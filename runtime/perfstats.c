// Battery draw for the overlay's [Performance] ShowPower (runtime/perfstats.h).
//
// OHOS exposes the gauge to ArkTS only, so the shell hands each once-a-second reading
// (voltage in µV, current in mA, charge state) to mhgu_ohos_set_device_stats()
// (runtime/platform/ohos.c) and everything the overlay needs is computed here.
//
// A reading is only trusted when it looks like a real gauge: 3.0..5.0 V, |current| under
// 10 A, current not zero. Real gauges report in whole milliamps and their current wanders
// by tens of mA, so the display uses a 5-sample median followed by an EMA (alpha 0.3):
// the median throws away the lone 0 / 4000 mA spike, the EMA keeps the number from
// flickering. Six consecutive rejected readings clear the history: the gauge stopped
// talking, so the old numbers must not stick around.
//
// While the charger is in the current is the charger's, not the device's draw, so the
// display says "chg" instead of a wattage, and it keeps saying it for 30 s after the
// charger leaves (the gauge needs a moment to settle, and a charger yanked mid-game
// would otherwise flash a bogus number).
//
// MHGU_PWR_LOG=1 in the environment appends every accepted sample to power.csv in the
// current directory (MHGU_HOME on the shell side) for offline analysis.
#include "rt.h"
#include "config.h"
#include "perfstats.h"
#include "power_tier.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define HIST 5              // median window
#define EMA_ALPHA 0.3       // after the median
#define DROP_LIMIT 6        // consecutive rejected samples that clear everything
#define CHG_LATCH_MS 30000  // the charger left: keep saying "chg" this long
#define UV_MIN 3000000      // 3.0 V
#define UV_MAX 5000000      // 5.0 V
#define MA_MAX 10000        // 10 A

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static int g_hist[HIST];    // last accepted discharges, in dw (0.1 W)
static int g_hist_n;        // how many of them are valid
static int g_hist_next;     // next slot
static int g_ema;           // smoothed dw, -1 unknown
static int g_charging;      // the last reading said charging/full
static int g_charging_ms;   // when that reading arrived
static int g_drops;         // consecutive rejected readings
static int g_samples;       // accepted readings since start
static int g_csv = -1;      // MHGU_PWR_LOG: 0 off, 1 on, -1 not asked yet

static int now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int)(ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
}

static int median_of(const int *v, int n) {
    int t[HIST];
    memcpy(t, v, sizeof(int) * (size_t)n);
    for (int i = 1; i < n; i++) {  // insertion sort: five entries
        int x = t[i], j = i - 1;
        while (j >= 0 && t[j] > x) { t[j + 1] = t[j]; j--; }
        t[j + 1] = x;
    }
    return n % 2 ? t[n / 2] : (t[n / 2 - 1] + t[n / 2] + 1) / 2;
}

#define CSV_MAX 2097152  // power.csv is rotated to power.csv.1 past this (a day of samples is ~2 MB)

static int csv_wanted(void) {
    if (g_csv < 0) {
        const char *on = getenv("MHGU_PWR_LOG");
        g_csv = on && *on && strcmp(on, "0") != 0;
        if (g_csv) {
            FILE *f = fopen("power.csv", "a");
            if (f) {
                fseek(f, 0, SEEK_END);
                if (ftell(f) == 0) fprintf(f, "time_s,uv,ma,state,w_x10,tier\n");
                fclose(f);
            } else {
                g_csv = 0;  // read-only home: stay quiet rather than fail every second
            }
        }
    }
    return g_csv;
}

// One record per accepted sample. The file stays open (the shell calls this once a second, reopening it
// every time was two syscalls for nothing) and is rotated once past CSV_MAX so a long MHGU_PWR_LOG=1 run
// cannot grow without bound; the previous file is replaced, which is enough for "what happened recently".
static void csv_append(int uv, int ma, int state, int dw, int tier) {
    static FILE *f;
    if (!f) {
        f = fopen("power.csv", "a");
        if (!f) return;
    }
    fprintf(f, "%d,%d,%d,%d,%.1f,%d\n", now_ms() / 1000, uv, ma, state, dw / 10.0, tier);
    if (ftell(f) < CSV_MAX) return;
    fclose(f);
    f = NULL;
    remove("power.csv.1");
    rename("power.csv", "power.csv.1");
}

// The shell's poll starts with the app, before the runtime has finished starting up: a sample that lands
// then is dropped, because the history is meaningless until the game is running (and the atomics behind it
// are not to be touched that early either).
void perfstats_sample(int uv, int ma, int state) {
    if (!config_runtime_ready()) return;
    if (uv < UV_MIN || uv > UV_MAX || ma == 0 || abs(ma) > MA_MAX) {
        pthread_mutex_lock(&g_lock);
        if (++g_drops >= DROP_LIMIT) {
            g_hist_n = 0;
            g_hist_next = 0;
            g_ema = -1;
            g_charging = 0;
        }
        pthread_mutex_unlock(&g_lock);
        return;
    }

    const int charging = state == 1 || state == 3 || ma > 150;  // (a charging phone reads positive mA)
    const int dw = ma < 0 ? (int)lround((double)uv / 1000.0 * (double)(-ma) / 100000.0) : 0;

    pthread_mutex_lock(&g_lock);
    g_drops = 0;
    g_samples++;
    if (charging) {
        g_charging = 1;
        g_charging_ms = now_ms();
        g_ema = -1;   // the discharge history is stale once the charger leaves
        g_hist_n = 0;
        g_hist_next = 0;
    } else {
        g_hist[g_hist_next] = dw;
        g_hist_next = (g_hist_next + 1) % HIST;
        if (g_hist_n < HIST) g_hist_n++;
        int med = median_of(g_hist, g_hist_n);
        g_ema = g_ema < 0 ? med : (int)lround(EMA_ALPHA * med + (1.0 - EMA_ALPHA) * g_ema);
        if (g_charging && now_ms() - g_charging_ms > CHG_LATCH_MS) g_charging = 0;
    }
    int watts_dw = g_ema;
    pthread_mutex_unlock(&g_lock);

    // Nothing here logs. The shell calls this from its own thread while the runtime keeps logging from the
    // guest's, and rt_log's per-line state (log.c g_mid) plus the one shared FILE* are single-threaded: two
    // writers there interleave into a stream musl then walks off. MHGU_PWR_LOG=1 records the same readings
    // in power.csv (its own file, under this module's lock) for anything that needs to look at them.
    if (csv_wanted()) csv_append(uv, ma, state, watts_dw, power_tier_current_fps());
}

double perfstats_watts(void) {
    pthread_mutex_lock(&g_lock);
    int dw = g_ema;
    pthread_mutex_unlock(&g_lock);
    return dw < 0 ? -1.0 : dw / 10.0;
}

int perfstats_charging(void) {
    pthread_mutex_lock(&g_lock);
    int chg = g_charging;
    pthread_mutex_unlock(&g_lock);
    return chg;
}

int perfstats_samples(void) {
    pthread_mutex_lock(&g_lock);
    int n = g_samples;
    pthread_mutex_unlock(&g_lock);
    return n;
}
