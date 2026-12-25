// Dynamic frame-rate tiers for the overlay's FPS limit (runtime/power_tier.h).
//
// The game holds its own frame rate from the ini's [Performance] FPS, so an idle menu or
// a paused game keeps rendering the full cap. This drops the cap while nothing happens
// and lifts it the moment the player does something:
//
//   - alone in the game world (no input for MHGU_IDLE_TIMEOUT seconds, default 8): idle fps
//   - in a menu or a pause screen, still (MHGU_MENU_QUIET seconds, default 2): idle fps
//   - any real input: back to the ini's value at once
//
// MHGU_IDLE_FPS / MHGU_MENU_IDLE_FPS / MHGU_IDLE_TIMEOUT / MHGU_MENU_QUIET (0/false turns
// the whole thing off). The shell reads the resulting value through mhgu.getPowerTier()
// and reports it as the display's expected frame rate, so the screen's idle refresh
// follows the tier too.
#ifndef POWER_TIER_H
#define POWER_TIER_H

#ifdef __cplusplus
extern "C" {
#endif

void  power_tier_tick(void);        // called per presented frame (runtime/hle/vi.c), cheap when nothing changes
void  power_tier_note_input(void);  // real input: lift the tier immediately
int   power_tier_current_fps(void);// the cap in force now (the ini's value when off)
bool  power_tier_idle(void);       // the tier is holding the cap below the ini's value (nothing is happening)
void  power_tier_set_enabled(int on);
int   power_tier_enabled(void);
void  power_tier_set_fps_notify(void (*fn)(int fps));  // tier changed: the shell re-reports its frame rate

#ifdef __cplusplus
}
#endif

#endif
