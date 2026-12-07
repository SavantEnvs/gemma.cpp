// Fuzzes gemma.cpp's BlobStore container reader (io/blob_store.cc): BlobReader's constructor (V1/V2
// header + directory parsing, BlobStore::IsValid, BytesBeforeBlobs/BytesAfterBlobs, GetRange),
// then Keys/Range/Find/CallWithSpan on every blob and Map(), as ModelStore does on a .sbs file.
// BlobReader only takes a Path, so the input is put in an in-memory file (memfd) and opened via
// /proc/self/fd — no filesystem write, so it works when the image and /tmp are read-only.
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <sys/mman.h>
#include <unistd.h>

#include "io/blob_store.h"
#include "io/io.h"

namespace {

// Mirrors of the constants in io/blob_store.cc (file-local there).
constexpr uint32_t kMagic = 0x0A534253;  // BlobStore::kMagic
constexpr uint64_t kMaxBlobs = 16 * 1024;  // BlobStore::kMaxBlobs
constexpr uint64_t kBlobAlign = 256;     // kBlobAlign
constexpr uint64_t kHeader = 16;         // sizeof(Header)
constexpr uint64_t kDirEntry = 32;       // 2 * kU128Bytes per blob

uint32_t U32(const uint8_t* p) { uint32_t v; memcpy(&v, p, 4); return v; }
uint64_t U64(const uint8_t* p) { uint64_t v; memcpy(&v, p, 8); return v; }
uint64_t RoundUp(uint64_t x) { return (x + kBlobAlign - 1) / kBlobAlign * kBlobAlign; }

// BlobReader's contract is "Aborts on error" (io/blob_store.h): BlobReader::BlobReader HWY_ABORTs
// on a zero-sized file, BlobStore::BlobStore HWY_ABORTs when neither header parses ("Failed to read
// BlobStore header or directory"), the Parse*V1/V2 functions HWY_ASSERT(IsValid(...)), and
// IsValid/BlobReader call GetRange, which HWY_ASSERTs offset % kBlobAlign == 0, bytes != 0 and
// offset + bytes <= file_bytes. This returns false exactly when one of those deliberate aborts
// would fire, replaying the same checks in the same order on the same bytes, and true otherwise.
// It does NOT reject inputs that reach a memory-safety problem first: when BytesAfterBlobs would
// size its vector from an inconsistent blob end (blob_end > file_bytes, or a V2 tail too small
// for header + directory), the input is passed to the library before the chain check.
bool WouldNotAbort(const uint8_t* d, uint64_t size) {
  if (size == 0) return false;  // BlobReader: "Zero-sized file"
  // ParseHeaderAndDirectoryV1: header at 0; magic, num_blobs != 0, <= kMaxBlobs, directory
  // readable. Any of these failing falls through to V2. Passing them, IsValid must hold.
  bool v2 = true;
  uint64_t hdr = 0, dir = 0;
  if (size >= kHeader && U32(d) == kMagic && U32(d + 4) != 0 && U32(d + 4) <= kMaxBlobs &&
      kHeader + kDirEntry * U32(d + 4) <= size) {
    v2 = false;
    hdr = 0;
    dir = kHeader;
  } else {
    // ParseHeaderAndDirectoryV2: header in the last 16 bytes; magic, num_blobs <= kMaxBlobs,
    // directory immediately before it (File::Read fails if it would start before offset 0).
    if (size < kHeader) return false;
    hdr = size - kHeader;
    if (U32(d + hdr) != kMagic || U32(d + hdr + 4) > kMaxBlobs) return false;
    if (kDirEntry * U32(d + hdr + 4) > hdr) return false;
    dir = hdr - kDirEntry * U32(d + hdr + 4);
  }
  const uint64_t nb = U32(d + hdr + 4);
  const uint64_t file_bytes = U64(d + hdr + 8);
  // IsValid: directory non-empty / num_blobs != 0, file_bytes == actual size.
  if (nb == 0 || file_bytes != size) return false;
  // BytesBeforeBlobs: V1 HWY_ASSERTs num_blobs < kMaxBlobs in PaddedHeaderAndDirBytes.
  if (!v2 && nb >= kMaxBlobs) return false;
  const uint64_t before = v2 ? RoundUp(kHeader) : RoundUp(kHeader + kDirEntry * nb);
  // Directory: num_blobs u128 keys, then num_blobs u128 {lo = offset, hi = bytes}.
  auto range = [&](uint64_t i, uint64_t& off, uint64_t& bytes) {  // GetRange's asserts
    off = U64(d + dir + 16 * nb + 16 * i);
    bytes = U64(d + dir + 16 * nb + 16 * i + 8);
    return off % kBlobAlign == 0 && bytes != 0 && off + bytes <= file_bytes;  // same u64 math
  };
  // BytesAfterBlobs: GetRange(num_blobs - 1), then a vector sized from the blob end.
  uint64_t off, bytes;
  if (!range(nb - 1, off, bytes)) return false;
  const uint64_t blob_end = RoundUp(off + bytes);
  if (blob_end > file_bytes) return true;                        // library's own size math
  if (v2 && file_bytes - blob_end < kHeader + kDirEntry * nb) return true;  // ditto
  const uint64_t after = file_bytes - blob_end;
  // IsValid loop: every blob back to back from `before`, GetRange asserts on each.
  uint64_t expected = before;
  for (uint64_t i = 0; i < nb; ++i) {
    if (!range(i, off, bytes)) return false;
    if (off != expected) return false;
    expected = RoundUp(expected + bytes);
  }
  // IsValid: blobs end at the file end, with or without the trailing padding/directory.
  return expected == file_bytes || expected + after == file_bytes;
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  if (!WouldNotAbort(data, size)) return -1;
  const int fd = memfd_create("fuzz_blob_reader", 0);
  if (fd < 0) abort();  // environment failure, not an input property: make it loud
  size_t done = 0;
  while (done < size) {
    const ssize_t n = write(fd, data + done, size - done);
    if (n <= 0) abort();
    done += static_cast<size_t>(n);
  }
  const std::string path = "/proc/self/fd/" + std::to_string(fd);
  {
    gcpp::BlobReader reader{gcpp::Path(path.c_str())};
    uint64_t sum = 0;
    for (size_t i = 0; i < reader.Keys().size(); ++i) {
      const std::string& key = reader.Keys()[i];
      const gcpp::BlobRange& range = reader.Range(i);
      sum += range.offset + range.bytes;
      reader.CallWithSpan<uint8_t>(key, [&sum](hwy::Span<const uint8_t> span) {
        for (size_t j = 0; j < span.size(); ++j) sum += span[j];
      });
    }
    gcpp::MapPtr mapped = reader.Map();
    if (mapped && reader.file_bytes() != 0) sum += mapped[reader.file_bytes() - 1];
    if (sum == 1) fprintf(stderr, "%s\n", "");  // keep `sum` observable
  }
  close(fd);
  return 0;
}
