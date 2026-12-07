// Fuzzes PaliGemma's PPM (P6) image reader (paligemma/image.cc ReadPPM), then the Resize and
// GetPatch steps the vision encoder runs on every loaded image. The input is passed as an
// exact-size heap copy so ASan sees reads past its end.
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <memory>

#include "paligemma/image.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  std::unique_ptr<char[]> buf(new char[size ? size : 1]);
  if (size) memcpy(buf.get(), data, size);
  gcpp::Image image;
  if (!image.ReadPPM(hwy::Span<const char>(buf.get(), size))) return 0;
  image.Resize(224, 224);
  float patch[14 * 14 * 3];
  image.GetPatch(0, patch);
  image.GetPatch(255, patch);
  return 0;
}
