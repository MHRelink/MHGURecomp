// Relink Runtime Mods — Phase 1 host core (loader, Lua settings bridge, events, managed hooks).
// Forge is untouched and unbridged: this file never calls Forge APIs, and Forge does not call it.
#define _GNU_SOURCE
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "cpu.h"
#include "overlay.h"
#include "rt.h"
#include "runtime_mod.h"
#include "runtime_mod_internal.h"
#include "runtime_mod_lua.h"
#include "runtime_mod_wasm.h"
#include "interp.h"
#include "romfs.h"
#include "runtime_mod_ui.h"
#include "mod_native.h"
#include "mod_native_content.h"
#include "settings_locale.h"

#ifdef _WIN32
#include <direct.h>
#include <windows.h>
#define rm_mkdir(p) _mkdir(p)
#define rm_strcasecmp _stricmp
#define strtok_r strtok_s
#else
#include <dlfcn.h>
#include <unistd.h>
#define rm_mkdir(p) mkdir((p), 0755)
#define rm_strcasecmp strcasecmp
#endif

#if defined(MHGU_OHOS)
#define RM_NATIVE_DESKTOP 0  // OHOS: no native B layer yet (dlopen from the HAP's data folder isn't wired)
#else
#define RM_NATIVE_DESKTOP 1  // desktop + Android (`.so` built for the device ABI; dlopen from the app's runtime_mods/)
#endif

// Replace an existing file with a staged one: POSIX rename() overwrites atomically; Windows rename() fails when the
// destination exists, so use MoveFileEx(REPLACE_EXISTING) (atomic replace on the same volume).
static int rm_replace_file(const char *from, const char *to) {
#if defined(_WIN32)
    return MoveFileExA(from, to, MOVEFILE_REPLACE_EXISTING) ? 0 : -1;
#else
    return rename(from, to);
#endif
}

#define RM_MAX_CALL_DEPTH 64
#define RM_MAX_AROUND 128
#define RM_MAX_FILE (1024 * 1024)
#define RM_ERROR_LIMIT 3

typedef struct {
    int active;
    int slot;
    RmMod *mod;
    uint32_t addr;
    int point_id;
    int phase;
    int priority;
    uint64_t seq;
    int fn_ref;
    int flags;
    int is_native;
    int is_wasm;
    void *nfn;
    void *nuser;
    void *wfn;
    int reported_short;
} RmHook;

typedef struct {
    int active;
    RmMod *mod;
    char name[40];
    int priority;
    uint64_t seq;
    int fn_ref;
    int is_native;
    int is_wasm;
    void *nfn;
    void *nuser;
    void *wfn;
} RmEvent;

typedef struct {
    int active;
    int kind;
    char detail[240];
} RmConflict;

struct RmCall {
    int active;
    uint64_t id;
    int point_id;
    uint32_t addr;
    Cpu *cpu;
    uint32_t entry_sp, entry_lr, origin_flags;
    uint32_t args[4];
    uint32_t result;
    RmMod *cur_mod;
    int cur_phase;
    RmHook **around;  // points at runtime_mod_hook_enter's stack list (only used while that call is active)
    int naround;
    RmHook *replace;
    struct { RmMod *writer; RmMod *reader; uint32_t value; } track[9];  // args 0..7, result 8 (hook write merge/conflict)
    int terminal_done;
    int instruction_hook;
    int insn_skip;
    uint32_t insn_next_pc;
    int replace_run;
    int short_recorded;
    RmMod *short_by;
    struct {
        int idx;
        int next_called;
        uint32_t cached;
        uint64_t cached_d0;
    } frames[RM_MAX_AROUND];
    int nframes;
};

typedef struct {
    const char *name;
    uint32_t off;
    uint32_t addr;
    int id;
} RmPoint;

typedef struct {
    char id[64];
    char name[64];
    int enabled;       // requested for next startup
    int boot_enabled;  // selection at this startup
    int failed;
    char kind[16];     // lua|native|wasm (management view)
    char deps[220];    // required/optional/conflict declarations, for the management view
} RmKnown;

#define RM_MAX_PATCH_LEN 64

typedef struct {
    int active;
    RmMod *mod;
    uint32_t addr;
    int len;
    uint8_t bytes[RM_MAX_PATCH_LEN];
    char label[48];
    uint64_t seq;
} RmPatch;

typedef struct {
    uint32_t addr;
    uint8_t orig;
} RmPatchOrig;

typedef struct {
    int active;
    RmMod *mod;
    uint32_t addr;
    uint32_t fn_lo, fn_hi;  // the containing function (forced-interpret range / per-function JIT bypass)
    int phase;
    int priority;
    uint64_t seq;
    int fn_ref, is_native, is_wasm;
    void *nfn, *nuser, *wfn;
} RmInsnHook;

typedef struct {
    int active;
    int input;      // default 1; 0 = HUD: no input capture, NoInputs window
    int has_pos;    // HUD fixed position (logical 1280x720 space)
    float pos_x, pos_y;
    int has_size;   // optional explicit size (HUD: content is raw draw list, so auto-resize cannot see it)
    float w, h;
    RmHudFn hud;
    uint64_t focus_seq;  // opt-in, suspend the settings page while editing
    int page;       // 1 = full-page view (rm.ui_page): fills the overlay, title bar with close, captures input
    RmMod *mod;
    char title[96];
    int fn_ref, is_native, is_wasm;
    void *nfn, *nuser, *wfn;
    uint64_t seq;
} RmUiPanel;

typedef struct { uint32_t addr, size; int used; } RmGuestBlock;
// Host-level content ID claims (cross-mod collision guard for custom piece IDs / icon slots / reserved IDs).
// A mod's claims are released when it is rolled back or when Runtime Mods shut down; no claim survives a mod.
typedef struct { RmMod *owner; uint8_t kind; uint16_t id; char *json; } RmClaim;
// P2.1 global equipment/content instances: per-save/item instances referencing a catalog (kind, content_id) with a level and
// optional JSON properties; owned by the creating mod, visible to all loaded mods, released on unload/shutdown.
typedef struct { uint32_t id; RmMod *owner; uint8_t kind; uint16_t content_id; uint32_t level; char *json; } RmInstance;

struct RmHost {
    int initialized;
    int active;
    char dir[PATH_MAX];
    char port_version[64];
#define RM_NPOINTS 15
    RmPoint points[RM_NPOINTS];
    // Dynamic vectors (Phase 3): no fixed mod/hook/event/setting/... caps; grow on demand (memory-bound).
    RmMod **mods; int nmods, cap_mods;
    RmSetting **settings; int nsettings, cap_settings;
    RmHook **hooks; int nhooks, cap_hooks;
    RmInsnHook **insns; int ninsns, cap_insns;
    RmUiPanel **panels; int npanels, cap_panels;
    RmEvent **events; int nevents, cap_events;
    RmKnown **known; int nknown, cap_known;
    int auto_enable;
    struct RmManifest *plans; int nplans;
    RmPatch **patches; int npatches, cap_patches;
    RmPatchOrig *patch_orig; int npatch_orig, cap_patch_orig;
    RmConflict **conflicts; int nconflicts, cap_conflicts;
    RmGuestBlock *guest_blocks; int nguest_blocks, cap_guest_blocks;  // guest_alloc arena (HLE heap + reuse)
    RmClaim *claims; int nclaims, cap_claims;
    RmInstance *instances; int ninstances, cap_instances; uint32_t next_instance_id;                       // content ID claims (see rm_host_content_claim)
    // P4.3 input snapshots (polled once in runtime_mods_frame; independent of Forge's takes)
    int input_key;
    int input_codes[96], input_prev[96], ninput, nprev;
    float mouse_x, mouse_y, mouse_dx, mouse_dy;
    uint32_t mouse_buttons, mouse_prev;
    int mouse_inside;
    float stick_lx, stick_ly, stick_rx, stick_ry;
    int touch_down;
    float touch_x, touch_y;
    // P5 hit settlement (feedback v1 #2): per-hit accumulation at game.hit.damage (0x29d6f8); HP confirmed at
    // game.hit.settle (0x297ddc, alias of game.monster.apply).
    int track_enabled;
    uint32_t track_hit_addr, track_damage_addr, track_apply_addr, track_update_addr;
    uint32_t hit_settle_point_id, hit_damage_point_id;
    struct { uint32_t attack, owner, target, attack_number, motion_value, attack_kind, attack_type, shooter;
             uint32_t seq, instance, contact_tick; int used; } hit_tracks[8];  // used: 0 free, 1 pending, 2 consumed
    int nhit_tracks, hit_track_next, hit_track_seq;
    struct { uint32_t enemy, part, damage, kind; uint32_t attack, owner, attack_number, motion_value, attack_kind;
             uint32_t attack_type, shooter, instance, contact_tick, pending_id; int attr, used; } pending_hits[16];
    int npending, pending_next, pending_seq;
    uint32_t logic_tick, settle_seq, attack_seq, inst_hit_count, inst_hit_last, last_attack_ptr, last_attack_num;
    // Per-attack-instance settled-hit counters (feedback #3: interleaved attacks must not reset each other's
    // hit_index). Kept while the instance is the current attack or still has pending hits; aggregate applies use 0.
    uint32_t inst_cnt_id[32], inst_cnt_n[32];
    // per-apply snapshot (game.monster.apply / game.hit.settle entry, before hooks)
    uint32_t apply_enemy, apply_hp_before, apply_hp_valid, apply_now_id, apply_now_tick;
    uint32_t apply_pending_count, apply_aggregate, apply_hit_index, apply_contact_tick, apply_part, apply_damage, apply_kind, apply_attr;
    uint32_t apply_attack, apply_owner, apply_num, apply_motion, apply_ackind, apply_atype, apply_shooter, apply_instance;
    int apply_attacker_slot, apply_is_local;
    // per-hit snapshot at game.hit.damage (0x29d6f8; HP not applied yet)
    uint32_t dmg_enemy, dmg_part, dmg_damage, dmg_kind, dmg_contact_tick, dmg_attack, dmg_owner, dmg_num, dmg_motion;
    uint32_t dmg_ackind, dmg_atype, dmg_shooter, dmg_instance, dmg_attr;
    int dmg_attacker_slot, dmg_is_local;
    uint64_t next_seq;
    uint64_t next_call_id;
    RmMod *lua_mod;
    int lua_phase;
    int nfailed;
    char last_init_error[512];
    char last_error[400];
    char event_q[64][40];
    double event_dt[64];
    int q_head, q_tail, q_count;
    uint64_t originals_total;
    uint64_t hook_calls_total;
};

static RmHost g_host;
static RmHost *H = &g_host;

static void set_error(const char *fmt, ...);
void rm_host_set_error(const char *fmt, ...);

// Append a zeroed element to a pointer vector (arr is T**; n/cap are its count/capacity); NULL on OOM.
static void *vec_new(void ***arr, int *n, int *cap, size_t sz) {
    if (*n >= *cap) {
        int nc = *cap ? *cap * 2 : 16;
        void **na = realloc(*arr, (size_t)nc * sizeof *na);
        if (!na) { set_error("out of memory"); return NULL; }
        *arr = na;
        *cap = nc;
    }
    void *p = calloc(1, sz);
    if (!p) { set_error("out of memory"); return NULL; }
    (*arr)[(*n)++] = p;
    return p;
}
static void *vec_grow_contig(void **arr, int *n, int *cap, size_t elem_sz) {
    if (*n >= *cap) {
        int nc = *cap ? *cap * 2 : 64;
        void *na = realloc(*arr, (size_t)nc * elem_sz);
        if (!na) { set_error("out of memory"); return NULL; }
        *arr = na;
        *cap = nc;
    }
    return (char *)*arr + (size_t)(*n) * elem_sz;  // caller increments n
}
extern uint32_t (*g_interp_insn_hook)(Cpu *c, uint32_t pc);                // in interp.c: BEFORE
extern uint32_t (*g_interp_insn_after)(Cpu *c, uint32_t pc, uint32_t next);  // in interp.c: AFTER (next override)
extern int (*g_interp_insn_need_interp)(uint32_t entry);                     // in interp.c: per-function JIT bypass
static int patch_addr_in_code(uint32_t addr);
static int mod_skip(RmMod *m);
static RmCall *active_call_by_id(long long call_id);
// Game, audio and draw threads can enter unrelated hooks concurrently.
static __thread RmCall *t_call_stack[RM_MAX_CALL_DEPTH];
static __thread int t_call_depth, t_next_depth;
static __thread RmCall *t_lua_call;
// A callback from guest_exec or a guest_call may re-enter the guest.
// Descend from the actual executing stack, not the suspended game CPU.
static __thread Cpu *t_guest_cpu;
static Cpu *guest_current(void) { return t_guest_cpu ? t_guest_cpu : kernel_current_cpu(); }
static void guest_run(Cpu *cpu, int interpreted) {
    Cpu *prev = t_guest_cpu;
    t_guest_cpu = cpu;
    if (interpreted) interp_run(cpu);
    else rt_dispatch(cpu);
    t_guest_cpu = prev;
}
static __thread RmMod *g_native_running;  // native (B layer) callback currently on this thread, for crash attribution

const char *runtime_mods_native_crash(void) {
    RmMod *m = (RmMod *)g_native_running;
    return m ? m->id : NULL;
}

static uint64_t now_ns(void) { return plat_now_ns(); }

void runtime_mods_events_emit(const char *name, double dt);

// ----------------------------------------------------------------------------- logging / messages

static void set_error(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(H->last_error, sizeof H->last_error, fmt, ap);
    va_end(ap);
    LOG("[rm] %s\n", H->last_error);
}

void rm_host_set_error(const char *fmt, ...) {
    va_list ap;
    char msg[300];
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    set_error("%s", msg);
}

static void set_init_error(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(H->last_init_error, sizeof H->last_init_error, fmt, ap);
    va_end(ap);
    H->nfailed++;
    LOG("[rm] load error: %s\n", H->last_init_error);
}

const char *rm_host_last_error(void) { return H->last_error; }
const char *runtime_mods_last_error(void) { return H->last_error; }
const char *runtime_mods_last_init_error(void) { return H->last_init_error; }

// ----------------------------------------------------------------------------- small helpers

static char *read_file_alloc(const char *path, size_t *len_out) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long n = ftell(f);
    if (n < 0 || n > RM_MAX_FILE) { fclose(f); return NULL; }
    if (fseek(f, 0, SEEK_SET) != 0) { fclose(f); return NULL; }
    char *b = malloc((size_t)n + 1);
    if (!b) { fclose(f); return NULL; }
    size_t rd = fread(b, 1, (size_t)n, f);
    fclose(f);
    if (rd != (size_t)n) { free(b); return NULL; }
    b[n] = 0;
    if (len_out) *len_out = (size_t)n;
    return b;
}

static char *trim(char *s) {
    while (*s && isspace((unsigned char)*s)) s++;
    char *e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1])) *--e = 0;
    return s;
}

static int name_ok(const char *s) {
    if (!s || !*s || strlen(s) > 48) return 0;
    for (const char *p = s; *p; p++)
        if (!(isalnum((unsigned char)*p) || *p == '-' || *p == '_' || *p == '.')) return 0;
    return 1;
}

static int parse_size(const char *s, uint64_t *out) {
    char *end = NULL;
    errno = 0;
    unsigned long long v = strtoull(s, &end, 10);
    if (errno || end == s) return -1;
    while (*end && isspace((unsigned char)*end)) end++;
    uint64_t mul = 1;
    if (!rm_strcasecmp(end, "kib") || !rm_strcasecmp(end, "k")) mul = 1024;
    else if (!rm_strcasecmp(end, "mib") || !rm_strcasecmp(end, "m")) mul = 1024 * 1024;
    else if (*end) return -1;
    if (v > UINT64_MAX / mul) return -1;
    *out = (uint64_t)v * mul;
    return 0;
}

static const char *lang_code(int language) {
    static const char *const codes[8] = {"en", "es", "zh", "ko", "ja", "fr", "de", "ru"};
    if (language < 0 || language > 7) language = 0;
    return codes[language];
}

static const char *locale_text(RmMod *mod, int language, const char *key, const char *fallback) {
    if (!key || !*key || !mod) return fallback;
    if (language < 0 || language > 7) language = 0;
    const char *buf = mod->locales[language];
    if (!buf) return fallback;
    size_t klen = strlen(key);
    for (const char *p = buf; *p;) {
        const char *eol = strchr(p, '\n');
        const char *end = eol ? eol : p + strlen(p);
        const char *q = p;
        while (q < end && isspace((unsigned char)*q)) q++;
        if (q < end && *q != '#' && *q != ';') {
            const char *eq = q;
            while (eq < end && *eq != '=') eq++;
            const char *ke = eq;
            while (ke > q && isspace((unsigned char)ke[-1])) ke--;
            if (eq < end && ke > q && (size_t)(ke - q) == klen && !strncmp(q, key, klen)) {
                const char *v = eq + 1;
                while (v < end && isspace((unsigned char)*v)) v++;
                const char *ve = end;
                while (ve > v && isspace((unsigned char)ve[-1])) ve--;
                static __thread char value[512];
                size_t n = (size_t)(ve - v);
                if (n >= sizeof value) n = sizeof value - 1;
                memcpy(value, v, n);
                value[n] = 0;
                return value;
            }
        }
        if (!eol) break;
        p = eol + 1;
    }
    return fallback;
}

static void load_locales(RmMod *mod) {
    for (int i = 0; i < 8; i++) {
        char path[PATH_MAX];
        snprintf(path, sizeof path, "%s/locales/%s.ini", mod->dir, lang_code(i));
        mod->locales[i] = read_file_alloc(path, NULL);
    }
}

static void free_locales(RmMod *mod) {
    for (int i = 0; i < 8; i++) {
        free(mod->locales[i]);
        mod->locales[i] = NULL;
    }
}

// ----------------------------------------------------------------------------- named points

static void init_points(const char *port_version) {
    snprintf(H->port_version, sizeof H->port_version, "%s", port_version ? port_version : "");
    uint32_t main_text = 0x200000u;
    if (g_modules[0].base) main_text = g_modules[0].base + g_modules[0].text_off;
    // MHGU 1.4.0 main offsets (base 0x200000): game.update = forge OFF_UPDATE; the others are the port's
    // absolute main addresses in hitsync.c (0x370968, 0x297ddc, 0x29dd40).
    H->points[0] = (RmPoint){"game.update", 0x3DA8FCu, 0, 1};
    H->points[1] = (RmPoint){"game.hit", 0x170968u, 0, 2};
    H->points[2] = (RmPoint){"game.monster.apply", 0x97DDCu, 0, 3};
    H->points[3] = (RmPoint){"game.monster.aggro", 0x9DD40u, 0, 4};
    // more main functions used by the port (absolute in hitsync.c; offsets from main base 0x200000)
    H->points[4] = (RmPoint){"game.reaction.rank", 0x67254u, 0, 5};
    H->points[5] = (RmPoint){"game.net.action", 0x1FF308u, 0, 6};
    H->points[6] = (RmPoint){"game.equip.lookup", 0x13C208u, 0, 7};
    // 0x29d6f8 (enemy, part, damage, kind): per-hit damage accumulation (part/status); HP is NOT changed here.
    // BEFORE hooks may change r2 (damage); context at this point is pending (hp_known=false, hp_confirmed=false).
    H->points[7] = (RmPoint){"game.hit.damage", 0x9D6F8u, 0, 8};
    // P5 M4: weapon/equipment icon lookup: 0x760918(manager, kind r1, value r2, float rect[4] r3); kind 4 = weapon class;
    // AFTER hook can rewrite rect[4] for a custom class (choosing an atlas rect in HD_cmn_icon_GSM_NOMIP).
    H->points[8] = (RmPoint){"game.equip.icon_rect", 0x560918u, 0, 9};
    // 0x76e6a8(ui, slot, element, kind, [sp] value): applies the icon rect to a UI element (after hooks see the element).
    H->points[9] = (RmPoint){"game.equip.icon_set", 0x56E6A8u, 0, 10};
    // 0x297ddc (monster apply; alias of game.monster.apply): consumes accumulated hit fields into HP +0x370, parts/KO.
    // This is the confirmed positive-settlement point (feedback v1 #2): hooks here only run when pending hits exist.
    H->points[10] = (RmPoint){"game.hit.settle", 0x97DDCu, 0, 11};
    // P5 M5: model submission (main offset 0x894ff0 -> 0xa94ff0, generated f_a94ff0(model r0, context r1)).
    // Hook phases: BEFORE=before draw (may edit the model/joints; original runs with the edits), AFTER=after draw
    // (may edit the return value; or restore what BEFORE saved), AROUND=wrap (call_next/restore). game.model.before_draw
    // and game.model.after_draw are aliases for the same entry; the canonical event name is game.model.draw.
    H->points[11] = (RmPoint){"game.model.draw", 0x894FF0u, 0, 12};
    H->points[12] = (RmPoint){"game.model.before_draw", 0x894FF0u, 0, 13};
    H->points[13] = (RmPoint){"game.model.after_draw", 0x894FF0u, 0, 14};
    // uKowareModel/stage model submission (main offset 0x51bed0 -> 0x71bed0, generated f_71bed0).
    H->points[14] = (RmPoint){"game.model.stage_draw", 0x51BED0u, 0, 15};
    for (int i = 0; i < RM_NPOINTS; i++) {
        uint32_t a = main_text + H->points[i].off;
        if (dispatch_lookup(a)) {
            H->points[i].addr = a;
        } else {
            H->points[i].addr = 0;
            LOG("[rm] warning: named point %s is not a recompiled function at %08x in this build\n", H->points[i].name, a);
        }
    }
    H->track_hit_addr = H->points[1].addr;
    H->track_damage_addr = H->points[7].addr;
    H->track_apply_addr = H->points[2].addr;
    H->track_update_addr = H->points[0].addr;
    H->hit_damage_point_id = H->points[7].id;
    H->hit_settle_point_id = H->points[10].id;
    H->track_enabled = (H->track_hit_addr && H->track_damage_addr && H->track_apply_addr) ? 1 : 0;
}

static RmPoint *point_by_name(const char *name) {
    for (int i = 0; i < RM_NPOINTS; i++)
        if (H->points[i].addr && !strcmp(H->points[i].name, name)) return &H->points[i];
    return NULL;
}

static RmPoint *point_by_addr(uint32_t addr) {
    for (int i = 0; i < RM_NPOINTS; i++)
        if (H->points[i].addr == addr && addr) return &H->points[i];
    return NULL;
}

static const char *hook_name(uint32_t addr) {
    RmPoint *p = point_by_addr(addr);
    if (p) return p->name;
    static __thread char buf[24];
    snprintf(buf, sizeof buf, "%08x", addr);
    return buf;
}

// ----------------------------------------------------------------------------- settings / config / F1 rows

static int find_setting_idx(const char *row_id) {
    for (int i = 0; i < H->nsettings; i++) {
        RmSetting *s = H->settings[i];
        if (!s->active) continue;
        char id[96];
        snprintf(id, sizeof id, "rm.%s.%s", s->mod->id, s->spec.id);
        if (!strcmp(id, row_id)) return i;
    }
    return -1;
}

static RmSetting *find_setting_key(RmMod *mod, const char *key) {
    for (int i = 0; i < H->nsettings; i++) {
        RmSetting *s = H->settings[i];
        if (s->active && s->mod == mod && !strcmp(s->spec.key, key)) return s;
    }
    return NULL;
}

static void choice_set(RmSetting *s, int idx) {
    if (idx < 0 || idx >= s->spec.nchoices) return;
    s->choice_index = idx;
    snprintf(s->sval, sizeof s->sval, "%s", s->spec.choices[idx]);
}

static void snapshot_mod_settings(RmMod *mod) {
    for (int i = 0; i < H->nsettings; i++) {
        RmSetting *s = H->settings[i];
        if (!s->active || s->mod != mod) continue;
        s->bsaved = s->bval;
        s->isaved = s->ival;
        s->fsaved = s->fval;
        s->choice_saved = s->choice_index;
        snprintf(s->ssaved, sizeof s->ssaved, "%s", s->sval);
    }
}

static void apply_config(RmMod *mod) {
    char path[PATH_MAX];
    snprintf(path, sizeof path, "%s/config.ini", mod->dir);
    char *buf = read_file_alloc(path, NULL);
    if (buf) {
        for (char *save = NULL, *line = strtok_r(buf, "\r\n", &save); line; line = strtok_r(NULL, "\r\n", &save)) {
            char *t = trim(line);
            if (!*t || *t == '#' || *t == ';') continue;
            char *eq = strchr(t, '=');
            if (!eq) continue;
            *eq = 0;
            char *k = trim(t), *v = trim(eq + 1);
            RmSetting *s = find_setting_key(mod, k);
            if (!s) continue;
            if (s->spec.kind == RM_SET_BOOL) s->bval = (!rm_strcasecmp(v, "true") || !strcmp(v, "1") || !rm_strcasecmp(v, "on"));
            else if (s->spec.kind == RM_SET_INT) s->ival = strtol(v, NULL, 10);
            else if (s->spec.kind == RM_SET_FLOAT) s->fval = strtod(v, NULL);
            else if (s->spec.kind == RM_SET_TEXT) snprintf(s->sval, sizeof s->sval, "%s", v);
            else if (s->spec.kind == RM_SET_CHOICE) {
                for (int i = 0; i < s->spec.nchoices; i++)
                    if (!strcmp(s->spec.choices[i], v)) { choice_set(s, i); break; }
            }
        }
        free(buf);
    }
    snapshot_mod_settings(mod);
}

static int save_mod_config(RmMod *mod) {
    int count = 0;
    for (int i = 0; i < H->nsettings; i++)
        if (H->settings[i]->active && H->settings[i]->mod == mod) count++;
    if (!count) return 0;
    char path[PATH_MAX], tmp[PATH_MAX];
    snprintf(path, sizeof path, "%s/config.ini", mod->dir);
    snprintf(tmp, sizeof tmp, "%s/config.ini.tmp", mod->dir);
    FILE *f = fopen(tmp, "wb");
    if (!f) {
        set_error("cannot write %s: %s", path, strerror(errno));
        return -1;
    }
    for (int i = 0; i < H->nsettings; i++) {
        RmSetting *s = H->settings[i];
        if (!s->active || s->mod != mod || s->spec.kind == RM_SET_ACTION) continue;
        if (s->spec.kind == RM_SET_BOOL) fprintf(f, "%s=%s\n", s->spec.key, s->bval ? "true" : "false");
        else if (s->spec.kind == RM_SET_INT) fprintf(f, "%s=%ld\n", s->spec.key, s->ival);
        else if (s->spec.kind == RM_SET_FLOAT) fprintf(f, "%s=%.6g\n", s->spec.key, s->fval);
        else fprintf(f, "%s=%s\n", s->spec.key, s->sval);
    }
    if (fflush(f) != 0 || fclose(f) != 0) {
        remove(tmp);
        set_error("cannot write %s", path);
        return -1;
    }
    if (rm_replace_file(tmp, path) != 0) {
        remove(tmp);
        set_error("cannot replace %s", path);
        return -1;
    }
    return 0;
}

static int settings_dirty(void) {
    for (int i = 0; i < H->nsettings; i++) {
        RmSetting *s = H->settings[i];
        if (!s->active || s->spec.kind == RM_SET_ACTION) continue;
        if (s->spec.kind == RM_SET_BOOL) { if (s->bval != s->bsaved) return 1; }
        else if (s->spec.kind == RM_SET_INT) { if (s->ival != s->isaved) return 1; }
        else if (s->spec.kind == RM_SET_FLOAT) { if (s->fval != s->fsaved) return 1; }
        else if (s->spec.kind == RM_SET_TEXT) { if (strcmp(s->sval, s->ssaved)) return 1; }
        else if (s->choice_index != s->choice_saved || strcmp(s->sval, s->ssaved)) return 1;
    }
    return 0;
}

static int settings_save(void) {
    for (int i = 0; i < H->nmods; i++) {
        RmMod *m = H->mods[i];
        if (!m->active) continue;
        if (save_mod_config(m) != 0) return -1;
        snapshot_mod_settings(m);
    }
    runtime_mods_events_emit("host.settings_save", 0);
    return 0;
}

static int settings_reset_page(int page) {
    for (int i = 0; i < H->nsettings; i++) {
        RmSetting *s = H->settings[i];
        if (!s->active || s->page_index != page || s->spec.kind == RM_SET_ACTION) continue;
        s->bval = s->bdef;
        s->ival = s->idef;
        s->fval = s->fdef;
        snprintf(s->sval, sizeof s->sval, "%s", s->sdef);
        if (s->spec.kind == RM_SET_CHOICE) choice_set(s, s->choice_def);
    }
    return 0;
}

static void settings_discard(void) {
    for (int i = 0; i < H->nsettings; i++) {
        RmSetting *s = H->settings[i];
        if (!s->active || s->spec.kind == RM_SET_ACTION) continue;
        s->bval = s->bsaved;
        s->ival = s->isaved;
        s->fval = s->fsaved;
        s->choice_index = s->choice_saved;
        snprintf(s->sval, sizeof s->sval, "%s", s->ssaved);
    }
}

static int settings_find_row(const char *row_id) { return find_setting_idx(row_id); }

static void rm_manage_toggle(const char *id);

static void settings_adjust(const char *row_id, int delta) {
    int i = settings_find_row(row_id);
    if (i < 0) return;
    RmSetting *s = H->settings[i];
    if (s->spec.kind == RM_SET_BOOL) s->bval = delta > 0 ? 1 : 0;
    else if (s->spec.kind == RM_SET_INT) s->ival += delta;
    else if (s->spec.kind == RM_SET_CHOICE) {
        int n = s->spec.nchoices;
        if (n > 0) choice_set(s, ((s->choice_index + delta) % n + n) % n);
    }
}

static void settings_activate(const char *row_id) {
    if (!strncmp(row_id, "rm.manage.toggle.", 17)) {
        rm_manage_toggle(row_id + 17);
        return;
    }
    int i = settings_find_row(row_id);
    if (i < 0) return;
    RmSetting *s = H->settings[i];
    if (s->spec.kind == RM_SET_BOOL) s->bval = !s->bval;
    else if (s->spec.kind == RM_SET_ACTION && s->spec.is_wasm_action && s->spec.wfn) {
        char err[300] = "";
        if (rm_wasm_call_action(s->mod, s->spec.wfn, err, sizeof err) != 0) {
            s->mod->error_count++;
            H->last_error[0] = 0;
            snprintf(H->last_error, sizeof H->last_error, "[rm:%s] wasm action '%s' error: %.220s", s->mod->id, s->spec.id, err);
            LOG("[rm] %s\n", H->last_error);
            if (s->mod->error_count >= RM_ERROR_LIMIT && !s->mod->hooks_disabled) {
                s->mod->hooks_disabled = 1;
                LOG("[rm] disabled hooks/events for %s after %d errors\n", s->mod->id, s->mod->error_count);
            }
        }
    } else if (s->spec.kind == RM_SET_ACTION && s->spec.is_native_action && s->spec.nfn) {
        RmMod *prev_run = (RmMod *)g_native_running;
        g_native_running = s->mod;
        ((RmActionFn)s->spec.nfn)((const RmHostApi *)s->mod->native_api, s->spec.nuser);
        g_native_running = prev_run;
    } else if (s->spec.kind == RM_SET_ACTION && s->spec.fn_ref) {
        char err[300] = "";
        if (rm_lua_call_event(s->mod, s->spec.fn_ref, "action", 0, err, sizeof err) != 0) {
            s->mod->error_count++;
            H->last_error[0] = 0;
            snprintf(H->last_error, sizeof H->last_error, "[rm:%s] action '%s' error: %.220s", s->mod->id, s->spec.id, err);
            LOG("[rm] %s\n", H->last_error);
            if (s->mod->error_count >= RM_ERROR_LIMIT && !s->mod->hooks_disabled) {
                s->mod->hooks_disabled = 1;
                LOG("[rm] disabled hooks/events for %s after %d errors\n", s->mod->id, s->mod->error_count);
            }
        }
    }
}

static RmSetting *setting_by_row(const char *row_id) {
    int i = settings_find_row(row_id);
    return i >= 0 ? H->settings[i] : NULL;
}
static double settings_get_float(const char *row_id) {
    RmSetting *s = setting_by_row(row_id);
    return s && s->spec.kind == RM_SET_FLOAT ? s->fval : 0;
}
static void settings_set_float(const char *row_id, double value) {
    RmSetting *s = setting_by_row(row_id);
    if (s && s->spec.kind == RM_SET_FLOAT) s->fval = value;
}
static const char *settings_get_text(const char *row_id) {
    RmSetting *s = setting_by_row(row_id);
    return s && s->spec.kind == RM_SET_TEXT ? s->sval : "";
}
static int settings_set_text(const char *row_id, const char *text) {
    RmSetting *s = setting_by_row(row_id);
    if (!s || s->spec.kind != RM_SET_TEXT) return -1;
    if (!text || strlen(text) >= RM_UI_TEXT_MAX || strchr(text, '\n') || strchr(text, '\r')) {
        set_error("text value is too long or contains a newline (max %d bytes)", RM_UI_TEXT_MAX - 1);
        return -1;
    }
    snprintf(s->sval, sizeof s->sval, "%s", text);
    return 0;
}

static void settings_set_choice(const char *row_id, int index) {
    int i = settings_find_row(row_id);
    if (i < 0) return;
    RmSetting *s = H->settings[i];
    if (s->spec.kind == RM_SET_CHOICE) choice_set(s, index);
}

static RmKnown *known_find(const char *id) {
    for (int i = 0; i < H->nknown; i++)
        if (!strcmp(H->known[i]->id, id)) return H->known[i];
    return NULL;
}

static int known_any_pending(void) {
    for (int i = 0; i < H->nknown; i++)
        if (H->known[i]->enabled != H->known[i]->boot_enabled) return 1;
    return 0;
}

// Only a missing file means no preferences. An unreadable list could contain explicit opt-outs.
static char *read_enabled(const char *path) {
    struct stat st;
    if (stat(path, &st) != 0) return errno == ENOENT ? strdup("") : NULL;
    if (!S_ISREG(st.st_mode)) return NULL;
    size_t n;
    char *buf = read_file_alloc(path, &n);
    if (buf && memchr(buf, 0, n)) { free(buf); return NULL; }
    if (buf && !strncmp(buf, "\xef\xbb\xbf", 3)) memmove(buf, buf + 3, n - 3 + 1);
    return buf;
}

// Same '# off: id' convention as mods/load_order.txt. Return the entry including any inline comment.
static char *enabled_entry(char *line, char id[64], int *off) {
    char *s = trim(line);
    *off = !strncmp(s, "# off: ", 7);
    if (*off) s = trim(s + 7);
    size_t n = 0;
    while (s[n] && !((s[n] == '#' || s[n] == ';') && (!n || isspace((unsigned char)s[n - 1])))) n++;
    while (n && isspace((unsigned char)s[n - 1])) n--;
    snprintf(id, 64, "%.*s", (int)n, s);
    return s;
}

static void rm_manage_toggle(const char *id) {
    RmKnown *k = known_find(id);
    if (!k) return;
    int enabling = !k->enabled;
    char path[PATH_MAX], tmp[PATH_MAX];
    snprintf(path, sizeof path, "%s/enabled.txt", H->dir);
    snprintf(tmp, sizeof tmp, "%s/enabled.txt.tmp", H->dir);
    char *buf = read_enabled(path);
    if (!buf) { set_error("cannot read %s", path); return; }
    FILE *f = fopen(tmp, "wbx");
    if (!f && errno == EEXIST && remove(tmp) == 0) f = fopen(tmp, "wbx");
    if (!f) { free(buf); set_error("cannot write %s", path); return; }
    int present = 0;
    const char *prefix = enabling ? "" : "# off: ";
    for (char *save = NULL, *line = strtok_r(buf, "\r\n", &save); line; line = strtok_r(NULL, "\r\n", &save)) {
        char name[64]; int off;
        char *entry = enabled_entry(line, name, &off);
        if (!strcmp(name, id)) {
            if (!present && (enabling || H->auto_enable)) fprintf(f, "%s%s\n", prefix, entry);
            present = 1;
        } else fprintf(f, "%s\n", line);
    }
    free(buf);
    if (!present && (enabling || H->auto_enable)) fprintf(f, "%s%s\n", prefix, id);
    long size = ftell(f);
    int ok = !ferror(f) && size >= 0 && size <= RM_MAX_FILE;
    if (fclose(f) != 0 || !ok) {
        remove(tmp);
        set_error("cannot write %s", path);
        return;
    }
    if (rm_replace_file(tmp, path) != 0) {
        remove(tmp);
        set_error("cannot replace %s", path);
        return;
    }
    k->enabled = enabling;
    LOG("[rm] %s %s (restart required)\n", enabling ? "enabled" : "disabled", id);
}

static void emit_manage_row(RmUiEmit emit, void *ctx, const char *id, const char *title, const char *help, int action) {
    RmUiRow row;
    memset(&row, 0, sizeof row);
    snprintf(row.id, sizeof row.id, "%s", id);
    snprintf(row.title, sizeof row.title, "%.199s", title ? title : "");
    snprintf(row.help, sizeof row.help, "%.511s", help ? help : "");
    row.kind = action ? RM_UI_ACTION : RM_UI_HEADER;
    row.header = !action;
    row.action = action;
    row.enabled = action ? 1 : 0;
    emit(ctx, &row);
}

static void emit_manage_rows(int language, RmUiEmit emit, void *ctx) {
    emit_manage_row(emit, ctx, "rm.manage.header", settings_text(language, "Runtime Mods"), "", 0);
    if (known_any_pending()) emit_manage_row(emit, ctx, "rm.manage.pending", settings_text(language, "* Restart required"), "", 0);
    for (int i = 0; i < H->nknown; i++) {
        RmKnown *k = H->known[i];
        char title[200], id[96];
        snprintf(title, sizeof title, "%s%s%s", k->name, k->failed ? " - " : "", k->failed ? settings_text(language, "Failed") : "");
        char help[512];
        if (k->failed)
            snprintf(help, sizeof help, "kind=%s%s%s%s%s", k->kind[0] ? k->kind : "?", k->deps[0] ? "; " : "", k->deps,
                     (k->deps[0] || k->kind[0]) ? "; " : "", runtime_mods_last_init_error());
        else
            snprintf(help, sizeof help, "kind=%s%s%s", k->kind[0] ? k->kind : "?", k->deps[0] ? "; " : "", k->deps);
        snprintf(id, sizeof id, "rm.manage.hdr.%s", k->id);
        emit_manage_row(emit, ctx, id, title, help, 0);
        const char *verb = k->enabled ? settings_text(language, "Turn off") : settings_text(language, "Turn on");
        snprintf(title, sizeof title, "%s %s", verb, k->name);
        snprintf(id, sizeof id, "rm.manage.toggle.%s", k->id);
        emit_manage_row(emit, ctx, id, title, settings_text(language, "* Restart required"), 1);
    }
    emit_manage_row(emit, ctx, "rm.manage.conflicts", settings_text(language, "Mod conflicts"), "", 0);
    if (H->nconflicts == 0) {
        emit_manage_row(emit, ctx, "rm.manage.no_conflicts", settings_text(language, "No conflicts found"), "", 0);
    } else {
        for (int i = 0; i < H->nconflicts; i++) {
            if (!H->conflicts[i]->active) continue;
            char id[64];
            snprintf(id, sizeof id, "rm.manage.conflict.%d", i);
            emit_manage_row(emit, ctx, id, H->conflicts[i]->detail, H->conflicts[i]->detail, 0);
        }
    }
    if (H->nfailed > 0 || runtime_mods_last_init_error()[0]) {
        char title[260];
        snprintf(title, sizeof title, "%s: %s", settings_text(language, "Failed"), runtime_mods_last_init_error());
        emit_manage_row(emit, ctx, "rm.manage.last_error", title, runtime_mods_last_init_error(), 0);
    }
}

static void ui_rows(int page, int language, RmUiEmit emit, void *ctx) {
    if (page == RM_UI_PAGE_MANAGE) {
        emit_manage_rows(language, emit, ctx);
        return;
    }
    for (int mi = 0; mi < H->nmods; mi++) {
        RmMod *m = H->mods[mi];
        if (!m->active) continue;
        int has = 0;
        for (int i = 0; i < H->nsettings; i++)
            if (H->settings[i]->active && H->settings[i]->mod == m && H->settings[i]->page_index == page) has = 1;
        if (!has) continue;
        RmUiRow header;
        memset(&header, 0, sizeof header);
        snprintf(header.id, sizeof header.id, "rm.%s.header", m->id);
        snprintf(header.title, sizeof header.title, "%s", locale_text(m, language, "name", m->name));
        header.kind = RM_UI_HEADER;
        header.header = 1;
        header.enabled = 0;
        emit(ctx, &header);
        for (int i = 0; i < H->nsettings; i++) {
            RmSetting *s = H->settings[i];
            if (!s->active || s->mod != m || s->page_index != page) continue;
            RmUiRow row;
            memset(&row, 0, sizeof row);
            snprintf(row.id, sizeof row.id, "rm.%s.%s", m->id, s->spec.id);
            snprintf(row.title, sizeof row.title, "%s",
                     s->spec.label_key[0] ? locale_text(m, language, s->spec.label_key, s->spec.label) : s->spec.label);
            if (!row.title[0]) snprintf(row.title, sizeof row.title, "%s", s->spec.id);
            snprintf(row.help, sizeof row.help, "%s",
                     s->spec.help_key[0] ? locale_text(m, language, s->spec.help_key, s->spec.help) : s->spec.help);
            row.enabled = 1;
            if (s->spec.kind == RM_SET_BOOL) {
                row.kind = RM_UI_BOOL;
                snprintf(row.value, sizeof row.value, "%s", settings_text(language, s->bval ? "On" : "Off"));
            } else if (s->spec.kind == RM_SET_INT) {
                row.kind = RM_UI_INT;
                snprintf(row.value, sizeof row.value, "%ld", s->ival);
            } else if (s->spec.kind == RM_SET_FLOAT) {
                row.kind = RM_UI_FLOAT;
                row.fmin = s->spec.fmin;
                row.fmax = s->spec.fmax;
                row.fstep = s->spec.fstep;
                snprintf(row.value, sizeof row.value, "%.2f", s->fval);
            } else if (s->spec.kind == RM_SET_TEXT) {
                row.kind = RM_UI_TEXT;
                snprintf(row.value, sizeof row.value, "%s", s->sval);
            } else if (s->spec.kind == RM_SET_ACTION) {
                row.kind = RM_UI_ACTION;
                row.action = 1;
            } else {
                row.kind = RM_UI_CHOICE;
                row.menu = 1;
                row.nchoices = s->spec.nchoices;
                row.selected = s->choice_index;
                for (int k = 0; k < s->spec.nchoices && k < 8; k++)
                    snprintf(row.choices[k], sizeof row.choices[k], "%s",
                             s->spec.choice_keys[k][0] ? locale_text(m, language, s->spec.choice_keys[k], s->spec.choices[k])
                                                       : s->spec.choices[k]);
                snprintf(row.value, sizeof row.value, "%s",
                         s->choice_index >= 0 && s->choice_index < s->spec.nchoices
                             ? (s->spec.choice_keys[s->choice_index][0]
                                    ? locale_text(m, language, s->spec.choice_keys[s->choice_index], s->spec.choices[s->choice_index])
                                    : s->spec.choices[s->choice_index])
                             : "");
            }
            emit(ctx, &row);
        }
    }
    if (page == 6 && (H->nknown > 0 || H->nmods > 0 || H->nfailed > 0 || H->nconflicts > 0)) {
        RmUiRow row;
        memset(&row, 0, sizeof row);
        snprintf(row.id, sizeof row.id, "rm.manage");
        snprintf(row.title, sizeof row.title, "%s", settings_text(language, "Runtime Mods"));
        row.kind = RM_UI_ACTION;
        row.action = 1;
        row.enabled = 1;
        emit(ctx, &row);
    }
}

static const RmUiOps g_ui_ops = {ui_rows, settings_adjust, settings_activate, settings_set_choice,
                                 settings_get_float, settings_set_float, settings_get_text, settings_set_text,
                                 settings_dirty, settings_save, settings_reset_page, settings_discard,
                                 rm_host_last_error};

// ----------------------------------------------------------------------------- settings / config API (Lua)

int rm_host_setting_add(RmMod *mod, const RmSettingSpec *spec, int *out_slot) {
    int page = rm_ui_page_index(spec->page[0] ? spec->page : "mods");
    if (page < 0) { set_error("unknown settings page '%s'", spec->page); return -1; }
    for (int i = 0; i < H->nsettings; i++) {
        RmSetting *s = H->settings[i];
        if (s->active && s->mod == mod && !strcmp(s->spec.id, spec->id)) {
            set_error("duplicate setting id: %s", spec->id);
            return -1;
        }
    }
    RmSetting *s = vec_new((void ***)&H->settings, &H->nsettings, &H->cap_settings, sizeof *s);
    if (!s) return -1;
    s->active = 1;
    s->mod = mod;
    s->spec = *spec;
    s->page_index = page;
    if (spec->kind == RM_SET_BOOL) {
        s->bval = s->bdef = s->bsaved = spec->def_bool ? 1 : 0;
    } else if (spec->kind == RM_SET_INT) {
        s->ival = s->idef = s->isaved = spec->def_int;
    } else if (spec->kind == RM_SET_FLOAT) {
        double lo = spec->fmin, hi = spec->fmax;
        if (hi <= lo) { lo = -1000000.0; hi = 1000000.0; }
        s->spec.fmin = lo;
        s->spec.fmax = hi;
        if (!(s->spec.fstep > 0)) s->spec.fstep = 0.1;
        double d = spec->def_float;
        if (d < lo) d = lo;
        if (d > hi) d = hi;
        s->fval = s->fdef = s->fsaved = d;
    } else if (spec->kind == RM_SET_TEXT) {
        if (strlen(spec->def_text) >= RM_UI_TEXT_MAX || strchr(spec->def_text, '\n') || strchr(spec->def_text, '\r')) {
            s->active = 0;
            set_error("text default is too long or contains a newline");
            return -1;
        }
        snprintf(s->sval, sizeof s->sval, "%s", spec->def_text);
        snprintf(s->sdef, sizeof s->sdef, "%s", spec->def_text);
        snprintf(s->ssaved, sizeof s->ssaved, "%s", spec->def_text);
    } else if (spec->kind == RM_SET_ACTION) {
        if (!spec->fn_ref && !(spec->is_native_action && spec->nfn) && !(spec->is_wasm_action && spec->wfn)) { s->active = 0; set_error("action setting needs a callback"); return -1; }
    } else if (spec->kind == RM_SET_CHOICE) {
        if (spec->nchoices < 1 || spec->nchoices > 8) { s->active = 0; set_error("choice setting needs 1..8 choices"); return -1; }
        int def = 0;
        if (spec->def_choice[0]) {
            def = -1;
            for (int i = 0; i < spec->nchoices; i++)
                if (!strcmp(spec->choices[i], spec->def_choice)) { def = i; break; }
            if (def < 0) { s->active = 0; set_error("default choice is not in choices"); return -1; }
        }
        s->choice_def = s->choice_saved = def;
        s->choice_index = def;
        snprintf(s->sdef, sizeof s->sdef, "%s", spec->choices[def]);
        snprintf(s->ssaved, sizeof s->ssaved, "%s", s->sdef);
        snprintf(s->sval, sizeof s->sval, "%s", s->sdef);
    } else {
        s->active = 0;
        set_error("unsupported setting kind");
        return -1;
    }
    if (out_slot) *out_slot = H->nsettings - 1;
    return 0;
}

int rm_host_setting_locale(RmMod *mod, const char *id, const char *label_key, const char *help_key) {
    if (!mod || !id || !*id) { set_error("setting_locale: id required"); return -1; }
    for (int i = 0; i < H->nsettings; i++) {
        RmSetting *s = H->settings[i];
        if (!s->active || s->mod != mod || strcmp(s->spec.id, id)) continue;
        if (label_key) {
            if (strlen(label_key) >= sizeof s->spec.label_key) { set_error("setting_locale: label_key too long"); return -1; }
            snprintf(s->spec.label_key, sizeof s->spec.label_key, "%s", label_key);
        }
        if (help_key) {
            if (strlen(help_key) >= sizeof s->spec.help_key) { set_error("setting_locale: help_key too long"); return -1; }
            snprintf(s->spec.help_key, sizeof s->spec.help_key, "%s", help_key);
        }
        return 0;
    }
    set_error("setting_locale: no active setting '%s'", id);
    return -1;
}

int rm_host_config_get(RmMod *mod, const char *key, int *kind, int *bval, long *ival, double *fval, char *sval, size_t sval_size) {
    RmSetting *s = find_setting_key(mod, key);
    if (!s || s->spec.kind == RM_SET_ACTION) { set_error("config key not found: %s", key); return -1; }
    if (kind) *kind = s->spec.kind;
    if (bval) *bval = s->bval;
    if (ival) *ival = s->ival;
    if (fval) *fval = s->fval;
    if (sval && sval_size) snprintf(sval, sval_size, "%s", s->sval);
    return 0;
}

// ----------------------------------------------------------------------------- events

static const char *event_perm_name(const char *name) {
    if (!strncmp(name, "host.", 5)) return "event.host";
    if (!strncmp(name, "game.", 5)) return "event.game";
    return NULL;
}

static int event_add_core(RmMod *mod, const char *name, int priority, int fn_ref, int is_native, void *nfn, void *nuser, int is_wasm, void *wfn, int *out_handle) {
    if (!name || strlen(name) > 39 || !event_perm_name(name)) { set_error("invalid event name"); return -1; }
    if (strcmp(name, "host.frame") && strcmp(name, "host.settings_save") && !point_by_name(name)) {
        set_error("unknown or unavailable event '%s' (host.frame, host.settings_save, and the named game.* points are)", name);
        return -1;
    }
    int slot = H->nevents;
    RmEvent *ev = vec_new((void ***)&H->events, &H->nevents, &H->cap_events, sizeof *ev);
    if (!ev) return -1;
    ev->active = 1;
    ev->mod = mod;
    ev->priority = priority;
    ev->seq = H->next_seq++;
    ev->fn_ref = fn_ref;
    ev->is_native = is_native;
    ev->is_wasm = is_wasm;
    ev->nfn = nfn;
    ev->nuser = nuser;
    ev->wfn = wfn;
    snprintf(ev->name, sizeof ev->name, "%s", name);
    if (out_handle) *out_handle = slot + 1;
    return 0;
}

int rm_host_event_add(RmMod *mod, const char *name, int priority, int fn_ref, int *out_handle) {
    return event_add_core(mod, name, priority, fn_ref, 0, NULL, NULL, 0, NULL, out_handle);
}

int rm_host_event_remove(RmMod *mod, int handle) {
    if (handle < 1 || handle > H->nevents) { set_error("invalid event handle"); return -1; }
    RmEvent *ev = H->events[handle - 1];
    if (!ev->active || ev->mod != mod) { set_error("invalid event handle"); return -1; }
    ev->active = 0;
    return 0;
}

void runtime_mods_events_emit(const char *name, double dt) {
    if (!H->active || !name || strlen(name) > 39) return;
    if (H->q_count >= (int)(sizeof H->event_q / sizeof H->event_q[0])) return;
    int t = H->q_tail;
    snprintf(H->event_q[t], sizeof H->event_q[t], "%s", name);
    H->event_dt[t] = dt;
    H->q_tail = (t + 1) % (int)(sizeof H->event_q / sizeof H->event_q[0]);
    H->q_count++;
}

int runtime_mods_events_drain(void) {
    int drained = 0;
    while (H->q_count > 0) {
        char name[40];
        double dt;
        snprintf(name, sizeof name, "%s", H->event_q[H->q_head]);
        dt = H->event_dt[H->q_head];
        H->q_head = (H->q_head + 1) % (int)(sizeof H->event_q / sizeof H->event_q[0]);
        H->q_count--;
        drained++;
        RmEvent **list = __builtin_alloca((size_t)(H->nevents ? H->nevents : 1) * sizeof *list);
        int n = 0;
        for (int i = 0; i < H->nevents; i++) {
            RmEvent *ev = H->events[i];
            if (ev->active && ev->mod->active && !ev->mod->hooks_disabled && !strcmp(ev->name, name)) list[n++] = ev;
        }
        for (int i = 0; i < n; i++)
            for (int j = i + 1; j < n; j++) {
                RmEvent *a = list[i], *b = list[j];
                if (b->priority > a->priority || (b->priority == a->priority && b->seq < a->seq)) {
                    list[i] = b;
                    list[j] = a;
                }
            }
        RmCall *saved_call = t_lua_call;
        t_lua_call = NULL;
        for (int i = 0; i < n; i++) {
            RmEvent *ev = list[i];
            if (ev->mod->hooks_disabled) continue;
            if (ev->is_wasm) {
                int kind = !strcmp(name, "host.frame") ? 1 : !strcmp(name, "host.settings_save") ? 2
                         : !strcmp(name, "game.update") ? 3 : !strcmp(name, "game.hit") ? 4
                         : !strcmp(name, "game.monster.apply") ? 5 : !strcmp(name, "game.monster.aggro") ? 6
                         : !strcmp(name, "game.reaction.rank") ? 7 : !strcmp(name, "game.net.action") ? 8
                         : !strcmp(name, "game.equip.lookup") ? 9 : !strcmp(name, "game.hit.damage") ? 10
                         : !strcmp(name, "game.equip.icon_rect") ? 11 : !strcmp(name, "game.equip.icon_set") ? 12
                         : !strcmp(name, "game.hit.settle") ? 13 : !strcmp(name, "game.model.draw") ? 14 : 9;
                char err[300] = "";
                if (rm_wasm_call_event(ev->mod, ev->wfn, kind, err, sizeof err) != 0) {
                    ev->mod->error_count++;
                    H->last_error[0] = 0;
                    snprintf(H->last_error, sizeof H->last_error, "[rm:%s] wasm event %s error: %.220s", ev->mod->id, name, err);
                    LOG("[rm] %s\n", H->last_error);
                    if (ev->mod->error_count >= RM_ERROR_LIMIT && !ev->mod->hooks_disabled) {
                        ev->mod->hooks_disabled = 1;
                        LOG("[rm] disabled hooks/events for %s after %d errors\n", ev->mod->id, ev->mod->error_count);
                    }
                }
                continue;
            }
            if (ev->is_native) {
                RmMod *prev_run = (RmMod *)g_native_running;
                g_native_running = ev->mod;
                ((RmEventFn)ev->nfn)((const RmHostApi *)ev->mod->native_api, ev->nuser, name, dt);
                g_native_running = prev_run;
                continue;
            }
            char err[300] = "";
            if (rm_lua_call_event(ev->mod, ev->fn_ref, name, dt, err, sizeof err) != 0) {
                ev->mod->error_count++;
                H->last_error[0] = 0;
                snprintf(H->last_error, sizeof H->last_error, "[rm:%s] event %s error: %.240s", ev->mod->id, name, err);
                LOG("[rm] %s\n", H->last_error);
                if (ev->mod->error_count >= RM_ERROR_LIMIT && !ev->mod->hooks_disabled) {
                    ev->mod->hooks_disabled = 1;
                    LOG("[rm] disabled hooks/events for %s after %d errors\n", ev->mod->id, ev->mod->error_count);
                }
            }
        }
        t_lua_call = saved_call;
    }
    return drained;
}

void runtime_mods_notify(const char *title, const char *text) { overlay_notice(title ? title : "", text ? text : ""); }
void rm_host_notify(RmMod *mod, const char *title, const char *text) {
    (void)mod;
    overlay_notice(title ? title : "", text ? text : "");
}
void rm_host_log(RmMod *mod, int level, const char *msg) {
    (void)level;
    LOG("[rm:%s] %s\n", mod->id, msg ? msg : "");
}

// ----------------------------------------------------------------------------- hook registry / dispatch

int runtime_mod_hook_has(uint32_t addr) {
    if (!H->active) return 0;
    // P5: always intercept game.hit / game.hit.settle while mods are loaded to track hit context (no mod hook needed)
    if ((H->track_hit_addr && addr == H->track_hit_addr) || (H->track_damage_addr && addr == H->track_damage_addr)
        || (H->track_apply_addr && addr == H->track_apply_addr) || (H->track_update_addr && addr == H->track_update_addr)) return 1;
    for (int i = 0; i < H->nhooks; i++)
        if (H->hooks[i]->active && H->hooks[i]->addr == addr) return 1;
    if (H->nevents) {
        for (int pi = 0; pi < RM_NPOINTS; pi++) {
            RmPoint *p = &H->points[pi];
            if (!p->addr || p->addr != addr) continue;
            for (int i = 0; i < H->nevents; i++)
                if (H->events[i]->active && H->events[i]->mod->active && !strcmp(H->events[i]->name, p->name)) return 1;
        }
    }
    return 0;
}

static void record_conflict(int kind, const char *detail) {
    RmConflict *c = vec_new((void ***)&H->conflicts, &H->nconflicts, &H->cap_conflicts, sizeof *c);
    if (!c) return;
    c->active = 1;
    c->kind = kind;
    snprintf(c->detail, sizeof c->detail, "%.239s", detail ? detail : "");
    LOG("[rm] conflict: %s\n", c->detail);
}

// Hook write tracking: read-modify-write composes automatically (A +10, B sees +10 then +100 => +110); identical writes
// merge; an absolute write over an earlier different writer without reading it is recorded as a conflict (last write
// wins, like an override; fix by using call_arg/call_result or priority/load order).
static const char *call_slot_name(int slot) {
    static __thread char nm[8];
    if (slot >= 0 && slot < 8) { snprintf(nm, sizeof nm, "r%d", slot); return nm; }
    return "result";
}
static void call_note_read(RmCall *c, RmMod *mod, int slot) {
    if (!c || slot < 0 || slot > 8) return;
    c->track[slot].reader = mod;
}
static void call_note_write(RmCall *c, RmMod *mod, int slot, uint32_t value) {
    if (!c || !mod || slot < 0 || slot > 8) return;
    typeof(c->track[0]) *t = &c->track[slot];
    if (t->writer && t->writer != mod && t->value != value && t->reader != mod) {
        char d[220];
        snprintf(d, sizeof d, "hook %s conflict at %s: %s set %u, %s writes %u without reading it (last write wins; read-modify-write to merge)",
                 slot == 8 ? "result" : "arg", hook_name(c->addr), t->writer->id, t->value, mod->id, value);
        record_conflict(RM_CONFLICT_HOOK_WRITE, d);
    }
    t->writer = mod;
    t->value = value;
    t->reader = NULL;
}

static int hook_add_common(RmMod *mod, uint32_t addr, int point_id, const char *pname, int phase, int priority,
                           int fn_ref, int flags, int is_native, void *nfn, void *nuser, int is_wasm, void *wfn, int *out_handle) {
    if (!mod || !addr) { set_error("invalid hook target"); return -1; }
    if (phase < RM_HOOK_BEFORE || phase > RM_HOOK_REPLACE) { set_error("invalid hook phase"); return -1; }
    if (priority < -1000000 || priority > 1000000) priority = priority < 0 ? -1000000 : 1000000;
    const char *name = pname ? pname : hook_name(addr);
    if (phase == RM_HOOK_REPLACE) {
        for (int i = 0; i < H->nhooks; i++) {
            RmHook *o = H->hooks[i];
            if (!o->active || o->phase != RM_HOOK_REPLACE || o->addr != addr) continue;
            char d[200];
            snprintf(d, sizeof d, "REPLACE conflict at %s: %s already replaces it; %s rejected", name, o->mod->id, mod->id);
            record_conflict(RM_CONFLICT_REPLACE_MULTIPLE, d);
            set_error("replace conflict: %s is already replaced by %s", name, o->mod->id);
            return -1;
        }
        uint32_t existing = fnhook_get(addr);
        if (existing && !(flags & RM_HOOK_OVERRIDE)) {
            set_error("REPLACE blocked at %s: Forge/port hook present (use BEFORE/AROUND or RM_HOOK_OVERRIDE)", name);
            return -1;
        }
        if (existing) {
            char d[200];
            snprintf(d, sizeof d, "REPLACE at %s by %s overrides an existing Forge/port detour (RM_HOOK_OVERRIDE)", name, mod->id);
            record_conflict(RM_CONFLICT_REPLACE_DETOUR, d);
        }
    }
    int slot = H->nhooks;
    RmHook *hk = vec_new((void ***)&H->hooks, &H->nhooks, &H->cap_hooks, sizeof *hk);
    if (!hk) return -1;
    hk->active = 1;
    hk->slot = slot;
    hk->mod = mod;
    hk->addr = addr;
    hk->point_id = point_id;
    hk->phase = phase;
    hk->priority = priority;
    hk->seq = H->next_seq++;
    hk->fn_ref = fn_ref;
    hk->flags = flags;
    hk->is_native = is_native;
    hk->is_wasm = is_wasm;
    hk->nfn = nfn;
    hk->nuser = nuser;
    hk->wfn = wfn;
    fnhook_rm_update(hk->addr);
    if (out_handle) *out_handle = slot + 1;
    return 0;
}

int rm_host_hook_add(RmMod *mod, const char *point, int phase, int priority, int fn_ref, int flags, int *out_handle) {
    RmPoint *p = point_by_name(point);
    if (!p) { set_error("unknown or unavailable hook point: %s", point ? point : "?"); return -1; }
    return hook_add_common(mod, p->addr, p->id, p->name, phase, priority, fn_ref, flags, 0, NULL, NULL, 0, NULL, out_handle);
}

int rm_host_hook_add_addr(RmMod *mod, uint32_t addr, int phase, int priority, int fn_ref, int flags, int *out_handle) {
    if (addr >= HLE_BASE || !dispatch_lookup(addr)) { set_error("hook address %08x is not a recompiled function entry", addr); return -1; }
    return hook_add_common(mod, addr, 0, NULL, phase, priority, fn_ref, flags, 0, NULL, NULL, 0, NULL, out_handle);
}

int rm_host_hook_remove(RmMod *mod, int handle) {
    if (handle < 1 || handle > H->nhooks) { set_error("invalid hook handle"); return -1; }
    RmHook *hk = H->hooks[handle - 1];
    if (!hk->active || hk->mod != mod) { set_error("invalid hook handle"); return -1; }
    hk->active = 0;
    fnhook_rm_update(hk->addr);
    return 0;
}

// ---- instruction-level hooks (Phase 2): BEFORE/AFTER handlers on PC(s) inside an interpreted function.
// The containing function is switched to the interpreter (dispatch_interpret). Each instruction at a hooked PC runs
// the handlers with a call handle (r0..r3 in args 0..3; args 0..3 are copied back to the CPU after the handlers).
// A BEFORE/AFTER handler may call rm.insn_skip(call, new_pc) to skip/redirect (AFTER: override the next PC; BEFORE: do
// not execute the instruction and continue at new_pc). The function stays interpreted after the last hook is removed.
static uint32_t runtime_mod_insn_run(Cpu *c, uint32_t pc, int phase);
static uint32_t runtime_mod_insn_before(Cpu *c, uint32_t pc) { return runtime_mod_insn_run(c, pc, RM_HOOK_BEFORE); }
static uint32_t runtime_mod_insn_after(Cpu *c, uint32_t pc, uint32_t next) {
    (void)next;
    return runtime_mod_insn_run(c, pc, RM_HOOK_AFTER);
}
int runtime_mod_insn_active_at(uint32_t pc) {
    for (int i = 0; i < H->ninsns; i++) {
        RmInsnHook *ih = H->insns[i];
        if (ih->active && pc >= ih->fn_lo && pc < ih->fn_hi) return 1;
    }
    return 0;
}
int runtime_mod_force_interp(uint32_t entry) {
    for (int i = 0; i < H->ninsns; i++) {
        RmInsnHook *ih = H->insns[i];
        if (ih->active && ih->fn_lo == entry) return 1;
    }
    return 0;
}
static void insn_update_ptr(void) {
    g_interp_insn_hook = NULL;
    g_interp_insn_after = NULL;
    g_interp_insn_need_interp = NULL;
    int any = 0;
    for (int i = 0; i < H->ninsns; i++) {
        if (!H->insns[i]->active) continue;
        any = 1;
        if (H->insns[i]->phase == RM_HOOK_AFTER) g_interp_insn_after = runtime_mod_insn_after;
        else g_interp_insn_hook = runtime_mod_insn_before;
    }
    if (any) g_interp_insn_need_interp = runtime_mod_insn_active_at;
}
int rm_host_insn_add(RmMod *mod, uint32_t addr, int phase, int priority, int fn_ref, int is_native, void *nfn, void *nuser,
                     int is_wasm, void *wfn, int *out_handle) {
    if (!mod || !addr) { set_error("insn hook: invalid target"); return -1; }
    if (phase != RM_HOOK_BEFORE && phase != RM_HOOK_AFTER) { set_error("insn hook: only BEFORE (1) and AFTER (3) are supported"); return -1; }
    if (addr >= HLE_BASE || !dispatch_lookup(addr)) { set_error("insn hook: %08x is not a recompiled function address", addr); return -1; }
    if (!patch_addr_in_code(addr)) { set_error("insn hook: %08x is not game code", addr); return -1; }
    if (priority < -1000000 || priority > 1000000) priority = priority < 0 ? -1000000 : 1000000;
    uint32_t next = 0, entry = dispatch_function_at(addr, &next);
    if (!entry) { set_error("insn hook: no function entry holds %08x", addr); return -1; }
    Module *m = &g_modules[addr >= SDK_BASE ? 1 : 0];
    uint32_t end = next ? next : m->base + m->text_off + m->text_size;
    interp_add_range(entry, end);  // RM's own forced-interpret range: no dispatch_interpret slots/stubs/hook slots
    int slot = H->ninsns;
    RmInsnHook *ih = vec_new((void ***)&H->insns, &H->ninsns, &H->cap_insns, sizeof *ih);
    if (!ih) return -1;
    ih->active = 1; ih->mod = mod; ih->addr = addr; ih->fn_lo = entry; ih->fn_hi = end; ih->phase = phase; ih->priority = priority; ih->seq = ++H->next_seq;
    ih->fn_ref = fn_ref; ih->is_native = is_native; ih->is_wasm = is_wasm; ih->nfn = nfn; ih->nuser = nuser; ih->wfn = wfn;
    insn_update_ptr();
    fnhook_rm_update(entry);  // g_fnhook bit so calls reach fnhook_enter -> runtime_mod_force_interp -> interp_run
    if (out_handle) *out_handle = slot + 1;
    return 0;
}
int rm_host_insn_remove(RmMod *mod, int handle) {
    if (handle < 1 || handle > H->ninsns) { set_error("invalid instruction hook handle"); return -1; }
    RmInsnHook *ih = H->insns[handle - 1];
    if (!ih->active || ih->mod != mod) { set_error("invalid instruction hook handle"); return -1; }
    ih->active = 0;
    insn_update_ptr();
    return 0;
}
int rm_host_insn_skip(RmMod *mod, long long call_id, uint32_t next_pc) {
    RmCall *c = active_call_by_id(call_id);
    if (!c || c->cur_mod != mod) { set_error("invalid or inactive call handle"); return -1; }
    c->insn_skip = 1;
    c->insn_next_pc = next_pc;
    return 0;
}
int runtime_mods_insn_count(void) {
    int n = 0;
    for (int i = 0; i < H->ninsns; i++) if (H->insns[i]->active) n++;
    return n;
}
static void remove_mod_insns(RmMod *m) {
    int any = 0;
    uint32_t *entries = __builtin_alloca((size_t)(H->ninsns ? H->ninsns : 1) * sizeof *entries);
    int nent = 0;
    for (int i = 0; i < H->ninsns; i++)
        if (H->insns[i]->active && H->insns[i]->mod == m) {
            H->insns[i]->active = 0;
            any = 1;
            entries[nent++] = H->insns[i]->fn_lo;
        }
    if (any) {
        insn_update_ptr();
        for (int i = 0; i < nent; i++) fnhook_rm_update(entries[i]);
    }
}
static int cmp_insn(const void *pa, const void *pb) {
    const RmInsnHook *a = *(const RmInsnHook *const *)pa, *b = *(const RmInsnHook *const *)pb;
    if (a->priority != b->priority) return a->priority > b->priority ? -1 : 1;
    return a->seq < b->seq ? -1 : (a->seq > b->seq ? 1 : 0);
}
static void insn_error(RmMod *m, uint32_t addr, const char *err) {
    m->error_count++;
    H->last_error[0] = 0;
    snprintf(H->last_error, sizeof H->last_error, "[rm:%s] instruction hook at %08x error: %.200s", m->id, addr, err ? err : "?");
    LOG("[rm] %s\n", H->last_error);
    if (m->error_count >= RM_ERROR_LIMIT && !m->hooks_disabled) {
        m->hooks_disabled = 1;
        LOG("[rm] disabled hooks/events for %s after %d errors\n", m->id, m->error_count);
    }
}
static uint32_t runtime_mod_insn_run(Cpu *c, uint32_t pc, int phase) {
    if (!H->active || !H->ninsns) return 0;
    RmInsnHook **list = __builtin_alloca((size_t)(H->ninsns ? H->ninsns : 1) * sizeof *list);
    int n = 0;
    for (int i = 0; i < H->ninsns; i++) {
        RmInsnHook *ih = H->insns[i];
        if (ih->active && ih->phase == phase && ih->addr == pc && !mod_skip(ih->mod)) list[n++] = ih;
    }
    if (!n) return 0;
    if (n > 1) qsort(list, (size_t)n, sizeof list[0], cmp_insn);
    RmCall call;
    memset(&call, 0, sizeof call);
    call.active = 1;
    call.id = __atomic_add_fetch(&H->next_call_id, 1, __ATOMIC_RELAXED);
    call.addr = pc;
    call.instruction_hook = 1;
    call.cpu = c;
    call.entry_sp = c->r[13];
    call.entry_lr = c->r[14];
    call.origin_flags = t_next_depth ? RM_ORIGIN_IN_CALL_NEXT : 0;
    for (int i = 0; i < 4; i++) call.args[i] = c->r[i];
    call.result = c->r[0];
    int pushed = t_call_depth < RM_MAX_CALL_DEPTH;
    if (pushed) t_call_stack[t_call_depth++] = &call;
    RmCall *saved_lua = t_lua_call;
    for (int k = 0; k < n; k++) {
        RmInsnHook *ih = list[k];
        RmMod *m = ih->mod;
        call.cur_mod = m;
        call.cur_phase = phase;
        if (ih->is_native) {
            t_lua_call = NULL;
            RmMod *prev_run = (RmMod *)g_native_running;
            g_native_running = m;
            ((RmHookFn)ih->nfn)((RmCallHandle *)&call, (const RmHostApi *)m->native_api, ih->nuser);
            g_native_running = prev_run;
            t_lua_call = saved_lua;
        } else if (ih->is_wasm) {
            t_lua_call = NULL;
            char err[300] = "";
            if (rm_wasm_call_hook(m, ih->wfn, (uint32_t)call.id, 0, err, sizeof err) != 0) insn_error(m, pc, err);
            t_lua_call = saved_lua;
        } else {
            t_lua_call = &call;
            char err[300] = "";
            if (rm_lua_call_hook(m, ih->fn_ref, (long long)call.id, 0, err, sizeof err) != 0) insn_error(m, pc, err);
            t_lua_call = saved_lua;
        }
    }
    for (int i = 0; i < 4; i++) c->r[i] = call.args[i];
    t_lua_call = saved_lua;
    if (pushed) t_call_depth--;
    call.active = 0;
    return call.insn_skip ? call.insn_next_pc : 0;
}
// ---- custom UI panels (Phase 2 MVP): mods register a titled panel with a draw callback called each ImGui frame while
// the overlay builds its frame (overlay.cpp binds text/button drawing through rm_ui_draw_bind). rm.ui_panel / text /
// button; the callback runs on the game thread inside the ImGui frame. Errors follow the 3-strike hook/event rule.
static RmUiDrawOps g_ui_draw;
void rm_ui_draw_bind(const RmUiDrawOps *ops) {
    if (ops) g_ui_draw = *ops;
    else memset(&g_ui_draw, 0, sizeof g_ui_draw);
}
void rm_host_ui_text(const char *text) {
    if (g_ui_draw.text) g_ui_draw.text(text ? text : "");
}
int rm_host_ui_button(const char *label) {
    return g_ui_draw.button ? g_ui_draw.button(label ? label : "") : 0;
}
int rm_host_ui_checkbox(const char *label, int value) {
    return g_ui_draw.checkbox ? g_ui_draw.checkbox(label ? label : "", value ? 1 : 0) : (value ? 1 : 0);
}
double rm_host_ui_slider(const char *label, double value, double min, double max, double step) {
    return g_ui_draw.slider ? g_ui_draw.slider(label ? label : "", value, min, max, step) : value;
}
int rm_host_ui_input(const char *label, char *buf, int size) {
    return g_ui_draw.input ? g_ui_draw.input(label ? label : "", buf, size) : 0;
}
int rm_host_ui_select(const char *label, const char *options, int index) {
    return g_ui_draw.select ? g_ui_draw.select(label ? label : "", options ? options : "", index) : index;
}
int rm_host_ui_table(const char *label, const char *data) {
    return g_ui_draw.table ? g_ui_draw.table(label ? label : "", data ? data : "") : -1;
}
int rm_host_ui_tree(const char *label) {
    return g_ui_draw.tree ? g_ui_draw.tree(label ? label : "") : 0;
}
void rm_host_ui_tree_end(void) {
    if (g_ui_draw.tree_end) g_ui_draw.tree_end();
}

// ---- P4 assets/textures/custom drawing ---------------------------------------------------------------------------
static int asset_rel_ok(const char *path) {
    if (!path || !*path || strlen(path) > 240) return 0;
    if (path[0] == '/' || path[0] == '\\' || strchr(path, '\\') || strstr(path, "..")) return 0;
    if (strchr(path, ':')) return 0;
    return 1;
}
int rm_host_asset_read(RmMod *mod, const char *path, void **out, int *out_len) {
    if (!mod || !out || !out_len || !asset_rel_ok(path)) { set_error("asset_read: invalid path (relative, no .., no drive/backslash)"); return -1; }
    char full[PATH_MAX];
    snprintf(full, sizeof full, "%s/%s", mod->dir, path);
    FILE *f = fopen(full, "rb");
    if (!f) { set_error("asset_read: cannot open %s", path); return -1; }
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); set_error("asset_read: seek failed"); return -1; }
    long sz = ftell(f);
    if (sz < 0 || sz > 8 * 1024 * 1024) { fclose(f); set_error("asset_read: file too large (max 8MiB)"); return -1; }
    rewind(f);
    unsigned char *buf = malloc((size_t)(sz ? sz : 1));
    if (!buf) { fclose(f); set_error("asset_read: out of memory"); return -1; }
    if (sz && fread(buf, 1, (size_t)sz, f) != (size_t)sz) { free(buf); fclose(f); set_error("asset_read: read failed"); return -1; }
    fclose(f);
    *out = buf;
    *out_len = (int)sz;
    return 0;
}
void rm_host_asset_free(void *p) { free(p); }

// P4.3 game resources (Forge forge_fs_* app:/ read parity): read files from the game's RomFS through romfs_host_path
// (which already resolves the mods' romfs overlays). Read-only; paths are relative (app:/ or rom:/ prefix accepted).
static const char *romfs_rel(const char *path) {
    if (!path || !*path || strlen(path) > 240 || strstr(path, "..") || strchr(path, '\\') || strchr(path, ':')) {
        // allow exactly one leading app:/ or rom:/ or romfs:/ prefix
        static __thread char rel[240];
        if (path) {
            const char *p = path;
            if (!strncmp(p, "app:/", 5)) p += 5;
            else if (!strncmp(p, "rom:/", 5)) p += 5;
            else if (!strncmp(p, "romfs:/", 7)) p += 7;
            else return NULL;
            if (!*p || strlen(p) > 200 || strstr(p, "..") || strchr(p, '\\') || strchr(p, ':')) return NULL;
            snprintf(rel, sizeof rel, "%s", p);
            return rel;
        }
        return NULL;
    }
    return path;
}
// P4.3 save-data read (Forge forge_fs_* savedata read-only starter): files under g_save_dir (host folder), read-only.
static int save_rel_ok(const char *path) {
    if (!path || !*path || strlen(path) > 220) return 0;
    if (path[0] == '/' || strchr(path, '\\') || strchr(path, ':') || strstr(path, "..")) return 0;
    return 1;
}
int rm_host_save_exists(const char *rel) {
    if (!save_rel_ok(rel) || !g_save_dir || !*g_save_dir) return 0;
    char full[PATH_MAX];
    snprintf(full, sizeof full, "%s/%s", g_save_dir, rel);
    struct stat st;
    return stat(full, &st) == 0 && S_ISREG(st.st_mode);
}
int rm_host_save_read(const char *rel, void **out, int *out_len, int max) {
    if (!out || !out_len) { set_error("save_read: invalid output"); return -1; }
    if (!save_rel_ok(rel) || !g_save_dir || !*g_save_dir) { set_error("save_read: invalid path or save folder"); return -1; }
    if (max <= 0) max = 8 * 1024 * 1024;
    if (max > 64 * 1024 * 1024) max = 64 * 1024 * 1024;
    char full[PATH_MAX];
    snprintf(full, sizeof full, "%s/%s", g_save_dir, rel);
    FILE *f = fopen(full, "rb");
    if (!f) { set_error("save_read: cannot open %s", rel); return -1; }
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); set_error("save_read: seek failed"); return -1; }
    long sz = ftell(f);
    if (sz < 0 || sz > max) { fclose(f); set_error("save_read: file too large (%ld > %d bytes)", sz, max); return -1; }
    rewind(f);
    unsigned char *buf = malloc((size_t)(sz ? sz : 1));
    if (!buf) { fclose(f); set_error("save_read: out of memory"); return -1; }
    if (sz && fread(buf, 1, (size_t)sz, f) != (size_t)sz) { free(buf); fclose(f); set_error("save_read: read failed"); return -1; }
    fclose(f);
    *out = buf;
    *out_len = (int)sz;
    return 0;
}

// ---- P4.3 save write / mod-private data store (atomic temp+rename; Lua first) ---------------------------------
static int write_file_atomic(const char *full, const void *data, int len) {
    char tmp[PATH_MAX + 32];
    snprintf(tmp, sizeof tmp, "%s.mhgu-rmtmp", full);
    FILE *f = fopen(tmp, "wb");
    if (!f) { set_error("write: cannot create temporary file"); return -1; }
    if (len > 0 && fwrite(data, 1, (size_t)len, f) != (size_t)len) { fclose(f); remove(tmp); set_error("write: short write"); return -1; }
    if (fclose(f) != 0) { remove(tmp); set_error("write: close failed"); return -1; }
    if (rm_replace_file(tmp, full) != 0) { remove(tmp); set_error("write: rename failed"); return -1; }
    return 0;
}
int rm_host_save_write(const char *rel, const void *data, int len) {
    if (!save_rel_ok(rel) || !g_save_dir || !*g_save_dir) { set_error("save_write: invalid path or save folder"); return -1; }
    if (len < 0 || len > 16 * 1024 * 1024) { set_error("save_write: data 0..16MiB"); return -1; }
    char full[PATH_MAX];
    snprintf(full, sizeof full, "%s/%s", g_save_dir, rel);
    return write_file_atomic(full, data, len);
}
int rm_host_save_delete(const char *rel) {
    if (!save_rel_ok(rel) || !g_save_dir || !*g_save_dir) { set_error("save_delete: invalid path or save folder"); return -1; }
    char full[PATH_MAX];
    snprintf(full, sizeof full, "%s/%s", g_save_dir, rel);
    if (remove(full) != 0) { set_error("save_delete: cannot remove %s", rel); return -1; }
    return 0;
}
// ---- P4 save transaction (Forge forge_fs_mountSaveData/openFile/commit semantics on the host save folder) ----------
// begin (mount) -> writes/deletes staged in *.mhgu-rm-tmp -> commit applies all with backup+manifest, rollback on
// failure, crash recovery (recover) from the manifest; discard drops staged changes. Direct save_write stays available.
#define RM_TX_MAX 16
static struct { int active; struct { char rel[220]; int created, deleted, had_orig; } p[RM_TX_MAX]; int n; } g_rm_tx;
static int tx_copy_file(const char *from, const char *to) {
    FILE *fi = fopen(from, "rb"); if (!fi) return -1;
    FILE *fo = fopen(to, "wb"); if (!fo) { fclose(fi); return -1; }
    char buf[8192]; size_t n; int ok = 0;
    while ((n = fread(buf, 1, sizeof buf, fi)) > 0) if (fwrite(buf, 1, n, fo) != n) { ok = -1; break; }
    fclose(fi); if (fclose(fo) != 0) ok = -1;
    return ok;
}
static int tx_path(const char *rel, const char *suffix, char *out, size_t n) {
    snprintf(out, n, "%s/%s%s", g_save_dir ? g_save_dir : "", rel, suffix ? suffix : "");
    return 0;
}
static int tx_journal_path(char *out, size_t n) { snprintf(out, n, "%s/.mhgu-rm-journal", g_save_dir ? g_save_dir : ""); return 0; }
// Roll back a commit that stopped part way (manifest + backups + new files).
int rm_host_save_tx_recover(void) {
    if (!g_save_dir || !*g_save_dir) { set_error("save_tx_recover: no save folder"); return -1; }
    char jp[PATH_MAX]; tx_journal_path(jp, sizeof jp);
    FILE *f = fopen(jp, "rb");
    if (!f) return 0;  // nothing to recover
    char line[300]; int actions[RM_TX_MAX], n = 0; char rels[RM_TX_MAX][220];
    while (fgets(line, sizeof line, f) && n < RM_TX_MAX) {
        char *e = line + strlen(line); while (e > line && (e[-1] == '\n' || e[-1] == '\r')) *--e = 0;
        if (line[0] != 'W' && line[0] != 'D') continue;
        char *r = line + 1; while (*r == ' ' || *r == '\t') r++;
        if (!*r || strlen(r) >= 220) continue;
        actions[n] = line[0]; snprintf(rels[n], sizeof rels[n], "%s", r); n++;
    }
    fclose(f);
    for (int i = 0; i < n; i++) {
        char base[PATH_MAX], bak[PATH_MAX], com[PATH_MAX], tmp[PATH_MAX];
        tx_path(rels[i], "", base, sizeof base); tx_path(rels[i], ".mhgu-rm-bak", bak, sizeof bak);
        tx_path(rels[i], ".mhgu-rm-commit", com, sizeof com); tx_path(rels[i], ".mhgu-rm-tmp", tmp, sizeof tmp);
        if (tx_copy_file(bak, base) == 0) unlink(bak);
        else if (actions[i] == 'W') unlink(base);  // a newly created file (no backup): remove the partial one
        unlink(com); unlink(tmp);
    }
    unlink(jp);
    return 0;
}
int rm_host_save_tx_status(void) { return g_rm_tx.active ? g_rm_tx.n : -1; }
int rm_host_save_tx_begin(void) {
    if (!g_save_dir || !*g_save_dir) { set_error("save_tx_begin: no save folder"); return -1; }
    if (g_rm_tx.active) { set_error("save_tx_begin: a transaction is already mounted"); return -1; }
    rm_host_save_tx_recover();
    memset(&g_rm_tx, 0, sizeof g_rm_tx);
    g_rm_tx.active = 1;
    return 0;
}
static int tx_find(const char *rel) {
    for (int i = 0; i < g_rm_tx.n; i++) if (!strcmp(g_rm_tx.p[i].rel, rel)) return i;
    return -1;
}
int rm_host_save_tx_write(const char *rel, const void *data, int len) {
    if (!g_rm_tx.active) { set_error("save_tx_write: no mounted transaction (save_tx_begin first)"); return -1; }
    if (!save_rel_ok(rel)) { set_error("save_tx_write: invalid path"); return -1; }
    if (len < 0 || len > 16 * 1024 * 1024) { set_error("save_tx_write: data 0..16MiB"); return -1; }
    int idx = tx_find(rel);
    if (idx < 0) {
        if (g_rm_tx.n >= RM_TX_MAX) { set_error("save_tx_write: too many changes before commit (%d)", RM_TX_MAX); return -1; }
        idx = g_rm_tx.n++;
        memset(&g_rm_tx.p[idx], 0, sizeof g_rm_tx.p[idx]);
        snprintf(g_rm_tx.p[idx].rel, sizeof g_rm_tx.p[idx].rel, "%s", rel);
    }
    char full[PATH_MAX], tmp[PATH_MAX];
    tx_path(rel, "", full, sizeof full); tx_path(rel, ".mhgu-rm-tmp", tmp, sizeof tmp);
    FILE *f = fopen(tmp, "wb");
    if (!f) { set_error("save_tx_write: cannot create staged file for %s", rel); return -1; }
    if (len > 0 && fwrite(data, 1, (size_t)len, f) != (size_t)len) { fclose(f); remove(tmp); set_error("save_tx_write: short write"); return -1; }
    if (fclose(f) != 0) { remove(tmp); set_error("save_tx_write: close failed"); return -1; }
    g_rm_tx.p[idx].created = 1; g_rm_tx.p[idx].deleted = 0;
    return 0;
}
int rm_host_save_tx_delete(const char *rel) {
    if (!g_rm_tx.active) { set_error("save_tx_delete: no mounted transaction"); return -1; }
    if (!save_rel_ok(rel)) { set_error("save_tx_delete: invalid path"); return -1; }
    int idx = tx_find(rel);
    if (idx < 0) {
        if (g_rm_tx.n >= RM_TX_MAX) { set_error("save_tx_delete: too many changes before commit"); return -1; }
        idx = g_rm_tx.n++;
        memset(&g_rm_tx.p[idx], 0, sizeof g_rm_tx.p[idx]);
        snprintf(g_rm_tx.p[idx].rel, sizeof g_rm_tx.p[idx].rel, "%s", rel);
    }
    char tmp[PATH_MAX]; tx_path(rel, ".mhgu-rm-tmp", tmp, sizeof tmp);
    unlink(tmp);
    g_rm_tx.p[idx].created = 0; g_rm_tx.p[idx].deleted = 1;
    return 0;
}
int rm_host_save_tx_discard(void) {
    if (!g_rm_tx.active) { set_error("save_tx_discard: no mounted transaction"); return -1; }
    for (int i = 0; i < g_rm_tx.n; i++) {
        char tmp[PATH_MAX]; tx_path(g_rm_tx.p[i].rel, ".mhgu-rm-tmp", tmp, sizeof tmp); unlink(tmp);
    }
    g_rm_tx.active = 0; g_rm_tx.n = 0;
    return 0;
}
int rm_host_save_tx_commit(void) {
    if (!g_rm_tx.active) { set_error("save_tx_commit: no mounted transaction"); return -1; }
    char jp[PATH_MAX]; tx_journal_path(jp, sizeof jp);
    if (g_rm_tx.n == 0) { unlink(jp); g_rm_tx.active = 0; return 0; }
    // manifest (W = written/created, D = deleted); a crash before this point leaves only tmp files (discarded later)
    FILE *j = fopen(jp, "wb");
    if (!j) { set_error("save_tx_commit: cannot write journal"); return -1; }
    for (int i = 0; i < g_rm_tx.n; i++) fprintf(j, "%c %s\n", g_rm_tx.p[i].created ? 'W' : 'D', g_rm_tx.p[i].rel);
    fclose(j);
    // phase 1: back up every existing original
    for (int i = 0; i < g_rm_tx.n; i++) {
        char base[PATH_MAX], bak[PATH_MAX];
        tx_path(g_rm_tx.p[i].rel, "", base, sizeof base); tx_path(g_rm_tx.p[i].rel, ".mhgu-rm-bak", bak, sizeof bak);
        struct stat st;
        if (stat(base, &st) == 0 && S_ISREG(st.st_mode)) {
            if (tx_copy_file(base, bak) != 0) {
                for (int k = 0; k <= i; k++) { char b2[PATH_MAX]; tx_path(g_rm_tx.p[k].rel, ".mhgu-rm-bak", b2, sizeof b2); if (stat(b2, &st) == 0) unlink(b2); }
                unlink(jp);
                set_error("save_tx_commit: backup of %s failed; nothing changed", g_rm_tx.p[i].rel);
                return -1;
            }
            g_rm_tx.p[i].had_orig = 1;
        }
    }
    // phase 2: apply; a failure rolls everything back from the backups
    int ok = 0;
    for (int i = 0; i < g_rm_tx.n; i++) {
        char base[PATH_MAX], tmp[PATH_MAX], bak[PATH_MAX];
        tx_path(g_rm_tx.p[i].rel, "", base, sizeof base); tx_path(g_rm_tx.p[i].rel, ".mhgu-rm-tmp", tmp, sizeof tmp);
        tx_path(g_rm_tx.p[i].rel, ".mhgu-rm-bak", bak, sizeof bak);
        if (g_rm_tx.p[i].created) {
            if (rm_replace_file(tmp, base) != 0) { ok = -1; break; }
        } else if (g_rm_tx.p[i].deleted) {
            if (unlink(base) != 0 && errno != ENOENT) { ok = -1; break; }
        }
        (void)bak;
    }
    if (ok != 0) {
        for (int i = 0; i < g_rm_tx.n; i++) {
            char base[PATH_MAX], bak[PATH_MAX], tmp[PATH_MAX];
            tx_path(g_rm_tx.p[i].rel, "", base, sizeof base); tx_path(g_rm_tx.p[i].rel, ".mhgu-rm-bak", bak, sizeof bak);
            tx_path(g_rm_tx.p[i].rel, ".mhgu-rm-tmp", tmp, sizeof tmp);
            struct stat st;
            if (g_rm_tx.p[i].had_orig && stat(bak, &st) == 0) { tx_copy_file(bak, base); unlink(bak); }
            else if (g_rm_tx.p[i].created && !g_rm_tx.p[i].had_orig) unlink(base);
            unlink(tmp);
        }
        unlink(jp);
        g_rm_tx.active = 0; g_rm_tx.n = 0;
        set_error("save_tx_commit: apply failed; rolled back");
        return -1;
    }
    for (int i = 0; i < g_rm_tx.n; i++) { char bak[PATH_MAX]; tx_path(g_rm_tx.p[i].rel, ".mhgu-rm-bak", bak, sizeof bak); unlink(bak); }
    unlink(jp);
    g_rm_tx.active = 0; g_rm_tx.n = 0;
    return 0;
}

static int data_rel_ok(const char *rel) { return save_rel_ok(rel); }
static int data_full(RmMod *mod, const char *rel, char *full, size_t n) {
    if (!mod || !data_rel_ok(rel)) { set_error("data: invalid name (relative, no ..)"); return -1; }
    char dir[PATH_MAX];
    snprintf(dir, sizeof dir, "%s/data", mod->dir);
    mkdir(dir, 0755);
    snprintf(full, n, "%s/%s", dir, rel);
    // create intermediate folders ("state/state.txt" -> data/state) so nested names work
    char *slash = full + strlen(dir) + 1;
    for (; (slash = strchr(slash, '/')) != NULL; slash++) {
        *slash = 0;
        mkdir(full, 0755);
        *slash = '/';
    }
    return 0;
}
int rm_host_data_exists(RmMod *mod, const char *rel) {
    char full[PATH_MAX];
    if (data_full(mod, rel, full, sizeof full) != 0) return 0;
    struct stat st;
    return stat(full, &st) == 0 && S_ISREG(st.st_mode);
}
int rm_host_data_read(RmMod *mod, const char *rel, void **out, int *out_len, int max) {
    if (!out || !out_len) { set_error("data_read: invalid output"); return -1; }
    char full[PATH_MAX];
    if (data_full(mod, rel, full, sizeof full) != 0) return -1;
    if (max <= 0) max = 8 * 1024 * 1024;
    if (max > 64 * 1024 * 1024) max = 64 * 1024 * 1024;
    FILE *f = fopen(full, "rb");
    if (!f) { set_error("data_read: cannot open %s", rel); return -1; }
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); set_error("data_read: seek failed"); return -1; }
    long sz = ftell(f);
    if (sz < 0 || sz > max) { fclose(f); set_error("data_read: file too large"); return -1; }
    rewind(f);
    unsigned char *buf = malloc((size_t)(sz ? sz : 1));
    if (!buf) { fclose(f); set_error("data_read: out of memory"); return -1; }
    if (sz && fread(buf, 1, (size_t)sz, f) != (size_t)sz) { free(buf); fclose(f); set_error("data_read: read failed"); return -1; }
    fclose(f);
    *out = buf; *out_len = (int)sz;
    return 0;
}
int rm_host_data_write(RmMod *mod, const char *rel, const void *data, int len) {
    if (len < 0 || len > 8 * 1024 * 1024) { set_error("data_write: data 0..8MiB"); return -1; }
    char full[PATH_MAX];
    if (data_full(mod, rel, full, sizeof full) != 0) return -1;
    return write_file_atomic(full, data, len);
}
int rm_host_data_delete(RmMod *mod, const char *rel) {
    char full[PATH_MAX];
    if (data_full(mod, rel, full, sizeof full) != 0) return -1;
    if (remove(full) != 0) { set_error("data_delete: cannot remove %s", rel); return -1; }
    return 0;
}

// P5: host-mediated shared state (opt-in): runtime_mods/shared/<key> files, atomic replace, key/value limits.
// Designed for a versioned read-only snapshot from a producer (e.g. a Forge adapter writing the same files).
static int shared_key_ok(const char *key) {
    if (!key || !*key || strlen(key) > 64) return 0;
    for (const char *p = key; *p; p++)
        if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '_' || *p == '-' || *p == '.')) return 0;
    return 1;
}
static int shared_path(const char *key, char *out, size_t n) {
    char dir[PATH_MAX];
    snprintf(dir, sizeof dir, "%s/shared", H->dir);
    mkdir(dir, 0755);
    snprintf(out, n, "%s/%s", dir, key);
    return 0;
}
int rm_host_shared_set(RmMod *mod, const char *key, const void *data, int len) {
    (void)mod;
    if (!shared_key_ok(key)) { set_error("shared_set: key must be 1..64 chars [A-Za-z0-9_.-]"); return -1; }
    if (len < 0 || len > 64 * 1024) { set_error("shared_set: value 0..64KiB"); return -1; }
    char full[PATH_MAX], tmp[PATH_MAX + 16];
    shared_path(key, full, sizeof full);
    snprintf(tmp, sizeof tmp, "%s.tmp", full);
    FILE *f = fopen(tmp, "wb");
    if (!f) { set_error("shared_set: cannot write %s", key); return -1; }
    if (len > 0 && fwrite(data, 1, (size_t)len, f) != (size_t)len) { fclose(f); remove(tmp); set_error("shared_set: short write"); return -1; }
    if (fclose(f) != 0) { remove(tmp); set_error("shared_set: close failed"); return -1; }
    if (rm_replace_file(tmp, full) != 0) { remove(tmp); set_error("shared_set: replace failed"); return -1; }
    return 0;
}
int rm_host_shared_exists(RmMod *mod, const char *key) {
    (void)mod;
    if (!shared_key_ok(key)) return 0;
    char full[PATH_MAX]; shared_path(key, full, sizeof full);
    struct stat st;
    return stat(full, &st) == 0 && S_ISREG(st.st_mode);
}
int rm_host_shared_get(RmMod *mod, const char *key, void **out, int *out_len) {
    (void)mod;
    if (!out || !out_len) { set_error("shared_get: invalid output"); return -1; }
    if (!shared_key_ok(key)) { set_error("shared_get: invalid key"); return -1; }
    char full[PATH_MAX]; shared_path(key, full, sizeof full);
    FILE *f = fopen(full, "rb");
    if (!f) { set_error("shared_get: %s not found", key); return -1; }
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); set_error("shared_get: seek failed"); return -1; }
    long sz = ftell(f);
    if (sz < 0 || sz > 64 * 1024) { fclose(f); set_error("shared_get: too large"); return -1; }
    rewind(f);
    unsigned char *buf = malloc((size_t)(sz ? sz : 1));
    if (!buf) { fclose(f); set_error("shared_get: out of memory"); return -1; }
    if (sz && fread(buf, 1, (size_t)sz, f) != (size_t)sz) { free(buf); fclose(f); set_error("shared_get: read failed"); return -1; }
    fclose(f);
    *out = buf; *out_len = (int)sz;
    return 0;
}
int rm_host_shared_delete(RmMod *mod, const char *key) {
    (void)mod;
    if (!shared_key_ok(key)) { set_error("shared_delete: invalid key"); return -1; }
    char full[PATH_MAX]; shared_path(key, full, sizeof full);
    if (remove(full) != 0) { set_error("shared_delete: %s not found", key); return -1; }
    return 0;
}
static int shared_cmp(const void *a, const void *b) { return strcmp((const char *)a, (const char *)b); }
int rm_host_shared_list_count(RmMod *mod) {
    (void)mod;
    char dir[PATH_MAX]; snprintf(dir, sizeof dir, "%s/shared", H->dir);
    DIR *d = opendir(dir);
    if (!d) return 0;
    int n = 0; struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.' || !shared_key_ok(e->d_name)) continue;
        char full[PATH_MAX]; snprintf(full, sizeof full, "%s/%s", dir, e->d_name);
        struct stat st; if (stat(full, &st) == 0 && S_ISREG(st.st_mode)) n++;
    }
    closedir(d);
    return n;
}
static __thread char shared_names[256][72];
static __thread int shared_n = -1;
const char *rm_host_shared_list_at(RmMod *mod, int index) {
    (void)mod;
    char (*names)[72] = shared_names;
    int *np = &shared_n;
    if (*np < 0) {
        int n = 0;
        n = 0;
        char dir[PATH_MAX]; snprintf(dir, sizeof dir, "%s/shared", H->dir);
        DIR *d = opendir(dir);
        if (d) {
            struct dirent *e;
            while ((e = readdir(d)) && n < 256) {
                if (e->d_name[0] == '.' || !shared_key_ok(e->d_name) || strlen(e->d_name) > 64) continue;
                char full[PATH_MAX]; snprintf(full, sizeof full, "%s/%s", dir, e->d_name);
                struct stat st;
                if (stat(full, &st) == 0 && S_ISREG(st.st_mode)) snprintf(names[n++], sizeof names[0], "%s", e->d_name);
            }
            closedir(d);
            qsort(names, (size_t)n, sizeof names[0], shared_cmp);
        }
        *np = n;
    }
    return index >= 0 && index < *np ? names[index] : NULL;
}
int rm_host_shared_list_prepare(RmMod *mod) { (void)mod; shared_n = -1; return 0; }

int rm_host_romfs_list_count(const char *dir) { return romfs_list_count(dir); }
int rm_host_romfs_list_at(const char *dir, int index, char *out, int outsz) { return romfs_list_at(dir, index, out, outsz); }

// P4: recursive file listing under a host folder (mod assets / mod data store), relative paths, sorted, max 256.
#define RM_LIST_MAX 256
static int list_walk(const char *base, const char *rel, const char *want_prefix, char out[][256], int n, int max) {
    char dirp[PATH_MAX];
    if (*rel) snprintf(dirp, sizeof dirp, "%s/%s", base, rel);
    else snprintf(dirp, sizeof dirp, "%s", base);
    DIR *d = opendir(dirp);
    if (!d) return n;
    struct dirent *e;
    while ((e = readdir(d)) && n < max) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char child[300];
        if (*rel) snprintf(child, sizeof child, "%s/%s", rel, e->d_name);
        else snprintf(child, sizeof child, "%s", e->d_name);
        char full[PATH_MAX];
        snprintf(full, sizeof full, "%s/%s", base, child);
        struct stat st;
        if (stat(full, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) n = list_walk(base, child, want_prefix, out, n, max);
        else if (S_ISREG(st.st_mode)) {
            if (!*want_prefix || !strncmp(child, want_prefix, strlen(want_prefix))) {
                snprintf(out[n], 256, "%s", child);
                n++;
            }
        }
    }
    closedir(d);
    return n;
}
static int list_cmp(const void *a, const void *b) { return strcmp((const char *)a, (const char *)b); }
// Scans into caller-provided storage (caller frees; no static allocation kept until exit: clean valgrind at shutdown).
static int list_scan(const char *base, const char *dir, char out[][256]) {
    char pref[256] = "";
    if (dir) {
        const char *p = dir;
        while (*p == '/') p++;
        snprintf(pref, sizeof pref, "%s", p);
        if (*pref && pref[strlen(pref) - 1] != '/') snprintf(pref + strlen(pref), sizeof pref - strlen(pref), "/");
        if (strstr(pref, "..") || strchr(pref, '\\')) return 0;
    }
    int n = list_walk(base, "", pref, out, 0, RM_LIST_MAX);
    qsort(out, (size_t)n, 256, list_cmp);
    return n;
}
static char (*list_alloc(void))[256] { return malloc((size_t)RM_LIST_MAX * 256); }
int rm_host_asset_list_count(RmMod *mod, const char *dir) {
    if (!mod) return 0;
    char (*l)[256] = list_alloc();
    if (!l) return 0;
    int n = list_scan(mod->dir, dir, l);
    free(l);
    return n;
}
int rm_host_asset_list_at(RmMod *mod, const char *dir, int index, char *out, int outsz) {
    if (!mod || !out || outsz < 2 || index < 0) return 0;
    char (*l)[256] = list_alloc();
    if (!l) return 0;
    int n = list_scan(mod->dir, dir, l);
    int rc = 0;
    if (index < n) { snprintf(out, (size_t)outsz, "%s", l[index]); rc = 1; }
    free(l);
    return rc;
}
int rm_host_data_list_count(RmMod *mod, const char *dir) {
    if (!mod) return 0;
    char base[PATH_MAX];
    snprintf(base, sizeof base, "%s/data", mod->dir);
    char (*l)[256] = list_alloc();
    if (!l) return 0;
    int n = list_scan(base, dir, l);
    free(l);
    return n;
}
int rm_host_data_list_at(RmMod *mod, const char *dir, int index, char *out, int outsz) {
    if (!mod || !out || outsz < 2 || index < 0) return 0;
    char base[PATH_MAX];
    snprintf(base, sizeof base, "%s/data", mod->dir);
    char (*l)[256] = list_alloc();
    if (!l) return 0;
    int n = list_scan(base, dir, l);
    int rc = 0;
    if (index < n) { snprintf(out, (size_t)outsz, "%s", l[index]); rc = 1; }
    free(l);
    return rc;
}

int rm_host_romfs_exists(const char *path) {
    const char *rel = romfs_rel(path);
    if (!rel) return 0;
    return romfs_host_path(rel) != NULL;
}
int rm_host_romfs_read(const char *path, void **out, int *out_len, int max) {
    if (!out || !out_len) { set_error("romfs_read: invalid output"); return -1; }
    const char *rel = romfs_rel(path);
    if (!rel) { set_error("romfs_read: invalid path (relative, or app:/..., no .. / backslash)"); return -1; }
    const char *hp = romfs_host_path(rel);
    if (!hp) { set_error("romfs_read: %s not found in the game's RomFS (or mods' overlays)", path); return -1; }
    if (max <= 0) max = 8 * 1024 * 1024;
    if (max > 64 * 1024 * 1024) max = 64 * 1024 * 1024;
    FILE *f = fopen(hp, "rb");
    if (!f) { set_error("romfs_read: cannot open %s", path); return -1; }
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); set_error("romfs_read: seek failed"); return -1; }
    long sz = ftell(f);
    if (sz < 0 || sz > max) { fclose(f); set_error("romfs_read: file too large (%ld > %d bytes)", sz, max); return -1; }
    rewind(f);
    unsigned char *buf = malloc((size_t)(sz ? sz : 1));
    if (!buf) { fclose(f); set_error("romfs_read: out of memory"); return -1; }
    if (sz && fread(buf, 1, (size_t)sz, f) != (size_t)sz) { free(buf); fclose(f); set_error("romfs_read: read failed"); return -1; }
    fclose(f);
    *out = buf;
    *out_len = (int)sz;
    return 0;
}
int rm_host_ui_texture_raw(const void *rgba, int w, int h) {
    if (!rgba || w < 1 || h < 1 || w > 2048 || h > 2048 || (long long)w * h > 4ll * 1024 * 1024) {
        set_error("ui_texture_raw: RGBA8 size 1..2048 (max 4M pixels) required"); return 0;
    }
    int t = rm_ui_texture_create_raw(rgba, w, h);
    if (!t) set_error("ui_texture_raw: no texture slot or overlay unavailable");
    return t;
}
int rm_host_ui_texture_file(RmMod *mod, const char *path) {
    void *raw = NULL; int len = 0, w = 0, h = 0;
    if (rm_host_asset_read(mod, path, &raw, &len) != 0) return 0;
    unsigned char *rgba = rm_image_decode_rgba((const unsigned char *)raw, len, &w, &h);
    free(raw);
    if (!rgba) { set_error("ui_texture_file: cannot decode image %s (PNG/JPEG/BMP/GIF/PSD/TGA/HDR)", path); return 0; }
    int t = rm_ui_texture_create_raw(rgba, w, h);
    free(rgba);
    if (!t) set_error("ui_texture_file: no texture slot or overlay unavailable");
    return t;
}
void rm_host_ui_texture_destroy(int handle) {
    if (handle > 0) rm_ui_texture_destroy(handle);
}
void rm_host_ui_space(float h) { if (g_ui_draw.space) g_ui_draw.space(h); }
void rm_host_ui_rect(float x, float y, float w, float h, uint32_t color) { if (g_ui_draw.rect) g_ui_draw.rect(x, y, w, h, color); }
void rm_host_ui_line(float x1, float y1, float x2, float y2, float th, uint32_t color) { if (g_ui_draw.line) g_ui_draw.line(x1, y1, x2, y2, th, color); }
void rm_host_ui_text_at(float x, float y, const char *text, uint32_t color) { if (g_ui_draw.text_at) g_ui_draw.text_at(x, y, text ? text : "", color); }
void rm_host_ui_image(int handle, float w, float h) { if (g_ui_draw.image) g_ui_draw.image(handle, w, h); }
void rm_host_ui_image_at(int handle, float x, float y, float w, float h) { if (g_ui_draw.image_at) g_ui_draw.image_at(handle, x, y, w, h); }
void rm_host_ui_progress(float x, float y, float w, float h, float frac, uint32_t fg, uint32_t bg) {
    if (g_ui_draw.progress) g_ui_draw.progress(x, y, w, h, frac, fg, bg);
}
float rm_host_ui_content_w(void) { return g_ui_draw.content_w ? g_ui_draw.content_w() : 0.0f; }
float rm_host_ui_content_h(void) { return g_ui_draw.content_h ? g_ui_draw.content_h() : 0.0f; }
int rm_host_ui_panel_add_ex(RmMod *mod, const char *title, int fn_ref, int is_native, void *nfn, void *nuser, int is_wasm,
                            void *wfn, int input, int has_pos, float px, float py, int has_size, float pw, float ph, int *out_handle) {
    if (!mod || !title || !*title || strlen(title) > 95) { set_error("ui_panel: title 1..95 bytes required"); return -1; }
    if (!fn_ref && !(is_native && nfn) && !(is_wasm && wfn)) { set_error("ui_panel: draw callback required"); return -1; }
    int slot = H->npanels;
    RmUiPanel *p = vec_new((void ***)&H->panels, &H->npanels, &H->cap_panels, sizeof *p);
    if (!p) return -1;
    p->active = 1; p->mod = mod; snprintf(p->title, sizeof p->title, "%s", title);
    p->fn_ref = fn_ref; p->is_native = is_native; p->is_wasm = is_wasm; p->nfn = nfn; p->nuser = nuser; p->wfn = wfn;
    p->input = input ? 1 : 0; p->has_pos = has_pos ? 1 : 0; p->pos_x = px; p->pos_y = py;
    p->has_size = has_size ? 1 : 0; p->w = pw; p->h = ph;
    p->seq = ++H->next_seq;
    if (out_handle) *out_handle = slot + 1;
    return 0;
}
int rm_host_ui_panel_add(RmMod *mod, const char *title, int fn_ref, int is_native, void *nfn, void *nuser, int is_wasm, void *wfn, int *out_handle) {
    return rm_host_ui_panel_add_ex(mod, title, fn_ref, is_native, nfn, nuser, is_wasm, wfn, 1, 0, 0, 0, 0, 0, 0, out_handle);
}
// P4: full-page view (the equivalent of a mod's own F1 page): a modal-like window filling the overlay, title bar with
// close, input captured; drawn through the same rm_host_ui_panel_add_ex machinery with page=1.
int rm_host_ui_page_add(RmMod *mod, const char *title, int fn_ref, int is_native, void *nfn, void *nuser, int is_wasm, void *wfn, int *out_handle) {
    int h = 0;
    if (rm_host_ui_panel_add_ex(mod, title, fn_ref, is_native, nfn, nuser, is_wasm, wfn, 1, 1, 0, 0, 1, 1280, 720, &h) != 0) return -1;
    if (h >= 1 && h <= H->npanels) H->panels[h - 1]->page = 1;
    if (out_handle) *out_handle = h;
    return 0;
}
// Overlay indices enumerate visible panels. Only mod-facing handles index
// the backing array directly, which may contain closed or disabled panels.
static RmUiPanel *ui_panel_at(int index);
int runtime_mods_ui_panel_focus(uint64_t *seq) {
    int index = -1, visible = 0;
    *seq = 0;
    for (int i = 0; i < H->npanels; ++i) {
        RmUiPanel *p = H->panels[i];
        if (!p->active || !p->mod->active || p->mod->hooks_disabled) continue;
        if (p->focus_seq > *seq) { *seq = p->focus_seq; index = visible; }
        ++visible;
    }
    return index;
}
int runtime_mods_ui_panel_page(int index) {
    RmUiPanel *p = ui_panel_at(index);
    return p && p->page;
}
int rm_host_ui_panel_remove(RmMod *mod, int handle) {
    if (handle < 1 || handle > H->npanels) { set_error("invalid ui panel handle"); return -1; }
    RmUiPanel *p = H->panels[handle - 1];
    if (!p->active || p->mod != mod) { set_error("invalid ui panel handle"); return -1; }
    p->active = 0;
    return 0;
}
static void remove_mod_ui(RmMod *m) {
    for (int i = 0; i < H->npanels; i++) if (H->panels[i]->mod == m) H->panels[i]->active = 0;
}
int runtime_mods_ui_panel_input(int index) {
    RmUiPanel *p = ui_panel_at(index);
    return !p || p->input;
}
int runtime_mods_ui_input_any(void) {
    for (int i = 0; i < H->npanels; i++)
        if (H->panels[i]->active && H->panels[i]->input && !mod_skip(H->panels[i]->mod)) return 1;
    return 0;
}
int runtime_mods_ui_panel_pos(int index, float *x, float *y) {
    RmUiPanel *p = ui_panel_at(index);
    if (!p || !p->has_pos) return 0;
    if (x) *x = p->pos_x;
    if (y) *y = p->pos_y;
    return 1;
}
int runtime_mods_ui_panel_size(int index, float *w, float *h) {
    RmUiPanel *p = ui_panel_at(index);
    if (!p || !p->has_size) return 0;
    if (w) *w = p->w;
    if (h) *h = p->h;
    return 1;
}
int runtime_mods_ui_panel_count(void) {
    int n = 0;
    for (int i = 0; i < H->npanels; i++) if (H->panels[i]->active && H->panels[i]->mod->active && !H->panels[i]->mod->hooks_disabled) n++;
    return n;
}
static RmUiPanel *ui_panel_at(int index) {
    int n = 0;
    for (int i = 0; i < H->npanels; i++) {
        RmUiPanel *p = H->panels[i];
        if (!p->active || !p->mod->active || p->mod->hooks_disabled) continue;
        if (n == index) return p;
        n++;
    }
    return NULL;
}
const char *runtime_mods_ui_panel_title(int index) {
    RmUiPanel *p = ui_panel_at(index);
    return p ? p->title : NULL;
}
void runtime_mods_ui_panel_close(int index) {
    RmUiPanel *p = ui_panel_at(index);
    if (p) p->active = 0;
}
int runtime_mods_ui_draw_hud(int index, const RmHudFrame *frame) {
    RmUiPanel *p = ui_panel_at(index);
    if (!p || !p->hud) return 0;
    if (frame && frame->version == RM_HUD_VERSION && frame->size >= sizeof *frame) {
        RmMod *prev = (RmMod *)g_native_running;
        g_native_running = p->mod;
        p->hud((const RmHostApi *)p->mod->native_api, p->nuser, frame);
        g_native_running = prev;
    }
    return 1;
}

int runtime_mods_ui_panel_draw(int index) {
    RmUiPanel *p = ui_panel_at(index);
    if (!p || p->hud) return -1;
    RmMod *m = p->mod;
    char err[300] = "";
    int rc = 0;
    RmCall *saved_lua = t_lua_call;
    if (p->is_native) {
        t_lua_call = NULL;
        RmMod *prev_run = (RmMod *)g_native_running;
        g_native_running = m;
        ((RmActionFn)p->nfn)((const RmHostApi *)m->native_api, p->nuser);
        g_native_running = prev_run;
        t_lua_call = saved_lua;
    } else if (p->is_wasm) {
        t_lua_call = NULL;
        rc = rm_wasm_call_action(m, p->wfn, err, sizeof err);
        t_lua_call = saved_lua;
    } else {
        t_lua_call = NULL;
        rc = rm_lua_call_ui(m, p->fn_ref, err, sizeof err);
        t_lua_call = saved_lua;
    }
    if (rc != 0) {
        m->error_count++;
        H->last_error[0] = 0;
        snprintf(H->last_error, sizeof H->last_error, "[rm:%s] ui panel '%s' error: %.200s", m->id, p->title, err);
        LOG("[rm] %s\n", H->last_error);
        if (m->error_count >= RM_ERROR_LIMIT && !m->hooks_disabled) {
            m->hooks_disabled = 1;
            LOG("[rm] disabled hooks/events for %s after %d errors\n", m->id, m->error_count);
        }
    }
    return rc;
}

static int cmp_before(const void *pa, const void *pb) {
    const RmHook *a = *(const RmHook *const *)pa, *b = *(const RmHook *const *)pb;
    if (a->priority != b->priority) return a->priority > b->priority ? -1 : 1;
    return a->seq < b->seq ? -1 : (a->seq > b->seq ? 1 : 0);
}
static int cmp_after(const void *pa, const void *pb) {
    const RmHook *a = *(const RmHook *const *)pa, *b = *(const RmHook *const *)pb;
    if (a->priority != b->priority) return a->priority < b->priority ? -1 : 1;
    return a->seq > b->seq ? -1 : (a->seq < b->seq ? 1 : 0);
}

static int mod_skip(RmMod *m) { return !m || !m->active || m->hooks_disabled; }

static RmCall *active_call_by_id(long long call_id) {
    for (int i = t_call_depth - 1; i >= 0; i--)
        if (t_call_stack[i] && t_call_stack[i]->active && t_call_stack[i]->id == (uint64_t)call_id) return t_call_stack[i];
    return NULL;
}

int rm_host_current_phase(RmMod *mod) {
    RmCall *c = t_lua_call;
    if (!c || c->cur_mod != mod) return 0;
    return c->cur_phase;
}

static RmCall *lua_ctx_call(RmMod *mod, long long call_id) {
    if (!t_lua_call || !t_lua_call->active) return NULL;
    if (t_lua_call->cur_mod != mod) return NULL;
    if (t_lua_call->id != (uint64_t)call_id) return NULL;
    return t_lua_call;
}

int rm_host_call_arg(RmMod *mod, long long call_id, int idx, uint32_t *out) {
    RmCall *c = lua_ctx_call(mod, call_id);
    if (!c) { set_error("invalid or inactive call handle"); return -1; }
    if (idx >= 0 && idx < 4) { *out = c->args[idx]; call_note_read(c, mod, idx); return 0; }
    if (idx >= 4 && idx < 8) { *out = LD32(c->entry_sp + 4u * (uint32_t)(idx - 4)); call_note_read(c, mod, idx); return 0; }
    set_error("argument index out of range (0..7)");
    return -1;
}

int rm_host_call_set_arg(RmMod *mod, long long call_id, int idx, uint32_t value) {
    RmCall *c = lua_ctx_call(mod, call_id);
    if (!c) { set_error("invalid or inactive call handle"); return -1; }
    if (idx >= 0 && idx < 4) { c->args[idx] = value; call_note_write(c, mod, idx, value); return 0; }
    if (idx >= 4 && idx < 8) { ST32(c->entry_sp + 4u * (uint32_t)(idx - 4), value); call_note_write(c, mod, idx, value); return 0; }
    set_error("argument index out of range (0..7)");
    return -1;
}

int rm_host_call_result(RmMod *mod, long long call_id, uint32_t *out) {
    RmCall *c = lua_ctx_call(mod, call_id);
    if (!c) { set_error("invalid or inactive call handle"); return -1; }
    *out = c->result;
    call_note_read(c, mod, 8);
    return 0;
}

int rm_host_call_set_result(RmMod *mod, long long call_id, uint32_t value) {
    RmCall *c = lua_ctx_call(mod, call_id);
    if (!c) { set_error("invalid or inactive call handle"); return -1; }
    c->result = value;
    call_note_write(c, mod, 8, value);
    return 0;
}

// game.hit.damage: a BEFORE/AROUND handler may change the damage/part/kind arguments; keep the pending hit and
// the damage-stage snapshot in sync with what the original receives (HP is still applied later at 0x297ddc).
static void hit_sync_pending_args(RmCall *call) {
    if (!H || !H->track_damage_addr || call->addr != H->track_damage_addr) return;
    int pi = (H->pending_next - 1) & 15;
    if (H->pending_hits[pi].used == 1) {
        H->pending_hits[pi].part = call->args[1];
        H->pending_hits[pi].damage = call->args[2];
        H->pending_hits[pi].kind = call->args[3];
    }
    H->dmg_part = call->args[1];
    H->dmg_damage = call->args[2];
    H->dmg_kind = call->args[3];
}

static void run_original_terminal(Cpu *c, uint32_t addr, RmCall *call) {
    H->originals_total++;
    if (fnhook_get(addr)) {
        c->pc = fnhook_get(addr);
        rt_dispatch(c);
    } else {
        fnhook_call_original(c, addr);
    }
    call->result = c->r[0];
    call->track[8].writer = NULL;  // the original is not a mod writer: AFTER handlers conflict only with each other
    call->track[8].reader = NULL;
    call->track[8].value = call->result;
    call->terminal_done = 1;
}

static void invoke_around(RmCall *call, int idx);

static void run_terminal(RmCall *call) {
    Cpu *c = call->cpu;
    RmCall *saved_call = t_lua_call;
    RmMod *saved_mod = call->cur_mod;
    int saved_phase = call->cur_phase;
    t_lua_call = NULL;
    call->cur_mod = NULL;
    call->cur_phase = 0;
    for (int i = 0; i < 4; i++) c->r[i] = call->args[i];
    hit_sync_pending_args(call);
    RmHook *rep = call->replace;
    if (rep && rep->active && !mod_skip(rep->mod)) {
        call->replace_run = 1;
        if (rep->is_wasm) {
            RmMod *pm = call->cur_mod;
            int pp = call->cur_phase;
            call->cur_mod = rep->mod;
            call->cur_phase = RM_HOOK_REPLACE;
            t_lua_call = NULL;
            char err[300] = "";
            int rc = rm_wasm_call_hook(rep->mod, rep->wfn, call->id, call->point_id, err, sizeof err);
            call->cur_mod = pm;
            call->cur_phase = pp;
            if (rc != 0) {
                rep->mod->error_count++;
                H->last_error[0] = 0;
                snprintf(H->last_error, sizeof H->last_error, "[rm:%s] wasm REPLACE error at %s: %.220s", rep->mod->id, hook_name(call->addr), err);
                LOG("[rm] %s\n", H->last_error);
                if (rep->mod->error_count >= RM_ERROR_LIMIT) rep->mod->hooks_disabled = 1;
                call->replace_run = 0;
                run_original_terminal(c, call->addr, call);
            } else {
                c->r[0] = call->result;
                call->terminal_done = 1;
            }
        } else if (rep->is_native) {
            RmMod *pm = call->cur_mod;
            int pp = call->cur_phase;
            call->cur_mod = rep->mod;
            call->cur_phase = RM_HOOK_REPLACE;
            t_lua_call = NULL;
            RmMod *prev_run = (RmMod *)g_native_running;
            g_native_running = rep->mod;
            ((RmHookFn)rep->nfn)((RmCallHandle *)call, (const RmHostApi *)rep->mod->native_api, rep->nuser);
            g_native_running = prev_run;
            call->cur_mod = pm;
            call->cur_phase = pp;
            c->r[0] = call->result;
            call->terminal_done = 1;
        } else {
            RmMod *pm = call->cur_mod;
            int pp = call->cur_phase;
            call->cur_mod = rep->mod;
            call->cur_phase = RM_HOOK_REPLACE;
            t_lua_call = call;
            char err[300] = "";
            int rc = rm_lua_call_hook(rep->mod, rep->fn_ref, call->id, call->point_id, err, sizeof err);
            t_lua_call = NULL;
            call->cur_mod = pm;
            call->cur_phase = pp;
            if (rc != 0) {
                rep->mod->error_count++;
                H->last_error[0] = 0;
                snprintf(H->last_error, sizeof H->last_error, "[rm:%s] REPLACE error at %s: %.240s", rep->mod->id,
                         hook_name(call->addr), err);
                LOG("[rm] %s\n", H->last_error);
                if (rep->mod->error_count >= RM_ERROR_LIMIT) rep->mod->hooks_disabled = 1;
                call->replace_run = 0;
                run_original_terminal(c, call->addr, call);
            } else {
                c->r[0] = call->result;
                call->terminal_done = 1;
            }
        }
    } else {
        run_original_terminal(c, call->addr, call);
    }
    t_lua_call = saved_call;
    call->cur_mod = saved_mod;
    call->cur_phase = saved_phase;
}

static int run_hook(RmCall *call, RmHook *hk, int phase) {
    RmMod *m = hk->mod;
    if (mod_skip(m) || !hk->active) return 0;
    RmCall *prev_lua = t_lua_call;
    RmMod *prev_mod = call->cur_mod;
    int prev_phase = call->cur_phase;
    call->cur_mod = m;
    call->cur_phase = phase;
    if (hk->is_native) {
        H->hook_calls_total++;
        t_lua_call = NULL;  // native handlers use the call handle + cur_mod, not the Lua context
        RmMod *prev_run = (RmMod *)g_native_running;
        g_native_running = m;
        ((RmHookFn)hk->nfn)((RmCallHandle *)call, (const RmHostApi *)m->native_api, hk->nuser);
        g_native_running = prev_run;
        t_lua_call = prev_lua;
        call->cur_mod = prev_mod;
        call->cur_phase = prev_phase;
        return 0;
    }
    if (hk->is_wasm) {
        H->hook_calls_total++;
        t_lua_call = NULL;
        char err[300] = "";
        int rc = rm_wasm_call_hook(m, hk->wfn, call->id, call->point_id, err, sizeof err);
        t_lua_call = prev_lua;
        call->cur_mod = prev_mod;
        call->cur_phase = prev_phase;
        if (rc != 0) {
            m->error_count++;
            H->last_error[0] = 0;
            snprintf(H->last_error, sizeof H->last_error, "[rm:%s] wasm hook error at %s phase %d: %.220s", m->id, hook_name(call->addr), phase, err);
            LOG("[rm] %s\n", H->last_error);
            if (m->error_count >= RM_ERROR_LIMIT && !m->hooks_disabled) {
                m->hooks_disabled = 1;
                LOG("[rm] disabled hooks/events for %s after %d errors\n", m->id, m->error_count);
            }
            return -1;
        }
        return 0;
    }
    t_lua_call = call;
    H->hook_calls_total++;
    char err[300] = "";
    int rc = rm_lua_call_hook(m, hk->fn_ref, call->id, call->point_id, err, sizeof err);
    t_lua_call = prev_lua;
    call->cur_mod = prev_mod;
    call->cur_phase = prev_phase;
    if (rc != 0) {
        m->error_count++;
        H->last_error[0] = 0;
        snprintf(H->last_error, sizeof H->last_error, "[rm:%s] hook error at %s phase %d: %.240s", m->id,
                 hook_name(call->addr), phase, err);
        LOG("[rm] %s\n", H->last_error);
        if (m->error_count >= RM_ERROR_LIMIT && !m->hooks_disabled) {
            m->hooks_disabled = 1;
            LOG("[rm] disabled hooks/events for %s after %d errors\n", m->id, m->error_count);
        }
        return -1;
    }
    return 0;
}

static void invoke_around(RmCall *call, int idx) {
    if (idx >= call->naround) {
        run_terminal(call);
        return;
    }
    RmHook *hk = call->around[idx];
    if (!hk || !hk->active || mod_skip(hk->mod)) {
        invoke_around(call, idx + 1);
        return;
    }
    if (call->nframes >= RM_MAX_AROUND) {
        set_error("around nesting too deep");
        run_terminal(call);
        return;
    }
    call->frames[call->nframes].idx = idx;
    call->frames[call->nframes].next_called = 0;
    call->frames[call->nframes].cached = 0;
    call->nframes++;
    int err = run_hook(call, hk, RM_HOOK_AROUND);
    int next_called = call->frames[call->nframes - 1].next_called;
    call->nframes--;
    if (err) {
        if (!next_called) invoke_around(call, idx + 1);
    } else if (!next_called && !call->terminal_done) {
        if (!call->short_recorded) {
            call->short_recorded = 1;
            call->short_by = hk->mod;
            // A permanent replacement can skip the original hundreds of times per
            // frame. Keep one persistent diagnostic per registration, not per call.
            if (!__atomic_exchange_n(&hk->reported_short, 1, __ATOMIC_RELAXED)) {
                char d[200];
                snprintf(d, sizeof d, "AROUND short-circuit at %s by %s: remaining handlers/original skipped", hook_name(call->addr), hk->mod->id);
                record_conflict(RM_CONFLICT_SHORT_CIRCUIT, d);
            }
        }
    }
    if (call->nframes > 0) call->frames[call->nframes - 1].cached = call->result;
}

static int call_next_impl(RmCall *c) {
    if (c->cur_phase != RM_HOOK_AROUND) { set_error("call_next is only valid in AROUND handlers"); return -1; }
    if (c->nframes <= 0) { set_error("no active around frame"); return -1; }
    int fi = c->nframes - 1;
    if (c->frames[fi].next_called) {
        c->result = c->frames[fi].cached;
        c->cpu->v.d[0] = c->frames[fi].cached_d0;
        return 0;
    }
    c->frames[fi].next_called = 1;
    RmCall *saved_lua = t_lua_call;
    RmMod *saved_mod = c->cur_mod;
    int saved_phase = c->cur_phase;
    t_lua_call = NULL;
    c->cur_mod = NULL;
    c->cur_phase = 0;
    for (int i = 0; i < 4; i++) c->cpu->r[i] = c->args[i];
    t_next_depth++;
    invoke_around(c, c->frames[fi].idx + 1);
    t_next_depth--;
    c->frames[fi].cached = c->result;
    c->frames[fi].cached_d0 = c->cpu->v.d[0];
    t_lua_call = saved_lua;
    c->cur_mod = saved_mod;
    c->cur_phase = saved_phase;
    return 0;
}

static int call_skip_impl(RmCall *c, uint32_t value) {
    if (c->cur_phase != RM_HOOK_AROUND) { set_error("call_skip is only valid in AROUND handlers"); return -1; }
    c->result = value;
    return 0;
}

int rm_host_call_next(RmMod *mod, long long call_id) {
    RmCall *c = lua_ctx_call(mod, call_id);
    if (!c) { set_error("invalid or inactive call handle"); return -1; }
    return call_next_impl(c);
}

int rm_host_call_skip(RmMod *mod, long long call_id, uint32_t value) {
    RmCall *c = lua_ctx_call(mod, call_id);
    if (!c) { set_error("invalid or inactive call handle"); return -1; }
    return call_skip_impl(c, value);
}

static int point_has_event(const char *name) {
    for (int i = 0; i < H->nevents; i++) {
        RmEvent *ev = H->events[i];
        if (ev->active && ev->mod->active && !mod_skip(ev->mod) && !strcmp(ev->name, name)) return 1;
    }
    return 0;
}

static int hook_eligible(RmHook *hk, uint32_t addr, int is_apply, int apply_pending) {
    if (!hk->active || hk->addr != addr || mod_skip(hk->mod)) return 0;
    // game.hit.settle hooks (alias of game.monster.apply) only run when pending hits exist for this apply
    if (is_apply && hk->point_id == H->hit_settle_point_id && !apply_pending) return 0;
    return 1;
}

static void hit_player_match(uint32_t owner, int *slot, int *is_local) {
    *slot = -1; *is_local = 0;
    uint32_t sp = kernel_mapped(0x1a85b58u, 4) ? LD32(0x1a85b58u) : 0;
    uint32_t gc = kernel_mapped(0x1a8ca48u, 4) ? LD32(0x1a8ca48u) : 0;
    uint32_t myslot = gc && kernel_mapped(gc + 0x30u, 4) ? LD32(gc + 0x30u) : 0xffffffffu;
    if (sp && kernel_mapped(sp + 0x1c, 16))
        for (int s = 0; s < 4; s++)
            if (owner && owner == LD32(sp + 0x1c + 4u * (uint32_t)s)) {
                *slot = s;
                if (myslot < 4 && (uint32_t)s == myslot) *is_local = 1;
            }
}

// P5: structured hit context for the current call:
//  - game.hit.damage (0x29d6f8): per-hit pending context (hp_known/hp_confirmed=false, hp_* nil, pending=true)
//  - game.hit.settle / game.monster.apply (0x297ddc): confirmed apply context (HP before/after/loss, positive,
//    settled, aggregate/pending_count; attribution matched/ambiguous/unknown)
int rm_host_hit_context(RmMod *mod, long long call_id, RmHitInfo *out) {
    (void)mod;
    RmCall *c = NULL;
    for (int i = t_call_depth - 1; i >= 0; i--)
        if (t_call_stack[i] && t_call_stack[i]->active && t_call_stack[i]->id == (uint64_t)call_id) { c = t_call_stack[i]; break; }
    if (!c || !out) { set_error("hit_context: invalid call handle"); return -1; }
    memset(out, 0, sizeof *out);
    int after = c->cur_phase == RM_HOOK_AFTER;
    if (H->track_damage_addr && c->addr == H->track_damage_addr) {
        // pending per-hit context (damage accumulated; HP not applied yet)
        uint32_t en = c->args[0], part = c->args[1], dmg = c->args[2], kind = c->args[3];
        uint32_t st = kernel_mapped(en + 0x1428u, 4) ? LD32(en + 0x1428u) : 0;
        out->target = en;
        out->target_id = st && kernel_mapped(st + 0x1b6u, 2) ? LD16(st + 0x1b6u) : 0;
        out->part = part; out->damage = dmg; out->kind = kind;
        out->attacker = H->dmg_owner;
        out->attacker_is_player = H->dmg_attacker_slot >= 0 ? 1 : 0;
        out->is_local = (uint32_t)H->dmg_is_local;
        out->attacker_slot = H->dmg_attacker_slot;
        out->attack = H->dmg_attack;
        out->attack_number = H->dmg_num;
        out->motion_value = (int32_t)H->dmg_motion;
        out->attack_kind = H->dmg_ackind;
        out->attack_type = H->dmg_atype;
        out->attack_shooter = H->dmg_shooter;
        out->attack_instance_id = H->dmg_instance;
        out->contact_tick = H->dmg_contact_tick;
        out->settle_id = 0; out->settle_tick = 0; out->hit_index = 0;
        out->attribution = (int)H->dmg_attr;
        out->pending = 1; out->pending_count = 1;
        return 0;
    }
    // apply stage (game.monster.apply / game.hit.settle)
    uint32_t en = H->apply_enemy;
    uint32_t st = kernel_mapped(en + 0x1428u, 4) ? LD32(en + 0x1428u) : 0;
    int hp_ok = st && kernel_mapped(st + 0x370u, 4);
    uint32_t hp = hp_ok ? LD32(st + 0x370u) : 0;
    int before_ok = H->apply_hp_valid && H->apply_enemy == en;
    out->target = en;
    out->target_id = st && kernel_mapped(st + 0x1b6u, 2) ? LD16(st + 0x1b6u) : 0;
    out->part = H->apply_part; out->damage = H->apply_damage; out->kind = H->apply_kind;
    out->attack = H->apply_attack; out->attacker = H->apply_owner;
    out->attack_number = H->apply_num; out->motion_value = (int32_t)H->apply_motion;
    out->attack_kind = H->apply_ackind; out->attack_type = H->apply_atype; out->attack_shooter = H->apply_shooter;
    out->attack_instance_id = H->apply_instance; out->hit_index = H->apply_hit_index;
    out->contact_tick = H->apply_contact_tick; out->settle_tick = H->apply_now_tick; out->settle_id = H->apply_now_id;
    out->attacker_slot = H->apply_attacker_slot;
    out->attacker_is_player = H->apply_attacker_slot >= 0 ? 1 : 0;
    out->is_local = (uint32_t)H->apply_is_local;
    out->attribution = (int)H->apply_attr;
    out->aggregate = H->apply_aggregate; out->pending_count = H->apply_pending_count; out->pending = 0;
    out->hp_known = (uint32_t)(before_ok && hp_ok);
    out->hp_confirmed = (uint32_t)(after && before_ok && hp_ok);
    out->hp_before = before_ok ? H->apply_hp_before : 0;
    out->hp_after = after && hp_ok ? hp : (before_ok ? H->apply_hp_before : 0);
    out->hp_loss = (after && before_ok && hp_ok && H->apply_hp_before >= hp) ? H->apply_hp_before - hp : 0;
    out->positive = (out->hp_confirmed && out->hp_loss > 0) ? 1 : 0;
    out->settled = (out->hp_confirmed && H->apply_pending_count > 0) ? 1 : 0;
    return 0;
}

static int inst_cnt_find(RmHost *h, uint32_t inst) {
    for (int i = 0; i < 32; i++)
        if (h->inst_cnt_id[i] == inst) return i;
    return -1;
}

static int inst_cnt_has_pending(RmHost *h, uint32_t inst) {
    int n = h->npending < 16 ? h->npending : 16;
    for (int k = 0; k < n; k++) {
        int i = (h->pending_next - n + k) & 15;
        if (h->pending_hits[i].used == 1 && h->pending_hits[i].instance == inst) return 1;
    }
    // A tracked contact whose damage has not arrived yet (game.hit was seen, game.hit.damage not yet) still owns its
    // instance's counter: another attack contacting a target in between must not reset it (feedback #3).
    int tn = h->nhit_tracks < 8 ? h->nhit_tracks : 8;
    for (int k = 0; k < tn; k++) {
        int i = (h->hit_track_next - tn + k) & 7;
        if (h->hit_tracks[i].used == 1 && h->hit_tracks[i].instance == inst) return 1;
    }
    return 0;
}

static int inst_cnt_slot(RmHost *h, uint32_t inst, int create) {
    int i = inst_cnt_find(h, inst);
    if (i >= 0 || !create) return i;
    for (int s = 0; s < 32; s++)
        if (h->inst_cnt_id[s] == 0 || (h->inst_cnt_id[s] != h->attack_seq && !inst_cnt_has_pending(h, h->inst_cnt_id[s]))) {
            h->inst_cnt_id[s] = inst;
            h->inst_cnt_n[s] = 0;
            return s;
        }
    i = (int)(inst & 31u);
    h->inst_cnt_id[i] = inst;
    h->inst_cnt_n[i] = 0;
    return i;
}

static uint32_t inst_cnt_next(RmHost *h, uint32_t inst) {
    int i = inst_cnt_slot(h, inst, 1);
    return ++h->inst_cnt_n[i];
}

void runtime_mod_hook_enter(Cpu *c, uint32_t addr) {
    // P5: track context before any early return (works even when no mod hooks the point itself)
    if (H->active && addr) {
        if (addr == H->track_update_addr) {
            H->logic_tick++;
        } else if (addr == H->track_hit_addr) {
            uint32_t at = c->r[1], tgt = c->r[2];
            if (at && kernel_mapped(at, 0x78)) {
                int i = H->hit_track_next & 7;
                uint32_t num = LD16(at + 0x34);
                H->hit_tracks[i].used = 1;
                H->hit_tracks[i].attack = at;
                H->hit_tracks[i].owner = LD32(at + 0x0c);
                H->hit_tracks[i].target = tgt;
                H->hit_tracks[i].attack_number = num;
                H->hit_tracks[i].motion_value = (uint32_t)(int32_t)(int16_t)LD16(at + 0x38);
                H->hit_tracks[i].attack_kind = LD8(at + 0x6d);
                H->hit_tracks[i].attack_type = LD8(at + 0x3a);
                H->hit_tracks[i].shooter = LD32(at + 0x70);
                H->hit_tracks[i].seq = ++H->hit_track_seq;
                H->hit_tracks[i].contact_tick = H->logic_tick;
                // instance: new when the attack pointer or its number (+0x34, the per-swing attack number) changes
                if (!H->attack_seq || at != H->last_attack_ptr || num != H->last_attack_num) {
                    H->attack_seq++;
                    H->inst_hit_count = 0;
                    H->inst_hit_last = H->attack_seq;
                    H->last_attack_ptr = at;
                    H->last_attack_num = num;
                    int cs = inst_cnt_slot(H, H->attack_seq, 1);  // fresh counter for the new instance
                    if (cs >= 0) H->inst_cnt_n[cs] = 0;
                }
                H->hit_tracks[i].instance = H->attack_seq;
                H->hit_track_next++;
                if (H->nhit_tracks < 8) H->nhit_tracks++;
            }
        } else if (addr == H->track_damage_addr) {
            // 0x29d6f8: per-hit accumulation (part/status); match the oldest pending attack track for this target
            uint32_t en = c->r[0], part = c->r[1], dmg = c->r[2], kind = c->r[3];
            int n = H->nhit_tracks < 8 ? H->nhit_tracks : 8, match = -1, extra = 0;
            for (int k = 0; k < n; k++) {
                int i = (H->hit_track_next - n + k) & 7;
                if (!H->hit_tracks[i].used || H->hit_tracks[i].used == 2 || H->hit_tracks[i].target != en) continue;
                if (match < 0) match = i; else extra = 1;
            }
            H->dmg_enemy = en; H->dmg_part = part; H->dmg_damage = dmg; H->dmg_kind = kind;
            H->dmg_contact_tick = H->dmg_attack = H->dmg_owner = H->dmg_num = H->dmg_motion = 0;
            H->dmg_ackind = H->dmg_atype = H->dmg_shooter = H->dmg_instance = H->dmg_attr = 0;
            H->dmg_attacker_slot = -1; H->dmg_is_local = 0;
            if (match >= 0) {
                H->hit_tracks[match].used = 2;
                H->dmg_attr = extra ? 2 : 1;
                H->dmg_contact_tick = H->hit_tracks[match].contact_tick;
                H->dmg_attack = H->hit_tracks[match].attack;
                H->dmg_owner = H->hit_tracks[match].owner;
                H->dmg_num = H->hit_tracks[match].attack_number;
                H->dmg_motion = H->hit_tracks[match].motion_value;
                H->dmg_ackind = H->hit_tracks[match].attack_kind;
                H->dmg_atype = H->hit_tracks[match].attack_type;
                H->dmg_shooter = H->hit_tracks[match].shooter;
                H->dmg_instance = H->hit_tracks[match].instance;
                hit_player_match(H->dmg_owner, &H->dmg_attacker_slot, &H->dmg_is_local);
            }
            int pi = H->pending_next & 15;
            memset(&H->pending_hits[pi], 0, sizeof H->pending_hits[pi]);
            H->pending_hits[pi].used = 1;
            H->pending_hits[pi].enemy = en; H->pending_hits[pi].part = part;
            H->pending_hits[pi].damage = dmg; H->pending_hits[pi].kind = kind;
            H->pending_hits[pi].attack = H->dmg_attack; H->pending_hits[pi].owner = H->dmg_owner;
            H->pending_hits[pi].attack_number = H->dmg_num; H->pending_hits[pi].motion_value = H->dmg_motion;
            H->pending_hits[pi].attack_kind = H->dmg_ackind; H->pending_hits[pi].attack_type = H->dmg_atype;
            H->pending_hits[pi].shooter = H->dmg_shooter; H->pending_hits[pi].instance = H->dmg_instance;
            H->pending_hits[pi].contact_tick = H->dmg_contact_tick; H->pending_hits[pi].pending_id = ++H->pending_seq;
            H->pending_hits[pi].attr = (int)H->dmg_attr;
            H->pending_next++;
            if (H->npending < 16) H->npending++;
        } else if (addr == H->track_apply_addr) {
            // 0x297ddc: actual HP/part/KO application; consume pending hits for this enemy, snapshot HP before
            uint32_t en = c->r[0];
            uint32_t st = kernel_mapped(en + 0x1428u, 4) ? LD32(en + 0x1428u) : 0;
            H->apply_enemy = en;
            H->apply_hp_valid = (st && kernel_mapped(st + 0x370u, 4)) ? 1 : 0;
            H->apply_hp_before = H->apply_hp_valid ? LD32(st + 0x370u) : 0;
            H->apply_now_tick = H->logic_tick;
            H->apply_now_id = 0; H->apply_pending_count = 0; H->apply_aggregate = 0; H->apply_hit_index = 0;
            H->apply_contact_tick = 0; H->apply_part = 0; H->apply_damage = 0; H->apply_kind = 0; H->apply_attr = 0;
            H->apply_attack = H->apply_owner = H->apply_num = H->apply_motion = 0;
            H->apply_ackind = H->apply_atype = H->apply_shooter = H->apply_instance = 0;
            H->apply_attacker_slot = -1; H->apply_is_local = 0;
            int n = H->npending < 16 ? H->npending : 16;
            int cnt = 0, first = -1, anymatched = 0;
            uint32_t sumdmg = 0, earliest = 0xffffffffu;
            for (int k = 0; k < n; k++) {
                int i = (H->pending_next - n + k) & 15;
                if (!H->pending_hits[i].used || H->pending_hits[i].used != 1 || H->pending_hits[i].enemy != en) continue;
                if (first < 0) first = i;
                cnt++;
                sumdmg += H->pending_hits[i].damage;
                if (H->pending_hits[i].contact_tick < earliest) earliest = H->pending_hits[i].contact_tick;
                if (H->pending_hits[i].attr >= 1) anymatched = 1;
            }
            for (int k = 0; k < n; k++) {
                int i = (H->pending_next - n + k) & 15;
                if (H->pending_hits[i].used == 1 && H->pending_hits[i].enemy == en) H->pending_hits[i].used = 2;
            }
            if (cnt > 0) {
                H->apply_pending_count = (uint32_t)cnt;
                H->apply_now_id = ++H->settle_seq;
                H->apply_contact_tick = earliest == 0xffffffffu ? 0 : earliest;
                if (cnt == 1) {
                    typeof(H->pending_hits[0]) *ph = &H->pending_hits[first];
                    H->apply_attr = (uint32_t)ph->attr;
                    H->apply_part = ph->part; H->apply_damage = ph->damage; H->apply_kind = ph->kind;
                    H->apply_attack = ph->attack; H->apply_owner = ph->owner; H->apply_num = ph->attack_number;
                    H->apply_motion = ph->motion_value; H->apply_ackind = ph->attack_kind; H->apply_atype = ph->attack_type;
                    H->apply_shooter = ph->shooter; H->apply_instance = ph->instance;
                    if (ph->instance) {
                        // Count per instance, not "last instance": an interleaved attack B settling first must not
                        // reset A's count while A still has pending hits (feedback #3).
                        H->apply_hit_index = inst_cnt_next(H, ph->instance);
                        H->inst_hit_last = ph->instance;
                        H->inst_hit_count = H->apply_hit_index;
                    }
                    hit_player_match(H->apply_owner, &H->apply_attacker_slot, &H->apply_is_local);
                } else {
                    H->apply_aggregate = 1;
                    H->apply_attr = anymatched ? 2 : 0;
                    H->apply_damage = sumdmg;
                }
            }
        }
    }
    int is_apply = addr && addr == H->track_apply_addr;
    int apply_pending = is_apply && H->apply_pending_count > 0;
    int any = 0;
    for (int i = 0; i < H->nhooks; i++)
        if (hook_eligible(H->hooks[i], addr, is_apply, apply_pending)) { any = 1; break; }
    RmPoint *p = point_by_addr(addr);
    int ev_apply = 0, ev_settle = 0, ev_any = 0;
    if (is_apply) {
        ev_apply = point_has_event("game.monster.apply");
        ev_settle = apply_pending && point_has_event("game.hit.settle");
        ev_any = ev_apply || ev_settle;
    } else if (p) {
        ev_any = point_has_event(p->name);
    }
    if (!any && !ev_any) {
        // Tracking-only interception (no RM hook/event here): continue the chain exactly as if RM were not here
        // (Forge/port detour or the original function). Without this, enabling tracking would swallow the call.
        if (H->active && addr && (addr == H->track_update_addr || addr == H->track_hit_addr || addr == H->track_damage_addr || addr == H->track_apply_addr)) {
            H->originals_total++;
            uint32_t detour = fnhook_get(addr);
            if (detour) { c->pc = detour; rt_dispatch(c); }
            else fnhook_call_original(c, addr);
        }
        return;
    }
    RmCall call;
    memset(&call, 0, sizeof call);
    call.active = 1;
    call.id = __atomic_add_fetch(&H->next_call_id, 1, __ATOMIC_RELAXED);
    call.point_id = p ? p->id : 0;
    call.addr = addr;
    call.cpu = c;
    call.entry_sp = c->r[13];
    call.entry_lr = c->r[14];
    call.origin_flags = t_next_depth ? RM_ORIGIN_IN_CALL_NEXT : 0;
    for (int i = 0; i < 4; i++) call.args[i] = c->r[i];
    call.result = c->r[0];
    int counts[3] = {0, 0, 0};
    for (int i = 0; i < H->nhooks; i++) {
        RmHook *hk = H->hooks[i];
        if (!hook_eligible(hk, addr, is_apply, apply_pending)) continue;
        if (hk->phase == RM_HOOK_BEFORE) counts[0]++;
        else if (hk->phase == RM_HOOK_AROUND) counts[1]++;
        else if (hk->phase == RM_HOOK_AFTER) counts[2]++;
    }
    size_t total = (size_t)(counts[0] + counts[1] + counts[2]);
    RmHook **all = __builtin_alloca((total ? total : 1) * sizeof *all);
    RmHook **lists[3] = {all, all + counts[0], all + counts[0] + counts[1]};
    int fill[3] = {0, 0, 0};
    for (int i = 0; i < H->nhooks; i++) {
        RmHook *hk = H->hooks[i];
        if (!hook_eligible(hk, addr, is_apply, apply_pending)) continue;
        if (hk->phase == RM_HOOK_BEFORE) lists[0][fill[0]++] = hk;
        else if (hk->phase == RM_HOOK_AROUND) lists[1][fill[1]++] = hk;
        else if (hk->phase == RM_HOOK_AFTER) lists[2][fill[2]++] = hk;
        else if (hk->phase == RM_HOOK_REPLACE && !call.replace) call.replace = hk;
    }
    if (counts[0] > 1) qsort(lists[0], counts[0], sizeof(RmHook *), cmp_before);
    if (counts[1] > 1) qsort(lists[1], counts[1], sizeof(RmHook *), cmp_before);
    if (counts[2] > 1) qsort(lists[2], counts[2], sizeof(RmHook *), cmp_after);
    call.naround = counts[1];
    call.around = lists[1];
    int pushed = t_call_depth < RM_MAX_CALL_DEPTH;
    if (pushed) t_call_stack[t_call_depth++] = &call;
    RmCall *saved_lua = t_lua_call;
    t_lua_call = NULL;
    for (int i = 0; i < counts[0]; i++) run_hook(&call, lists[0][i], RM_HOOK_BEFORE);
    if (counts[1] > 0) invoke_around(&call, 0);
    else run_terminal(&call);
    for (int i = 0; i < counts[2]; i++) run_hook(&call, lists[2][i], RM_HOOK_AFTER);
    t_lua_call = saved_lua;
    c->r[0] = call.result;
    if (pushed) t_call_depth--;
    call.active = 0;
    if (is_apply) {
        if (ev_apply) runtime_mods_events_emit("game.monster.apply", 0);
        if (ev_settle) runtime_mods_events_emit("game.hit.settle", 0);
        if (ev_apply || ev_settle) runtime_mods_events_drain();
    } else if (ev_any && p) {
        runtime_mods_events_emit(p->name, 0);
        runtime_mods_events_drain();
    }
}

// ----------------------------------------------------------------------------- guest memory access

int rm_host_guest_read32(RmMod *mod, uint32_t addr, uint32_t *out) {
    if (!kernel_mapped(addr, 4)) { set_error("guest address %08x is not mapped", addr); return -1; }
    *out = LD32(addr);
    return 0;
}

int rm_host_guest_write32(RmMod *mod, uint32_t addr, uint32_t value) {
    if (!kernel_mapped(addr, 4)) { set_error("guest address %08x is not mapped", addr); return -1; }
    ST32(addr, value);
    return 0;
}

int rm_host_guest_read_bytes(RmMod *mod, uint32_t addr, void *out, int len) {
    (void)mod;
    if (len <= 0 || len > 4096) { set_error("guest_read_bytes: length must be 1..4096"); return -1; }
    if (!kernel_mapped(addr, (uint32_t)len)) { set_error("guest address %08x..%08x is not mapped", addr, addr + (uint32_t)len); return -1; }
    memcpy(out, G2H(addr), (size_t)len);
    return 0;
}

int rm_host_guest_write_bytes(RmMod *mod, uint32_t addr, const void *data, int len) {
    (void)mod;
    if (len <= 0 || len > 4096) { set_error("guest_write_bytes: length must be 1..4096"); return -1; }
    if (!kernel_mapped(addr, (uint32_t)len)) { set_error("guest address %08x..%08x is not mapped", addr, addr + (uint32_t)len); return -1; }
    memcpy(G2H(addr), data, (size_t)len);
    return 0;
}

uint32_t rm_host_point_addr(const char *name) {
    RmPoint *p = point_by_name(name);
    return p ? p->addr : 0;
}

// P4: up to 8 arguments (r0-r3 + stack words at [sp], AAPCS); the caller stack is moved down 32KiB when mapped so
// the callee gets a clean frame. Shared by guest_call/guest_exec.
static int guest_prepare_call(Cpu *cur, Cpu *tmp, const uint32_t *args, int nargs) {
    if (nargs < 0) nargs = 0;
    if (nargs > 8) { set_error("guest_call/guest_exec: at most 8 arguments (r0-r3 + 4 stack words)"); return -1; }
    for (int i = 0; i < 8; i++) tmp->r[i] = i < nargs ? args[i] : 0;
    uint32_t sp = cur->r[13];
    if (sp > 0x8000u && kernel_mapped(sp - 0x8000u, 0x8000u)) sp -= 0x8000u;
    sp &= ~15u;
    if (nargs > 4) {
        if (!kernel_mapped(sp, 16)) { set_error("guest_call/guest_exec: stack is not mapped for arguments 4..7"); return -1; }
        for (int i = 4; i < nargs; i++) ST32(sp + 4u * (uint32_t)(i - 4), args[i]);
    }
    tmp->r[13] = sp;
    tmp->r[14] = 0;
    return 0;
}

int rm_host_guest_call(RmMod *mod, uint32_t addr, const uint32_t *args, int nargs, uint32_t *out) {
    (void)mod;
    if (addr >= HLE_BASE || !dispatch_lookup(addr)) { set_error("guest_call: %08x is not a recompiled function entry", addr); return -1; }
    Cpu *cur = guest_current();
    if (!cur) { set_error("guest_call: only callable from a hook/event on the game thread"); return -1; }
    Cpu tmp = *cur;
    if (guest_prepare_call(cur, &tmp, args, nargs) != 0) return -1;
    tmp.pc = addr;
    guest_run(&tmp, 0);
    if (out) *out = tmp.r[0];
    return 0;
}

// P5: hard-float guest calls (AAPCS VFP): integer args r0-r3 (+stack, same as guest_call), then float args in
// s0-s15 (floats array) OR double args in d0-d7 (doubles array); returns (r0, s0/f0, d0). Mixed float+double args in
// one call are rejected (s/d share the register bank; separate calls or a typed wrapper would be needed).
int rm_host_guest_call_fp(RmMod *mod, uint32_t addr, const uint32_t *ints, int nints,
                          const float *floats, int nfloats, const double *doubles, int ndoubles,
                          uint32_t *out_r0, float *out_f0, double *out_d0) {
    (void)mod;
    if (addr >= HLE_BASE || !dispatch_lookup(addr)) { set_error("guest_call_fp: %08x is not a recompiled function entry", addr); return -1; }
    if (nfloats < 0 || nfloats > 16 || ndoubles < 0 || ndoubles > 8) { set_error("guest_call_fp: up to 16 floats (s0-s15) or 8 doubles (d0-d7)"); return -1; }
    if (nfloats > 0 && ndoubles > 0) { set_error("guest_call_fp: use floats or doubles, not both (s/d share the bank)"); return -1; }
    Cpu *cur = guest_current();
    if (!cur) { set_error("guest_call_fp: only callable from a hook/event on the game thread"); return -1; }
    Cpu tmp = *cur;
    if (guest_prepare_call(cur, &tmp, ints, nints) != 0) return -1;
    for (int i = 0; i < nfloats; i++) tmp.v.f[i] = floats[i];
    for (int i = 0; i < ndoubles; i++) tmp.v.df[i] = doubles[i];
    tmp.pc = addr;
    guest_run(&tmp, 0);
    if (out_r0) *out_r0 = tmp.r[0];
    if (out_f0) *out_f0 = tmp.v.f[0];
    if (out_d0) *out_d0 = tmp.v.df[0];
    return 0;
}

// ---- P4 guest arena: guest_alloc/free (reuse inside the 64MiB HLE heap; freed blocks are reused, never returned to the bump allocator) ----
static pthread_mutex_t g_guest_arena_lock = PTHREAD_MUTEX_INITIALIZER;
static RmGuestBlock *guest_block_at(uint32_t addr) {
    for (int i = 0; i < H->nguest_blocks; i++)
        if (H->guest_blocks[i].used && addr >= H->guest_blocks[i].addr && addr + 4 <= H->guest_blocks[i].addr + H->guest_blocks[i].size)
            return &H->guest_blocks[i];
    return NULL;
}
uint32_t rm_host_guest_alloc(RmMod *mod, uint32_t size) {
    (void)mod;
    if (!size || size > 16u * 1024u * 1024u) { set_error("guest_alloc: size must be 1..16MiB"); return 0; }
    uint32_t need = (size + 63u) & ~63u;
    if (need < 64) need = 64;
    pthread_mutex_lock(&g_guest_arena_lock);
    for (int i = 0; i < H->nguest_blocks; i++) {
        RmGuestBlock *b = &H->guest_blocks[i];
        if (b->used || b->size < need) continue;
        uint32_t a = b->addr;
        if (b->size >= need + 64) {
            RmGuestBlock *nb = vec_grow_contig((void **)&H->guest_blocks, &H->nguest_blocks, &H->cap_guest_blocks, sizeof *nb);
            if (nb) {
                nb->addr = a + need;
                nb->size = b->size - need;
                nb->used = 0;
                H->nguest_blocks++;
                H->guest_blocks[i].size = need;
            }
        }
        H->guest_blocks[i].used = 1;
        memset(G2H(a), 0, need);
        pthread_mutex_unlock(&g_guest_arena_lock);
        return a;
    }
    uint32_t a = hle_try_alloc(need);
    if (!a) { pthread_mutex_unlock(&g_guest_arena_lock); set_error("guest_alloc: guest heap exhausted (64MiB HLE heap shared; freed blocks are reused)"); return 0; }
    RmGuestBlock *b = vec_grow_contig((void **)&H->guest_blocks, &H->nguest_blocks, &H->cap_guest_blocks, sizeof *b);
    if (!b) { pthread_mutex_unlock(&g_guest_arena_lock); set_error("guest_alloc: out of memory"); return 0; }
    b->addr = a; b->size = need; b->used = 1;
    H->nguest_blocks++;
    memset(G2H(a), 0, need);
    pthread_mutex_unlock(&g_guest_arena_lock);
    return a;
}
int rm_host_guest_free(RmMod *mod, uint32_t addr) {
    (void)mod;
    if (!addr) { set_error("guest_free: null address"); return -1; }
    pthread_mutex_lock(&g_guest_arena_lock);
    for (int i = 0; i < H->nguest_blocks; i++) {
        RmGuestBlock *b = &H->guest_blocks[i];
        if (!b->used || b->addr != addr) continue;
        b->used = 0;
        for (int changed = 1; changed; ) {
            changed = 0;
            for (int j = 0; j < H->nguest_blocks; j++) {
                RmGuestBlock *o = &H->guest_blocks[j];
                if (o == b || o->used || !o->size) continue;
                if (b->addr + b->size == o->addr) { b->size += o->size; o->size = 0; changed = 1; }
                else if (o->addr + o->size == b->addr) { b->addr = o->addr; b->size += o->size; o->size = 0; changed = 1; }
            }
        }
        pthread_mutex_unlock(&g_guest_arena_lock);
        return 0;
    }
    pthread_mutex_unlock(&g_guest_arena_lock);
    set_error("guest_free: %08x is not a live guest_alloc block", addr);
    return -1;
}

// ---- content ID claims (P1 registry): cross-mod numeric ID allocation / collision checks --------------------------
// Kinds and ranges: weapon_piece 0x100..0xffff (0..255 are GU native rows), icon_slot 128..255 (private 64x64 TEX
// slots in the spirit of super-wzk register_icon), style_id 10..65535 (native style engine reserved), model_id
// 0..65535. IDs are process-global until the owning mod unloads; the same ID cannot be claimed twice, even by the
// same mod. Lua: rm.content_claim(kind, id) / rm.content_alloc(kind, first, last).
static int content_kind(const char *kind, uint32_t *lo, uint32_t *hi) {
    if (!kind) return 0;
    if (!strcmp(kind, "weapon_piece") || !strcmp(kind, "weapon")) { *lo = 0x100; *hi = 0xffff; return 1; }
    if (!strcmp(kind, "icon_slot") || !strcmp(kind, "icon")) { *lo = 128; *hi = 255; return 2; }
    if (!strcmp(kind, "style_id") || !strcmp(kind, "style")) { *lo = 10; *hi = 65535; return 3; }
    if (!strcmp(kind, "model_id") || !strcmp(kind, "model")) { *lo = 0; *hi = 65535; return 4; }
    // P2.3 content catalog IDs: separate namespaces per content class, custom range 0x100..0xffff (0..255 native).
    if (!strcmp(kind, "item") || !strcmp(kind, "item_id")) { *lo = 0x100; *hi = 0xffff; return 5; }
    if (!strcmp(kind, "equipment") || !strcmp(kind, "equip_id")) { *lo = 0x100; *hi = 0xffff; return 6; }
    if (!strcmp(kind, "trait") || !strcmp(kind, "effect") || !strcmp(kind, "trait_id")) { *lo = 0x100; *hi = 0xffff; return 7; }
    if (!strcmp(kind, "monster") || !strcmp(kind, "monster_id")) { *lo = 0x100; *hi = 0xffff; return 8; }
    if (!strcmp(kind, "quest") || !strcmp(kind, "quest_id")) { *lo = 0x100; *hi = 0xffff; return 9; }
    if (!strcmp(kind, "map") || !strcmp(kind, "map_id")) { *lo = 0x100; *hi = 0xffff; return 10; }
    if (!strcmp(kind, "recipe") || !strcmp(kind, "recipe_id")) { *lo = 0x100; *hi = 0xffff; return 11; }
    return 0;
}
static int content_claim_used(uint8_t k, uint16_t id, RmMod **owner) {
    for (int i = 0; i < H->nclaims; i++)
        if (H->claims[i].kind == k && H->claims[i].id == id) { if (owner) *owner = H->claims[i].owner; return 1; }
    return 0;
}
static int content_claim_add(RmMod *mod, uint8_t k, uint16_t id) {
    if (H->nclaims == H->cap_claims) {
        int nc = H->cap_claims ? H->cap_claims * 2 : 16;
        RmClaim *p = realloc(H->claims, (size_t)nc * sizeof *p);
        if (!p) { set_error("content id: out of memory"); return -1; }
        H->claims = p; H->cap_claims = nc;
    }
    H->claims[H->nclaims++] = (RmClaim){ mod, k, id, NULL };
    return 0;
}
static RmClaim *content_claim_find(uint8_t k, uint16_t id);
int rm_host_content_claim_auto(RmMod *mod, const char *kind, uint32_t *out) {
    uint32_t lo = 0, hi = 0;
    int k = content_kind(kind, &lo, &hi);
    if (!mod || !k || !out) { set_error("content_claim: invalid args"); return -1; }
    for (uint32_t id = lo; id <= hi; id++) {
        if (content_claim_find((uint8_t)k, (uint16_t)id)) continue;
        if (rm_host_content_claim(mod, kind, id) == 1) { *out = id; return 0; }
        return -1;
    }
    set_error("content_claim: no free id for %s", kind);
    return -1;
}

// P2 global content metadata: each claimed ID may carry a JSON descriptor (owned by the claiming mod, freed on release).
// Set by mhgu.weapon for weapon_piece (id/name/kind/base_id/level/icon_slot/...) so other mods / native registries /
// trade/UI modules can enumerate and resolve cross-mod content without sharing Lua states.
static RmClaim *content_claim_find(uint8_t k, uint16_t id) {
    for (int i = 0; i < H->nclaims; i++)
        if (H->claims[i].kind == k && H->claims[i].id == id) return &H->claims[i];
    return NULL;
}
int rm_host_content_meta_set(RmMod *mod, const char *kind, uint32_t id, const char *json) {
    uint32_t lo = 0, hi = 0;
    int k = content_kind(kind, &lo, &hi);
    if (!mod || !k || !json) { set_error("content_meta: invalid args"); return -1; }
    RmClaim *c = content_claim_find((uint8_t)k, (uint16_t)id);
    if (!c || c->owner != mod) { set_error("content_meta: %s 0x%x is not claimed by this mod", kind, id); return -1; }
    char *copy = strdup(json);
    if (!copy) { set_error("content_meta: out of memory"); return -1; }
    free(c->json);
    c->json = copy;
    return 0;
}
const char *rm_host_content_meta_get(const char *kind, uint32_t id, const char **owner) {
    uint32_t lo = 0, hi = 0;
    int k = content_kind(kind, &lo, &hi);
    if (!k) { set_error("content_meta: unknown kind '%s'", kind ? kind : "?"); return NULL; }
    RmClaim *c = content_claim_find((uint8_t)k, (uint16_t)id);
    if (!c || !c->json) return NULL;
    if (owner) *owner = c->owner ? c->owner->id : "?";
    return c->json;
}
int rm_host_content_meta_count(const char *kind) {
    uint32_t lo = 0, hi = 0;
    int k = content_kind(kind, &lo, &hi);
    if (!k) return 0;
    int n = 0;
    for (int i = 0; i < H->nclaims; i++) if (H->claims[i].kind == k && H->claims[i].json) n++;
    return n;
}
int rm_host_content_meta_at(const char *kind, int index, uint32_t *id, const char **owner, const char **json) {
    uint32_t lo = 0, hi = 0;
    int k = content_kind(kind, &lo, &hi);
    if (!k || index < 0) return 0;
    int n = 0;
    for (int i = 0; i < H->nclaims; i++) {
        RmClaim *c = &H->claims[i];
        if (c->kind != k || !c->json) continue;
        if (n++ != index) continue;
        if (id) *id = c->id;
        if (owner) *owner = c->owner ? c->owner->id : "?";
        if (json) *json = c->json;
        return 1;
    }
    return 0;
}
static const char *kind_name_of_claim(int k) {
    switch (k) {
    case 1: return "weapon_piece";
    case 2: return "icon_slot";
    case 3: return "style_id";
    case 4: return "model_id";
    case 5: return "item";
    case 6: return "equipment";
    case 7: return "trait";
    case 8: return "monster";
    case 9: return "quest";
    case 10: return "map";
    case 11: return "recipe";
    default: return "?";
    }
}
// ---- P2.1 global equipment/content instances (RmInstance) ----
static RmInstance *instance_find(uint32_t id) {
    for (int i = 0; i < H->ninstances; i++) if (H->instances[i].id == id) return &H->instances[i];
    return NULL;
}
int rm_host_instance_create(RmMod *mod, const char *kind, uint32_t content_id, uint32_t level, const char *json, uint32_t *out_id) {
    uint32_t lo = 0, hi = 0;
    int k = content_kind(kind, &lo, &hi);
    if (!mod || !k || content_id < lo || content_id > hi || level > 32 || !out_id) {
        set_error("instance_create: invalid kind/content/level (%s 0x%x level %u)", kind ? kind : "?", content_id, level);
        return -1;
    }
    RmClaim *c = content_claim_find((uint8_t)k, (uint16_t)content_id);
    if (!c) { set_error("instance_create: content %s 0x%x is not registered", kind, content_id); return -1; }
    if (json && strlen(json) > 4096) { set_error("instance_create: metadata must be <= 4096 bytes"); return -1; }
    uint32_t id = H->next_instance_id ? H->next_instance_id : 1;
    while (id == 0 || instance_find(id)) id++;
    if (H->ninstances >= 65536) { set_error("instance_create: too many instances"); return -1; }
    RmInstance *inst = vec_grow_contig((void **)&H->instances, &H->ninstances, &H->cap_instances, sizeof *inst);
    if (!inst) { set_error("instance_create: out of memory"); return -1; }
    inst->id = id; inst->owner = mod; inst->kind = (uint8_t)k; inst->content_id = (uint16_t)content_id;
    inst->level = level; inst->json = json && *json ? strdup(json) : NULL;
    H->ninstances++;
    H->next_instance_id = id + 1;
    *out_id = id;
    return 0;
}
int rm_host_instance_get(uint32_t id, const char **kind, uint32_t *content_id, uint32_t *level, const char **owner, const char **json) {
    RmInstance *inst = instance_find(id);
    if (!inst) return 0;
    if (kind) *kind = kind_name_of_claim(inst->kind);
    if (content_id) *content_id = inst->content_id;
    if (level) *level = inst->level;
    if (owner) *owner = inst->owner ? inst->owner->id : "?";
    if (json) *json = inst->json ? inst->json : "";
    return 1;
}
int rm_host_instance_count(const char *kind) {
    int k = kind ? content_kind(kind, &(uint32_t){0}, &(uint32_t){0}) : 0;
    if (kind && !k) return 0;
    int n = 0;
    for (int i = 0; i < H->ninstances; i++) if (!kind || H->instances[i].kind == k) n++;
    return n;
}
int rm_host_instance_at(int index, const char *kind, uint32_t *id, const char **out_kind, uint32_t *content_id, uint32_t *level, const char **owner, const char **json) {
    int k = kind ? content_kind(kind, &(uint32_t){0}, &(uint32_t){0}) : 0;
    if (index < 0 || (kind && !k)) return 0;
    int n = 0;
    for (int i = 0; i < H->ninstances; i++) {
        RmInstance *inst = &H->instances[i];
        if (kind && inst->kind != k) continue;
        if (n++ != index) continue;
        if (id) *id = inst->id;
        if (out_kind) *out_kind = kind_name_of_claim(inst->kind);
        if (content_id) *content_id = inst->content_id;
        if (level) *level = inst->level;
        if (owner) *owner = inst->owner ? inst->owner->id : "?";
        if (json) *json = inst->json ? inst->json : "";
        return 1;
    }
    return 0;
}
int rm_host_instance_update(RmMod *mod, uint32_t id, uint32_t level, const char *json) {
    RmInstance *inst = instance_find(id);
    if (!mod || !inst || inst->owner != mod || level > 32 || (json && strlen(json) > 4096)) {
        set_error("instance_update: not owned by this mod or invalid args");
        return -1;
    }
    char *copy = json && *json ? strdup(json) : NULL;
    free(inst->json);
    inst->json = copy;
    inst->level = level;
    return 0;
}
int rm_host_instance_delete(RmMod *mod, uint32_t id) {
    for (int i = 0; i < H->ninstances; i++) {
        if (H->instances[i].id != id) continue;
        if (!mod || H->instances[i].owner != mod) { set_error("instance_delete: not owned by this mod"); return -1; }
        free(H->instances[i].json);
        for (int j = i + 1; j < H->ninstances; j++) H->instances[j - 1] = H->instances[j];
        H->ninstances--;
        return 0;
    }
    set_error("instance_delete: no such instance %u", id);
    return -1;
}
void rm_host_instances_release(RmMod *mod) {
    int w = 0;
    for (int i = 0; i < H->ninstances; i++) {
        if (H->instances[i].owner == mod) { free(H->instances[i].json); continue; }
        H->instances[w++] = H->instances[i];
    }
    H->ninstances = w;
}
// 1 = claimed by this mod, 0 = conflict/invalid (error set).
int rm_host_content_claim(RmMod *mod, const char *kind, uint32_t id) {
    uint32_t lo = 0, hi = 0;
    int k = content_kind(kind, &lo, &hi);
    if (!mod || !k) { set_error("content id: unknown kind '%s'", kind ? kind : "?"); return 0; }
    if (id < lo || id > hi) {
        set_error("content id %s: %u (0x%x) outside %u..%u", kind, id, id, lo, hi);
        return 0;
    }
    RmMod *owner = NULL;
    if (content_claim_used((uint8_t)k, (uint16_t)id, &owner)) {
        set_error("content id %s 0x%x already claimed by mod %s", kind, id, owner ? owner->id : "?");
        return 0;
    }
    if (content_claim_add(mod, (uint8_t)k, (uint16_t)id) != 0) return 0;
    return 1;
}
// 0 = allocated (written to *out), -1 = invalid/exhausted (error set).
int rm_host_content_alloc(RmMod *mod, const char *kind, uint32_t first, uint32_t last, uint32_t *out) {
    uint32_t lo = 0, hi = 0;
    int k = content_kind(kind, &lo, &hi);
    if (!mod || !k || !out) { set_error("content alloc: %s", !k ? "unknown kind" : "invalid args"); return -1; }
    if (first < lo) first = lo;
    if (last > hi) last = hi;
    if (first > last) { set_error("content alloc %s: empty range %u..%u", kind, first, last); return -1; }
    for (uint32_t id = first; id <= last; id++) {
        if (content_claim_used((uint8_t)k, (uint16_t)id, NULL)) continue;
        if (content_claim_add(mod, (uint8_t)k, (uint16_t)id) != 0) return -1;
        *out = id;
        return 0;
    }
    set_error("content alloc %s: range 0x%x..0x%x exhausted", kind, first, last);
    return -1;
}
// Release all claims owned by a mod (rollback / unload).
void rm_host_claims_release(RmMod *mod) {
    int w = 0;
    for (int i = 0; i < H->nclaims; i++) {
        if (H->claims[i].owner == mod) { free(H->claims[i].json); continue; }
        H->claims[w++] = H->claims[i];
    }
    H->nclaims = w;
}
int rm_host_guest_exec(RmMod *mod, uint32_t addr, const uint32_t *args, int nargs, uint32_t *out) {
    (void)mod;
    Cpu *cur = guest_current();
    if (!cur) { set_error("guest_exec: only callable from a hook/event/action on the game thread"); return -1; }
    pthread_mutex_lock(&g_guest_arena_lock);
    RmGuestBlock *b = guest_block_at(addr);
    uint32_t lo = b ? b->addr : 0, hi = b ? b->addr + b->size : 0;
    pthread_mutex_unlock(&g_guest_arena_lock);
    if (!b) { set_error("guest_exec: %08x is not inside a guest_alloc block (use guest_alloc + guest_write_bytes)", addr); return -1; }
    if (!kernel_mapped(lo, hi - lo)) { set_error("guest_exec: guest block is not mapped"); return -1; }
    Cpu tmp = *cur;
    if (guest_prepare_call(cur, &tmp, args, nargs) != 0) return -1;
    tmp.r[14] = 0xFFFFFFFEu;  // even return sentinel: the interpreter stops when bx lr reaches it
    tmp.pc = addr;
    interp_add_range(lo, hi);
    guest_run(&tmp, 1);
    if (out) *out = tmp.r[0];
    return 0;
}

int rm_host_guest_scan(RmMod *mod, const void *pat, int plen, uint32_t start, uint32_t size, uint32_t *out, int max) {
    (void)mod;
    if (!pat || plen < 1 || plen > 64 || size == 0 || size > 0x10000000u || !out || max < 1) {
        set_error("guest_scan: pattern 1..64 bytes, size 1..256MiB, result buffer required");
        return -1;
    }
    uint64_t end = (uint64_t)start + size;
    if (end > 0x100000000ull) end = 0x100000000ull;
    int n = 0;
    for (uint64_t page = start & ~0xFFFull; page < end && n < max; page += 0x1000) {
        uint32_t pg = (uint32_t)page;
        if (!kernel_mapped(pg, 0x1000)) continue;
        uint32_t s = pg < start ? start : pg;
        uint32_t e = (uint32_t)(page + 0x1000 < end ? page + 0x1000 : end);
        for (uint32_t a = s; a + (uint32_t)plen <= e && n < max; a++)
            if (memcmp(G2H(a), pat, (size_t)plen) == 0) out[n++] = a;
    }
    return n;
}

// ---- managed data patches (overlay: non-overlap applies, identical bytes merge, differing bytes conflict and the
// first writer is kept; removing a layer recomputes the effective bytes from the original bytes + remaining layers).
// Code patches are refused in Phase 2a (hooking the function entry via rm.hook(addr, ...) is the supported path).
static int patch_addr_in_code(uint32_t addr) {
    for (int i = 0; i < 2; i++) {
        Module *m = &g_modules[i];
        if (!m->base || !m->text_size) continue;
        uint32_t lo = m->base + m->text_off, hi = lo + m->text_size;
        if (addr >= lo && addr < hi) return 1;
    }
    return 0;
}

static int patch_effective(uint32_t addr, uint8_t *val) {
    uint64_t best = UINT64_MAX;
    int found = 0;
    for (int i = 0; i < H->npatches; i++) {
        RmPatch *p = H->patches[i];
        if (!p->active || addr < p->addr || addr >= p->addr + (uint32_t)p->len) continue;
        if (p->seq < best) {
            best = p->seq;
            *val = p->bytes[addr - p->addr];
            found = 1;
        }
    }
    return found;
}

static int patch_orig_find(uint32_t addr, uint8_t *orig) {
    for (int i = 0; i < H->npatch_orig; i++)
        if (H->patch_orig[i].addr == addr) {
            if (orig) *orig = H->patch_orig[i].orig;
            return 1;
        }
    return 0;
}

static void patch_recompute(void) {
    for (int i = 0; i < H->npatch_orig; i++) {
        uint32_t a = H->patch_orig[i].addr;
        uint8_t v;
        ST8(a, patch_effective(a, &v) ? v : H->patch_orig[i].orig);
    }
}

int rm_host_patch_add(RmMod *mod, uint32_t addr, const void *bytes, int len, const char *label, int *out_handle) {
    if (!mod || !bytes || len < 1 || len > RM_MAX_PATCH_LEN) { set_error("patch_add: 1..64 bytes required"); return -1; }
    if ((uint64_t)addr + (uint64_t)len > 0x100000000ull) { set_error("patch_add: address range overflows"); return -1; }
    if (!kernel_mapped(addr, (uint32_t)len)) { set_error("patch_add: guest address %08x..%08x is not mapped", addr, addr + (uint32_t)len); return -1; }
    int is_code = patch_addr_in_code(addr);
    uint32_t code_entry = 0, code_end = 0;
    if (is_code) {
        uint32_t next = 0;
        code_entry = dispatch_function_at(addr, &next);
        if (!code_entry) { set_error("patch_add: no recompiled function entry holds %08x", addr); return -1; }
        Module *m = &g_modules[addr >= SDK_BASE ? 1 : 0];
        code_end = next ? next : m->base + m->text_off + m->text_size;
        if ((uint64_t)addr + (uint64_t)len > code_end) { set_error("patch_add: code patch spans more than one function (%08x..%08x)", addr, code_end); return -1; }
    }
    const uint8_t *nb = (const uint8_t *)bytes;
    for (int i = 0; i < len; i++) {
        uint8_t cur;
        if (patch_effective(addr + (uint32_t)i, &cur) && cur != nb[i]) {
            char d[220];
            snprintf(d, sizeof d, "patch conflict at %08x: %s writes %02x, %s wants %02x; first writer kept", addr + (uint32_t)i,
                     mod->id, cur, mod->id, nb[i]);
            record_conflict(RM_CONFLICT_PATCH_BYTES, d);
            set_error("patch conflict at %08x: another mod already wrote %02x (wanted %02x); first writer kept", addr + (uint32_t)i, cur, nb[i]);
            return -1;
        }
    }
    int slot = H->npatches;
    for (int i = 0; i < len; i++) {
        uint32_t a = addr + (uint32_t)i;
        uint8_t orig;
        if (!patch_orig_find(a, &orig)) {
            orig = LD8(a);
            RmPatchOrig *po = vec_grow_contig((void **)&H->patch_orig, &H->npatch_orig, &H->cap_patch_orig, sizeof *po);
            if (!po) return -1;
            po->addr = a;
            po->orig = orig;
            H->npatch_orig++;
        }
    }
    RmPatch *p = vec_new((void ***)&H->patches, &H->npatches, &H->cap_patches, sizeof *p);
    if (!p) return -1;
    p->active = 1;
    p->mod = mod;
    p->addr = addr;
    p->len = len;
    memcpy(p->bytes, nb, (size_t)len);
    snprintf(p->label, sizeof p->label, "%.47s", label ? label : "");
    p->seq = ++H->next_seq;
    for (int i = 0; i < len; i++) ST8(addr + (uint32_t)i, nb[i]);
    if (is_code) {
        int r = dispatch_interpret(code_entry, code_end);
        if (r < 0) {
            for (int i = 0; i < len; i++) { uint8_t o; if (patch_orig_find(addr + (uint32_t)i, &o)) ST8(addr + (uint32_t)i, o); }
            p->active = 0;
            set_error("patch_add: cannot switch %08x to the interpreter for this code patch", code_entry);
            return -1;
        }
    }
    if (out_handle) *out_handle = slot + 1;
    return 0;
}

int rm_host_patch_remove(RmMod *mod, int handle) {
    if (handle < 1 || handle > H->npatches) { set_error("invalid patch handle"); return -1; }
    RmPatch *p = H->patches[handle - 1];
    if (!p->active || p->mod != mod) { set_error("invalid patch handle"); return -1; }
    p->active = 0;
    patch_recompute();
    return 0;
}

static void remove_mod_patches(RmMod *mod) {
    int any = 0;
    for (int i = 0; i < H->npatches; i++)
        if (H->patches[i]->active && H->patches[i]->mod == mod) { H->patches[i]->active = 0; any = 1; }
    if (any) patch_recompute();
}

int runtime_mods_patch_count(void) {
    int n = 0;
    for (int i = 0; i < H->npatches; i++) if (H->patches[i]->active) n++;
    return n;
}

// ----------------------------------------------------------------------------- loaded-mod queries / B layer host API

uint32_t rm_host_game_base(void) {
    uint32_t base = 0x200000u;
    if (g_modules[0].base) base = g_modules[0].base + g_modules[0].text_off;
    return base;
}

int rm_host_mod_loaded(RmMod *mod, const char *id) {
    (void)mod;
    if (!id) return 0;
    for (int i = 0; i < H->nmods; i++)
        if (H->mods[i]->active && !strcmp(H->mods[i]->id, id)) return 1;
    return 0;
}

const char *rm_host_mod_version(RmMod *mod, const char *id) {
    (void)mod;
    for (int i = 0; i < H->nmods; i++)
        if (H->mods[i]->active && !strcmp(H->mods[i]->id, id ? id : "")) return H->mods[i]->version;
    return NULL;
}

static RmHostApi g_native_api;

static RmMod *native_api_mod(const RmHostApi *api) { return api && api->ctx ? (RmMod *)api->ctx : NULL; }

// Append-only so an old guest pointer cannot call a different mod after a reload.
// As with hooks, register on the game thread and unload only after it quiesces.
typedef struct { RmMod *owner; RmGuestCallback cb; } GuestSlot;
static GuestSlot guest_slots[RM_CALLBACK_COUNT];
static unsigned guest_slot_count;
static pthread_mutex_t guest_slot_lock = PTHREAD_MUTEX_INITIALIZER;

RM_NATIVE_EXPORT int rm_native_guest_callback_add(const RmHostApi *api, const RmGuestCallback *spec, uint32_t *entry) {
    RmMod *m = native_api_mod(api);
    if (!m || !m->is_native || m->native_api != api || g_native_running != m ||
        !entry || !spec || spec->version != RM_GUEST_CALLBACK_VERSION || spec->size < sizeof *spec || !spec->fn ||
        (spec->original && (spec->original >= HLE_BASE || !dispatch_lookup(spec->original)))) return -1;
    pthread_mutex_lock(&guest_slot_lock);
    unsigned i = __atomic_load_n(&guest_slot_count, __ATOMIC_RELAXED);
    if (i >= RM_CALLBACK_COUNT) { pthread_mutex_unlock(&guest_slot_lock); return -1; }
    guest_slots[i] = (GuestSlot){m, *spec};
    __atomic_store_n(&guest_slot_count, i + 1, __ATOMIC_RELEASE);
    pthread_mutex_unlock(&guest_slot_lock);
    *entry = RM_CALLBACK_BASE + 16u * i;
    return 0;
}

static void guest_slots_close(RmMod *m) {
    for (unsigned i = 0; i < guest_slot_count; i++)
        if (guest_slots[i].owner == m) guest_slots[i] = (GuestSlot){0};
}

void runtime_mod_guest_callback(Cpu *cpu) {
    uint32_t i = (cpu->pc - RM_CALLBACK_BASE) / 16u;
    if ((cpu->pc & 15u) || i >= __atomic_load_n(&guest_slot_count, __ATOMIC_ACQUIRE)) { cpu->r[0] = 0; return; }
    GuestSlot *s = &guest_slots[i];
    RmMod *m = s->owner;
    if (mod_skip(m) || !m->native_api) { cpu->r[0] = 0; return; }
    RmGuestFrame f = {sizeof f, RM_GUEST_CALLBACK_VERSION, cpu->pc, cpu->r[13], cpu->r[14], {0}};
    memcpy(f.r, cpu->r, sizeof f.r);
    RmMod *prev = (RmMod *)g_native_running;
    g_native_running = m;
    int action = s->cb.fn(m->native_api, s->cb.user, &f);
    g_native_running = prev;
    if (action == RM_GUEST_ORIGINAL && s->cb.original) {
        cpu->pc = s->cb.original;
        fnhook_call_original(cpu, s->cb.original);
    } else cpu->r[0] = action == RM_GUEST_RETURN ? f.r[0] : 0;
}

static RmCall *native_call_ctx(const RmHostApi *api, RmCallHandle *handle) {
    RmMod *m = native_api_mod(api);
    RmCall *c = (RmCall *)handle;
    if (!m || !m->is_native || !c || !c->active) return NULL;
    int found = 0;
    for (int i = 0; i < t_call_depth; i++)
        if (t_call_stack[i] == c) { found = 1; break; }
    if (!found || c->cur_mod != m) return NULL;
    return c;
}

static int n_setting_bool(const RmHostApi *api, const char *id, const char *page, const char *key, const char *label, const char *help, int def) {
    RmMod *m = native_api_mod(api);
    if (!m) return -1;
    RmSettingSpec s;
    memset(&s, 0, sizeof s);
    s.kind = RM_SET_BOOL;
    if (!id || !*id) { set_error("setting_bool: id required"); return -1; }
    snprintf(s.id, sizeof s.id, "%.39s", id);
    snprintf(s.page, sizeof s.page, "%.23s", (page && *page) ? page : "mods");
    snprintf(s.key, sizeof s.key, "%.63s", (key && *key) ? key : id);
    snprintf(s.label, sizeof s.label, "%.199s", (label && *label) ? label : id);
    snprintf(s.help, sizeof s.help, "%.511s", help ? help : "");
    s.def_bool = def ? 1 : 0;
    int slot = 0;
    if (rm_host_setting_add(m, &s, &slot) != 0) return -1;
    return slot + 1;
}

static int n_setting_int(const RmHostApi *api, const char *id, const char *page, const char *key, const char *label, const char *help, long def) {
    RmMod *m = native_api_mod(api);
    if (!m) return -1;
    RmSettingSpec s;
    memset(&s, 0, sizeof s);
    s.kind = RM_SET_INT;
    if (!id || !*id) { set_error("setting_int: id required"); return -1; }
    snprintf(s.id, sizeof s.id, "%.39s", id);
    snprintf(s.page, sizeof s.page, "%.23s", (page && *page) ? page : "mods");
    snprintf(s.key, sizeof s.key, "%.63s", (key && *key) ? key : id);
    snprintf(s.label, sizeof s.label, "%.199s", (label && *label) ? label : id);
    snprintf(s.help, sizeof s.help, "%.511s", help ? help : "");
    s.def_int = def;
    int slot = 0;
    if (rm_host_setting_add(m, &s, &slot) != 0) return -1;
    return slot + 1;
}

static int n_setting_choice(const RmHostApi *api, const char *id, const char *page, const char *key, const char *label, const char *help,
                            const char *const *choices, int nchoices, const char *def) {
    RmMod *m = native_api_mod(api);
    if (!m) return -1;
    if (!choices || nchoices < 1 || nchoices > 8) { set_error("setting_choice: 1..8 choices required"); return -1; }
    RmSettingSpec s;
    memset(&s, 0, sizeof s);
    s.kind = RM_SET_CHOICE;
    if (!id || !*id) { set_error("setting_choice: id required"); return -1; }
    snprintf(s.id, sizeof s.id, "%.39s", id);
    snprintf(s.page, sizeof s.page, "%.23s", (page && *page) ? page : "mods");
    snprintf(s.key, sizeof s.key, "%.63s", (key && *key) ? key : id);
    snprintf(s.label, sizeof s.label, "%.199s", (label && *label) ? label : id);
    snprintf(s.help, sizeof s.help, "%.511s", help ? help : "");
    s.nchoices = nchoices;
    for (int i = 0; i < nchoices; i++) snprintf(s.choices[i], sizeof s.choices[i], "%.63s", choices[i] ? choices[i] : "");
    if (def && *def) snprintf(s.def_choice, sizeof s.def_choice, "%.63s", def);
    int slot = 0;
    if (rm_host_setting_add(m, &s, &slot) != 0) return -1;
    return slot + 1;
}

static int n_config_get_bool(const RmHostApi *api, const char *key, int *out) {
    RmMod *m = native_api_mod(api);
    if (!m || !key || !out) return -1;
    int kind = 0, b = 0;
    if (rm_host_config_get(m, key, &kind, &b, NULL, NULL, NULL, 0) != 0 || kind != RM_SET_BOOL) return -1;
    *out = b;
    return 0;
}
static int n_config_get_int(const RmHostApi *api, const char *key, long *out) {
    RmMod *m = native_api_mod(api);
    if (!m || !key || !out) return -1;
    int kind = 0;
    long v = 0;
    if (rm_host_config_get(m, key, &kind, NULL, &v, NULL, NULL, 0) != 0 || kind != RM_SET_INT) return -1;
    *out = v;
    return 0;
}
static int n_config_get_choice(const RmHostApi *api, const char *key, char *out, size_t n) {
    RmMod *m = native_api_mod(api);
    if (!m || !key || !out || !n) return -1;
    int kind = 0;
    if (rm_host_config_get(m, key, &kind, NULL, NULL, NULL, out, n) != 0 || kind != RM_SET_CHOICE) return -1;
    return 0;
}

static int n_config_get_text(const RmHostApi *api, const char *key, char *out, size_t n) {
    RmMod *m = native_api_mod(api);
    if (!m || !key || !out || !n) return -1;
    int kind = 0;
    if (rm_host_config_get(m, key, &kind, NULL, NULL, NULL, out, n) != 0 || kind != RM_SET_TEXT) return -1;
    return 0;
}
static int n_config_get_float(const RmHostApi *api, const char *key, double *out) {
    RmMod *m = native_api_mod(api);
    if (!m || !key || !out) return -1;
    int kind = 0;
    double f = 0;
    if (rm_host_config_get(m, key, &kind, NULL, NULL, &f, NULL, 0) != 0 || kind != RM_SET_FLOAT) return -1;
    *out = f;
    return 0;
}
static int n_setting_text(const RmHostApi *api, const char *id, const char *page, const char *key, const char *label, const char *help, const char *def) {
    RmMod *m = native_api_mod(api);
    if (!m) return -1;
    RmSettingSpec s;
    memset(&s, 0, sizeof s);
    s.kind = RM_SET_TEXT;
    if (!id || !*id) { set_error("setting_text: id required"); return -1; }
    snprintf(s.id, sizeof s.id, "%.39s", id);
    snprintf(s.page, sizeof s.page, "%.23s", (page && *page) ? page : "mods");
    snprintf(s.key, sizeof s.key, "%.63s", (key && *key) ? key : id);
    snprintf(s.label, sizeof s.label, "%.199s", (label && *label) ? label : id);
    snprintf(s.help, sizeof s.help, "%.511s", help ? help : "");
    snprintf(s.def_text, sizeof s.def_text, "%.127s", def ? def : "");
    int slot = 0;
    if (rm_host_setting_add(m, &s, &slot) != 0) return -1;
    return slot + 1;
}
static int n_setting_float(const RmHostApi *api, const char *id, const char *page, const char *key, const char *label, const char *help, double def, double min, double max, double step) {
    RmMod *m = native_api_mod(api);
    if (!m) return -1;
    RmSettingSpec s;
    memset(&s, 0, sizeof s);
    s.kind = RM_SET_FLOAT;
    if (!id || !*id) { set_error("setting_float: id required"); return -1; }
    snprintf(s.id, sizeof s.id, "%.39s", id);
    snprintf(s.page, sizeof s.page, "%.23s", (page && *page) ? page : "mods");
    snprintf(s.key, sizeof s.key, "%.63s", (key && *key) ? key : id);
    snprintf(s.label, sizeof s.label, "%.199s", (label && *label) ? label : id);
    snprintf(s.help, sizeof s.help, "%.511s", help ? help : "");
    s.def_float = def, s.fmin = min, s.fmax = max, s.fstep = step;
    int slot = 0;
    if (rm_host_setting_add(m, &s, &slot) != 0) return -1;
    return slot + 1;
}
static int n_setting_action(const RmHostApi *api, const char *id, const char *page, const char *label, const char *help, RmActionFn fn, void *user) {
    RmMod *m = native_api_mod(api);
    if (!m || !fn || !id || !*id) { set_error("setting_action: id and fn required"); return -1; }
    RmSettingSpec s;
    memset(&s, 0, sizeof s);
    s.kind = RM_SET_ACTION;
    snprintf(s.id, sizeof s.id, "%.39s", id);
    snprintf(s.page, sizeof s.page, "%.23s", (page && *page) ? page : "mods");
    snprintf(s.key, sizeof s.key, "%.63s", id);
    snprintf(s.label, sizeof s.label, "%.199s", (label && *label) ? label : id);
    snprintf(s.help, sizeof s.help, "%.511s", help ? help : "");
    s.is_native_action = 1;
    s.nfn = (void *)fn;
    s.nuser = user;
    int slot = 0;
    if (rm_host_setting_add(m, &s, &slot) != 0) return -1;
    return slot + 1;
}
static int n_setting_locale(const RmHostApi *api, const char *id, const char *label_key, const char *help_key) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_setting_locale(m, id, label_key, help_key) : -1;
}
static int n_ui_panel_add(const RmHostApi *api, const char *title, RmActionFn fn, void *user, int *out_handle) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_ui_panel_add(m, title, 0, 1, (void *)fn, user, 0, NULL, out_handle) : -1;
}
// P2.1 independent export: read-only native query over the global content catalog (RmClaim metadata).
static int content_copy_out(char *dst, uint32_t cap, const char *src) {
    if (!dst || cap == 0) return 0;
    int n = snprintf(dst, (size_t)cap, "%s", src ? src : "");
    return n < 0 ? 0 : n;
}
static int content_query_get(const char *kind, uint32_t id, char *owner, uint32_t owner_cap, char *json, uint32_t json_cap) {
    if (!kind || id > 0xffff) return 0;
    const char *o = NULL;
    const char *j = rm_host_content_meta_get(kind, id, &o);
    if (!j) return 0;
    content_copy_out(owner, owner_cap, o);
    return content_copy_out(json, json_cap, j);
}
static int content_query_count(const char *kind) {
    return kind ? rm_host_content_meta_count(kind) : 0;
}
static int content_query_at(const char *kind, uint32_t index, uint32_t *id, char *owner, uint32_t owner_cap, char *json, uint32_t json_cap) {
    if (!kind || !id) return 0;
    uint32_t cid = 0;
    const char *o = NULL, *j = NULL;
    if (!rm_host_content_meta_at(kind, (int)index, &cid, &o, &j)) return 0;
    *id = cid;
    content_copy_out(owner, owner_cap, o);
    return content_copy_out(json, json_cap, j);
}
RM_NATIVE_EXPORT const RmNativeContentQueryV1 *rm_native_content_query_v1(void) {
    static const RmNativeContentQueryV1 q = {
        (uint32_t)sizeof(RmNativeContentQueryV1), 1u, content_query_get, content_query_count, content_query_at
    };
    return &q;
}
RM_NATIVE_EXPORT int rm_native_content_claim_v1(const RmHostApi *api, const RmNativeContentClaimV1 *spec) {
    RmMod *m = native_api_mod(api);
    if (!m || !spec || spec->size < sizeof(RmNativeContentClaimV1) || spec->version != 1 || !spec->kind || !spec->out_id) return -1;
    uint32_t id = spec->id;
    if (id) {
        if (rm_host_content_claim(m, spec->kind, id) != 1) return -1;
    } else {
        if (rm_host_content_claim_auto(m, spec->kind, &id) != 0) return -1;
    }
    if (spec->json && *spec->json) {
        if (rm_host_content_meta_set(m, spec->kind, id, spec->json) != 0) {
            rm_host_claims_release(m);  // roll back the claim if the descriptor is invalid/too large
            return -1;
        }
    }
    *spec->out_id = id;
    return 0;
}
RM_NATIVE_EXPORT int rm_native_content_meta_set_v1(const RmHostApi *api, const char *kind, uint32_t id, const char *json) {
    RmMod *m = native_api_mod(api);
    if (!m || !kind || !json) return -1;
    return rm_host_content_meta_set(m, kind, id, json);
}
static int inst_copy(char *dst, uint32_t cap, const char *src) {
    if (!dst || cap == 0) return 0;
    int n = snprintf(dst, (size_t)cap, "%s", src ? src : "");
    return n < 0 ? 0 : n;
}
static int n_inst_create(const RmHostApi *api, const char *kind, uint32_t content_id, uint32_t level, const char *json, uint32_t *out) {
    RmMod *m = native_api_mod(api);
    if (!m || !out) return -1;
    return rm_host_instance_create(m, kind, content_id, level, json, out);
}
static int n_inst_get(uint32_t id, char *kind, uint32_t kcap, uint32_t *content_id, uint32_t *level, char *owner, uint32_t ocap, char *json, uint32_t jcap) {
    const char *k = NULL, *o = NULL, *j = NULL;
    if (!rm_host_instance_get(id, &k, content_id, level, &o, &j)) return 0;
    inst_copy(kind, kcap, k);
    inst_copy(owner, ocap, o);
    return inst_copy(json, jcap, j);
}
static int n_inst_count(const char *kind) {
    return rm_host_instance_count(kind && *kind ? kind : NULL);
}
static int n_inst_at(uint32_t index, const char *kind, uint32_t *id, char *kind_out, uint32_t kcap, uint32_t *content_id, uint32_t *level,
                     char *owner, uint32_t ocap, char *json, uint32_t jcap) {
    const char *k = NULL, *o = NULL, *j = NULL;
    if (!id || !rm_host_instance_at((int)index, kind && *kind ? kind : NULL, id, &k, content_id, level, &o, &j)) return 0;
    inst_copy(kind_out, kcap, k);
    inst_copy(owner, ocap, o);
    return inst_copy(json, jcap, j);
}
static int n_inst_update(const RmHostApi *api, uint32_t id, uint32_t level, const char *json) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_instance_update(m, id, level, json) : -1;
}
static int n_inst_remove(const RmHostApi *api, uint32_t id) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_instance_delete(m, id) : -1;
}
RM_NATIVE_EXPORT const RmNativeInstanceV1 *rm_native_instance_v1(void) {
    static const RmNativeInstanceV1 v = {
        (uint32_t)sizeof(RmNativeInstanceV1), 1u, n_inst_create, n_inst_get, n_inst_count, n_inst_at, n_inst_update, n_inst_remove
    };
    return &v;
}
// A handle is owned by one mod, unlike a transient overlay index.
RM_NATIVE_EXPORT int rm_native_panel_focus_v1(const RmHostApi *api, int handle, int focus) {
    RmMod *m = native_api_mod(api);
    if (!m || handle < 1 || handle > H->npanels) return 0;
    RmUiPanel *p = H->panels[handle - 1];
    if (!p->active || !p->input || p->mod != m || mod_skip(m)) return 0;
    if (focus) p->focus_seq = ++H->next_seq;
    return 1;
}
static int n_ui_panel_remove(const RmHostApi *api, int handle) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_ui_panel_remove(m, handle) : -1;
}
static void n_ui_text(const RmHostApi *api, const char *text) {
    (void)api; rm_host_ui_text(text);
}
static int n_ui_button(const RmHostApi *api, const char *label) {
    (void)api; return rm_host_ui_button(label);
}
static int n_ui_checkbox(const RmHostApi *api, const char *label, int value) {
    (void)api; return rm_host_ui_checkbox(label, value);
}
static double n_ui_slider(const RmHostApi *api, const char *label, double value, double min, double max, double step) {
    (void)api; return rm_host_ui_slider(label, value, min, max, step);
}
static int n_ui_input(const RmHostApi *api, const char *label, char *buf, int size) {
    (void)api; return rm_host_ui_input(label, buf, size);
}
static int n_ui_select(const RmHostApi *api, const char *label, const char *options, int index) {
    (void)api; return rm_host_ui_select(label, options, index);
}
static int n_ui_table(const RmHostApi *api, const char *label, const char *data) {
    (void)api; return rm_host_ui_table(label, data);
}
static int n_ui_tree(const RmHostApi *api, const char *label) {
    (void)api; return rm_host_ui_tree(label);
}
static void n_ui_tree_end(const RmHostApi *api) {
    (void)api; rm_host_ui_tree_end();
}
int rm_host_asset_read(RmMod *mod, const char *path, void **out, int *out_len);
static int n_input_down(const RmHostApi *api, int code) { (void)api; return rm_host_input_down(code); }
static int n_input_pressed(const RmHostApi *api, int code) { (void)api; return rm_host_input_pressed(code); }
static int n_input_released(const RmHostApi *api, int code) { (void)api; return rm_host_input_released(code); }
static int n_input_key_pressed(const RmHostApi *api, char *out, int outsz) { (void)api; return rm_host_input_key_pressed(out, outsz); }
static void n_input_mouse(const RmHostApi *api, float *x, float *y, uint32_t *buttons, int *inside, float *dx, float *dy) {
    (void)api; rm_host_input_mouse(x, y, buttons, inside, dx, dy);
}
static void n_input_mouse_free(const RmHostApi *api, int v) { (void)api; rm_host_input_mouse_free(v); }
static int n_keybind_rows(const RmHostApi *api, const char **out, int max) {
    (void)api;
    static const char *const rows[] = {"MoveUp", "MoveDown", "MoveLeft", "MoveRight", "Walk", "A", "B", "X", "Y", "L", "R",
                                       "ZL", "ZR", "Plus", "Minus", "DpadUp", "DpadDown", "DpadLeft", "DpadRight", "LStick",
                                       "RStick", "ItemLeft", "ItemRight"};
    int n = (int)(sizeof rows / sizeof *rows);
    if (out) { if (n > max) n = max; for (int i = 0; i < n; i++) out[i] = rows[i]; }
    return n;
}
static int n_keybind_get(const RmHostApi *api, const char *row, char *out, int outsz) { (void)api; return rm_host_keybind_get(row, out, outsz); }
static int n_keybind_mod(const RmHostApi *api, const char *row, char *out, int outsz) { (void)api; return rm_host_keybind_mod(row, out, outsz); }
static int n_keybind_set(const RmHostApi *api, const char *row, const char *keys) { (void)api; return rm_host_keybind_set(row, keys); }
static int n_net_tcp_connect(const RmHostApi *api, const char *host, int port, int to) { (void)api; return rm_host_net_tcp_connect(host, port, to); }
static int n_net_tcp_listen(const RmHostApi *api, int port, int *out_port) { (void)api; return rm_host_net_tcp_listen(port, out_port); }
static int n_net_accept(const RmHostApi *api, int h, int to) { (void)api; return rm_host_net_accept(h, to); }
static int n_net_send(const RmHostApi *api, int h, const void *d, int len) { (void)api; return rm_host_net_send(h, d, len); }
static int n_net_recv(const RmHostApi *api, int h, void *b, int max, int to) { (void)api; return rm_host_net_recv(h, b, max, to); }
static int n_net_udp_open(const RmHostApi *api, int port, int *out_port) { (void)api; return rm_host_net_udp_open(port, out_port); }
static int n_net_sendto(const RmHostApi *api, int h, const char *host, int port, const void *d, int len) { (void)api; return rm_host_net_sendto(h, host, port, d, len); }
static int n_net_recvfrom(const RmHostApi *api, int h, void *b, int max, int to, char *host, int hs, int *port) { (void)api; return rm_host_net_recvfrom(h, b, max, to, host, hs, port); }
static void n_net_close(const RmHostApi *api, int h) { (void)api; rm_host_net_close(h); }
static int n_net_resolve(const RmHostApi *api, const char *host, char *out, int outsz) { (void)api; return rm_host_net_resolve(host, out, outsz); }
static int n_ui_panel_add_ex(const RmHostApi *api, const char *title, RmActionFn fn, void *user, int input, int has_pos, float x,
                             float y, int has_size, float w, float h, int *out_handle) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_ui_panel_add_ex(m, title, 0, 1, (void *)fn, user, 0, NULL, input, has_pos, x, y, has_size, w, h, out_handle) : -1;
}
static int n_asset_read(const RmHostApi *api, const char *path, void **out, int *len) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_asset_read(m, path, out, len) : -1;
}
static void n_asset_free(void *p) { rm_host_asset_free(p); }
static int n_romfs_list_count(const RmHostApi *api, const char *dir) { (void)api; return rm_host_romfs_list_count(dir); }
static int n_romfs_list_at(const RmHostApi *api, const char *dir, int i, char *out, int outsz) { (void)api; return rm_host_romfs_list_at(dir, i, out, outsz); }
static int n_asset_list_count(const RmHostApi *api, const char *dir) { RmMod *m = native_api_mod(api); return m ? rm_host_asset_list_count(m, dir) : 0; }
static int n_asset_list_at(const RmHostApi *api, const char *dir, int i, char *out, int outsz) { RmMod *m = native_api_mod(api); return m ? rm_host_asset_list_at(m, dir, i, out, outsz) : 0; }
static int n_data_list_count(const RmHostApi *api, const char *dir) { RmMod *m = native_api_mod(api); return m ? rm_host_data_list_count(m, dir) : 0; }
static int n_data_list_at(const RmHostApi *api, const char *dir, int i, char *out, int outsz) { RmMod *m = native_api_mod(api); return m ? rm_host_data_list_at(m, dir, i, out, outsz) : 0; }
static void n_input_sticks(const RmHostApi *api, float *lx, float *ly, float *rx, float *ry) {
    (void)api; rm_host_input_sticks(lx, ly, rx, ry);
}
static int n_input_touch(const RmHostApi *api, float *x, float *y) { (void)api; return rm_host_input_touch(x, y); }
static int n_save_tx_begin(const RmHostApi *api) { (void)api; return rm_host_save_tx_begin(); }
static int n_save_tx_write(const RmHostApi *api, const char *rel, const void *data, int len) { (void)api; return rm_host_save_tx_write(rel, data, len); }
static int n_save_tx_delete(const RmHostApi *api, const char *rel) { (void)api; return rm_host_save_tx_delete(rel); }
static int n_save_tx_commit(const RmHostApi *api) { (void)api; return rm_host_save_tx_commit(); }
static int n_save_tx_discard(const RmHostApi *api) { (void)api; return rm_host_save_tx_discard(); }
static int n_save_tx_status(const RmHostApi *api) { (void)api; return rm_host_save_tx_status(); }
static int n_save_tx_recover(const RmHostApi *api) { (void)api; return rm_host_save_tx_recover(); }
RM_NATIVE_EXPORT int rm_native_hud_add(const RmHostApi *api, const RmHudSpec *spec, int *handle) {
    RmMod *m = native_api_mod(api);
    if (!m || m->native_api != api || !handle || !spec || spec->version != RM_HUD_VERSION ||
        spec->size < sizeof *spec || !spec->draw) return -1;
    int h;
    if (rm_host_ui_panel_add_ex(m, m->id, 0, 1, (void *)spec->draw, spec->user, 0, NULL,
                                0, 0, 0, 0, 0, 0, 0, &h)) return -1;
    H->panels[h - 1]->hud = spec->draw;
    *handle = h;
    return 0;
}
static int n_ui_page_add(const RmHostApi *api, const char *title, RmActionFn fn, void *user, int *out_handle) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_ui_page_add(m, title, 0, 1, (void *)fn, user, 0, NULL, out_handle) : -1;
}
static int n_save_read(const RmHostApi *api, const char *rel, void **out, int *len, int max) { (void)api; return rm_host_save_read(rel, out, len, max); }
static int n_save_write(const RmHostApi *api, const char *rel, const void *data, int len) { (void)api; return rm_host_save_write(rel, data, len); }
static int n_save_delete(const RmHostApi *api, const char *rel) { (void)api; return rm_host_save_delete(rel); }
static int n_save_exists(const RmHostApi *api, const char *rel) { (void)api; return rm_host_save_exists(rel); }
static int n_data_read(const RmHostApi *api, const char *rel, void **out, int *len, int max) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_data_read(m, rel, out, len, max) : -1;
}
static int n_data_write(const RmHostApi *api, const char *rel, const void *data, int len) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_data_write(m, rel, data, len) : -1;
}
static int n_shared_set(const RmHostApi *api, const char *key, const void *data, int len) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_shared_set(m, key, data, len) : -1;
}
static int n_shared_get(const RmHostApi *api, const char *key, void **out, int *len) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_shared_get(m, key, out, len) : -1;
}
static int n_shared_delete(const RmHostApi *api, const char *key) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_shared_delete(m, key) : -1;
}
static int n_shared_exists(const RmHostApi *api, const char *key) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_shared_exists(m, key) : 0;
}
static int n_data_delete(const RmHostApi *api, const char *rel) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_data_delete(m, rel) : -1;
}
static int n_data_exists(const RmHostApi *api, const char *rel) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_data_exists(m, rel) : 0;
}
static int n_romfs_read(const RmHostApi *api, const char *path, void **out, int *len, int max) {
    (void)api; return rm_host_romfs_read(path, out, len, max);
}
static int n_romfs_exists(const RmHostApi *api, const char *path) { (void)api; return rm_host_romfs_exists(path); }
static int n_ui_texture_file(const RmHostApi *api, const char *path) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_ui_texture_file(m, path) : 0;
}
static int n_ui_texture_raw(const RmHostApi *api, const void *rgba, int w, int h) { (void)api; return rm_host_ui_texture_raw(rgba, w, h); }
static void n_ui_texture_destroy(int handle) { rm_host_ui_texture_destroy(handle); }
static void n_ui_space(float h) { rm_host_ui_space(h); }
static void n_ui_rect(float x, float y, float w, float h, uint32_t c) { rm_host_ui_rect(x, y, w, h, c); }
static void n_ui_line(float x1, float y1, float x2, float y2, float th, uint32_t c) { rm_host_ui_line(x1, y1, x2, y2, th, c); }
static void n_ui_text_at(float x, float y, const char *s, uint32_t c) { rm_host_ui_text_at(x, y, s, c); }
static void n_ui_image(int handle, float w, float h) { rm_host_ui_image(handle, w, h); }
static void n_ui_image_at(int handle, float x, float y, float w, float h) { rm_host_ui_image_at(handle, x, y, w, h); }
static void n_ui_progress(float x, float y, float w, float h, float frac, uint32_t fg, uint32_t bg) { rm_host_ui_progress(x, y, w, h, frac, fg, bg); }
static float n_ui_content_w(const RmHostApi *api) { (void)api; return rm_host_ui_content_w(); }
static float n_ui_content_h(const RmHostApi *api) { (void)api; return rm_host_ui_content_h(); }
static int n_insn_add(const RmHostApi *api, uint32_t addr, int phase, int priority, RmHookFn fn, void *user, int *out_handle) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_insn_add(m, addr, phase, priority, 0, 1, (void *)fn, user, 0, NULL, out_handle) : -1;
}
static int n_insn_skip(const RmHostApi *api, RmCallHandle *call, uint32_t next_pc) {
    RmMod *m = native_api_mod(api);
    return (m && call) ? rm_host_insn_skip(m, (long long)((RmCall *)call)->id, next_pc) : -1;
}
static int n_insn_remove(const RmHostApi *api, int handle) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_insn_remove(m, handle) : -1;
}
static int n_guest_read_bytes(const RmHostApi *api, uint32_t addr, void *out, int len) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_guest_read_bytes(m, addr, out, len) : -1;
}
static int n_guest_write_bytes(const RmHostApi *api, uint32_t addr, const void *data, int len) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_guest_write_bytes(m, addr, data, len) : -1;
}
static int n_guest_call(const RmHostApi *api, uint32_t addr, const uint32_t *args, int nargs, uint32_t *out) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_guest_call(m, addr, args, nargs, out) : -1;
}
// Keep the legacy 8-argument path untouched. Stage all spill words locally
// before writing guest memory. VFP doubles require an even pair of S slots;
// a later float may backfill a single hole until the first VFP spill.
static int native_guest_invoke(const RmHostApi *api, RmGuestCall *call, Cpu *tmp) {
    if (!api || !call ||
        call->size < sizeof *call || call->version != 1 || call->reserved ||
        call->argc > RM_GUEST_ARG_MAX || (call->argc && !call->args) ||
        call->addr >= HLE_BASE || !dispatch_lookup(call->addr)) return -1;
    Cpu *cur = guest_current();
    if (!cur || cur->r[13] < 0x8000u) return -1;
    // A native mod's game-thread HLE callback runs outside the RM dispatcher. Accept only a currently loaded mod's
    // exact table there; never substitute another mod's table while an RM callback is already being dispatched.
    if (g_native_running) {
        if (g_native_running->native_api != api) return -1;
    } else {
        int i = 0;
        for (; i < H->nmods; i++) {
            RmMod *m = H->mods[i];
            if (m->active && m->is_native && m->native_api == api) break;
        }
        if (i == H->nmods) return -1;
    }
    uint32_t sp = (cur->r[13] - 0x8000u) & ~15u;
    if (!sp || !kernel_mapped(sp, 0x8000u)) return -1;
    *tmp = *cur;
    uint32_t stack[2 * RM_GUEST_ARG_MAX] = {0}, saved[2 * RM_GUEST_ARG_MAX];
    unsigned core = 0, used = 0, words = 0;
    for (unsigned i = 0; i < call->argc; i++) {
        const RmGuestArg *arg = &call->args[i];
        if (arg->reserved) return -1;
        if (arg->kind == RM_GUEST_U32) {
            if (core < 4) tmp->r[core++] = arg->value.u32;
            else stack[words++] = arg->value.u32;
            continue;
        }
        if (arg->kind != RM_GUEST_F32 && arg->kind != RM_GUEST_F64) return -1;
        unsigned width = arg->kind == RM_GUEST_F64 ? 2 : 1;
        unsigned mask = (1u << width) - 1, slot = 0;
        while (slot < 16 && (used & (mask << slot))) slot += width;
        if (slot < 16) {
            used |= mask << slot;
            memcpy(&tmp->v.s[slot], &arg->value, 4 * width);
        } else {
            used = 0xffff;
            if (width == 2) words += words & 1;
            memcpy(stack + words, &arg->value, 4 * width);
            words += width;
        }
    }
    tmp->r[13] = sp;
    tmp->r[14] = 0;
    tmp->pc = call->addr;
    memcpy(saved, G2H(sp), words * 4);
    memcpy(G2H(sp), stack, words * 4);
    guest_run(tmp, 0);
    memcpy(G2H(sp), saved, words * 4);
    call->r0 = tmp->r[0];
    return 0;
}

RM_NATIVE_EXPORT int rm_native_guest_call_ex(const RmHostApi *api, RmGuestCall *call) {
    Cpu tmp;
    return native_guest_invoke(api, call, &tmp);
}

RM_NATIVE_EXPORT int rm_native_guest_call_fp_ex(const RmHostApi *api, RmGuestCall *call, RmGuestFpResult *out) {
    if (!out || out->size < sizeof *out || out->version != 1 || out->count < 1 || out->count > 4 ||
        (out->kind != RM_GUEST_F32 && out->kind != RM_GUEST_F64)) return -1;
    Cpu tmp;
    if (native_guest_invoke(api, call, &tmp)) return -1;
    if (out->kind == RM_GUEST_F32)
        memcpy(out->values.f32, tmp.v.f, out->count * sizeof(float));
    else
        memcpy(out->values.f64, tmp.v.df, out->count * sizeof(double));
    return 0;
}

static uint32_t n_guest_alloc(const RmHostApi *api, uint32_t size) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_guest_alloc(m, size) : 0;
}
static int n_guest_free(const RmHostApi *api, uint32_t addr) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_guest_free(m, addr) : -1;
}
static int n_guest_exec(const RmHostApi *api, uint32_t addr, const uint32_t *args, int nargs, uint32_t *out) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_guest_exec(m, addr, args, nargs, out) : -1;
}
static int n_guest_call_fp(const RmHostApi *api, uint32_t addr, const uint32_t *ints, int nints,
                           const float *floats, int nfloats, const double *doubles, int ndoubles,
                           uint32_t *out_r0, float *out_f0, double *out_d0) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_guest_call_fp(m, addr, ints, nints, floats, nfloats, doubles, ndoubles, out_r0, out_f0, out_d0) : -1;
}
static int n_guest_scan(const RmHostApi *api, const void *pat, int plen, uint32_t start, uint32_t size, uint32_t *out, int max) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_guest_scan(m, pat, plen, start, size, out, max) : -1;
}
static int n_patch_add(const RmHostApi *api, uint32_t addr, const void *bytes, int len, const char *label, int *out_handle) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_patch_add(m, addr, bytes, len, label, out_handle) : -1;
}
static int n_patch_remove(const RmHostApi *api, int handle) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_patch_remove(m, handle) : -1;
}
static uint32_t n_point_addr(const RmHostApi *api, const char *name) {
    (void)api;
    return rm_host_point_addr(name);
}
int rm_host_wasm_hook_add(RmMod *mod, const char *point, int phase, int priority, void *wfn, int flags, int *out_handle) {
    RmPoint *p = point_by_name(point);
    if (!p) { set_error("unknown or unavailable hook point: %s", point ? point : "?"); return -1; }
    if (!wfn) { set_error("wasm hook function missing"); return -1; }
    return hook_add_common(mod, p->addr, p->id, p->name, phase, priority, 0, flags, 0, NULL, NULL, 1, wfn, out_handle);
}
int rm_host_wasm_hook_add_addr(RmMod *mod, uint32_t addr, int phase, int priority, void *wfn, int flags, int *out_handle) {
    if (!wfn) { set_error("wasm hook function missing"); return -1; }
    return hook_add_common(mod, addr, 0, NULL, phase, priority, 0, flags, 0, NULL, NULL, 1, wfn, out_handle);
}
int rm_host_wasm_event_add(RmMod *mod, const char *name, int priority, void *wfn, int *out_handle) {
    if (!wfn) { set_error("wasm event function missing"); return -1; }
    return event_add_core(mod, name, priority, 0, 0, NULL, NULL, 1, wfn, out_handle);
}
static RmCall *wasm_ctx_call(RmMod *mod, long long call_id) {
    RmCall *c = active_call_by_id(call_id);
    if (!c || c->cur_mod != mod) return NULL;
    return c;
}
int rm_host_wasm_call_arg(RmMod *mod, long long call_id, int idx, uint32_t *out) {
    RmCall *c = wasm_ctx_call(mod, call_id);
    if (!c || !out) { set_error("invalid or inactive call handle"); return -1; }
    if (idx >= 0 && idx < 4) { *out = c->args[idx]; call_note_read(c, mod, idx); return 0; }
    if (idx >= 4 && idx < 8) { *out = LD32(c->entry_sp + 4u * (uint32_t)(idx - 4)); call_note_read(c, mod, idx); return 0; }
    set_error("argument index out of range (0..7)"); return -1;
}
int rm_host_wasm_call_set_arg(RmMod *mod, long long call_id, int idx, uint32_t value) {
    RmCall *c = wasm_ctx_call(mod, call_id);
    if (!c) { set_error("invalid or inactive call handle"); return -1; }
    if (idx >= 0 && idx < 4) { c->args[idx] = value; call_note_write(c, mod, idx, value); return 0; }
    if (idx >= 4 && idx < 8) { ST32(c->entry_sp + 4u * (uint32_t)(idx - 4), value); call_note_write(c, mod, idx, value); return 0; }
    set_error("argument index out of range (0..7)"); return -1;
}
int rm_host_wasm_call_result(RmMod *mod, long long call_id, uint32_t *out) {
    RmCall *c = wasm_ctx_call(mod, call_id);
    if (!c || !out) { set_error("invalid or inactive call handle"); return -1; }
    *out = c->result;
    call_note_read(c, mod, 8);
    return 0;
}
int rm_host_wasm_call_set_result(RmMod *mod, long long call_id, uint32_t value) {
    RmCall *c = wasm_ctx_call(mod, call_id);
    if (!c) { set_error("invalid or inactive call handle"); return -1; }
    c->result = value;
    call_note_write(c, mod, 8, value);
    return 0;
}
int rm_host_wasm_call_next(RmMod *mod, long long call_id) {
    RmCall *c = wasm_ctx_call(mod, call_id);
    if (!c) { set_error("invalid or inactive call handle"); return -1; }
    return call_next_impl(c);
}
int rm_host_wasm_call_skip(RmMod *mod, long long call_id, uint32_t value) {
    RmCall *c = wasm_ctx_call(mod, call_id);
    if (!c) { set_error("invalid or inactive call handle"); return -1; }
    return call_skip_impl(c, value);
}

static int n_hook_add(const RmHostApi *api, const char *point, int phase, int priority, RmHookFn fn, void *user, int flags, int *out_handle) {
    RmMod *m = native_api_mod(api);
    if (!m || !fn) { set_error("hook_add: invalid arguments"); return -1; }
    RmPoint *p = point_by_name(point);
    if (!p) { set_error("unknown or unavailable hook point: %s", point ? point : "?"); return -1; }
    return hook_add_common(m, p->addr, p->id, p->name, phase, priority, 0, flags, 1, (void *)fn, user, 0, NULL, out_handle);
}
static int n_hook_add_addr(const RmHostApi *api, uint32_t addr, int phase, int priority, RmHookFn fn, void *user, int flags, int *out_handle) {
    RmMod *m = native_api_mod(api);
    if (!m || !fn) { set_error("hook_add_addr: invalid arguments"); return -1; }
    if (addr >= HLE_BASE || !dispatch_lookup(addr)) { set_error("hook address %08x is not a recompiled function entry", addr); return -1; }
    return hook_add_common(m, addr, 0, NULL, phase, priority, 0, flags, 1, (void *)fn, user, 0, NULL, out_handle);
}
static int n_hook_remove(const RmHostApi *api, int handle) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_hook_remove(m, handle) : -1;
}

RM_NATIVE_EXPORT int rm_native_call_arm(const RmHostApi *api, RmCallHandle *handle, const RmArmEntry *spec) {
    if (!H || !spec || spec->version != RM_ARM_ENTRY_VERSION || spec->size < sizeof *spec ||
        !spec->entry || (spec->entry & 3u) || spec->entry > UINT32_MAX - 4u ||
        t_call_depth <= 0 || (void *)t_call_stack[t_call_depth - 1] != (void *)handle) return -1;
    RmCall *c = native_call_ctx(api, handle);
    if (!c || c->cur_mod->native_api != api || g_native_running != c->cur_mod || c->instruction_hook ||
        c->cur_phase != RM_HOOK_AROUND || !c->cpu) return -1;
    uint32_t entry = spec->entry;
    pthread_mutex_lock(&g_guest_arena_lock);
    RmGuestBlock *b = guest_block_at(entry);
    uint32_t lo = b ? b->addr : 0, size = b ? b->size : 0;
    pthread_mutex_unlock(&g_guest_arena_lock);
    if (!size || !kernel_mapped(lo, size)) return -1;
    interp_add_range(lo, lo + size);
    Cpu *cpu = c->cpu;
    uint32_t pc = cpu->pc, lr = cpu->r[14], sp = cpu->r[13];
    for (int i = 0; i < 4; i++) cpu->r[i] = c->args[i];
    cpu->pc = entry;
    guest_run(cpu, 1);
    cpu->pc = pc;
    cpu->r[14] = lr;
    cpu->r[13] = sp;
    c->result = cpu->r[0];
    return 0;
}

RM_NATIVE_EXPORT int rm_native_call_origin(const RmHostApi *api, RmCallHandle *handle, RmCallOrigin *out) {
    if (!H || !out || out->version != RM_CALL_ORIGIN_VERSION || out->size < sizeof *out ||
        t_call_depth <= 0 || (void *)t_call_stack[t_call_depth - 1] != (void *)handle) return -1;
    RmCall *c = native_call_ctx(api, handle);
    if (!c || c->cur_mod->native_api != api || g_native_running != c->cur_mod) return -1;
    out->entry_lr = c->entry_lr;
    out->entry_pc = c->addr;
    out->depth = (uint32_t)(t_call_depth - 1);
    out->flags = c->origin_flags;
    return 0;
}

static int n_call_arg(const RmHostApi *api, RmCallHandle *h, int index, uint32_t *out) {
    RmCall *c = native_call_ctx(api, h);
    RmMod *m = native_api_mod(api);
    if (!c || !out) { set_error("invalid call handle"); return -1; }
    if (index >= 0 && index < 4) { *out = c->args[index]; call_note_read(c, m, index); return 0; }
    if (index >= 4 && index < 8) { *out = LD32(c->entry_sp + 4u * (uint32_t)(index - 4)); call_note_read(c, m, index); return 0; }
    set_error("argument index out of range (0..7)");
    return -1;
}
static int n_call_set_arg(const RmHostApi *api, RmCallHandle *h, int index, uint32_t value) {
    RmCall *c = native_call_ctx(api, h);
    RmMod *m = native_api_mod(api);
    if (!c) { set_error("invalid call handle"); return -1; }
    if (index >= 0 && index < 4) { c->args[index] = value; call_note_write(c, m, index, value); return 0; }
    if (index >= 4 && index < 8) { ST32(c->entry_sp + 4u * (uint32_t)(index - 4), value); call_note_write(c, m, index, value); return 0; }
    set_error("argument index out of range (0..7)");
    return -1;
}
static int n_call_result(const RmHostApi *api, RmCallHandle *h, uint32_t *out) {
    RmCall *c = native_call_ctx(api, h);
    RmMod *m = native_api_mod(api);
    if (!c || !out) { set_error("invalid call handle"); return -1; }
    *out = c->result;
    call_note_read(c, m, 8);
    return 0;
}
static int n_call_set_result(const RmHostApi *api, RmCallHandle *h, uint32_t value) {
    RmCall *c = native_call_ctx(api, h);
    RmMod *m = native_api_mod(api);
    if (!c) { set_error("invalid call handle"); return -1; }
    c->result = value;
    call_note_write(c, m, 8, value);
    return 0;
}
// Arguments are live until the terminal runs. AROUND may also supply a
// result directly by omitting call_next. Both views alias the same VFP bank.
static Cpu *native_fp_slot(const RmHostApi *api, RmCallHandle *h, uint32_t target, uint32_t index,
                           uint32_t limit, int writing) {
    if (t_call_depth <= 0 || (void *)t_call_stack[t_call_depth-1] != (void *)h) return NULL;
    RmCall *c = native_call_ctx(api, h);
    if (!c || c->instruction_hook || c->cur_mod->native_api != api || g_native_running != c->cur_mod) return NULL;
    int around = c->cur_phase == RM_HOOK_AROUND;
    int next = around && c->nframes && c->frames[c->nframes-1].next_called;
    if (target == RM_FP_ARGUMENT && index < limit && !next &&
        (around || c->cur_phase == RM_HOOK_BEFORE || c->cur_phase == RM_HOOK_REPLACE)) return c->cpu;
    if (target == RM_FP_RESULT && index == 0 &&
        (c->cur_phase == RM_HOOK_AFTER || next || (writing && (around || c->cur_phase == RM_HOOK_REPLACE))))
        return c->cpu;
    return NULL;
}

RM_NATIVE_EXPORT int rm_native_call_f32_get(const RmHostApi *api, RmCallHandle *h, RmF32 *v) {
    if (!v || v->size < sizeof *v || v->version != 1) return -1;
    Cpu *cpu = native_fp_slot(api, h, v->target, v->index, 16, 0);
    if (!cpu) return -1;
    memcpy(&v->value, &cpu->v.f[v->index], sizeof v->value);
    return 0;
}

RM_NATIVE_EXPORT int rm_native_call_f32_set(const RmHostApi *api, RmCallHandle *h, const RmF32 *v) {
    if (!v || v->size < sizeof *v || v->version != 1) return -1;
    Cpu *cpu = native_fp_slot(api, h, v->target, v->index, 16, 1);
    if (!cpu) return -1;
    memcpy(&cpu->v.f[v->index], &v->value, sizeof v->value);
    return 0;
}

RM_NATIVE_EXPORT int rm_native_call_f64_get(const RmHostApi *api, RmCallHandle *h, RmF64 *v) {
    if (!v || v->size < sizeof *v || v->version != 1) return -1;
    Cpu *cpu = native_fp_slot(api, h, v->target, v->index, 8, 0);
    if (!cpu) return -1;
    memcpy(&v->value, &cpu->v.df[v->index], sizeof v->value);
    return 0;
}

RM_NATIVE_EXPORT int rm_native_call_f64_set(const RmHostApi *api, RmCallHandle *h, const RmF64 *v) {
    if (!v || v->size < sizeof *v || v->version != 1) return -1;
    Cpu *cpu = native_fp_slot(api, h, v->target, v->index, 8, 1);
    if (!cpu) return -1;
    memcpy(&cpu->v.df[v->index], &v->value, sizeof v->value);
    return 0;
}

static int n_hit_context(const RmHostApi *api, RmCallHandle *h, RmHitInfo *out) {
    RmCall *c = native_call_ctx(api, h);
    RmMod *m = native_api_mod(api);
    if (!c || !out) { set_error("invalid call handle"); return -1; }
    return rm_host_hit_context(m, c->id, out);
}
static int n_call_next(const RmHostApi *api, RmCallHandle *h) {
    RmCall *c = native_call_ctx(api, h);
    if (!c) { set_error("invalid or inactive call handle"); return -1; }
    return call_next_impl(c);
}
static int n_call_skip(const RmHostApi *api, RmCallHandle *h, uint32_t value) {
    RmCall *c = native_call_ctx(api, h);
    if (!c) { set_error("invalid or inactive call handle"); return -1; }
    return call_skip_impl(c, value);
}

static int n_event_add(const RmHostApi *api, const char *name, int priority, RmEventFn fn, void *user, int *out_handle) {
    RmMod *m = native_api_mod(api);
    if (!m || !fn) { set_error("event_add: invalid arguments"); return -1; }
    return event_add_core(m, name, priority, 0, 1, (void *)fn, user, 0, NULL, out_handle);
}
static int n_event_remove(const RmHostApi *api, int handle) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_event_remove(m, handle) : -1;
}
static int n_guest_read_u32(const RmHostApi *api, uint32_t addr, uint32_t *out) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_guest_read32(m, addr, out) : -1;
}
static int n_guest_write_u32(const RmHostApi *api, uint32_t addr, uint32_t value) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_guest_write32(m, addr, value) : -1;
}
static void n_log(const RmHostApi *api, int level, const char *msg) {
    RmMod *m = native_api_mod(api);
    if (m) rm_host_log(m, level, msg);
}
static void n_notify(const RmHostApi *api, const char *title, const char *text) {
    RmMod *m = native_api_mod(api);
    if (m) rm_host_notify(m, title, text);
}
static int n_mod_loaded(const RmHostApi *api, const char *id) {
    RmMod *m = native_api_mod(api);
    return rm_host_mod_loaded(m, id);
}
static const char *n_mod_version(const RmHostApi *api, const char *id) {
    RmMod *m = native_api_mod(api);
    return rm_host_mod_version(m, id);
}
static uint32_t n_game_base(const RmHostApi *api) {
    (void)api;
    return rm_host_game_base();
}
static const char *n_last_error(const RmHostApi *api) {
    (void)api;
    return rm_host_last_error();
}

static void init_native_api(void) {
    memset(&g_native_api, 0, sizeof g_native_api);
    g_native_api.size = (uint32_t)sizeof g_native_api;
    g_native_api.version = RM_NATIVE_API_VERSION;
    g_native_api.ctx = NULL;
    g_native_api.setting_bool = n_setting_bool;
    g_native_api.setting_int = n_setting_int;
    g_native_api.setting_choice = n_setting_choice;
    g_native_api.config_get_bool = n_config_get_bool;
    g_native_api.config_get_int = n_config_get_int;
    g_native_api.config_get_choice = n_config_get_choice;
    g_native_api.config_get_text = n_config_get_text;
    g_native_api.config_get_float = n_config_get_float;
    g_native_api.setting_text = n_setting_text;
    g_native_api.setting_float = n_setting_float;
    g_native_api.setting_action = n_setting_action;
    g_native_api.setting_locale = n_setting_locale;
    g_native_api.hook_add = n_hook_add;
    g_native_api.hook_add_addr = n_hook_add_addr;
    g_native_api.hook_remove = n_hook_remove;
    g_native_api.call_arg = n_call_arg;
    g_native_api.call_set_arg = n_call_set_arg;
    g_native_api.call_result = n_call_result;
    g_native_api.call_set_result = n_call_set_result;
    g_native_api.hit_context = n_hit_context;
    g_native_api.call_next = n_call_next;
    g_native_api.call_skip = n_call_skip;
    g_native_api.event_add = n_event_add;
    g_native_api.event_remove = n_event_remove;
    g_native_api.guest_read_u32 = n_guest_read_u32;
    g_native_api.guest_write_u32 = n_guest_write_u32;
    g_native_api.guest_read_bytes = n_guest_read_bytes;
    g_native_api.guest_write_bytes = n_guest_write_bytes;
    g_native_api.guest_call = n_guest_call;
    g_native_api.guest_alloc = n_guest_alloc;
    g_native_api.guest_free = n_guest_free;
    g_native_api.guest_exec = n_guest_exec;
    g_native_api.guest_call_fp = n_guest_call_fp;
    g_native_api.guest_scan = n_guest_scan;
    g_native_api.patch_add = n_patch_add;
    g_native_api.patch_remove = n_patch_remove;
    g_native_api.point_addr = n_point_addr;
    g_native_api.insn_add = n_insn_add;
    g_native_api.insn_remove = n_insn_remove;
    g_native_api.insn_skip = n_insn_skip;
    g_native_api.ui_panel_add = n_ui_panel_add;
    g_native_api.ui_panel_remove = n_ui_panel_remove;
    g_native_api.ui_text = n_ui_text;
    g_native_api.ui_button = n_ui_button;
    g_native_api.ui_checkbox = n_ui_checkbox;
    g_native_api.ui_slider = n_ui_slider;
    g_native_api.ui_input = n_ui_input;
    g_native_api.ui_select = n_ui_select;
    g_native_api.ui_table = n_ui_table;
    g_native_api.ui_tree = n_ui_tree;
    g_native_api.ui_tree_end = n_ui_tree_end;
    g_native_api.asset_read = n_asset_read;
    g_native_api.asset_free = n_asset_free;
    g_native_api.romfs_read = n_romfs_read;
    g_native_api.romfs_exists = n_romfs_exists;
    g_native_api.save_read = n_save_read;
    g_native_api.save_write = n_save_write;
    g_native_api.save_delete = n_save_delete;
    g_native_api.save_exists = n_save_exists;
    g_native_api.data_read = n_data_read;
    g_native_api.data_write = n_data_write;
    g_native_api.shared_set = n_shared_set;
    g_native_api.shared_get = n_shared_get;
    g_native_api.shared_delete = n_shared_delete;
    g_native_api.shared_exists = n_shared_exists;
    g_native_api.data_delete = n_data_delete;
    g_native_api.data_exists = n_data_exists;
    g_native_api.romfs_list_count = n_romfs_list_count;
    g_native_api.romfs_list_at = n_romfs_list_at;
    g_native_api.asset_list_count = n_asset_list_count;
    g_native_api.asset_list_at = n_asset_list_at;
    g_native_api.data_list_count = n_data_list_count;
    g_native_api.data_list_at = n_data_list_at;
    g_native_api.input_sticks = n_input_sticks;
    g_native_api.input_touch = n_input_touch;
    g_native_api.save_tx_begin = n_save_tx_begin;
    g_native_api.save_tx_write = n_save_tx_write;
    g_native_api.save_tx_delete = n_save_tx_delete;
    g_native_api.save_tx_commit = n_save_tx_commit;
    g_native_api.save_tx_discard = n_save_tx_discard;
    g_native_api.save_tx_status = n_save_tx_status;
    g_native_api.save_tx_recover = n_save_tx_recover;
    g_native_api.ui_page_add = n_ui_page_add;
    g_native_api.input_down = n_input_down;
    g_native_api.input_pressed = n_input_pressed;
    g_native_api.input_released = n_input_released;
    g_native_api.input_key_pressed = n_input_key_pressed;
    g_native_api.input_mouse = n_input_mouse;
    g_native_api.input_mouse_free = n_input_mouse_free;
    g_native_api.keybind_rows = n_keybind_rows;
    g_native_api.keybind_get = n_keybind_get;
    g_native_api.keybind_mod = n_keybind_mod;
    g_native_api.keybind_set = n_keybind_set;
    g_native_api.net_tcp_connect = n_net_tcp_connect;
    g_native_api.net_tcp_listen = n_net_tcp_listen;
    g_native_api.net_accept = n_net_accept;
    g_native_api.net_send = n_net_send;
    g_native_api.net_recv = n_net_recv;
    g_native_api.net_udp_open = n_net_udp_open;
    g_native_api.net_sendto = n_net_sendto;
    g_native_api.net_recvfrom = n_net_recvfrom;
    g_native_api.net_close = n_net_close;
    g_native_api.net_resolve = n_net_resolve;
    g_native_api.ui_panel_add_ex = n_ui_panel_add_ex;
    g_native_api.ui_texture_file = n_ui_texture_file;
    g_native_api.ui_texture_raw = n_ui_texture_raw;
    g_native_api.ui_texture_destroy = n_ui_texture_destroy;
    g_native_api.ui_space = n_ui_space;
    g_native_api.ui_rect = n_ui_rect;
    g_native_api.ui_line = n_ui_line;
    g_native_api.ui_text_at = n_ui_text_at;
    g_native_api.ui_image = n_ui_image;
    g_native_api.ui_image_at = n_ui_image_at;
    g_native_api.ui_progress = n_ui_progress;
    g_native_api.ui_content_w = n_ui_content_w;
    g_native_api.ui_content_h = n_ui_content_h;
    g_native_api.log = n_log;
    g_native_api.notify = n_notify;
    g_native_api.mod_loaded = n_mod_loaded;
    g_native_api.mod_version = n_mod_version;
    g_native_api.game_base = n_game_base;
    g_native_api.last_error = n_last_error;
}

// ----------------------------------------------------------------------------- loader / manifest

#define RM_MAX_DEPS 32
#define RM_MAX_ORDER 16

enum { RM_DEP_REQUIRED = 1, RM_DEP_OPTIONAL = 2, RM_DEP_CONFLICT = 3 };
typedef struct {
    char id[48];
    char range[128];
    int kind;
} RmDep;

typedef struct RmManifest {
    char id[32], name[64], version[16], kind[16], lua[128], native[128], wasm[128], aot[128], aot_x86_64[128], aot_aarch64[128], engine[16];
    uint32_t api;
    uint32_t native_abi_min, native_abi_max;
    uint64_t memory_max, instruction_limit;
    int timeout_ms;
    int jit;  // 2 auto, 1 on, 0 off
    RmDep deps[RM_MAX_DEPS];
    int ndeps;
    char after[RM_MAX_ORDER][48];
    int nafter;
    char before[RM_MAX_ORDER][48];
    int nbefore;
} RmManifest;

// ----------------------------------------------------------------------------- version / range matching (MC-style semver ranges)

typedef struct {
    int major, minor, patch;
    char pre[32];
} RmVer;

static int ver_parse_n(const char *s, RmVer *v, int *parts_out) {
    memset(v, 0, sizeof *v);
    if (!s) return -1;
    while (isspace((unsigned char)*s)) s++;
    if (*s == 'v' || *s == 'V') s++;
    int parts = 0;
    const char *p = s;
    while (parts < 3) {
        if (!isdigit((unsigned char)*p)) return -1;
        char *end = NULL;
        long n = strtol(p, &end, 10);
        if (end == p || n < 0 || n > 999999) return -1;
        if (parts == 0) v->major = (int)n;
        else if (parts == 1) v->minor = (int)n;
        else v->patch = (int)n;
        parts++;
        p = end;
        if (*p != '.') break;
        p++;
        if (!isdigit((unsigned char)*p)) return -1;
    }
    if (parts < 3 && *p == '.') return -1;
    if (*p == '-') {
        p++;
        size_t k = 0;
        while (*p && *p != '+' && !isspace((unsigned char)*p)) {
            if (k + 1 < sizeof v->pre) v->pre[k++] = *p;
            p++;
        }
        v->pre[k] = 0;
        if (!v->pre[0]) return -1;
    }
    if (*p == '+') {
        p++;
        if (!isalnum((unsigned char)*p)) return -1;
        while (*p && (isalnum((unsigned char)*p) || *p == '.' || *p == '-')) p++;
    }
    while (isspace((unsigned char)*p)) p++;
    if (*p) return -1;
    if (parts_out) *parts_out = parts;
    return 0;
}

static int ver_parse(const char *s, RmVer *v) { return ver_parse_n(s, v, NULL); }

static int pre_id_cmp(const char *a, size_t alen, const char *b, size_t blen) {
    int anum = alen > 0, bnum = blen > 0;
    for (size_t i = 0; i < alen; i++) if (!isdigit((unsigned char)a[i])) anum = 0;
    for (size_t i = 0; i < blen; i++) if (!isdigit((unsigned char)b[i])) bnum = 0;
    if (anum && bnum) {
        while (alen > 1 && *a == '0') a++, alen--;
        while (blen > 1 && *b == '0') b++, blen--;
        if (alen != blen) return alen < blen ? -1 : 1;
        int c = memcmp(a, b, alen);
        return c < 0 ? -1 : (c > 0 ? 1 : 0);
    }
    if (anum != bnum) return anum ? -1 : 1;  // numeric identifiers sort before alphanumeric
    size_t n = alen < blen ? alen : blen;
    int c = memcmp(a, b, n);
    if (c) return c < 0 ? -1 : 1;
    return alen == blen ? 0 : (alen < blen ? -1 : 1);
}

static int pre_cmp(const char *a, const char *b) {
    while (*a || *b) {
        const char *ae = strchr(a, '.'), *be = strchr(b, '.');
        size_t alen = ae ? (size_t)(ae - a) : strlen(a);
        size_t blen = be ? (size_t)(be - b) : strlen(b);
        if (!*a && !b) return 0;
        int c = pre_id_cmp(a, alen, b, blen);
        if (c) return c;
        if (!ae || !be) break;
        a = ae + 1;
        b = be + 1;
    }
    return 0;
}

static int ver_cmp(const RmVer *a, const RmVer *b) {
    if (a->major != b->major) return a->major < b->major ? -1 : 1;
    if (a->minor != b->minor) return a->minor < b->minor ? -1 : 1;
    if (a->patch != b->patch) return a->patch < b->patch ? -1 : 1;
    if (!a->pre[0] && !b->pre[0]) return 0;
    if (!a->pre[0]) return 1;   // release > pre-release
    if (!b->pre[0]) return -1;
    return pre_cmp(a->pre, b->pre);
}

static int range_check_one(const RmVer *v, const char *raw, char *err, size_t errsz);

static int range_check_alt(const RmVer *v, const char *alt, char *err, size_t errsz) {
    const char *p = alt;
    while (*p) {
        while (*p && (isspace((unsigned char)*p) || *p == ',')) p++;
        if (!*p) break;
        if (*p == '[' || *p == '(') {
            const char *close = strpbrk(p, "])");
            if (!close) { snprintf(err, errsz, "unterminated range interval"); return -1; }
            char inside[160];
            size_t n = (size_t)(close - p - 1);
            if (n >= sizeof inside) { snprintf(err, errsz, "range interval too long"); return -1; }
            memcpy(inside, p + 1, n);
            inside[n] = 0;
            int lo_inc = *p == '[', hi_inc = *close == ']';
            char *comma = strchr(inside, ',');
            if (!comma) {
                char *s = trim(inside);
                RmVer a;
                if (ver_parse(s, &a) != 0) { snprintf(err, errsz, "invalid version in interval '%s'", s); return -1; }
                if (!lo_inc || !hi_inc) { snprintf(err, errsz, "single-version interval needs [x]"); return -1; }
                if (ver_cmp(v, &a) != 0) return 0;
            } else {
                *comma = 0;
                char *lo = trim(inside), *hi = trim(comma + 1);
                if (*lo) {
                    RmVer a;
                    if (ver_parse(lo, &a) != 0) { snprintf(err, errsz, "invalid lower bound '%s'", lo); return -1; }
                    int c = ver_cmp(v, &a);
                    if (c < 0 || (c == 0 && !lo_inc)) return 0;
                }
                if (*hi) {
                    RmVer b;
                    if (ver_parse(hi, &b) != 0) { snprintf(err, errsz, "invalid upper bound '%s'", hi); return -1; }
                    int c = ver_cmp(v, &b);
                    if (c > 0 || (c == 0 && !hi_inc)) return 0;
                }
            }
            p = close + 1;
            continue;
        }
        const char *q = p;
        while (*q && *q != ',' && !isspace((unsigned char)*q)) q++;
        char tok[160];
        size_t n = (size_t)(q - p);
        if (n >= sizeof tok) { snprintf(err, errsz, "range token too long"); return -1; }
        memcpy(tok, p, n);
        tok[n] = 0;
        int r = range_check_one(v, tok, err, errsz);
        if (r <= 0) return r;
        p = q;
    }
    return 1;
}

static int range_check_one(const RmVer *v, const char *raw, char *err, size_t errsz) {
    char tok[160];
    snprintf(tok, sizeof tok, "%s", raw);
    char *t = trim(tok);
    if (!*t || !strcmp(t, "*")) return 1;
    const char *rest = t;
    if (!strncmp(t, ">=", 2) || !strncmp(t, "<=", 2) || !strncmp(t, "==", 2)) rest = t + 2;
    else if (*t == '>' || *t == '<' || *t == '=' || *t == '^' || *t == '~') rest = t + 1;
    else rest = NULL;
    if (!rest) {
        // bare version or x/* wildcard (prefix match); e.g. 1.2.3, 1.2.x, 1.*
        if (strchr(t, 'x') || strchr(t, 'X') || strchr(t, '*')) {
            int want[3] = {0, 0, 0}, have = 0;
            char copy[160];
            snprintf(copy, sizeof copy, "%s", t);
            char *save = NULL;
            for (char *part = strtok_r(copy, ".", &save); part; part = strtok_r(NULL, ".", &save)) {
                if (have >= 3) { snprintf(err, errsz, "invalid wildcard version '%s'", t); return -1; }
                if (!strcmp(part, "x") || !strcmp(part, "X") || !strcmp(part, "*")) break;
                char *end = NULL;
                long n = strtol(part, &end, 10);
                if (end == part || *end || n < 0 || n > 999999) { snprintf(err, errsz, "invalid wildcard version '%s'", t); return -1; }
                want[have++] = (int)n;
            }
            int got[3] = {v->major, v->minor, v->patch};
            for (int i = 0; i < have; i++) if (got[i] != want[i]) return 0;
            return 1;
        }
        RmVer a;
        if (ver_parse(t, &a) != 0) { snprintf(err, errsz, "invalid version '%s'", t); return -1; }
        return ver_cmp(v, &a) == 0;
    }
    int parts = 0;
    RmVer a;
    if (ver_parse_n(rest, &a, &parts) != 0) { snprintf(err, errsz, "invalid version '%s'", rest); return -1; }
    int c = ver_cmp(v, &a);
    if (!strncmp(t, ">=", 2)) return c >= 0;
    if (!strncmp(t, "<=", 2)) return c <= 0;
    if (!strncmp(t, "==", 2) || *t == '=') return c == 0;
    if (*t == '>') return c > 0;
    if (*t == '<') return c < 0;
    if (*t == '^') {
        RmVer hi = a;
        if (a.major > 0) { hi.major = a.major + 1; hi.minor = 0; hi.patch = 0; }
        else if (parts == 1) { hi.major = 1; hi.minor = 0; hi.patch = 0; }
        else if (a.minor > 0) { hi.major = 0; hi.minor = a.minor + 1; hi.patch = 0; }
        else if (parts == 2) { hi.major = 0; hi.minor = 1; hi.patch = 0; }
        else { hi.major = 0; hi.minor = 0; hi.patch = a.patch + 1; }
        hi.pre[0] = 0;
        return c >= 0 && ver_cmp(v, &hi) < 0;
    }
    if (*t == '~') {
        RmVer hi = a;
        if (parts == 1) { hi.major = a.major + 1; hi.minor = 0; hi.patch = 0; }
        else { hi.minor = a.minor + 1; hi.patch = 0; }
        hi.pre[0] = 0;
        return c >= 0 && ver_cmp(v, &hi) < 0;
    }
    snprintf(err, errsz, "invalid range operator in '%s'", t);
    return -1;
}

// 1: matches, 0: does not match, -1: invalid version/range (err filled)
static int range_satisfies(const char *version, const char *range, char *err, size_t errsz) {
    RmVer v;
    if (ver_parse(version, &v) != 0) { snprintf(err, errsz, "invalid version '%s'", version ? version : ""); return -1; }
    if (!range || !*range) return 1;
    char copy[512];
    snprintf(copy, sizeof copy, "%s", range);
    char *r = trim(copy);
    if (!*r || !strcmp(r, "*")) return 1;
    char *save = NULL;
    for (char *alt = strtok_r(r, "|", &save); alt; alt = strtok_r(NULL, "|", &save)) {
        // strtok on single '|' leaves empty tokens for "||"; skip empties
        char *a = trim(alt);
        if (!*a) continue;
        int rc = range_check_alt(&v, a, err, errsz);
        if (rc < 0) return -1;
        if (rc > 0) return 1;
    }
    return 0;
}

static int range_valid(const char *range, char *err, size_t errsz) {
    return range_satisfies("0.0.0", range, err, errsz) < 0 ? -1 : 0;
}

// ----------------------------------------------------------------------------- manifest parsing

// Match the running process, not the guest CPU or the device's hardware ISA.
static const char *native_host_key(void) {
#if defined(__ANDROID__)
    #define RM_NATIVE_OS "android"
#elif defined(_WIN32)
    #define RM_NATIVE_OS "windows"
#elif defined(__linux__) && !defined(MHGU_OHOS)
    #define RM_NATIVE_OS "linux"
#elif defined(__APPLE__)
    #define RM_NATIVE_OS "macos"
#endif
#if defined(RM_NATIVE_OS) && (defined(__aarch64__) || defined(_M_ARM64))
    return "native_" RM_NATIVE_OS "_aarch64";
#elif defined(RM_NATIVE_OS) && (defined(__x86_64__) || defined(_M_X64))
    return "native_" RM_NATIVE_OS "_x86_64";
#else
    return NULL;
#endif
#undef RM_NATIVE_OS
}

static int parse_manifest(const char *path, RmManifest *mf, char *err, size_t errsz) {
    memset(mf, 0, sizeof *mf);
    mf->api = 1;
    mf->memory_max = 0;       // trust model default: unlimited (0)
    mf->instruction_limit = 0;
    mf->timeout_ms = 0;
    mf->jit = 2;
    snprintf(mf->kind, sizeof mf->kind, "lua");
    snprintf(mf->engine, sizeof mf->engine, "auto");
    int game_seen = 0, version_seen = 0;
    const char *host_key = native_host_key();
    bool host_entry = false;
    char section[32] = "mod";
    char *buf = read_file_alloc(path, NULL);
    if (!buf) { snprintf(err, errsz, "cannot read mod.ini"); return -1; }
    for (char *save = NULL, *line = strtok_r(buf, "\r\n", &save); line; line = strtok_r(NULL, "\r\n", &save)) {
        char *t = trim(line);
        if (!*t || *t == '#' || *t == ';') continue;
        if (*t == '[') {
            char *close = strchr(t, ']');
            if (!close) { snprintf(err, errsz, "bad section header: %s", t); free(buf); return -1; }
            *close = 0;
            snprintf(section, sizeof section, "%s", trim(t + 1));
            if (strcmp(section, "mod") && strcmp(section, "dependencies") && strcmp(section, "optional_dependencies") &&
                strcmp(section, "conflicts") && strcmp(section, "load_order")) {
                snprintf(err, errsz, "unknown section [%s]", section);
                free(buf);
                return -1;
            }
            continue;
        }
        char *eq = strchr(t, '=');
        if (!eq) continue;
        *eq = 0;
        char *k = trim(t), *v = trim(eq + 1);
        for (char *c = v; *c; c++)
            if ((*c == '#' || *c == ';') && (c == v || isspace((unsigned char)c[-1]))) { *c = 0; break; }
        v = trim(v);
        if (!strcmp(section, "dependencies") || !strcmp(section, "optional_dependencies") || !strcmp(section, "conflicts")) {
            if (!name_ok(k)) { snprintf(err, errsz, "[%s] bad mod id '%s'", section, k); free(buf); return -1; }
            if (mf->ndeps >= RM_MAX_DEPS) { snprintf(err, errsz, "too many dependency entries"); free(buf); return -1; }
            for (int i = 0; i < mf->ndeps; i++)
                if (!strcmp(mf->deps[i].id, k)) { snprintf(err, errsz, "duplicate dependency entry '%s'", k); free(buf); return -1; }
            RmDep *d = &mf->deps[mf->ndeps++];
            memset(d, 0, sizeof *d);
            snprintf(d->id, sizeof d->id, "%s", k);
            snprintf(d->range, sizeof d->range, "%s", *v ? v : "*");
            d->kind = !strcmp(section, "dependencies") ? RM_DEP_REQUIRED : !strcmp(section, "optional_dependencies") ? RM_DEP_OPTIONAL : RM_DEP_CONFLICT;
            char rerr[160];
            if (range_valid(d->range, rerr, sizeof rerr) != 0) {
                snprintf(err, errsz, "bad version range for '%s' ('%s'): %s", k, d->range, rerr);
                free(buf);
                return -1;
            }
            continue;
        }
        if (!strcmp(section, "load_order")) {
            if (strcmp(k, "after") && strcmp(k, "before")) { snprintf(err, errsz, "unknown [load_order] key '%s'", k); free(buf); return -1; }
            char copy[256];
            snprintf(copy, sizeof copy, "%s", v);
            for (char *s2 = NULL, *tok = strtok_r(copy, ", \t", &s2); tok; tok = strtok_r(NULL, ", \t", &s2)) {
                if (!name_ok(tok)) { snprintf(err, errsz, "bad mod id '%s' in [load_order] %s", tok, k); free(buf); return -1; }
                if (!strcmp(k, "after")) {
                    if (mf->nafter >= RM_MAX_ORDER) { snprintf(err, errsz, "too many load_order after entries"); free(buf); return -1; }
                    snprintf(mf->after[mf->nafter++], 48, "%s", tok);
                } else {
                    if (mf->nbefore >= RM_MAX_ORDER) { snprintf(err, errsz, "too many load_order before entries"); free(buf); return -1; }
                    snprintf(mf->before[mf->nbefore++], 48, "%s", tok);
                }
            }
            continue;
        }
        // [mod]
        if (!strcmp(k, "id")) snprintf(mf->id, sizeof mf->id, "%s", v);
        else if (!strcmp(k, "name")) snprintf(mf->name, sizeof mf->name, "%s", v);
        else if (!strcmp(k, "version")) { snprintf(mf->version, sizeof mf->version, "%s", v); version_seen = 1; }
        else if (!strcmp(k, "kind")) snprintf(mf->kind, sizeof mf->kind, "%s", v);
        else if (!strcmp(k, "lua")) snprintf(mf->lua, sizeof mf->lua, "%s", v);
        else if (host_key && !strcmp(k, host_key)) {
            // An explicit override wins in either order. Never retry a broken entry with another library.
            if (!*v || strlen(v) >= sizeof mf->native) {
                snprintf(err, errsz, "empty or oversized %s", k);
                free(buf);
                return -1;
            }
            snprintf(mf->native, sizeof mf->native, "%s", v);
            host_entry = true;
        } else if (!host_entry && !strcmp(k, "native")) snprintf(mf->native, sizeof mf->native, "%s", v);
        else if (!strcmp(k, "wasm")) snprintf(mf->wasm, sizeof mf->wasm, "%s", v);
        else if (!strcmp(k, "aot")) snprintf(mf->aot, sizeof mf->aot, "%s", v);
        else if (!strcmp(k, "aot_x86_64")) snprintf(mf->aot_x86_64, sizeof mf->aot_x86_64, "%s", v);
        else if (!strcmp(k, "aot_aarch64")) snprintf(mf->aot_aarch64, sizeof mf->aot_aarch64, "%s", v);
        else if (!strcmp(k, "engine")) snprintf(mf->engine, sizeof mf->engine, "%s", v);
        else if (!strcmp(k, "api")) mf->api = (uint32_t)strtoul(v, NULL, 10);
        else if (!strcmp(k, "native_abi_min")) mf->native_abi_min = (uint32_t)strtoul(v, NULL, 10);
        else if (!strcmp(k, "native_abi_max")) mf->native_abi_max = (uint32_t)strtoul(v, NULL, 10);
        else if (!strcmp(k, "game")) { game_seen = 1; if (strcmp(v, RM_GAME_VERSION)) { snprintf(err, errsz, "game version '%s' is not %s", v, RM_GAME_VERSION); free(buf); return -1; } }
        else if (!strcmp(k, "memory_max")) { if (parse_size(v, &mf->memory_max) != 0) { snprintf(err, errsz, "bad memory_max '%s'", v); free(buf); return -1; } }
        else if (!strcmp(k, "instruction_limit")) mf->instruction_limit = strtoull(v, NULL, 10);
        else if (!strcmp(k, "timeout_ms")) { long x = strtol(v, NULL, 10); mf->timeout_ms = x > 0 ? (int)x : 0; }
        else if (!strcmp(k, "jit")) {
            if (!rm_strcasecmp(v, "off") || !strcmp(v, "0")) mf->jit = 0;
            else if (!rm_strcasecmp(v, "on") || !strcmp(v, "1")) mf->jit = 1;
            else if (!rm_strcasecmp(v, "auto")) mf->jit = 2;
            else { snprintf(err, errsz, "bad jit '%s' (auto/on/off)", v); free(buf); return -1; }
        }
        // permissions and unknown [mod] keys: accepted/ignored (trust model: no permission gating; forward-compatible metadata)
    }
    free(buf);
    if (!mf->id[0]) { snprintf(err, errsz, "missing id"); return -1; }
    if (!game_seen) { snprintf(err, errsz, "missing required field 'game'"); return -1; }
    if (!version_seen || !mf->version[0]) { snprintf(err, errsz, "missing required field 'version'"); return -1; }
    if (ver_parse(mf->version, &(RmVer){0}) != 0) { snprintf(err, errsz, "invalid version '%s' (use MAJOR.MINOR.PATCH[-pre])", mf->version); return -1; }
    if (mf->memory_max && mf->memory_max < 64 * 1024) mf->memory_max = 64 * 1024;
    if (mf->memory_max > 256ull * 1024 * 1024) mf->memory_max = 256ull * 1024 * 1024;
    return 0;
}

// AOT: an arch-specific .aot (aot_x86_64/aot_aarch64, or a single-arch generic aot) is preferred on its host arch;
// otherwise fall back to the portable .wasm. AOT is compiled by wamrc 2.3.0 for the same WAMR version/ABI.
static const char *wasm_select(const RmManifest *mf, int *is_aot) {
    if (is_aot) *is_aot = 0;
#if defined(__x86_64__) || defined(_M_X64)
    if (mf->aot_x86_64[0]) { if (is_aot) *is_aot = 1; return mf->aot_x86_64; }
#elif defined(__aarch64__) || defined(_M_ARM64)
    if (mf->aot_aarch64[0]) { if (is_aot) *is_aot = 1; return mf->aot_aarch64; }
#endif
    if (mf->aot[0]) { if (is_aot) *is_aot = 1; return mf->aot; }
    if (mf->wasm[0]) return mf->wasm;
    return NULL;
}
static int check_modfile(const char *dir, const char *rel, char *err, size_t errsz) {
    if (strchr(rel, '/') || strchr(rel, '\\') || strstr(rel, "..")) { snprintf(err, errsz, "invalid module path '%s'", rel); return -1; }
    char lp[PATH_MAX];
    snprintf(lp, sizeof lp, "%s/%s", dir, rel);
    struct stat st;
    if (stat(lp, &st) != 0 || !S_ISREG(st.st_mode)) { snprintf(err, errsz, "missing %s", rel); return -1; }
    return 0;
}

static int parse_mod(const char *id, RmManifest *mf, char *err, size_t errsz) {
    char dir[PATH_MAX], path[PATH_MAX];
    snprintf(dir, sizeof dir, "%s/%s", H->dir, id);
    snprintf(path, sizeof path, "%s/mod.ini", dir);
    if (parse_manifest(path, mf, err, errsz) != 0) return -1;
    if (strcmp(mf->id, id)) { snprintf(err, errsz, "manifest id '%s' does not match folder", mf->id); return -1; }
    if (strcmp(mf->kind, "lua") && strcmp(mf->kind, "native") && strcmp(mf->kind, "wasm")) {
        snprintf(err, errsz, "unknown kind '%s' (lua|native|wasm)", mf->kind);
        return -1;
    }
    if (mf->api != RM_API_VERSION) { snprintf(err, errsz, "api %u, host supports %u", mf->api, RM_API_VERSION); return -1; }
    if (strcmp(mf->engine, "auto") && strcmp(mf->engine, "luajit") && strcmp(mf->engine, "lua54")) { snprintf(err, errsz, "unknown engine '%s'", mf->engine); return -1; }
    if (!strcmp(mf->kind, "lua")) {
        if (!mf->lua[0] || strchr(mf->lua, '/') || strchr(mf->lua, '\\') || strstr(mf->lua, "..")) { snprintf(err, errsz, "invalid lua entry path"); return -1; }
        char lp[PATH_MAX];
        snprintf(lp, sizeof lp, "%s/%s", dir, mf->lua);
        struct stat st;
        if (stat(lp, &st) != 0 || !S_ISREG(st.st_mode)) { snprintf(err, errsz, "missing %s", mf->lua); return -1; }
    } else if (!strcmp(mf->kind, "native")) {
        if (!mf->native[0]) {
            const char *key = native_host_key();
            snprintf(err, errsz, "missing native entry (native%s%s)", key ? " or " : "", key ? key : "");
            return -1;
        }
        if (strchr(mf->native, '/') || strchr(mf->native, '\\') || strstr(mf->native, "..")) { snprintf(err, errsz, "invalid native library path"); return -1; }
        char lp[PATH_MAX];
        snprintf(lp, sizeof lp, "%s/%s", dir, mf->native);
        struct stat st;
        if (stat(lp, &st) != 0 || !S_ISREG(st.st_mode)) { snprintf(err, errsz, "missing %s", mf->native); return -1; }
    } else {
        if (!wasm_select(mf, NULL)) { snprintf(err, errsz, "wasm or aot module required (wasm= / aot= / aot_x86_64= / aot_aarch64=)"); return -1; }
        const char *rels[4] = {mf->wasm, mf->aot, mf->aot_x86_64, mf->aot_aarch64};
        for (int i = 0; i < 4; i++)
            if (rels[i][0] && check_modfile(dir, rels[i], err, errsz) != 0) return -1;
    }
    return 0;
}

// ----------------------------------------------------------------------------- native (B layer) loading

#if RM_NATIVE_DESKTOP
#ifdef _WIN32
static void *native_open_lib(const char *path) { return (void *)LoadLibraryA(path); }
static void *native_sym(void *lib, const char *name) { return lib ? (void *)GetProcAddress((HMODULE)lib, name) : NULL; }
static void native_close_lib(void *lib) { if (lib) FreeLibrary((HMODULE)lib); }
static const char *native_dl_error(void) { return "LoadLibrary failed (see GetLastError)"; }
#else
#if defined(__ANDROID__)
#include <SDL3/SDL_system.h>
#include <fcntl.h>
#include <unistd.h>
// Android cannot map code from the user-selected external files folder.
// Only stage the native entry already selected by the Runtime Mods loader.
static _Thread_local char native_error[256];
static void *native_open_lib(const char *path) {
    native_error[0] = 0;
    const char *root = SDL_GetAndroidInternalStoragePath();
    char tmp[PATH_MAX];
    if (!root || !*root || (unsigned)snprintf(tmp, sizeof tmp, "%s/rmod-XXXXXX", root) >= sizeof tmp) {
        snprintf(native_error, sizeof native_error, "no private Android files path");
        return NULL;
    }
    int src = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    struct stat st;
    if (src < 0 || fstat(src, &st) || !S_ISREG(st.st_mode) || st.st_size <= 0) {
        if (src >= 0) close(src);
        snprintf(native_error, sizeof native_error, "cannot read native mod file");
        return NULL;
    }
    void *lib = NULL;
    int fd = mkstemp(tmp);
    if (fd < 0) goto fail;
    // Mark read-only before copying. Only this already-open fd can write.
    if (fchmod(fd, S_IRUSR)) goto fail;
    char buf[16384];
    for (off_t left = st.st_size; left > 0;) {
        ssize_t n = read(src, buf, left > (off_t)sizeof buf ? sizeof buf : (size_t)left);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) { if (!n) errno = EIO; goto fail; }
        for (ssize_t i = 0; i < n;) {
            ssize_t sent = write(fd, buf + i, n - i);
            if (sent < 0 && errno == EINTR) continue;
            if (sent <= 0) { if (!sent) errno = EIO; goto fail; }
            i += sent;
        }
        left -= n;
    }
    close(src);
    if (close(fd)) {
        snprintf(native_error, sizeof native_error, "close private native file: %s", strerror(errno));
    } else {
        lib = dlopen(tmp, RTLD_NOW | RTLD_LOCAL);
        if (!lib) {
            const char *msg = dlerror();
            snprintf(native_error, sizeof native_error, "%s", msg ? msg : "dlopen failed");
        }
    }
    unlink(tmp);
    return lib;
fail:
    snprintf(native_error, sizeof native_error, "stage private native file: %s", strerror(errno));
    if (fd >= 0) { close(fd); unlink(tmp); }
    close(src);
    return NULL;
}
static const char *native_dl_error(void) { return native_error; }
#else
static void *native_open_lib(const char *path) { return dlopen(path, RTLD_NOW | RTLD_LOCAL); }
static const char *native_dl_error(void) { const char *e = dlerror(); return e ? e : "dlopen failed"; }
#endif

static void *native_sym(void *lib, const char *name) { return lib ? dlsym(lib, name) : NULL; }
static void native_close_lib(void *lib) { if (lib) dlclose(lib); }
#endif

// v13 view: exact 944-byte RmHostApi layout before v15/v16/v17 inserted 6 pointers in the middle. Built from the
// v17 table by segment copies (compile-time offset asserts below); old mods (e.g. ones that only know v13) receive it.
typedef struct { uint8_t bytes[944]; } RmHostApiV13;
_Static_assert(sizeof(RmHostApi) == 992, "v17 RmHostApi size changed; update views/tests");
_Static_assert(offsetof(RmHostApi, call_next) == 176 && offsetof(RmHostApi, data_delete) == 600 &&
               offsetof(RmHostApi, guest_scan) == 912, "v17 layout changed; update v13/v17 views");
static void build_api_v13(const RmHostApi *src, RmHostApiV13 *out) {
    memset(out, 0, sizeof *out);
    memcpy(out->bytes + 0, (const uint8_t *)src + 0, 168);     // up to before call_next (skips hit_context at 168)
    memcpy(out->bytes + 168, (const uint8_t *)src + 176, 392); // call_next .. data_write (skips shared_* at 568)
    memcpy(out->bytes + 560, (const uint8_t *)src + 600, 304); // data_delete .. guest_exec (skips guest_call_fp at 904)
    memcpy(out->bytes + 864, (const uint8_t *)src + 912, 80);  // guest_scan .. end
    uint32_t size = 944, version = 13;
    memcpy(out->bytes + 0, &size, 4);
    memcpy(out->bytes + 4, &version, 4);
}

// Compatibility views supported by this host. v17 is the current table; v13 is the legacy view. Future append-only
// versions extend the table at the end: a vN view is the prefix of the newest table, and older views stay here.
// Host-visible state a failed rmod_init may have created. v17 -> v13 fallback is only retried when the failed
// attempt left none: otherwise a mod that registered callbacks/hooks before rejecting the ABI would get duplicate
// registrations (or guest allocations) on the second attempt. Declared ranges avoid the failed attempt entirely.
static long native_registration_count(void) {
    return (long)H->nhooks + H->ninsns + H->nsettings + H->npanels + H->nevents + H->npatches + H->nconflicts +
           H->nguest_blocks + guest_slot_count;
}

static void *make_native_api_view(RmMod *m, uint32_t version) {
    if (version == 17) {
        RmHostApi *api = malloc(sizeof *api);
        if (!api) return NULL;
        *api = g_native_api;
        api->version = 17, api->size = (uint32_t)sizeof *api, api->ctx = m;
        return api;
    }
    if (version == 13) {
        RmHostApiV13 *v = malloc(sizeof *v);
        if (!v) return NULL;
        build_api_v13(&g_native_api, v);
        void *ctx = m;
        memcpy(v->bytes + 8, &ctx, sizeof ctx);  // ctx is at offset 8 in both v13 and v17
        return v;
    }
    return NULL;
}

static int init_native(RmMod *m, char *err, size_t errsz) {
    typedef int (*RmInitFn)(const RmHostApi *);
    typedef void (*RmShutdownFn)(void);
    typedef const char *(*RmErrFn)(void);
    typedef uint32_t (*RmAbiFn)(void);
    void *lib = native_open_lib(m->native_path);
    if (!lib) { snprintf(err, errsz, "cannot load %s: %s", m->native_path, native_dl_error()); return -1; }
    RmInitFn init = (RmInitFn)native_sym(lib, "rmod_init");
    if (!init) { snprintf(err, errsz, "missing export rmod_init in %s", m->native_path); native_close_lib(lib); return -1; }
    RmErrFn ef = (RmErrFn)native_sym(lib, "rmod_last_error");
    // Declared range: exports win over mod.ini; both 0 = unspecified (legacy behavior: v17 then v13 fallback).
    RmAbiFn fmin = (RmAbiFn)native_sym(lib, "rmod_abi_min"), fmax = (RmAbiFn)native_sym(lib, "rmod_abi_max");
    uint32_t req_min = 0, req_max = 0;
    if (fmin && fmax) { req_min = fmin(); req_max = fmax(); }
    else if (m->native_abi_min || m->native_abi_max) { req_min = m->native_abi_min; req_max = m->native_abi_max; }
    if (req_min && !req_max) req_max = req_min;
    if (req_max && !req_min) req_min = req_max;
    if (req_min > req_max) { snprintf(err, errsz, "bad native ABI range v%u..v%u", req_min, req_max); native_close_lib(lib); return -1; }
    uint32_t cand[2] = {17, 13};
    int ncand = 0;
    if (req_min || req_max) {
        if (req_max >= 17 && req_min <= 17) cand[ncand++] = 17;
        if (req_max >= 13 && req_min <= 13) cand[ncand++] = 13;
        if (!ncand) {
            snprintf(err, errsz, "no compatible native ABI: mod needs v%u..v%u, host supports v13 and v17", req_min, req_max);
            native_close_lib(lib); return -1;
        }
    } else { cand[0] = 17, cand[1] = 13, ncand = 2; }
    const char *last = NULL;
    for (int i = 0; i < ncand; i++) {
        void *api = make_native_api_view(m, cand[i]);
        if (!api) { snprintf(err, errsz, "out of memory"); native_close_lib(lib); return -1; }
        m->native_lib = lib;
        m->native_api = api;
        long effects_before = native_registration_count();
        RmMod *prev_run = (RmMod *)g_native_running;
        g_native_running = m;
        int rc = init((const RmHostApi *)api);
        g_native_running = prev_run;
        if (rc == 0) {
            m->native_shutdown = (RmShutdownFn)native_sym(lib, "rmod_shutdown");
            m->native_abi_version = cand[i];
            LOG("[rm] %s: native ABI v%u (size=%u%s)\n", m->id, cand[i], cand[i] == 17 ? 992u : 944u,
                req_min ? " declared" : "");
            return 0;
        }
        last = ef ? ef() : NULL;
        long effects_after = native_registration_count();
        guest_slots_close(m);
        free(api);
        m->native_lib = NULL;
        m->native_api = NULL;
        if (i + 1 < ncand && effects_after != effects_before) {
            snprintf(err, errsz, "init failed after registering host state; not retrying older ABI "
                                 "(declare native_abi_min/max or make failed rmod_init side-effect-free): %s",
                     (last && *last) ? last : "rmod_init returned an error");
            native_close_lib(lib);
            return -1;
        }
    }
    snprintf(err, errsz, "%s", (last && *last) ? last : "rmod_init returned an error");
    native_close_lib(lib);
    return -1;
}

static void close_native(RmMod *m) {
    if (m->native_lib && m->native_shutdown) {
        RmMod *prev_run = (RmMod *)g_native_running;
        g_native_running = m;
        m->native_shutdown();
        g_native_running = prev_run;
    }
    guest_slots_close(m);
    if (m->native_lib) native_close_lib(m->native_lib);
    free(m->native_api);
    m->native_lib = NULL;
    m->native_api = NULL;
    m->native_shutdown = NULL;
}
#else
static int init_native(RmMod *m, char *err, size_t errsz) {
    (void)m;
    snprintf(err, errsz, "native mods (kind=native) are not supported on this build (OHOS; use Lua or WASM)");
    return -1;
}
static void close_native(RmMod *m) { (void)m; }
#endif

// ----------------------------------------------------------------------------- init / rollback / resolution

static void remove_mod_bits(RmMod *m) {
    remove_mod_insns(m);
    remove_mod_ui(m);
    for (int i = 0; i < H->nhooks; i++) {
        RmHook *hk = H->hooks[i];
        if (hk->active && hk->mod == m) {
            hk->active = 0;
            fnhook_rm_update(hk->addr);
        }
    }
}

static void rollback_mod(RmMod *m) {
    if (m->rollback_done) return;
    m->rollback_done = 1;
    for (int i = 0; i < H->nsettings; i++)
        if (H->settings[i]->mod == m) H->settings[i]->active = 0;
    remove_mod_bits(m);
    for (int i = 0; i < H->nevents; i++)
        if (H->events[i]->mod == m) H->events[i]->active = 0;
    remove_mod_patches(m);
    rm_host_claims_release(m);
    rm_host_instances_release(m);
    m->active = 0;
}

static int init_mod(const char *id, const RmManifest *mf, char *err, size_t errsz) {
    RmMod *m = vec_new((void ***)&H->mods, &H->nmods, &H->cap_mods, sizeof *m);
    if (!m) { snprintf(err, errsz, "out of memory"); return -1; }
    m->host = H;
    snprintf(m->id, sizeof m->id, "%s", id);
    snprintf(m->name, sizeof m->name, "%s", mf->name[0] ? mf->name : id);
    snprintf(m->version, sizeof m->version, "%s", mf->version);
    snprintf(m->dir, sizeof m->dir, "%s/%s", H->dir, id);
    m->is_native = !strcmp(mf->kind, "native");
    m->is_wasm = !strcmp(mf->kind, "wasm");
    if (m->is_native) {
        snprintf(m->native_path, sizeof m->native_path, "%s/%s", m->dir, mf->native);
        m->native_abi_min = mf->native_abi_min;
        m->native_abi_max = mf->native_abi_max;
    }
    else if (m->is_wasm) {
        int aot = 0;
        const char *sel = wasm_select(mf, &aot);
        m->wasm_aot = aot;
        snprintf(m->wasm_path, sizeof m->wasm_path, "%s/%s", m->dir, sel ? sel : mf->wasm);
    } else snprintf(m->lua_path, sizeof m->lua_path, "%s/%s", m->dir, mf->lua);
    snprintf(m->engine, sizeof m->engine, "%s", mf->engine);
    m->jit = mf->jit;
    m->memory_max = mf->memory_max;
    m->instruction_limit = mf->instruction_limit;
    m->timeout_ms = mf->timeout_ms;
    load_locales(m);
    int rc = m->is_native ? init_native(m, err, errsz) : m->is_wasm ? rm_wasm_init(m, err, errsz) : rm_lua_init(m, err, errsz);
    if (rc != 0) {
        m->failed = 1;
        rollback_mod(m);
        free_locales(m);
        return -1;
    }
    apply_config(m);
    m->active = 1;
    if (m->is_native)
        LOG("[rm] loaded %s (%s %s) kind=native\n", m->id, m->name, m->version);
    else if (m->is_wasm)
        LOG("[rm] loaded %s (%s %s) kind=wasm backend=%s\n", m->id, m->name, m->version, m->wasm_aot ? "aot" : "wasm");
    else
        LOG("[rm] loaded %s (%s %s) kind=lua backend=%s jit=%s\n", m->id, m->name, m->version, rm_lua_backend_name(),
            !strcmp(rm_lua_backend_name(), "luajit") ? ((m->jit == 0) ? "off" : "on") : "n/a");
    return 0;
}

static int find_plan(RmManifest *plans, int n, const char *id) {
    for (int i = 0; i < n; i++)
        if (!strcmp(plans[i].id, id)) return i;
    return -1;
}

enum { PLAN_PENDING = 0, PLAN_LOADED = 1, PLAN_FAILED = 2 };

static void fail_plan(RmManifest *plans, int i, int *state, const char *fmt, ...) {
    if (state[i] == PLAN_FAILED) return;
    state[i] = PLAN_FAILED;
    char msg[300];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    set_init_error("%s: %s", plans[i].id, msg);
}

static void load_plans(RmManifest *plans, int n) {
    int *state = calloc((size_t)(n ? n : 1), sizeof *state);
    if (!state) { set_init_error("out of memory"); return; }
    for (int i = 0; i < n; i++) state[i] = PLAN_PENDING;

    // 1. validate declared dependencies: presence, version ranges, conflicts (optional present must match too)
    for (int i = 0; i < n; i++) {
        if (state[i] == PLAN_FAILED) continue;
        for (int d = 0; d < plans[i].ndeps; d++) {
            RmDep *dep = &plans[i].deps[d];
            int di = find_plan(plans, n, dep->id);
            if (di == i) {
                fail_plan(plans, i, state, dep->kind == RM_DEP_CONFLICT ? "conflicts with itself" : "depends on itself");
                break;
            }
            if (dep->kind == RM_DEP_REQUIRED) {
                if (di < 0) {
                    RmKnown *k = known_find(dep->id);
                    fail_plan(plans, i, state, "required dependency '%s' %s", dep->id,
                              k && k->boot_enabled ? "failed to load (manifest error)" : "is not enabled");
                    break;
                }
                char rerr[160];
                int ok = range_satisfies(plans[di].version, dep->range, rerr, sizeof rerr);
                if (ok != 1) {
                    fail_plan(plans, i, state, "requires %s %s, found %s", dep->id, dep->range, plans[di].version);
                    break;
                }
            } else if (dep->kind == RM_DEP_OPTIONAL) {
                if (di >= 0) {
                    char rerr[160];
                    int ok = range_satisfies(plans[di].version, dep->range, rerr, sizeof rerr);
                    if (ok != 1) {
                        fail_plan(plans, i, state, "optional dependency %s %s, found %s", dep->id, dep->range, plans[di].version);
                        break;
                    }
                }
            } else {  // conflict
                if (di >= 0) {
                    char rerr[160];
                    int ok = range_satisfies(plans[di].version, dep->range, rerr, sizeof rerr);
                    if (ok == 1) {
                        fail_plan(plans, i, state, "conflicts with %s %s", dep->id, plans[di].version);
                        break;
                    }
                }
            }
        }
    }

    // 2. dependency/load-order resolution: required deps first, optional deps and [load_order] when present
    for (;;) {
        int progress = 0;
        for (int i = 0; i < n; i++) {
            if (state[i] != PLAN_PENDING) continue;
            for (int d = 0; d < plans[i].ndeps; d++) {
                RmDep *dep = &plans[i].deps[d];
                if (dep->kind != RM_DEP_REQUIRED) continue;
                int di = find_plan(plans, n, dep->id);
                if (di < 0 || state[di] == PLAN_FAILED) {
                    fail_plan(plans, i, state, "required dependency '%s' failed to load", dep->id);
                    progress = 1;
                    break;
                }
            }
        }
        if (progress) continue;
        int pick = -1;
        for (int i = 0; i < n; i++) {
            if (state[i] != PLAN_PENDING) continue;
            int wait = 0;
            for (int d = 0; d < plans[i].ndeps && !wait; d++) {
                RmDep *dep = &plans[i].deps[d];
                if (dep->kind == RM_DEP_CONFLICT) continue;
                int di = find_plan(plans, n, dep->id);
                if (di >= 0 && di != i && state[di] == PLAN_PENDING) wait = 1;
            }
            for (int k = 0; k < plans[i].nafter && !wait; k++) {
                int di = find_plan(plans, n, plans[i].after[k]);
                if (di >= 0 && di != i && state[di] == PLAN_PENDING) wait = 1;
            }
            for (int j = 0; j < n && !wait; j++) {
                if (j == i || state[j] != PLAN_PENDING) continue;
                for (int k = 0; k < plans[j].nbefore; k++)
                    if (!strcmp(plans[j].before[k], plans[i].id)) { wait = 1; break; }
            }
            if (!wait) { pick = i; break; }
        }
        if (pick < 0) {
            char cyc[400] = "";
            for (int i = 0; i < n; i++)
                if (state[i] == PLAN_PENDING) {
                    if (strlen(cyc) + strlen(plans[i].id) + 3 < sizeof cyc) {
                        if (cyc[0]) strcat(cyc, ", ");
                        strcat(cyc, plans[i].id);
                    }
                }
            for (int i = 0; i < n; i++)
                if (state[i] == PLAN_PENDING) fail_plan(plans, i, state, "dependency/load-order cycle among: %s", cyc);
            break;
        }
        char ierr[400] = "";
        if (init_mod(plans[pick].id, &plans[pick], ierr, sizeof ierr) != 0) {
            state[pick] = PLAN_FAILED;
            set_init_error("%s: init error: %.300s", plans[pick].id, ierr);
            H->nfailed--;  // the failed RmMod itself is counted by runtime_mods_failed_count
        } else {
            state[pick] = PLAN_LOADED;
        }
    }
    free(state);
}

static int known_add(const char *id, int enabled) {
    RmKnown *k = vec_new((void ***)&H->known, &H->nknown, &H->cap_known, sizeof *k);
    if (!k) { set_init_error("out of memory"); return 0; }
    snprintf(k->id, sizeof k->id, "%s", id);
    snprintf(k->name, sizeof k->name, "%s", id);
    k->enabled = k->boot_enabled = enabled;
    return 1;
}

static int known_cmp(const void *a, const void *b) {
    return strcmp((*(RmKnown *const *)a)->id, (*(RmKnown *const *)b)->id);
}

static void known_manifest(RmKnown *k, RmManifest *mf) {
    char err[360] = "";
    if (k->boot_enabled) {
        k->failed = parse_mod(k->id, mf, err, sizeof err) != 0;
        if (k->failed) set_init_error("%s: %.300s", k->id, err);
        else H->nplans++;
    } else {
        char path[PATH_MAX];
        snprintf(path, sizeof path, "%s/%s/mod.ini", H->dir, k->id);
        parse_manifest(path, mf, err, sizeof err);
    }
    if (mf->name[0]) snprintf(k->name, sizeof k->name, "%s", mf->name);
    snprintf(k->kind, sizeof k->kind, "%s", (mf->kind[0] && !err[0]) ? mf->kind : "?");
    for (int i = 0; i < mf->ndeps; i++) {
        const char *kind = mf->deps[i].kind == RM_DEP_REQUIRED ? "requires " : mf->deps[i].kind == RM_DEP_OPTIONAL ? "optional " : "conflicts ";
        size_t n = strlen(k->deps);
        if (n + 1 < sizeof k->deps)
            snprintf(k->deps + n, sizeof k->deps - n, "%s%s%s %s", n ? "; " : "", kind, mf->deps[i].id, mf->deps[i].range);
    }
}

const char *runtime_mods_dir(void) {
    const char *e = getenv("MHGU_RUNTIME_MODS_DIR");
    return (e && *e) ? e : "runtime_mods";
}

void runtime_mods_make_dir(void) {
    const char *d = runtime_mods_dir();
    if (rm_mkdir(d) != 0 && errno != EEXIST) LOG("[rm] cannot create %s: %s\n", d, strerror(errno));
}

#ifdef __ANDROID__
#define RM_AUTO_ENABLE 1
#else
#define RM_AUTO_ENABLE 0
#endif

// Forge asks for RomFS layers before runtime_mods_init. Share one snapshot, but don't run mod code until init.
void runtime_mods_scan(int auto_enable) {
    if (H->dir[0]) return;
    memset(H, 0, sizeof *H);
    H->auto_enable = auto_enable;
    if (snprintf(H->dir, sizeof H->dir, "%s", runtime_mods_dir()) >= PATH_MAX - 64) {
        set_init_error("runtime mods path too long");
        return;
    }
    char path[PATH_MAX];
    snprintf(path, sizeof path, "%s/enabled.txt", H->dir);
    struct stat st;
    if (!auto_enable && stat(path, &st) != 0 && errno == ENOENT) return;
    char *list = read_enabled(path);
    if (!list) { set_init_error("cannot read %s", path); return; }
    for (char *save = NULL, *line = strtok_r(list, "\r\n", &save); line; line = strtok_r(NULL, "\r\n", &save)) {
        char id[64]; int off;
        enabled_entry(line, id, &off);
        if (!*id || (off && !auto_enable)) continue;
        if (!name_ok(id) || !strcmp(id, ".") || !strcmp(id, "..")) { set_init_error("bad mod name in enabled.txt: %s", id); continue; }
        RmKnown *k = known_find(id);
        if (k) {
            if (off) k->enabled = k->boot_enabled = 0;
            else if (k->boot_enabled) set_init_error("duplicate mod id in enabled.txt: %s", id);
            continue;
        }
        snprintf(path, sizeof path, "%s/%s", H->dir, id);
        if (stat(path, &st) != 0 || !S_ISDIR(st.st_mode)) {
            if (!off) set_init_error("enabled mod folder not found: %s", id);
            continue;
        }
        if (!known_add(id, !off)) { free(list); return; }
    }
    free(list);

    // Keep user order first, then new folders in name order. Never rewrite the list just for discovery.
    int listed = H->nknown;
    DIR *d = opendir(H->dir);
    if (d) {
        struct dirent *e;
        while ((e = readdir(d))) {
            const char *id = e->d_name;
            if (*id == '.' || !name_ok(id) || !strcmp(id, "shared") || known_find(id)) continue;
            snprintf(path, sizeof path, "%s/%s/mod.ini", H->dir, id);
            if (stat(path, &st) == 0 && S_ISREG(st.st_mode) && !known_add(id, auto_enable)) break;
        }
        closedir(d);
    }
    if (H->nknown - listed > 1)
        qsort(H->known + listed, (size_t)(H->nknown - listed), sizeof *H->known, known_cmp);
    if (!H->nknown) return;
    int enabled = 0;
    for (int i = 0; i < H->nknown; i++) enabled += H->known[i]->boot_enabled;
    H->plans = calloc((size_t)enabled + 1, sizeof *H->plans);  // one scratch slot for disabled entries
    if (!H->plans) { set_init_error("out of memory"); return; }
    for (int i = 0; i < H->nknown; i++) known_manifest(H->known[i], &H->plans[H->nplans]);
}

int runtime_mods_romfs_layers(const char **out, int max) {
    runtime_mods_scan(RM_AUTO_ENABLE);
    if (!H->initialized && !H->plans) return 0;
    int n = 0;
    for (int i = 0; i < H->nknown && n < max; i++) {
        RmKnown *k = H->known[i];
        if (!k->boot_enabled || (H->auto_enable && k->failed) || strstr(k->id, "..")) continue;
        char path[PATH_MAX];
        snprintf(path, sizeof path, "%s/%s/romfs", H->dir, k->id);
        struct stat st;
        if (stat(path, &st) || !S_ISDIR(st.st_mode)) continue;
        out[n] = strdup(path);
        if (!out[n]) { set_error("out of memory"); break; }
        n++;
        LOG("[mods] runtime mod %s: romfs %s\n", k->id, path);
    }
    return n;
}

void runtime_mods_init(const char *port_version) {
    if (H->initialized) return;
    runtime_mods_scan(RM_AUTO_ENABLE);
    g_interp_insn_hook = NULL;
    g_interp_insn_after = NULL;
    g_interp_insn_need_interp = NULL;
    init_points(port_version);
    init_native_api();
    rm_ui_bind(&g_ui_ops);
    H->initialized = 1;
    H->active = 1;
    if (H->track_enabled) {
        fnhook_rm_update(H->track_hit_addr);
        fnhook_rm_update(H->track_damage_addr);
        fnhook_rm_update(H->track_apply_addr);
        fnhook_rm_update(H->track_update_addr);
    }
    load_plans(H->plans, H->nplans);
    free(H->plans);
    H->plans = NULL;
    for (int i = 0; i < H->nknown; i++) {
        RmKnown *k = H->known[i];
        k->failed = k->boot_enabled && !rm_host_mod_loaded(NULL, k->id);
    }
    LOG("[rm] Runtime Mods: %d loaded, %d failed (Lua %s%s)\n", runtime_mods_loaded_count(), runtime_mods_failed_count(),
        rm_lua_backend_name(), RM_NATIVE_DESKTOP ? " + native" : "");
}

void runtime_mods_shutdown(void) {
    if (!H->dir[0]) return;
    free(H->plans);
    H->plans = NULL;
    for (int i = 0; i < H->nmods; i++) {
        RmMod *m = H->mods[i];
        if (m->active || m->failed) {
            remove_mod_bits(m);
            remove_mod_patches(m);
            if (m->is_native) close_native(m);
            else if (m->is_wasm) rm_wasm_close(m);
            else if (m->lua_priv) rm_lua_close(m);
            free_locales(m);
        }
    }
    // Free every dynamic vector (P3.4 leak hygiene / valgrind attribution). Handles are invalid after shutdown.
    for (int i = 0; i < H->nmods; i++) {
        RmMod *m = H->mods[i];
        if (m->active || m->failed) {
            remove_mod_bits(m);
            remove_mod_patches(m);
        }
        if (!m->is_native || m->native_lib) close_native(m);
        if (m->is_wasm && m->wasm_priv) rm_wasm_close(m);
        if (!m->is_native && !m->is_wasm && m->lua_priv) rm_lua_close(m);
        free_locales(m);
        free(m);
    }
    free(H->mods); H->mods = NULL; H->nmods = H->cap_mods = 0;
    for (int i = 0; i < H->nsettings; i++) free(H->settings[i]);
    free(H->settings); H->settings = NULL; H->nsettings = H->cap_settings = 0;
    for (int i = 0; i < H->nhooks; i++) free(H->hooks[i]);
    free(H->hooks); H->hooks = NULL; H->nhooks = H->cap_hooks = 0;
    for (int i = 0; i < H->ninsns; i++) free(H->insns[i]);
    free(H->insns); H->insns = NULL; H->ninsns = H->cap_insns = 0;
    for (int i = 0; i < H->npanels; i++) free(H->panels[i]);
    free(H->panels); H->panels = NULL; H->npanels = H->cap_panels = 0;
    for (int i = 0; i < H->nevents; i++) free(H->events[i]);
    free(H->events); H->events = NULL; H->nevents = H->cap_events = 0;
    for (int i = 0; i < H->nknown; i++) free(H->known[i]);
    free(H->known); H->known = NULL; H->nknown = H->cap_known = 0;
    for (int i = 0; i < H->npatches; i++) free(H->patches[i]);
    free(H->patches); H->patches = NULL; H->npatches = H->cap_patches = 0;
    free(H->patch_orig); H->patch_orig = NULL; H->npatch_orig = H->cap_patch_orig = 0;
    for (int i = 0; i < H->nconflicts; i++) free(H->conflicts[i]);
    free(H->conflicts); H->conflicts = NULL; H->nconflicts = H->cap_conflicts = 0;
    free(H->guest_blocks); H->guest_blocks = NULL; H->nguest_blocks = H->cap_guest_blocks = 0;
    for (int i = 0; i < H->nclaims; i++) free(H->claims[i].json);
    free(H->claims); H->claims = NULL; H->nclaims = H->cap_claims = 0;
    for (int i = 0; i < H->ninstances; i++) free(H->instances[i].json);
    free(H->instances); H->instances = NULL; H->ninstances = H->cap_instances = 0; H->next_instance_id = 0;
    H->q_count = H->q_head = 0;
    H->active = 0;
    H->initialized = 0;
    g_interp_insn_hook = NULL;
    g_interp_insn_after = NULL;
    g_interp_insn_need_interp = NULL;
    rm_ui_draw_bind(NULL);
    rm_ui_textures_reset();
    rm_ui_bind(NULL);
    H->dir[0] = 0;
}

int rm_host_keybind_get(const char *row, char *out, int outsz) { return host_input_bind_get(row, out, outsz); }
int rm_host_keybind_mod(const char *row, char *out, int outsz) { return host_input_bind_mod(row, out, outsz); }
int rm_host_keybind_set(const char *row, const char *text) { return host_input_bind_set(row, text); }

// ---- P4.3 input snapshot / queries (Forge forge_input_* parity starter) ------------------------------------------
static const struct { const char *name; int code; } rm_pad_names[] = {
    {"Pad A", 0x2000}, {"Pad B", 0x2001}, {"Pad X", 0x2002}, {"Pad Y", 0x2003},
    {"Pad L", 0x2009}, {"Pad R", 0x200A}, {"Pad ZL", 0x2040}, {"Pad ZR", 0x2041},
    {"Pad LStick", 0x2007}, {"Pad RStick", 0x2008}, {"Pad Plus", 0x2006}, {"Pad Minus", 0x2004},
    {"Pad Up", 0x200B}, {"Pad Down", 0x200C}, {"Pad Left", 0x200D}, {"Pad Right", 0x200E},
};
static const char *rm_pad_name(int code) {
    for (size_t i = 0; i < sizeof rm_pad_names / sizeof *rm_pad_names; i++)
        if (rm_pad_names[i].code == code) return rm_pad_names[i].name;
    return NULL;
}
int rm_host_input_code(const char *name) {
    if (!name || !*name) return 0;
    for (size_t i = 0; i < sizeof rm_pad_names / sizeof *rm_pad_names; i++)
        if (!strcmp(rm_pad_names[i].name, name)) return rm_pad_names[i].code;
    return host_input_key_code(name);
}
static int input_snap_has(const int *codes, int n, int code) {
    for (int i = 0; i < n; i++) if (codes[i] == code) return 1;
    return 0;
}
int rm_host_input_down(int code) { return input_snap_has(H->input_codes, H->ninput, code); }
int rm_host_input_pressed(int code) { return input_snap_has(H->input_codes, H->ninput, code) && !input_snap_has(H->input_prev, H->nprev, code); }
int rm_host_input_released(int code) { return !input_snap_has(H->input_codes, H->ninput, code) && input_snap_has(H->input_prev, H->nprev, code); }
int rm_host_input_key_pressed(char *out, int outsz) {
    if (!H->input_key || !out || outsz < 2) return 0;
    const char *n = rm_pad_name(H->input_key);
    if (!n) n = host_input_key_name(H->input_key);
    if (!n || !*n) return 0;
    snprintf(out, (size_t)outsz, "%s", n);
    return 1;
}
void rm_host_input_mouse(float *x, float *y, uint32_t *buttons, int *inside, float *dx, float *dy) {
    if (x) *x = H->mouse_x;
    if (y) *y = H->mouse_y;
    if (buttons) *buttons = H->mouse_buttons;
    if (inside) *inside = H->mouse_inside;
    if (dx) *dx = H->mouse_dx;
    if (dy) *dy = H->mouse_dy;
}
void rm_host_input_mouse_free(int v) { host_input_set_mouse_free(v != 0); }
int rm_host_input_mouse_free_state(void) { return host_input_mouse_free() ? 1 : 0; }
static float stick_norm(int32_t v) { float f = (float)v / 32767.0f; return f < -1.0f ? -1.0f : f > 1.0f ? 1.0f : f; }
void rm_host_input_sticks(float *lx, float *ly, float *rx, float *ry) {
    if (lx) *lx = H->stick_lx;
    if (ly) *ly = H->stick_ly;
    if (rx) *rx = H->stick_rx;
    if (ry) *ry = H->stick_ry;
}
int rm_host_input_touch(float *x, float *y) {
    if (!H->touch_down) return 0;
    if (x) *x = H->touch_x;
    if (y) *y = H->touch_y;
    return 1;
}
static void input_snapshot(void) {
    HostMouse m;
    memset(&m, 0, sizeof m);
    host_input_rm_mouse(&m);
    int32_t st[4] = {0, 0, 0, 0};
    forge_rm_input_sticks(st);
    H->stick_lx = stick_norm(st[0]); H->stick_ly = stick_norm(st[1]);
    H->stick_rx = stick_norm(st[2]); H->stick_ry = stick_norm(st[3]);
    float tx = 0, ty = 0;
    H->touch_down = forge_rm_input_touch(&tx, &ty);
    H->touch_x = tx; H->touch_y = ty;
    H->mouse_x = m.x; H->mouse_y = m.y; H->mouse_inside = m.inside ? 1 : 0;
    H->mouse_dx = m.dx; H->mouse_dy = m.dy;
    H->mouse_prev = H->mouse_buttons;
    H->mouse_buttons = m.buttons;
    H->input_key = host_input_rm_key_take();
    H->nprev = H->ninput;
    memcpy(H->input_prev, H->input_codes, sizeof H->input_codes);
    H->ninput = host_input_held(H->input_codes, (int)(sizeof H->input_codes / sizeof H->input_codes[0]));
    {   // merge scripted/control-file pad buttons so rm.input_* and style.commands see MHGU_CONTROL/MHGU_INPUT presses
        int extra[32];
        int cap = (int)(sizeof H->input_codes / sizeof H->input_codes[0]) - H->ninput;
        int en = cap > 0 ? host_input_scripted_held(extra, cap < (int)(sizeof extra / sizeof *extra) ? cap : (int)(sizeof extra / sizeof *extra)) : 0;
        for (int i = 0; i < en; i++) {
            int dup = 0;
            for (int j = 0; j < H->ninput; j++) if (H->input_codes[j] == extra[i]) { dup = 1; break; }
            if (!dup) H->input_codes[H->ninput++] = extra[i];
        }
    }
    if (H->ninput < 0) H->ninput = 0;
}

void runtime_mods_frame(float dt) {
    input_snapshot();
    if (!H->initialized || !H->active) return;
    int have_frame = 0;
    for (int i = 0; i < H->nevents; i++)
        if (H->events[i]->active && H->events[i]->mod->active && !H->events[i]->mod->hooks_disabled && !strcmp(H->events[i]->name, "host.frame")) {
            have_frame = 1;
            break;
        }
    if (have_frame) runtime_mods_events_emit("host.frame", (double)dt);
    if (H->q_count > 0) runtime_mods_events_drain();
}

// ----------------------------------------------------------------------------- introspection

// ---- M5-4: last NVN draw snapshot (cmdbuf.c draw_trace -> here; Lua rm.nvn_draw) -------------------------------
static RmNvnDrawInfo g_nvn_draw;
static RmNvnDrawInfo g_nvn_ring[RM_NVN_DRAW_RING];
static int g_nvn_ring_n, g_nvn_ring_next;
static uint32_t g_nvn_gen;
void rm_nvn_draw_note(const char *what, uint32_t lr, uint32_t count, uint64_t index_buffer,
                      const uint64_t *vb_addr, const uint64_t *vb_size, int vb_count) {
    if (vb_count < 0) vb_count = 0;
    if (vb_count > 8) vb_count = 8;
    RmNvnDrawInfo d;
    memset(&d, 0, sizeof d);
    if (what) snprintf(d.what, sizeof d.what, "%s", what);
    d.lr = lr, d.count = count, d.index_buffer = index_buffer, d.vb_count = (uint32_t)vb_count;
    for (int i = 0; i < 8; i++) {
        d.vb_addr[i] = i < vb_count ? vb_addr[i] : 0;
        d.vb_size[i] = i < vb_count ? vb_size[i] : 0;
    }
    d.generation = ++g_nvn_gen;
    g_nvn_draw = d;
    g_nvn_ring[g_nvn_ring_next] = d;
    g_nvn_ring_next = (g_nvn_ring_next + 1) % RM_NVN_DRAW_RING;
    if (g_nvn_ring_n < RM_NVN_DRAW_RING) g_nvn_ring_n++;
}
int rm_nvn_draw_get(RmNvnDrawInfo *out) {
    if (!out || !g_nvn_draw.generation) return 0;
    *out = g_nvn_draw;
    return 1;
}
int rm_nvn_draws(RmNvnDrawInfo *out, int max) {
    if (!out || max <= 0) return 0;
    if (max > RM_NVN_DRAW_RING) max = RM_NVN_DRAW_RING;
    if (max > g_nvn_ring_n) max = g_nvn_ring_n;
    for (int i = 0; i < max; i++) {
        int slot = (g_nvn_ring_next - 1 - i + RM_NVN_DRAW_RING) % RM_NVN_DRAW_RING;
        out[i] = g_nvn_ring[slot];
    }
    return max;
}
void rm_nvn_draw_clear(void) { memset(&g_nvn_draw, 0, sizeof g_nvn_draw); memset(g_nvn_ring, 0, sizeof g_nvn_ring); g_nvn_ring_n = g_nvn_ring_next = 0; g_nvn_gen = 0; }

int runtime_mods_loaded_count(void) {
    int n = 0;
    for (int i = 0; i < H->nmods; i++) if (H->mods[i]->active) n++;
    return n;
}
const char *runtime_mods_loaded_id(int index) {
    int n = 0;
    for (int i = 0; i < H->nmods; i++)
        if (H->mods[i]->active) {
            if (n == index) return H->mods[i]->id;
            n++;
        }
    return NULL;
}
int runtime_mods_failed_count(void) {
    int n = H->nfailed;
    for (int i = 0; i < H->nmods; i++) if (H->mods[i]->failed) n++;
    return n;
}
int runtime_mods_hook_count(void) {
    int n = 0;
    for (int i = 0; i < H->nhooks; i++) if (H->hooks[i]->active) n++;
    return n;
}
int runtime_mods_setting_count(void) {
    int n = 0;
    for (int i = 0; i < H->nsettings; i++) if (H->settings[i]->active) n++;
    return n;
}
int runtime_mods_event_count(void) {
    int n = 0;
    for (int i = 0; i < H->nevents; i++) if (H->events[i]->active) n++;
    return n;
}
int runtime_mods_conflicts_count(int kind) {
    int n = 0;
    for (int i = 0; i < H->nconflicts; i++)
        if (H->conflicts[i]->active && (kind == 0 || H->conflicts[i]->kind == kind)) n++;
    return n;
}
int runtime_mods_error_count(const char *mod_id) {
    for (int i = 0; i < H->nmods; i++)
        if (!strcmp(H->mods[i]->id, mod_id ? mod_id : "")) return H->mods[i]->error_count;
    return -1;
}

void runtime_mods_report(void) {
    if (!H->initialized) return;
    int loaded = runtime_mods_loaded_count(), failed = runtime_mods_failed_count();
    if (!loaded && !failed) return;
    LOG("[rm] runtime mods: %d loaded, %d failed\n", loaded, failed);
    for (int i = 0; i < H->nmods; i++) {
        RmMod *m = H->mods[i];
        if (m->active) LOG("[rm]   %s %s (%s%s%s)\n", m->id, m->version, m->is_native ? "native" : m->is_wasm ? "wasm" : "lua", m->hooks_disabled ? ", hooks disabled" : "", m->jit == 0 && !m->is_native && !m->is_wasm ? ", jit off" : "");
        else if (m->failed) LOG("[rm]   %s failed to load\n", m->id);
    }
}
