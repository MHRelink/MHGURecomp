// Battery draw for the overlay's [Performance] ShowPower, fed by the shell's once-a-second device poll.
//
// Android and OHOS give native code no battery current. The shell reads
// batteryInfo.voltage / nowCurrent / chargingStatus (napi mhgu.setDeviceStats) and
// mhgu_ohos_set_device_stats() lands each reading here; the overlay asks for a smoothed
// wattage. Sampling is free-standing so the PC build links without the shell.
#ifndef PERFSTATS_H
#define PERFSTATS_H

#ifdef __cplusplus
extern "C" {
#endif

void perfstats_sample(int uvolt, int milliamp, int charge_state);  // charge_state: 0 unknown, 1 charging, 2 discharging, 3 full
double perfstats_watts(void);    // smoothed discharge power, negative while unknown/charging
int perfstats_charging(void);    // the charger is in (last reading, latched for a moment)
int perfstats_samples(void);     // accepted samples since start (0 = the gauge is not reporting)

#ifdef __cplusplus
}
#endif

#endif
