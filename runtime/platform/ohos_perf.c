// OHOS GamePerformance (游戏场景感知): see ohos_perf.h. The documented C API lives in libgame_performance.z.so
// (<GameServiceKit/game_performance.h>), which this SDK's sysroot does not ship: the symbols are resolved with
// dlopen, and all types here are the header's opaque pointers, so only the documented prototypes and string formats
// are needed.
#include "ohos_perf.h"
#include <dlfcn.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

typedef struct GamePerformance_InitParameters GamePerformance_InitParameters;
typedef struct GamePerformance_ConfigInfo GamePerformance_ConfigInfo;
typedef struct GamePerformance_SceneInfo GamePerformance_SceneInfo;
typedef struct GamePerformance_PackageInfo GamePerformance_PackageInfo;

// importance 1 (least) .. 5 (most); one scene: the gameplay. Engine/game and device levels from the documented enums.
enum {
    SCENE_ID = 1,
    SCENE_IMPORTANCE = 4,
    ENGINE_TYPE_OTHERS = 200,
    GAME_TYPE_RPG = 2,
    LEVEL_HIGH = 3,
};

static struct {
    int (*init_create)(GamePerformance_InitParameters **);
    int (*init_destroy)(GamePerformance_InitParameters **);
    int (*init_set_bundle)(GamePerformance_InitParameters *, const char *);
    int (*init_set_version)(GamePerformance_InitParameters *, const char *);
    int (*init_run)(GamePerformance_InitParameters *);
    int (*pkg_create)(GamePerformance_PackageInfo **);
    int (*pkg_destroy)(GamePerformance_PackageInfo **);
    int (*pkg_bundle)(GamePerformance_PackageInfo *, const char *);
    int (*pkg_version)(GamePerformance_PackageInfo *, const char *);
    int (*pkg_engine)(GamePerformance_PackageInfo *, int);
    int (*pkg_game)(GamePerformance_PackageInfo *, int);
    int (*pkg_update)(GamePerformance_PackageInfo *);
    int (*cfg_create)(GamePerformance_ConfigInfo **);
    int (*cfg_destroy)(GamePerformance_ConfigInfo **);
    int (*cfg_cur_res)(GamePerformance_ConfigInfo *, const char *);
    int (*cfg_max_res)(GamePerformance_ConfigInfo *, const char *);
    int (*cfg_cur_fps)(GamePerformance_ConfigInfo *, int64_t);
    int (*cfg_max_fps)(GamePerformance_ConfigInfo *, int64_t);
    int (*cfg_aa)(GamePerformance_ConfigInfo *, bool);
    int (*cfg_multithread)(GamePerformance_ConfigInfo *, bool);
    int (*cfg_shadow)(GamePerformance_ConfigInfo *, bool);
    int (*cfg_particle)(GamePerformance_ConfigInfo *, bool);
    int (*cfg_update)(GamePerformance_ConfigInfo *);
    int (*scene_create)(GamePerformance_SceneInfo **);
    int (*scene_destroy)(GamePerformance_SceneInfo **);
    int (*scene_set_id)(GamePerformance_SceneInfo *, int64_t);
    int (*scene_set_importance)(GamePerformance_SceneInfo *, int);
    int (*scene_set_key_thread)(GamePerformance_SceneInfo *, const char *);
    int (*scene_set_cur_fps)(GamePerformance_SceneInfo *, int64_t);
    int (*scene_set_max_fps)(GamePerformance_SceneInfo *, int64_t);
    int (*scene_set_time)(GamePerformance_SceneInfo *, int64_t);
    int (*scene_set_cpu)(GamePerformance_SceneInfo *, int);
    int (*scene_set_gpu)(GamePerformance_SceneInfo *, int);
    int (*scene_set_ddr)(GamePerformance_SceneInfo *, int);
    int (*scene_update)(GamePerformance_SceneInfo *);
} g;

static bool g_tried, g_ready;
static GamePerformance_ConfigInfo *g_cfg;
static GamePerformance_SceneInfo *g_scene;
static int g_w, g_h, g_rate;
static bool g_aa, g_idle_cfg, g_idle_sent;
static int64_t g_scene_t0, g_last_tick;

static int64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

#define SYM(field, name) (*(void **)&g.field = dlsym(h, "HMS_GamePerformance_" name), g.field != NULL)

void ohos_perf_init(const char *bundle_name, const char *app_version) {
    if (g_tried) return;
    g_tried = true;
    void *h = dlopen("libgame_performance.z.so", RTLD_NOW | RTLD_LOCAL);
    if (!h) return;
    if (!(SYM(init_create, "CreateInitParameters") && SYM(init_destroy, "DestroyInitParameters") &&
          SYM(init_set_bundle, "InitParameters_SetBundleName") && SYM(init_set_version, "InitParameters_SetAppVersion") &&
          SYM(init_run, "Init") && SYM(pkg_create, "CreatePackageInfo") && SYM(pkg_destroy, "DestroyPackageInfo") &&
          SYM(pkg_bundle, "PackageInfo_SetBundleName") && SYM(pkg_version, "PackageInfo_SetAppVersion") &&
          SYM(pkg_engine, "PackageInfo_SetEngineType") && SYM(pkg_game, "PackageInfo_SetGameType") &&
          SYM(pkg_update, "UpdatePackageInfo") &&
          SYM(cfg_create, "CreateConfigInfo") && SYM(cfg_destroy, "DestroyConfigInfo") &&
          SYM(cfg_cur_res, "ConfigInfo_SetCurrentResolution") && SYM(cfg_max_res, "ConfigInfo_SetMaxResolution") &&
          SYM(cfg_cur_fps, "ConfigInfo_SetCurrentFrameRate") && SYM(cfg_max_fps, "ConfigInfo_SetMaxFrameRate") &&
          SYM(cfg_aa, "ConfigInfo_SetAntiAliasingEnabled") && SYM(cfg_multithread, "ConfigInfo_SetMultithreadingEnabled") &&
          SYM(cfg_shadow, "ConfigInfo_SetShadowEnabled") && SYM(cfg_particle, "ConfigInfo_SetParticleEnabled") &&
          SYM(cfg_update, "UpdateConfigInfo") &&
          SYM(scene_create, "CreateSceneInfo") && SYM(scene_destroy, "DestroySceneInfo") &&
          SYM(scene_set_id, "SceneInfo_SetSceneID") && SYM(scene_set_importance, "SceneInfo_SetImportanceLevel") &&
          SYM(scene_set_key_thread, "SceneInfo_SetKeyThread") && SYM(scene_set_cur_fps, "SceneInfo_SetCurrentFrameRate") &&
          SYM(scene_set_max_fps, "SceneInfo_SetMaxFrameRate") && SYM(scene_set_time, "SceneInfo_SetSceneTime") &&
          SYM(scene_set_cpu, "SceneInfo_SetRecommendedCpuLevel") &&
          SYM(scene_set_gpu, "SceneInfo_SetRecommendedGpuLevel") &&
          SYM(scene_set_ddr, "SceneInfo_SetRecommendedDdrLevel") && SYM(scene_update, "UpdateSceneInfo"))) {
        dlclose(h);
        memset(&g, 0, sizeof g);
        return;
    }
    GamePerformance_InitParameters *p = NULL;
    int rc = g.init_create(&p);
    if (rc == 0 && !p) rc = -1;
    if (rc == 0) rc = g.init_set_bundle(p, bundle_name);
    if (rc == 0) rc = g.init_set_version(p, app_version);
    if (rc == 0) rc = g.init_run(p);
    if (p) g.init_destroy(&p);
    if (rc != 0) {  // e.g. 1010300002 GAME_PERFORMANCE_AUTH_FAILED (app not registered in AGC): default scheduling
        dlclose(h);
        memset(&g, 0, sizeof g);
        return;
    }
    {   // PackageInfo: the app's identity + engine/game type (required fields bundleName/appVersion)
        GamePerformance_PackageInfo *pkg = NULL;
        if (g.pkg_create(&pkg) == 0 && pkg) {
            int r = g.pkg_bundle(pkg, bundle_name);
            if (r == 0) r = g.pkg_version(pkg, app_version);
            if (r == 0) r = g.pkg_engine(pkg, ENGINE_TYPE_OTHERS);
            if (r == 0) r = g.pkg_game(pkg, GAME_TYPE_RPG);
            if (r == 0) g.pkg_update(pkg);
            g.pkg_destroy(&pkg);
        }
    }
    if (g.cfg_create(&g_cfg) != 0) g_cfg = NULL;
    if (g.scene_create(&g_scene) != 0) g_scene = NULL;
    g_ready = true;
    g_scene_t0 = g_last_tick = now_ms();
}

// The picture plan the system is told about: resolution, frame rate, anti-aliasing, and - while the power tier
// has the cap down - shadows and particles off. A tier drop is exactly the case where the system should stop
// planning for the full-quality picture, so the flags travel with the frame rate instead of staying at true.
void ohos_perf_config(int width, int height, int fps, bool anti_aliasing) {
    g_w = width;
    g_h = height;
    g_rate = fps;
    g_aa = anti_aliasing;
    if (!g_ready || !g_cfg || width <= 0 || height <= 0 || fps <= 0) return;
    const bool full = !g_idle_cfg;
    char res[32];  // the documented format: AxB, e.g. 1260x1980
    snprintf(res, sizeof res, "%dx%d", width, height);
    int rc = g.cfg_cur_res(g_cfg, res);
    if (rc == 0) rc = g.cfg_max_res(g_cfg, res);
    if (rc == 0) rc = g.cfg_cur_fps(g_cfg, fps);
    if (rc == 0) rc = g.cfg_max_fps(g_cfg, fps);
    if (rc == 0) rc = g.cfg_aa(g_cfg, anti_aliasing);
    if (rc == 0) rc = g.cfg_multithread(g_cfg, true);  // the runtime stays multithreaded either way
    if (rc == 0) rc = g.cfg_shadow(g_cfg, full);
    if (rc == 0) rc = g.cfg_particle(g_cfg, full);
    if (rc == 0) g.cfg_update(g_cfg);
    if (rc == 0) g_idle_sent = g_idle_cfg;
}

void ohos_perf_tick(int fps, bool idle) {
    if (!g_ready) return;
    g_idle_cfg = idle;
    if (fps > 0 && (fps != g_rate || idle != g_idle_sent))  // the frame rate setting or the tier changed
        ohos_perf_config(g_w, g_h, fps, g_aa);
    int64_t now = now_ms();
    if (!g_scene || now - g_last_tick < 1000) return;
    g_last_tick = now;
    int rc = g.scene_set_id(g_scene, SCENE_ID);
    if (rc == 0) rc = g.scene_set_importance(g_scene, SCENE_IMPORTANCE);
    if (rc == 0) rc = g.scene_set_key_thread(g_scene, "render|logic");
    if (rc == 0) rc = g.scene_set_cur_fps(g_scene, g_rate);
    if (rc == 0) rc = g.scene_set_max_fps(g_scene, g_rate);
    if (rc == 0) rc = g.scene_set_time(g_scene, now - g_scene_t0);
    if (rc == 0) rc = g.scene_set_cpu(g_scene, LEVEL_HIGH);
    if (rc == 0) rc = g.scene_set_gpu(g_scene, LEVEL_HIGH);
    if (rc == 0) rc = g.scene_set_ddr(g_scene, LEVEL_HIGH);
    if (rc == 0) rc = g.scene_update(g_scene);
    if (rc != 0) g_ready = false;  // (if the service refuses, keep the default scheduling quietly)
}
