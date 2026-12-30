//
// ogl_refresh_rate.h
// Pure CPU helper used by the iOS ANGLE context to report the refresh rate the
// display actually sustains (kept GL-free so unit tests can exercise it).
//

#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// Reconcile the panel's static maximum refresh rate, the OS-granted
// CADisplayLink cadence, and the sustained swap cadence into the actual
// refresh rate (e.g. 120 Hz on ProMotion, 60 Hz in Low Power Mode or when
// presentation is capped/throttled). Never returns less than 30 or 0.
int OGL_SelectAchievedRefreshRate(int displayMaxHz, int displayLinkHz, int measuredSwapHz);

#ifdef __cplusplus
}
#endif
