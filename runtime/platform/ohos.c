// OHOS (HarmonyOS NEXT) host bits beside runtime/platform/linux.c (PLATFORM=ohos, i.e. -DMHGU_OHOS=1).
//
// The same split as Android's runtime/platform/android.c: linux.c is the host layer, and the few things an app
// package changes live here. What differs from Android is only where they come from — the HAP sandbox instead of
// the Java activity:
//   - the files folder (settings, saves, mods, log.txt) is handed over by the ArkTS shell, which owns the picker and
//     its persisted URI grant; it exports it as MHGU_HOME before the runtime starts (a real POSIX path, which is
//     what the picker's virtual path is not: ohos/docs/ohos-pitfalls.md).
//   - env.txt in that folder is still how the debug switches are set (MHGU_QUICKHUNT, MHGU_VK_DRIVER, MHGU_NO_BC...):
//     a HAP has no environment to start with.
//   - the crash box of a PC build is hilog here: a fullscreen HAP has no message box to show.
//   - the assets a PC release has beside the exe (pipelines.list, bonus/system) are HAP rawfile, which only the
//     ArkTS side can read; the bridge unpacks them into MHGU_HOME before starting the runtime (phase 2: for now a
//     missing pipelines.list falls back to the runtime's built-in pipelines).
//
// The names are android_* on purpose: linux.c calls the same six helpers on both mobile platforms, and one name for
// one job keeps that file free of #ifdef pairs.
#define _GNU_SOURCE
#include <errno.h>
#include <limits.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include <pthread.h>

#include <SDL3/SDL.h>

#include "../config.h"

#include "../log.h"
#include "../rt.h"

#if defined(__has_include)
#if __has_include(<hilog/log.h>)
#include <hilog/log.h>
#define MHGU_HAVE_HILOG 1
#endif
#endif

#define OHOS_LOG_DOMAIN 0x4D4858  // 'MHX'

static char home_dir[1024];

// The guest address window (4 GB, runtime/src cpu.h's GUEST_BASE) is claimed before anything else can map there.
// OHOS gives a process 39-bit addresses on some kernels and REFUSES MAP_FIXED_NOREPLACE over free ranges, so the
// fixed 1 TB base of a PC build fails and main()'s constructor exits EXIT_CRASH_RECOMP before any of its own code
// runs (seen as `Unexpected call: exit(20)` with no runtime log at all). Pick a free candidate from /proc/self/maps
// instead and MAP_FIXED it there; GUEST_BASE reads this at every use (cpu.h).
uint64_t g_guest_base = 0x1000000000ull;

uint64_t ohos_pick_guest_base(uint64_t size) {
    static const uint64_t cands[] = {0x1000000000ull, 0x1400000000ull, 0x1800000000ull, 0x2000000000ull,
                                     0x3000000000ull, 0x4000000000ull, 0x6000000000ull, 0x8000000000ull};
    char *maps = NULL;
    FILE *mf = fopen("/proc/self/maps", "r");
    if (mf) {
        fseek(mf, 0, SEEK_END);
        long mlen = ftell(mf);
        fseek(mf, 0, SEEK_SET);
        maps = (char *)malloc((size_t)mlen + 1);
        if (maps) {
            if (fread(maps, 1, (size_t)mlen, mf) != (size_t)mlen) { free(maps); maps = NULL; }
            else maps[mlen] = 0;
        }
        fclose(mf);
    }
    if (!maps) return 0;  // without a snapshot assume nothing is free: never stomp
    uint64_t chosen = 0;
    for (unsigned i = 0; i < sizeof cands / sizeof *cands && !chosen; i++) {
        const uint64_t lo = cands[i], hi = cands[i] + size;
        bool busy = false;
        for (char *ln = maps; ln && *ln; ) {
            uint64_t a = 0, b = 0;
            if (sscanf(ln, "%lx-%lx", &a, &b) == 2 && a < hi && b > lo) { busy = true; break; }
            char *nl = strchr(ln, '\n');
            ln = nl ? nl + 1 : NULL;
        }
        if (!busy) chosen = cands[i];
    }
    free(maps);
    return chosen;
}

// The app's files folder: what the ArkTS shell chose (MHGU_HOME), else the sandbox's own files dir ($HOME).
const char *android_home(void) {
    if (home_dir[0]) return home_dir;
    const char *from_shell = getenv("MHGU_HOME");
    const char *fallback = getenv("HOME");
    const char *use = (from_shell && *from_shell == '/') ? from_shell
                    : (fallback && *fallback == '/') ? fallback
                    : "/data/storage/el2/base/haps/entry/files";
    snprintf(home_dir, sizeof home_dir, "%s", use);
    return home_dir;
}

// The settings panel's Files folder picker changes the files folder at run time (what=8): update the cached
// android_home() value together with the environment, so the two paths (getenv vs android_home) never disagree.
void ohos_set_home(const char *dir) {
    if (!dir || !*dir) return;
    setenv("MHGU_HOME", dir, 1);
    snprintf(home_dir, sizeof home_dir, "%s", dir);
}

void android_load_env(void) {
    char path[1100];
    snprintf(path, sizeof path, "%s/env.txt", android_home());
    FILE *f = fopen(path, "r");
    if (!f) return;
    char line[1024];
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        char *eq = strchr(line, '=');
        if (line[0] == '#' || !eq || eq == line) continue;
        *eq = 0;
        setenv(line, eq + 1, 1);
    }
    fclose(f);
    rt_log("[ohos] env.txt read from %s\n", path);
}

// The ArkTS shell hands the files folder over (MHGU_HOME) before the runtime is entered; the working directory has
// to move there: main.c's own chdir sits in plat_standalone, which is skipped when MHGU_GAME_DIR is given (a folder
// picked by the player), so mhgurecomp.ini/mods/log.txt were looked up in "/" and could not be written.
void android_first_start(void) {
    const char *home = android_home();
    if (home && *home) {
        mkdir(home, 0755);
        if (chdir(home) != 0) rt_log("[ohos] chdir(%s) failed: %s\n", home, strerror(errno));
    }
}

// pipelines.list / bonus/system come from the HAP's rawfile, which only ArkTS can read: the bridge writes them into
// the files folder before starting the runtime. Nothing to unpack from inside the sandbox.
void android_unpack_assets(void) {}

// The game stopped on an error: leave a marker so the next start can offer the log (the ArkTS shell reads it).
void android_mark_crash(void) {
    char path[1100];
    snprintf(path, sizeof path, "%s/last-run-crashed", android_home());
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) close(fd);
}

void android_error_box(const char *msg) {
    // The launcher polls this file and shows it as a dialog (an app has no OS message box; Android's SDL_ShowMessageBox
    // ends in an AlertDialog).
    {
        char path[1100];
        const char *app = getenv("MHGU_APP_HOME");
        if (!app || !*app) app = android_home();
        snprintf(path, sizeof path, "%s/last_error.txt", app);
        FILE *out = fopen(path, "w");
        if (out) { fputs(msg ? msg : "", out); fclose(out); }
    }
#ifdef MHGU_HAVE_HILOG
    OH_LOG_Print(LOG_APP, LOG_ERROR, OHOS_LOG_DOMAIN, "MHGU", "%{public}s", msg);
#else
    (void)msg;
#endif
    fflush(stderr);
}

// ------------------------------------------------------------------ the settings panel's folder pickers
// The ArkTS shell owns the picker (native cannot persist-pick a URI). A request for the save's folder (4) or the game
// files' folder (7) goes to the shell through ui.c's ohos path; the shell calls mhgu_ohos_pick_folder(what, path) with
// what it chose, and the settings panel takes it from ui_take_picked_folder() on its next frame.
static char picked_path[1100];
static SDL_AtomicInt picked_ready;  // the kind (4/7/8/11) that chose picked_path
// The ArkTS thread writes picked_path, the game thread reads it: the atomic flag is not enough to keep the reader from
// seeing a half-copied path (the settings panel would then save a spliced directory).
static pthread_mutex_t picked_mu = PTHREAD_MUTEX_INITIALIZER;

void mhgu_ohos_pick_folder(int what, const char *path) {
    if (!path || !*path) {
        SDL_SetAtomicInt(&picked_ready, 0);
        return;
    }
    pthread_mutex_lock(&picked_mu);
    snprintf(picked_path, sizeof picked_path, "%s", path);
    pthread_mutex_unlock(&picked_mu);
    SDL_SetAtomicInt(&picked_ready, what);
}

int android_take_picked(char *out, size_t size) {
    int what = SDL_SetAtomicInt(&picked_ready, 0);
    if (what) {
        pthread_mutex_lock(&picked_mu);
        snprintf(out, size, "%s", picked_path);
        pthread_mutex_unlock(&picked_mu);
    }
    return what;
}

// android_import: on Android the app copies files in and out itself in Java. On OHOS the shell does it (what 1..9, 13
// in UiRequests.ets) and reports back through mhgu_finish_ui_request; nothing to do here.
bool android_import(int what, bool running) {
    (void)what;
    (void)running;
    return false;
}

// [Android] GameFolder from the ini: the game files elsewhere than the app's data/. main.c needs it before the
// settings can load (config_load wants the window system), so this reads that one line directly. Same as android.c's.
void android_game_folder(char *out, size_t size) {
    char path[1100];
    config_path(path, sizeof path);
    FILE *f = fopen(path, "r");
    if (!f) return;
    char line[1400];
    while (fgets(line, sizeof line, f)) {
        char *s = line;
        while (*s == ' ' || *s == '\t') s++;
        if (strncasecmp(s, "GameFolder", 10)) continue;
        s += 10;
        while (*s == ' ' || *s == '\t') s++;
        if (*s++ != '=') continue;
        while (*s == ' ' || *s == '\t') s++;
        s[strcspn(s, ";#\r\n")] = 0;
        for (char *e = s + strlen(s); e > s && (e[-1] == ' ' || e[-1] == '\t'); ) *--e = 0;
        if (*s) snprintf(out, size, "%s", s);
        break;
    }
    fclose(f);
}

// The settings have loaded (ui.c calls this after config_load). The ArkTS shell already put MHGU_GAME_DIR in the
// environment before the runtime started, so there is nothing left to do here beyond noting an ini-only choice:
// main.c read g_game_dir long ago, and a change needs the restart the panel asks for anyway.
void android_config_loaded(void) {
    const char *env = getenv("MHGU_GAME_DIR");
    char folder[1100] = "";
    android_game_folder(folder, sizeof folder);
    if (folder[0] && (!env || strcmp(env, folder) != 0))
        LOG("[ohos] ini GameFolder=%s differs from MHGU_GAME_DIR=%s: the restart applies it\n", folder, env ? env : "(unset)");
}

// main.c asks, when the game files are missing, whether the player wants to pick them now (Android opens
// ImportActivity). On OHOS the ArkTS shell owns the picker and only does that from the launcher: the runtime's
// message box already tells the player what to put where, so there is nothing to offer from here.
bool android_offer_import(const char *msg, char *data, size_t size) {
    (void)msg;
    (void)data;
    (void)size;
    return false;
}

// [Performance] ShowTemperature (runtime/overlay.cpp temperature_text): the battery's temperature in tenths of a
// degree C, INT_MIN while not known. The ArkTS shell polls batteryInfo.batteryTemperature and thermal.getLevel()
// every 2 s and hands them over through mhgu_ohos_thermal() (NAPI thermal()), because the OHOS SDK exposes
// neither to native code. Levels 0..6 line up with Android's thermal status.
static SDL_AtomicInt g_temp_tenths = {INT_MIN};
static SDL_AtomicInt g_thermal_level = {-1};

int android_temperature(void) {
    return SDL_GetAtomicInt(&g_temp_tenths);
}

int mhgu_ohos_thermal_level(void) {
    return SDL_GetAtomicInt(&g_thermal_level);
}

void mhgu_ohos_thermal(int temp_tenths, int level) {
    SDL_SetAtomicInt(&g_temp_tenths, temp_tenths);
    SDL_SetAtomicInt(&g_thermal_level, level);
}

// [Performance] ShowPower (runtime/perfstats.c): the same 1 s shell poll also reads the battery's
// voltage, current and charge status, because the OHOS SDK exposes none of them to native code either.
#include "../perfstats.h"
void mhgu_ohos_set_device_stats(int uv, int ma, int charge_state) {
    perfstats_sample(uv, ma, charge_state);
}
