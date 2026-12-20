// libhzos.meta.so for a headset that is not a Quest: the Horizon OS spatial
// audio streams Meta's Spatial SDK asks for (libMetaSpatialSDKSpatialAudio.so
// needs this library, which only Horizon OS has). Each call fails, so the SDK
// goes on without its spatialiser instead of failing to load.
#define HZ_EXPORT __attribute__((visibility("default")))
#define HZ_UNAVAILABLE (-1)

HZ_EXPORT int HzSpatialAudioStreamObject_create(void) { return HZ_UNAVAILABLE; }
HZ_EXPORT int HzSpatialAudioStreamObject_destroy(void) { return HZ_UNAVAILABLE; }
HZ_EXPORT int HzSpatialAudioStreamObject_executeParameters(void) { return HZ_UNAVAILABLE; }
HZ_EXPORT int HzSpatialAudioStreamAmbisonic_create(void) { return HZ_UNAVAILABLE; }
HZ_EXPORT int HzSpatialAudioStreamAmbisonic_destroy(void) { return HZ_UNAVAILABLE; }
HZ_EXPORT int HzSpatialAudioStreamAmbisonic_executeParameters(void) { return HZ_UNAVAILABLE; }
