// Touch, as the ArkTS shell sees it (XComponent onTouch), into the runtime: the port's own touch controls
// (runtime/touch.cpp) and its settings panel are driven by SDL finger events, which SDL's OHOS video driver does not
// produce for an XComponent in SURFACE mode — the shell forwards the fingers here instead.
//
// Coordinates arrive normalized to the component (0..1, y down), which is what SDL_TouchFingerEvent carries, so the
// runtime's own scaling (window size, safe areas) stays the single place that decides where a control is.
#define _GNU_SOURCE
#include <SDL3/SDL.h>

#include "../power_tier.h"  // idle frame-rate tier: a touch lifts it at once
#include <stdio.h>
#include <errno.h>
#include <string.h>
#include <stdlib.h>
#include <stdint.h>
#include <pthread.h>
#include <stdio.h>
#include <errno.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>

// phase: 0 down, 1 motion, 2 up, 3 canceled (the shell's TouchType order).
int mhgu_ohos_touch(int phase, int64_t id, float x, float y) {
    power_tier_note_input();  // idle frame-rate tier: a touch lifts it at once (runtime/power_tier.c)
    SDL_Event e;
    SDL_zero(e);
    switch (phase) {
        case 0: e.type = SDL_EVENT_FINGER_DOWN; break;
        case 1: e.type = SDL_EVENT_FINGER_MOTION; break;
        case 3: e.type = SDL_EVENT_FINGER_CANCELED; break;
        default: e.type = SDL_EVENT_FINGER_UP; break;
    }
    static float last_x[32], last_y[32];
    unsigned slot = (unsigned)id & 31;
    e.tfinger.type = e.type;
    e.tfinger.timestamp = SDL_GetTicksNS();
    e.tfinger.touchID = 1;                        // one touchscreen (SDL's mouse/touch emulation stays on)
    e.tfinger.fingerID = (SDL_FingerID)id;
    e.tfinger.x = x < 0 ? 0 : x > 1 ? 1 : x;
    e.tfinger.y = y < 0 ? 0 : y > 1 ? 1 : y;
    e.tfinger.dx = e.tfinger.x - last_x[slot];
    e.tfinger.dy = e.tfinger.y - last_y[slot];
    e.tfinger.pressure = e.type == SDL_EVENT_FINGER_UP || e.type == SDL_EVENT_FINGER_CANCELED ? 0.0f : 1.0f;
    if (e.type == SDL_EVENT_FINGER_DOWN) { e.tfinger.dx = e.tfinger.dy = 0.0f; }
    last_x[slot] = e.tfinger.x;
    last_y[slot] = e.tfinger.y;
    return SDL_PushEvent(&e) ? 0 : -1;
}

// The system back key (the shell's onBackPress): the game's menus and the settings panel read Escape, as SDL sends it
// on Android. sc/kc are SDL's (SDL_SCANCODE_ESCAPE / SDLK_ESCAPE here).
int mhgu_ohos_key(int scancode, int keycode, int down) {
    SDL_Event e;
    SDL_zero(e);
    e.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    e.key.scancode = (SDL_Scancode)scancode;
    e.key.key = (SDL_Keycode)keycode;
    e.key.down = down != 0;
    return SDL_PushEvent(&e) ? 0 : -1;
}

// Mouse, as a 2in1's shell sees it (XComponent onMouse / onAxisEvent). The desktop port reads SDL's mouse events to
// capture the pointer, drive the hunt camera and the in-game menus (runtime/host_input.c), and SDL's OHOS driver does
// not produce them for an XComponent in SURFACE mode: the shell forwards the pointer here instead.
//
// x/y are normalized to the component (0..1, y down), like the finger events above, so the runtime's own window
// scaling stays the single place that decides where a control is. dx/dy are the same units: host_input.c scales a
// motion event's x/y by the window width, so (x + dx, y + dy) lands on the next point, which is what a relative
// move means. button: 0 left / 1 right / 2 middle (SDL_BUTTON_LEFT..MIDDLE). action: 0 press, 1 release.
int mhgu_ohos_mouse(int action, int button, float x, float y) {
    static bool held[8];
    SDL_Event e;
    SDL_zero(e);
    x = x < 0 ? 0 : x > 1 ? 1 : x;
    y = y < 0 ? 0 : y > 1 ? 1 : y;
    if (action < 0) {  // (-1: a bare move: no button involved)
        e.type = SDL_EVENT_MOUSE_MOTION;
        e.motion.timestamp = SDL_GetTicksNS();
        e.motion.which = 1;  // (the one mouse SDL's OHOS driver registers for the shell's pointer)
        e.motion.state = 0;
        for (int i = 0; i < 8; i++) if (held[i]) e.motion.state |= SDL_BUTTON_MASK(i + 1);
        e.motion.x = e.motion.xrel = x;  // (only the delta is used: host_input.c adds xrel to the pointer's counts)
        e.motion.y = e.motion.yrel = y;
        return SDL_PushEvent(&e) ? 0 : -1;
    }
    if (button < 0 || button > 7) return -1;
    const bool down = action == 0;
    held[button] = down;
    e.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
    e.button.timestamp = SDL_GetTicksNS();
    e.button.which = 1;
    e.button.button = (Uint8)(button + 1);
    e.button.down = down;
    e.button.clicks = 1;
    e.button.x = x;
    e.button.y = y;
    return SDL_PushEvent(&e) ? 0 : -1;
}

// The wheel, as the shell sees it (onAxisEvent, vertical axis): notches > 0 is up (away from the player), the
// sign host_input.c expects for a turn of the menu pointer or a zoom step.
int mhgu_ohos_wheel(int notches) {
    SDL_Event e;
    SDL_zero(e);
    e.type = SDL_EVENT_MOUSE_WHEEL;
    e.wheel.timestamp = SDL_GetTicksNS();
    e.wheel.which = 1;
    e.wheel.integer_x = 0;
    e.wheel.integer_y = notches;
    e.wheel.direction = SDL_MOUSEWHEEL_NORMAL;
    return SDL_PushEvent(&e) ? 0 : -1;
}

// App lifecycle as ArkTS sees it: 0 foreground, 1 background. SDL's OHOS backend does not send SDL's application
// events itself, and runtime/host_input.c resets the touch controls and stops haptics on WILL_ENTER_BACKGROUND.
int mhgu_ohos_app(int state) {
    SDL_Event e;
    SDL_zero(e);
    e.type = state ? SDL_EVENT_WILL_ENTER_BACKGROUND : SDL_EVENT_WILL_ENTER_FOREGROUND;
    int rc = SDL_PushEvent(&e) ? 0 : -1;
    e.type = state ? SDL_EVENT_DID_ENTER_BACKGROUND : SDL_EVENT_DID_ENTER_FOREGROUND;
    if (!SDL_PushEvent(&e)) rc = -1;
    // host_input.c 消费的是 WINDOW_FOCUS_LOST/GAINED（清按键/触屏、Audio MuteInBackground 静音）；
    // 上面两个后台事件全仓无消费者，只推它们会让切后台继续出声、按键残留。
    SDL_zero(e);
    e.type = state ? SDL_EVENT_WINDOW_FOCUS_LOST : SDL_EVENT_WINDOW_FOCUS_GAINED;
    if (!SDL_PushEvent(&e)) rc = -1;
    return rc;
}

// The settings panel's "MHGU CLOUD" row asks the shell to open its cloud page. Store the save path; ArkTS polls
// mhgu.takeCloudRequest() and navigates. (Android does the same through JNI's openCloud().)
#include <stdatomic.h>
static char g_cloud_path[1024];
static _Atomic int g_cloud_req;
// The ArkTS shell drains these queues over NAPI. It used to poll both on a 500 ms timer; the shell now
// hands us a "wakeup" hook (ohos_set_request_notify_hook) that pokes its JS thread as soon as something
// lands, so the timer is gone and idle costs no ArkTS wakeups. Weak: the shell may not have set it.
void (*ohos_request_notify_hook)(void) = NULL;
void ohos_set_request_notify_hook(void (*fn)(void)) { ohos_request_notify_hook = fn; }

void ohos_cloud_request(const char *save_path) {
    snprintf(g_cloud_path, sizeof g_cloud_path, "%s", save_path ? save_path : "");
    atomic_store(&g_cloud_req, 1);
    if (ohos_request_notify_hook) ohos_request_notify_hook();
}
const char *mhgu_take_cloud_request(void) {
    if (!atomic_exchange(&g_cloud_req, 0)) return NULL;
    return g_cloud_path;
}

// Read/write one key in the runtime's settings file (section/key). The ArkTS shell's panels edit the same file
// config_load() reads; the game must be restarted for boot settings (the panel says so).
// The name comes from config.c's config_path(): MHGU_CONFIG wins, else mhguxx-relink.ini in MHGU_HOME. Writing to a
// hard-coded mhgurecomp.ini (as this did) meant the runtime never saw a single value the shell had saved.
#include <ctype.h>
static void ini_path(char *out, size_t n) {
    const char *cfg = getenv("MHGU_CONFIG");
    if (cfg && *cfg) { snprintf(out, n, "%s", cfg); return; }
    const char *home = getenv("MHGU_HOME");
    snprintf(out, n, "%s/mhguxx-relink.ini", home && *home ? home : ".");
}

int mhgu_ohos_ini_get(const char *section, const char *key, char *out, size_t n) {
    char path[1100];
    ini_path(path, sizeof path);
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    char line[512];
    bool in = false;
    int found = -1;
    while (fgets(line, sizeof line, f)) {
        char *p = line;
        while (*p && isspace((unsigned char)*p)) p++;
        if (*p == '[') {
            char *e = strchr(p, ']');
            if (e) { *e = 0; in = !strcmp(p + 1, section); }
            continue;
        }
        if (!in || *p == ';' || *p == '#') continue;
        char *eq = strchr(p, '=');
        if (!eq) continue;
        *eq = 0;
        char *ke = eq;
        while (ke > p && isspace((unsigned char)ke[-1])) ke--;
        *ke = 0;
        if (strcmp(p, key)) continue;
        char *v = eq + 1;
        while (*v && isspace((unsigned char)*v)) v++;
        char *ve = v + strlen(v);
        // (with a full 511-byte line, ve sits one past the buffer's last byte: trim first, then terminate only when
        // there is a byte to write, or the old *ve = 0 wrote outside line[])
        while (ve > v && (isspace((unsigned char)ve[-1]) || ve[-1] == '\r')) ve--;
        if (ve < line + sizeof line) *ve = 0; else v[sizeof line - 1 - (size_t)(v - line)] = 0;
        snprintf(out, n, "%s", v);
        found = 0;
        break;
    }
    fclose(f);
    return found;
}

// Replace (or append) section/key=value in the ini; a full rewrite via a temp file.
int mhgu_ohos_ini_set(const char *section, const char *key, const char *value) {
    char path[1100], tmp[1110];
    ini_path(path, sizeof path);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(path, "r");
    FILE *o = fopen(tmp, "w");
    if (!o) { if (f) fclose(f); return -1; }
    if (f) {
        char line[512];
        bool in = false, done = false;
        char sect[128] = {0};
        while (fgets(line, sizeof line, f)) {
            char *p = line;
            while (*p && isspace((unsigned char)*p)) p++;
            if (*p == '[') {
                char *e = strchr(p, ']');
                if (e) {
                    *e = 0;
                    snprintf(sect, sizeof sect, "%s", p + 1);
                    in = !strcmp(sect, section);
                }
                fputs(line, o);
                continue;
            }
            if (in && !done && *p != ';' && *p != '#') {
                char *eq = strchr(p, '=');
                if (eq) {
                    *eq = 0;
                    char *ke = eq;
                    while (ke > p && isspace((unsigned char)ke[-1])) ke--;
                    *ke = 0;
                    if (!strcmp(p, key)) {
                        fprintf(o, "%s = %s\n", key, value);
                        done = true;
                        continue;
                    }
                }
            }
            fputs(line, o);
        }
        fclose(f);
        if (!done) fprintf(o, "%s = %s\n", key, value);
    } else {
        fprintf(o, "[%s]\n%s = %s\n", section, key, value);
    }
    fclose(o);
    if (rename(tmp, path) != 0) {
        remove(tmp);
        return -2;
    }
    return 0;
}

// Folder/import/export requests from the settings panel (ui.c), forwarded to ArkTS: the shell owns the picker and
// fileIo (native cannot persist-pick a URI). The shell reads these with mhgu.takeUiRequest().
#include <stdbool.h>
typedef struct {
    int what;
    char from[1100];
    char to[1100];
    bool running;
} UiRequest;
static UiRequest g_ui_req;
static _Atomic int g_ui_pending;
// The game thread writes g_ui_req (1100-byte paths), the ArkTS thread serializes it: the atomic flag alone only says
// "something is pending", it does not stop a reader from seeing a half-written path. The mutex covers the struct.
static pthread_mutex_t g_ui_mu = PTHREAD_MUTEX_INITIALIZER;
void ohos_ui_request(int what, const char *from, const char *to, bool running) {
    pthread_mutex_lock(&g_ui_mu);
    g_ui_req.what = what;
    snprintf(g_ui_req.from, sizeof g_ui_req.from, "%s", from ? from : "");
    snprintf(g_ui_req.to, sizeof g_ui_req.to, "%s", to ? to : "");
    g_ui_req.running = running;
    pthread_mutex_unlock(&g_ui_mu);
    atomic_store(&g_ui_pending, 1);
    if (ohos_request_notify_hook) ohos_request_notify_hook();
}

// Serialize into "what|from|to|running" for the NAPI string return (empty when nothing pending).
const char *mhgu_take_ui_request(void) {
    static char buf[2400];
    static pthread_mutex_t take_mu = PTHREAD_MUTEX_INITIALIZER;
    if (!atomic_exchange(&g_ui_pending, 0)) return NULL;
    pthread_mutex_lock(&g_ui_mu);
    snprintf(buf, sizeof buf, "%d|%s|%s|%d", g_ui_req.what, g_ui_req.from, g_ui_req.to, g_ui_req.running ? 1 : 0);
    pthread_mutex_unlock(&g_ui_mu);
    return buf;
}

// The shell finished an import/export: 1 done, 2 cancelled, 3 failed. The runtime uses this to drop the "window away"
// flag and, after a game-files/save import, to refresh (as Android's java side does).
static _Atomic int g_ui_result;
void mhgu_finish_ui_request(int result) { atomic_store(&g_ui_result, result); }
int mhgu_take_ui_result(void) { return atomic_exchange(&g_ui_result, 0); }
