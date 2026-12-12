// SPDX-License-Identifier: GPL-2.0
#include <assert.h>
#include <stdio.h>
#include "../src/h4dash/state.h"
#include "../src/h4dash/json.h"

static struct state fresh(void) { struct state s = {.lost_at = -1, .idle_at = -1, .retry_at = 0}; return s; }

int main(void)
{
    /* 1. Manual battery-only boot (never saw USB): both manual idle AND manual
     * recording must stay WAIT and never auto-stop or auto-shutdown. */
    struct state s = fresh();
    struct sample bat = {.power = 0, .recording = 0, .busy = 0, .sd = 0, .battery = 1, .hot = 0};
    assert(advance(&s, bat, 0) == WAIT);
    assert(advance(&s, bat, 5) == WAIT);
    bat.recording = 1;
    assert(advance(&s, bat, 6) == WAIT);
    assert(advance(&s, bat, 10) == WAIT);
    assert(advance(&s, bat, 60) == WAIT);
    bat.recording = 0;
    assert(advance(&s, bat, 70) == WAIT);

    /* Plugging in USB later starts recording, then unplugging shuts down cleanly. */
    struct sample v = {.power = 1, .recording = 0, .busy = 0, .sd = 0, .battery = 1, .hot = 0};
    assert(advance(&s, v, 0) == START);
    assert(advance(&s, v, 1) == WAIT); // failed start is retried, not flooded
    v.recording = 1; v.power = 0;
    assert(advance(&s, v, 2) == WAIT);
    assert(advance(&s, v, 4.99) == WAIT);
    v.power = 1; assert(advance(&s, v, 5) == WAIT); // transient loss ignored
    v.power = 0; assert(advance(&s, v, 6) == WAIT);
    assert(advance(&s, v, 9) == STOP);
    assert(advance(&s, v, 10) == STOP); // stop failure is retried
    v.recording = 0; v.busy = 1; assert(advance(&s, v, 11) == WAIT);
    v.busy = 0; assert(advance(&s, v, 12) == WAIT);
    v.power = 1; assert(advance(&s, v, 13) == START); // restored during finalization
    v.recording = 1; v.power = 0; assert(advance(&s, v, 14) == WAIT);
    assert(advance(&s, v, 17) == STOP);
    v.recording = 0; assert(advance(&s, v, 18) == WAIT);
    v.power = -1; assert(advance(&s, v, 20) == WAIT); // unknown never means unplugged
    v.power = 0; assert(advance(&s, v, 21) == WAIT);
    assert(advance(&s, v, 24) == WAIT);
    assert(advance(&s, v, 26) == POWER_OFF);

    /* Manual stop while on USB (with brief busy finalization): respect user
     * stop until manual restart or real (>=3s) power loss cycle. */
    s = fresh();
    v = (struct sample){.power = 1, .recording = 0, .busy = 0, .sd = 0, .battery = 1, .hot = 0};
    assert(advance(&s, v, 0) == START);
    v.recording = 1; assert(advance(&s, v, 1) == WAIT);
    v.recording = 0; v.busy = 1; assert(advance(&s, v, 2) == WAIT); // finalizing manual stop
    v.busy = 0; assert(advance(&s, v, 3) == WAIT); // classified as manual_stop
    assert(advance(&s, v, 20) == WAIT); // stays stopped, does not fight user
    v.recording = 1; assert(advance(&s, v, 21) == WAIT); // user restarts manually
    v.power = 0; assert(advance(&s, v, 22) == WAIT);
    assert(advance(&s, v, 25) == STOP); // real USB loss stops cleanly

    /* Overheat stop while on USB is NOT a manual stop: auto-resumes when cooled. */
    s = fresh();
    v = (struct sample){.power = 1, .recording = 1, .busy = 0, .sd = 0, .battery = 1, .hot = 0};
    assert(advance(&s, v, 0) == WAIT);
    v.recording = 0; v.hot = 1; assert(advance(&s, v, 1) == WAIT);
    v.hot = 0; assert(advance(&s, v, 10) == START);

    /* Safety blocks: missing SD, missing battery, overheating, unknown busy. */
    s = fresh(); v.power = 1; v.sd = 1; assert(advance(&s, v, 30) == WAIT);
    v.sd = 0; v.battery = 0; assert(advance(&s, v, 30) == WAIT);
    v.battery = 1; v.hot = 1; assert(advance(&s, v, 30) == WAIT);
    v.hot = 0; v.busy = -1; assert(advance(&s, v, 30) == WAIT);

    /* 2. JSON parser and HERO4 v05.00.00 command_accepted() checks. */
    struct json j;
    assert(parse(&j, "{\"settings\":{\"10\":7},\"status\":{\"10\":0,\"8\":0,\"33\":0},\"name\":\"x\\\"y\"}") == 0);
    int o = member(&j, 0, "status"); assert(field(&j, o, "10") == 0 && field(&j, o, "8") == 0);
    assert(field(&j, o, "missing") == -1);
    assert(parse(&j, "{\"status\":{\"10\":null,\"8\":\"0\"}}") == 0);
    o = member(&j, 0, "status"); assert(field(&j, o, "10") == -1 && field(&j, o, "8") == -1);
    assert(parse(&j, "{\"status\":{\"10\":0,\"10\":1}}") == 0);
    assert(field(&j, member(&j, 0, "status"), "10") == -1);
    assert(parse(&j, "{\"status\":{\"10\":4294967296}}") == 0);
    assert(field(&j, member(&j, 0, "status"), "10") == -1);
    assert(parse(&j, "{\"status\":{\"10\":0") == -1);
    assert(parse(&j, "{\"status\":0}garbage") == -1);
    assert(parse(&j, "{\"status\":01}") == -1);
    assert(parse(&j, "{\"status\":0,}") == -1);

    /* Exact GoPro v05.00.00 responses: "{}\n", {"status":"0"}, {"status":0} accept;
     * errors with gperr or non-zero status or unrelated objects reject. */
    assert(parse(&j, "{}\n") == 0 && command_accepted(&j) == 1);
    assert(parse(&j, "{}") == 0 && command_accepted(&j) == 1);
    assert(parse(&j, "{\"status\":\"0\"}") == 0 && command_accepted(&j) == 1);
    assert(parse(&j, "{\"status\":0}") == 0 && field(&j, 0, "status") == 0 && command_accepted(&j) == 1);
    assert(parse(&j, "{\"status\":\"1\",\"gperr\":2}") == 0 && command_accepted(&j) == 0);
    assert(parse(&j, "{\"status\":0,\"gperr\":1}") == 0 && command_accepted(&j) == 0);
    assert(parse(&j, "{\"status\":1}") == 0 && command_accepted(&j) == 0);
    assert(parse(&j, "{\"status\":\"1\"}") == 0 && command_accepted(&j) == 0);
    assert(parse(&j, "{\"foo\":0}") == 0 && command_accepted(&j) == 0);
    assert(parse(&j, "[]") == 0 && command_accepted(&j) == 0);

    const char *complete = "{\"status\":{\"10\":0,\"8\":0},\"settings\":{\"10\":1}}";
    for (size_t n = 1; n < strlen(complete); n++) {
        char short_json[128]; memcpy(short_json, complete, n); short_json[n] = 0;
        assert(parse(&j, short_json) == -1);
    }
    unsigned random = 12345;
    for (int n = 0; n < 10000; n++) {
        char noise[64];
        for (unsigned i = 0; i < sizeof(noise) - 1; i++) {
            random = random * 1103515245 + 12345;
            noise[i] = (char)(32 + (random >> 16) % 95);
        }
        noise[sizeof(noise) - 1] = 0;
        parse(&j, noise);
    }
    puts("dashcam state and JSON boundary checks passed");
}
