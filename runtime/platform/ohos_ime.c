// System keyboard for the game's text entries (names, chat): the runtime's textinput.c holds what is typed and reads
// SDL_EVENT_TEXT_INPUT / key events; on a phone it expects the platform keyboard to appear while textinput_active()
// or overlay_wants_text() is true. Here that is the OHOS Input Method C API (the same call the old port used):
// attach a text editor proxy while a field is up, detach when it goes, and forward the callbacks as SDL events.
#define _GNU_SOURCE
typedef __CHAR16_TYPE__ char16_t;  // the C API headers are C++-flavoured: they use char16_t before any C header defines it
#include <SDL3/SDL.h>
#include <inputmethod/inputmethod_attach_options_capi.h>
#include <inputmethod/inputmethod_text_config_capi.h>
#include <inputmethod/inputmethod_controller_capi.h>
#include <inputmethod/inputmethod_text_editor_proxy_capi.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../overlay.h"
#include "../textinput.h"

static InputMethod_TextEditorProxy *g_proxy;
static InputMethod_InputMethodProxy *g_im;
static InputMethod_AttachOptions *g_opts;
static volatile bool g_attached;
static volatile bool g_enabled = true;

static void push_text_impl(const char *s) {
    // SDL3's SDL_TextInputEvent.text is a pointer: the event queue copies the struct, not the string, so the text has
    // to stay alive past the push — a ring of static buffers does that without an allocator per keystroke.
    static char ring[8][64];
    static int next;
    char *buf = ring[next++ & 7];
    snprintf(buf, 64, "%.63s", s);
    SDL_Event e;
    SDL_zero(e);
    e.type = SDL_EVENT_TEXT_INPUT;
    e.text.text = buf;
    SDL_PushEvent(&e);
}

static void push_key_impl(SDL_Scancode sc, SDL_Keycode key) {
    SDL_Event e;
    SDL_zero(e);
    e.type = SDL_EVENT_KEY_DOWN;
    e.key.scancode = sc;
    e.key.key = key;
    e.key.down = true;
    SDL_PushEvent(&e);
    e.type = SDL_EVENT_KEY_UP;
    e.key.down = false;
    SDL_PushEvent(&e);
}

// Public entry points for the ArkTS shell's system keyboard (the OHOS InputMethod C API cannot Attach from this
// native pthread: it needs a UIContext/focus only the ArkTS UI thread has). ArkTS attaches the keyboard and forwards
// insertText/deleteLeft/enter here; we turn them into SDL events the game's textinput.c already consumes.
void ohos_ime_insert_text(const char *s) { push_text_impl(s); }
void ohos_ime_delete_left(void) { push_key_impl(SDL_SCANCODE_BACKSPACE, SDLK_BACKSPACE); }
void ohos_ime_enter(void) { push_key_impl(SDL_SCANCODE_RETURN, SDLK_RETURN); }

static void utf16_to_utf8(const char16_t *src, size_t len, char *dst, size_t dstsz) {
    size_t o = 0;
    for (size_t i = 0; i < len && o + 4 < dstsz; i++) {
        unsigned int c = (unsigned int)src[i];
        if (c >= 0xD800 && c <= 0xDBFF && i + 1 < len) {
            unsigned int lo = (unsigned int)src[i + 1];
            if (lo >= 0xDC00 && lo <= 0xDFFF) { c = 0x10000 + ((c - 0xD800) << 10) + (lo - 0xDC00); i++; }
        }
        if (c < 0x80) dst[o++] = (char)c;
        else if (c < 0x800) { dst[o++] = (char)(0xC0 | (c >> 6)); dst[o++] = (char)(0x80 | (c & 0x3F)); }
        else if (c < 0x10000) { dst[o++] = (char)(0xE0 | (c >> 12)); dst[o++] = (char)(0x80 | ((c >> 6) & 0x3F)); dst[o++] = (char)(0x80 | (c & 0x3F)); }
        else { dst[o++] = (char)(0xF0 | (c >> 18)); dst[o++] = (char)(0x80 | ((c >> 12) & 0x3F)); dst[o++] = (char)(0x80 | ((c >> 6) & 0x3F)); dst[o++] = (char)(0x80 | (c & 0x3F)); }
    }
    dst[o] = 0;
}

static void cb_insert(InputMethod_TextEditorProxy *p, const char16_t *text, size_t len) {
    (void)p;
    char buf[512];
    utf16_to_utf8(text, len, buf, sizeof buf);
    push_text_impl(buf);
}
static void cb_del_back(InputMethod_TextEditorProxy *p, int32_t len) {
    (void)p; (void)len;
    push_key_impl(SDL_SCANCODE_BACKSPACE, SDLK_BACKSPACE);
}
static void cb_del_fwd(InputMethod_TextEditorProxy *p, int32_t len) {
    (void)p; (void)len;
    push_key_impl(SDL_SCANCODE_DELETE, SDLK_DELETE);
}
// The IME framework calls this during Attach to learn the editor's input type. It is MANDATORY: without it
// OH_InputMethodController_Attach fails with IME_ERR_NULL_POINTER (12802000) even though every pointer we pass is
// non-null. The config memory is only valid inside this callback.
static void cb_get_text_config(InputMethod_TextEditorProxy *p, InputMethod_TextConfig *config) {
    (void)p;
    if (!config) return;
    OH_TextConfig_SetInputType(config, IME_TEXT_INPUT_TYPE_TEXT);
    OH_TextConfig_SetEnterKeyType(config, IME_ENTER_KEY_DONE);
}

static void cb_enter(InputMethod_TextEditorProxy *p, InputMethod_EnterKeyType type) {
    (void)p; (void)type;
    push_key_impl(SDL_SCANCODE_RETURN, SDLK_RETURN);
}

// A detach is not the last thing the system does with the proxy: it may still run a teardown callback on it after
// Detach returns. Destroying the proxy right away is a use-after-free (the callback then runs on freed memory), so the
// objects of the previous session are parked here and only freed when the next attach starts (by then the system has
// long finished) or at the second detach after that.
static InputMethod_TextEditorProxy *g_retired_proxy;
static InputMethod_AttachOptions *g_retired_opts;

static void ime_free_retired(void) {
    if (g_retired_proxy) { OH_TextEditorProxy_Destroy(g_retired_proxy); g_retired_proxy = NULL; }
    if (g_retired_opts) { OH_AttachOptions_Destroy(g_retired_opts); g_retired_opts = NULL; }
}

static void ime_attach(void) {
    ime_free_retired();  // (the previous session's objects, now safe to free)
    if (g_attached || !g_enabled) return;
    g_proxy = OH_TextEditorProxy_Create();
    if (!g_proxy) return;
    OH_TextEditorProxy_SetGetTextConfigFunc(g_proxy, cb_get_text_config);
    OH_TextEditorProxy_SetInsertTextFunc(g_proxy, cb_insert);
    OH_TextEditorProxy_SetDeleteBackwardFunc(g_proxy, cb_del_back);
    OH_TextEditorProxy_SetDeleteForwardFunc(g_proxy, cb_del_fwd);
    OH_TextEditorProxy_SetSendEnterKeyFunc(g_proxy, cb_enter);
    g_opts = OH_AttachOptions_Create(true);  // show the keyboard
    if (!g_opts) { OH_TextEditorProxy_Destroy(g_proxy); g_proxy = NULL; return; }
    int32_t rc = OH_InputMethodController_Attach(g_proxy, g_opts, &g_im);
    if (rc != IME_ERR_OK) {
        fprintf(stderr, "[ime] attach failed rc=%d (want=%d proxy=%p opts=%p im=%p)\n", rc,
                (int)(textinput_active() || overlay_wants_text()),
                (void *)g_proxy, (void *)g_opts, (void *)g_im);
        OH_AttachOptions_Destroy(g_opts); g_opts = NULL;
        OH_TextEditorProxy_Destroy(g_proxy); g_proxy = NULL;
        return;
    }
    g_attached = true;
    fprintf(stderr, "[ime] attached (system keyboard shown)\n");
}

static void ime_detach(void) {
    if (!g_attached) return;
    if (g_im) OH_InputMethodController_Detach(g_im);
    g_im = NULL;
    g_attached = false;
    // (free the session before this one: its teardown has finished by now)
    ime_free_retired();
    g_retired_proxy = g_proxy;
    g_retired_opts = g_opts;
    g_proxy = NULL;
    g_opts = NULL;
    fprintf(stderr, "[ime] detached\n");
}

// Pushed by textinput.c's ime_notify (begin/end, and textinput_update crossing the screen-keyboard line):
// no polling thread — the state arrives when it changes, and idle costs no wakeups.
static bool ime_was = false;
extern void ohos_ui_request(int what, const char *from, const char *to, bool running);
static void ime_push(bool want) {
    // The C API Attach needs a UIContext/focus that only the ArkTS UI thread has. Ask the shell to
    // attach/detach the system keyboard through @ohos.inputMethod; it forwards text back through imeInput().
    if (want == ime_was) return;
    ohos_ui_request(22, want ? "1" : "0", "", want);
    fprintf(stderr, "[ime] requested ArkTS keyboard want=%d\n", (int)want);
    ime_was = want;
}

static void ime_state_notify(bool on) { ime_push(on && g_enabled); }

void ohos_ime_start(void) {
    static bool started;
    if (started) return;
    started = true;
    textinput_set_ime_notify(ime_state_notify);
}

// ArkTS: 0 = off (the launcher's page is not the game's), 1 = on.
void ohos_ime_set_enabled(int on) {
    g_enabled = on != 0;
    if (!g_enabled) {
        ime_detach();
        ime_push(false);   // (a field open while the page goes away: retract the keyboard request too)
    }
}
