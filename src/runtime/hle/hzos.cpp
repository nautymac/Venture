#include "core/hle.h"
#include "core/linker.h"
#include "core/process.h"
#include "common/log.h"

#include <atomic>
#include <cstdint>

// libhzos.meta.so: Horizon OS's spatial audio streams. Meta's Spatial SDK
// (Disney+) ships libMetaSpatialSDKSpatialAudio.so, which lists this library in
// DT_NEEDED; only Horizon OS has it, so without it the SDK's audio library fails
// to load. Every call reports the feature unavailable (-1) and the SDK goes on
// without its spatialiser, as on a headset that is not a Quest.
namespace venture::hle::hzos {
void register_libraries() {
  // The Spatial SDK ships for arm64 only.
  if (process_config().isa() != GuestIsa::a64) return;
  auto library = std::make_shared<HleLibrary>(
      "libhzos.meta.so", std::vector<std::string>{"/system/lib64/libhzos.meta.so"});
  for (const char* name : {"HzSpatialAudioStreamObject_create", "HzSpatialAudioStreamObject_destroy",
                           "HzSpatialAudioStreamObject_executeParameters", "HzSpatialAudioStreamAmbisonic_create",
                           "HzSpatialAudioStreamAmbisonic_destroy", "HzSpatialAudioStreamAmbisonic_executeParameters"})
    library->add_function(name, make_thunk(library->soname(), name, [](CallContext& ctx) {
      static std::atomic_bool said{false};
      if (!said.exchange(true))
        log::info("hzos", "Horizon OS spatial audio unavailable: the Spatial SDK plays without it");
      ctx.return_x(static_cast<std::uint64_t>(-1));
    }));
  Linker::get().register_hle_library(std::move(library));
}
}  // namespace venture::hle::hzos
