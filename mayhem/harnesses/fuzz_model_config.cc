// Fuzzes gemma.cpp's IFields deserializer (io/fields.cc ReadVisitor) on the two IFields blobs of
// every .sbs weights file, using the same u32 stream for both:
//  - `config`: ModelConfig::Read (gemma/configs.cc VisitFields for ModelConfig, LayerConfig,
//    VitConfig, nested vectors/strings), then Write()/Read()/Print() on what it read;
//  - `toc`: the sequence of MatPtr tensor descriptors (util/mat.h VisitFields), read with the same
//    loop as ModelStore::ReadMatPtrs (gemma/model_store.cc), including its TypeBits(GetType()).
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <vector>

#include "compression/types.h"
#include "gemma/configs.h"
#include "io/fields.h"
#include "util/mat.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  // The serialized form is a u32 stream (SerializedSpan); copy into an exact-size aligned vector.
  std::vector<uint32_t> u32(size / sizeof(uint32_t));
  if (!u32.empty()) memcpy(u32.data(), data, u32.size() * sizeof(uint32_t));
  const gcpp::SerializedSpan span(u32.data(), u32.size());

  gcpp::ModelConfig config;
  const gcpp::IFields::ReadResult result = config.Read(span, 0);
  if (result.pos != 0) {
    std::vector<uint32_t> out = config.Write();
    gcpp::ModelConfig again;
    if (!out.empty()) again.Read(gcpp::SerializedSpan(out.data(), out.size()), 0);
    config.Print();
  }

  // ModelStore::ReadMatPtrs: HWY_ABORTs when result.pos == 0 ("Deserializing MatPtr failed"),
  // so stop there instead; otherwise advance by pos + extra_u32 exactly as it does.
  size_t bits = 0;
  for (size_t pos = 0; pos < span.size();) {
    gcpp::MatPtr mat;
    const gcpp::IFields::ReadResult r = mat.Read(span, pos);
    if (r.pos == 0) break;
    pos = r.pos + r.extra_u32;
    bits += gcpp::TypeBits(mat.GetType()) + strlen(mat.Name());
  }
  if (bits == 1) config.Print();  // keep `bits` observable
  return 0;
}
