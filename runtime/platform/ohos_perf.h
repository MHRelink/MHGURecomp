// OHOS GamePerformance (游戏场景感知, Game Service Kit): reports the game's resolved configuration, its scenes and
// their frame rate to the system, which schedules CPU/GPU resources and thermal policy by scene.
// The C API is documented (libgame_performance.z.so, SystemCapability.GameService.GamePerformance) but the SDK's
// sysroot here has no GameServiceKit header or library, so the calls are resolved with dlopen at startup; a device
// without the library (or an app the service refuses, e.g. not registered in AGC: GAME_PERFORMANCE_AUTH_FAILED)
// keeps the system's default scheduling and every call here is a no-op.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// bundle / version between the app's own (the service checks the bundle name).
void ohos_perf_init(const char *bundle_name, const char *app_version);
// Window output size, current frame rate setting, anti-aliasing on: sent as ConfigInfo (UpdateConfigInfo).
void ohos_perf_config(int width, int height, int fps, bool anti_aliasing);
// The game's scene heartbeat (runtime/hle/vi.c): updates the scene's frame rate and duration once a second.
// `idle` says the power tier has dropped the cap (nothing is happening): the shadow/particle flags and the
// frame rate go down with it, so the system's resource plan follows the tier instead of the ini's setting.
void ohos_perf_tick(int fps, bool idle);

#ifdef __cplusplus
}
#endif
