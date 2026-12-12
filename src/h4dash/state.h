// SPDX-License-Identifier: GPL-2.0
#ifndef H4_DASH_STATE_H
#define H4_DASH_STATE_H
#include <stdbool.h>

enum action { WAIT, START, STOP, POWER_OFF };
struct state {
    double lost_at, idle_at, retry_at;
    int seen_power, was_recording, manual_stop;
};
struct sample {
    int power, recording, busy, sd, battery, hot, mode, sub_mode;
    int vbus, bat_level, csi_power, http_status;
};

static enum action advance(struct state *s, struct sample v, double now)
{
    if (v.power < 0 || v.recording < 0 || v.busy < 0) {
        s->lost_at = s->idle_at = -1;
        return WAIT; // An unknown sample never proves power loss or file completion.
    }
    if (v.power) {
        s->seen_power = 1;
        s->lost_at = s->idle_at = -1;
        if (v.recording) {
            s->was_recording = 1;
            s->manual_stop = 0;
            return WAIT;
        }
        if (s->was_recording) {
            if (v.busy)
                return WAIT; // Wait for RTOS finalization before classifying stop reason.
            s->was_recording = 0;
            if (v.sd == 0 && v.battery == 1 && v.hot == 0)
                s->manual_stop = 1; // Respect manual stop until next power cycle or manual restart.
        }
        if (!s->manual_stop && !v.busy && v.sd == 0 && v.battery == 1 && v.hot == 0 && now >= s->retry_at) {
            s->retry_at = now + 5;
            return START;
        }
        return WAIT;
    }
    /* Battery-only manual boot (never saw USB power): stay hands-off for both
     * manual idle and manual recording. */
    if (!s->seen_power) {
        s->lost_at = s->idle_at = -1;
        return WAIT;
    }
    if (s->lost_at < 0) { s->lost_at = now; s->retry_at = 0; }
    if (now - s->lost_at < 3) return WAIT;
    s->manual_stop = 0;
    s->was_recording = 0;
    if (v.recording) {
        s->idle_at = -1;
        if (now >= s->retry_at) {
            s->retry_at = now + 1;
            return STOP;
        }
        return WAIT;
    }
    if (v.busy) { s->idle_at = -1; return WAIT; }
    if (s->idle_at < 0) s->idle_at = now;
    // shortcut: busy/encoding idle are a proxy for RTOS finalization; verify on hardware.
    if (now - s->idle_at >= 2) return POWER_OFF;
    return WAIT;
}
#endif
