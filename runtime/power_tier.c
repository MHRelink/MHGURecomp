// Dynamic frame-rate tiers (runtime/power_tier.h).
//
// vi_apply_framerate() (runtime/hle/vi.c) runs once per presented frame and calls
// power_tier_tick(); host_input_event() and the shell's touch entry call
// power_tier_note_input() on anything the player actually does. The tier writes the ini's
// live FPS through config_set_live_fps(), so the rest of the runtime (the guest's
// frame-rate object, the display's expected rate) simply follows config_live_fps().
//
// Tiers: with no input for a while the cap drops to idle fps. A menu or a pause screen
// drops after menu_quiet (a static menu needs nothing more); the game world waits
// idle_timeout (the player may be reading a dialogue). Input lifts it in the same frame.
//
// The ini's own value is the base the tiers return to; it is remembered while the tier is
// below it, so a settings change (which publishes the ini's FPS again) is picked up on the
// next tick instead of being frozen at whatever the tier last wrote.
#include "rt.h"
#include "power_tier.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "config.h"
#include "overlay.h"
#include "platform.h"

#define DEFAULT_IDLE_FPS 30
#define DEFAULT_IDLE_TIMEOUT 8.0f
#define DEFAULT_MENU_QUIET 2.0f

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static int g_enabled = 1;
static int g_base = 60;          // the ini's FPS (or MHGU_FRAMERATE), remembered while below the cap
static int g_idle = DEFAULT_IDLE_FPS;
static float g_idle_timeout = DEFAULT_IDLE_TIMEOUT;
static float g_menu_quiet = DEFAULT_MENU_QUIET;
static float g_quiet;            // seconds since the last input
static int g_env_read;
static int g_written = -1;       // what the tier last wrote into the live FPS (-1: untouched)
static void (*g_notify)(int fps);

static int env_int(const char *name, int fallback, int lo, int hi) {
    const char *v = getenv(name);
    if (!v || !*v) return fallback;
    if (!strcmp(v, "0") || !strcmp(v, "false")) return 0;
    int n = atoi(v);
    return n < lo || n > hi ? fallback : n;
}

static float env_float(const char *name, float fallback, float lo, float hi) {
    const char *v = getenv(name);
    if (!v || !*v) return fallback;
    float f = (float)atof(v);
    return f < lo || f > hi ? fallback : f;
}

static void read_env(void) {
    if (g_env_read) return;
    g_env_read = 1;
    g_idle = env_int("MHGU_IDLE_FPS", DEFAULT_IDLE_FPS, 5, 240);
    g_idle_timeout = env_float("MHGU_IDLE_TIMEOUT", DEFAULT_IDLE_TIMEOUT, 1.0f, 600.0f);
    g_menu_quiet = env_float("MHGU_MENU_QUIET", DEFAULT_MENU_QUIET, 0.5f, 600.0f);
    if (!g_idle) g_enabled = 0;  // MHGU_IDLE_FPS=0: the whole scheme off
}

// The live FPS as the ini means it: whatever is there now, unless the tier is the one that
// put it there (then the remembered base is still the truth).
static int base_fps(void) {
    int live = (int)lroundf(config_live_fps());
    if (g_written >= 0 && live == g_written) return g_base;
    g_base = live;
    return g_base;
}

static void publish(int fps) {
    if (fps == g_written) return;
    g_written = fps;
    config_set_live_fps((float)fps);
    if (g_notify) g_notify(fps);
}

// The runtime has to be up before a tier may touch the live FPS (config_runtime_init ran, the guest's
// frame-rate object exists). vi_apply_framerate() calls power_tier_tick() once per presented frame, which
// includes the guest's init_array and the loader's own setup, where the config atomics are not initialised
// yet: reading them there hands lroundf() a garbage value, and writing that back would corrupt the frame
// rate the game starts with.
static bool live_ready(void) {
    return config_runtime_ready();
}

void power_tier_tick(void) {
    read_env();
    if (!live_ready()) return;  // (startup: the config is not up yet, leave the FPS alone)
    pthread_mutex_lock(&g_lock);
    const int enabled = g_enabled && g_idle >= 5;
    g_quiet += 1.0f / 60.0f;  // (a tick arrives roughly once a presented frame; the exact rate does not matter)
    const int base = base_fps();
    const int menu = overlay_menu_open() ? 1 : 0;
    const int idle = g_idle;
    const float quiet = g_quiet;
    const float timeout = menu ? g_menu_quiet : g_idle_timeout;
    pthread_mutex_unlock(&g_lock);

    int want = base;
    if (enabled && idle < base && quiet >= timeout) want = idle;
    publish(want);
}

void power_tier_note_input(void) {
    read_env();
    pthread_mutex_lock(&g_lock);
    g_quiet = 0;
    pthread_mutex_unlock(&g_lock);
    if (!live_ready()) return;
    pthread_mutex_lock(&g_lock);
    const int base = g_written >= 0 ? g_base : (int)lroundf(config_live_fps());
    const int enabled = g_enabled && g_idle >= 5;
    pthread_mutex_unlock(&g_lock);
    if (enabled && base != (int)lroundf(config_live_fps())) publish(base);
}

bool power_tier_idle(void) {
    read_env();
    if (!live_ready()) return false;
    pthread_mutex_lock(&g_lock);
    const bool on = g_enabled && g_idle >= 5 && g_written >= 0 && g_written < g_base;
    pthread_mutex_unlock(&g_lock);
    return on;
}

int power_tier_current_fps(void) {
    read_env();
    if (!live_ready()) return 0;  // 0 = "no answer yet": the shell falls back to the ini's own FPS
    pthread_mutex_lock(&g_lock);
    const int enabled = g_enabled && g_idle >= 5;
    int fps = enabled && g_written >= 0 ? g_written : (int)lroundf(config_live_fps());
    pthread_mutex_unlock(&g_lock);
    return fps;
}

void power_tier_set_enabled(int on) {
    read_env();
    pthread_mutex_lock(&g_lock);
    const int was = g_enabled;
    g_enabled = on != 0;
    pthread_mutex_unlock(&g_lock);
    if (!live_ready()) return;
    pthread_mutex_lock(&g_lock);
    const int base = g_written >= 0 ? g_base : (int)lroundf(config_live_fps());
    pthread_mutex_unlock(&g_lock);
    if (was && !g_enabled) publish(base);
}

int power_tier_enabled(void) {
    read_env();
    pthread_mutex_lock(&g_lock);
    int on = g_enabled && g_idle >= 5;
    pthread_mutex_unlock(&g_lock);
    return on;
}

void power_tier_set_fps_notify(void (*fn)(int fps)) {
    read_env();
    pthread_mutex_lock(&g_lock);
    g_notify = fn;
    pthread_mutex_unlock(&g_lock);
}
