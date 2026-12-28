/* trial_state_test.c - the trial start screen of NW-A55 without the screen.
 *
 * Part of `make trial-test`.  Time is made up, one step is 100 ms. */
#include "frontends/lvgl/page/trial_state.h"

#include <stdio.h>
#include <string.h>

static int failures, checks;
#define CHECK(c) do { checks++; if (!(c)) { \
    printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

#define PLAY 28     /* KEY_ENTER, as icx_key of the other two models */
#define NEXT 106

static TrialState s;
static MfTrialView v;
static uint32_t now;
static int online, visible, drawing;
static unsigned commits;
static int confirms, shown, hidden, redraws;

static void step(int n) {
    while (n-- > 0) {
        now += 100;
        unsigned d = trial_state_update(&s, &v, online, visible, commits, now);
        if (d & TRIAL_DO_CONFIRM) confirms++;
        if (d & TRIAL_DO_SHOWN) shown++;
        if (d & TRIAL_DO_HIDDEN) hidden++;
        if (d & TRIAL_DO_REDRAW) { redraws++; if (drawing) commits++; }
    }
}

static void fresh(uint32_t at) {
    memset(&s, 0, sizeof(s));
    memset(&v, 0, sizeof(v));
    v.present = v.active = v.timer_ok = true;
    v.left = 277;
    now = at;
    online = visible = drawing = 1;
    commits = 10;
    step(1);
    confirms = shown = hidden = redraws = 0;
}

static const char *clock_text(void) {
    static char b[16];
    trial_state_time(&s, b, sizeof(b));
    return b;
}

static void modes(void) {
    fresh(1000);
    CHECK(s.mode == TRIAL_FULL && !strcmp(clock_text(), "4:37"));
    CHECK(trial_state_msg(&s) == TRIAL_MSG_LEFT && trial_state_can_confirm(&s));
    trial_state_check_first(&s); step(1);
    CHECK(s.mode == TRIAL_BAR && !trial_state_can_confirm(&s));
    trial_state_tap(&s); step(1);
    CHECK(s.mode == TRIAL_FULL);

    trial_state_check_first(&s); v.left = 61; step(5);
    CHECK(s.mode == TRIAL_BAR);
    v.left = 60; step(1);
    CHECK(s.mode == TRIAL_FULL && !strcmp(clock_text(), "1:00"));
    trial_state_check_first(&s); v.left = 9; step(5);
    CHECK(s.mode == TRIAL_BAR && !strcmp(clock_text(), "0:09"));    /* only once */
    fresh(1000); trial_state_check_first(&s); v.left = -1; step(5);
    CHECK(s.mode == TRIAL_BAR);                     /* unknown is not the last minute */

    fresh(1000); v.present = v.active = false; memset(&s, 0, sizeof(s)); step(5);
    CHECK(s.mode == TRIAL_NONE);                    /* another model */
    fresh(1000); v.active = false; memset(&s, 0, sizeof(s)); step(5);
    CHECK(s.mode == TRIAL_NONE);                    /* confirmed before we started */
    trial_state_tap(&s); trial_state_check_first(&s);
    CHECK(s.mode == TRIAL_NONE);
}

static void messages(void) {
    fresh(1000); v.timer_ok = false; step(1);
    CHECK(trial_state_msg(&s) == TRIAL_MSG_NO_TIMER && trial_state_can_confirm(&s));
    v.left = -1; step(1);
    CHECK(s.mode == TRIAL_FULL && !strcmp(clock_text(), "-:--"));
    CHECK(trial_state_can_confirm(&s));
    v.left = 1; v.ending = true; step(1);
    CHECK(trial_state_msg(&s) == TRIAL_MSG_ENDING && !trial_state_can_confirm(&s));

    fresh(1000); online = 0; memset(&v, 0, sizeof(v)); step(1);
    CHECK(s.mode == TRIAL_FULL && trial_state_msg(&s) == TRIAL_MSG_OFFLINE);
    CHECK(!strcmp(clock_text(), "-:--") && !trial_state_can_confirm(&s));
    online = 1; step(1);                            /* back, but not told yet */
    CHECK(s.mode == TRIAL_FULL && trial_state_msg(&s) == TRIAL_MSG_OFFLINE);

    fresh(1000); v.saving = true; step(1);
    CHECK(trial_state_msg(&s) == TRIAL_MSG_SAVING);
    CHECK(!trial_state_can_check(&s) && !trial_state_can_confirm(&s));
    trial_state_check_first(&s);
    CHECK(s.mode == TRIAL_FULL);
    v.saving = false; v.failed = true; step(1);
    CHECK(trial_state_msg(&s) == TRIAL_MSG_FAILED && trial_state_can_confirm(&s));
    CHECK(trial_state_can_check(&s));
}

static void result(void) {
    for (int tap = 0; tap < 2; tap++) {
        fresh(1000); v.active = false; step(1);
        CHECK(s.mode == TRIAL_RESULT && trial_state_msg(&s) == TRIAL_MSG_CONFIRMED);
        CHECK(!trial_state_can_confirm(&s) && !trial_state_can_check(&s));
        if (tap) { trial_state_tap(&s); step(1); }
        else { step(45); CHECK(s.mode == TRIAL_RESULT); step(10); }
        CHECK(s.mode == TRIAL_NONE);
        step(50);
        CHECK(s.mode == TRIAL_NONE);
    }
    fresh(1000); trial_state_check_first(&s); v.active = false; step(1);
    CHECK(s.mode == TRIAL_RESULT);                  /* the daemon counted the key */
    fresh(1000); v.failed = true; step(1); v.failed = v.active = false; step(1);
    CHECK(trial_state_msg(&s) == TRIAL_MSG_CONFIRMED);  /* late, but it counts */
}

static void hold(void) {
    for (int touch = 0; touch < 2; touch++) {
        fresh(touch ? 1000 : (uint32_t)-1500);      /* wraps around */
#define DOWN(d) do { if (touch) trial_state_touch(&s, d, now); \
                     else CHECK(trial_state_key(&s, PLAY, d, now) == 1); } while (0)
        DOWN(1); step(15);
        CHECK(trial_state_progress(&s, now) == 50);
        step(14);
        CHECK(confirms == 0);
        step(1);
        CHECK(confirms == 1 && trial_state_msg(&s) == TRIAL_MSG_SAVING);
        CHECK(!trial_state_can_check(&s));
        step(20);
        CHECK(confirms == 1);                       /* once, however long */
        DOWN(0);
        v.saving = true; step(1); v.saving = false; v.failed = true; step(1);
        DOWN(1); step(31);
        CHECK(confirms == 2);                       /* again after a failure */
        DOWN(0);

        fresh(1000); DOWN(1); step(29); DOWN(0); step(20);
        CHECK(confirms == 0 && trial_state_progress(&s, now) == 0);
        DOWN(1); step(20);
        CHECK(confirms == 0);                       /* does not add up */

        for (int why = 0; why < 5; why++) {
            fresh(1000); DOWN(1); step(20);
            if (why == 0) trial_state_check_first(&s);
            if (why == 1) visible = 0;
            if (why == 2) online = 0;
            if (why == 3) v.ending = true;
            if (why == 4) v.saving = true;
            step(1);
            CHECK(trial_state_progress(&s, now) == 0);
            if (why == 0) trial_state_tap(&s);
            visible = online = 1; v.ending = v.saving = false;
            step(30);
            CHECK(confirms == 0);                   /* needs a new press */
        }
    }
    /* The same press reported twice does not count again after a failure. */
    fresh(1000); trial_state_touch(&s, 1, now); step(31);
    v.saving = true; step(1); v.saving = false; v.failed = true; step(1);
    trial_state_touch(&s, 1, now); step(40);
    CHECK(confirms == 1);
    /* Key and finger together ask once, also when the screen stalls for long. */
    fresh(1000); trial_state_key(&s, PLAY, 1, now); trial_state_touch(&s, 1, now);
    step(30);
    CHECK(confirms == 1);
    now += TRIAL_ANSWER_MS; step(1);
    CHECK(confirms == 1);
    /* Put away and back between two updates. */
    fresh(1000); trial_state_touch(&s, 1, now); step(20);
    trial_state_check_first(&s); trial_state_tap(&s); step(20);
    CHECK(confirms == 0);
    fresh(1000); v.hold = 40; step(1);
    CHECK(trial_state_progress(&s, now) == 40);     /* the daemon has the keys */
    trial_state_touch(&s, 1, now); step(15);
    CHECK(trial_state_progress(&s, now) == 50);
}

static void keys(void) {
    static const int codes[] = { 28, 164, 207 };
    for (int i = 0; i < 3; i++) {
        fresh(1000);
        CHECK(trial_state_key(&s, codes[i], 1, now) == 1);
        CHECK(trial_state_key(&s, codes[i], 0, now) == 1);
    }
    CHECK(trial_state_key(&s, NEXT, 1, now) == 0);

    trial_state_check_first(&s); step(1);           /* in the bar Play is Play */
    CHECK(trial_state_key(&s, PLAY, 1, now) == 0);
    trial_state_tap(&s); step(40);                  /* held since before */
    CHECK(trial_state_key(&s, PLAY, 1, now) == 0);  /* repeat */
    step(40);
    CHECK(confirms == 0 && trial_state_key(&s, PLAY, 0, now) == 0);
    CHECK(trial_state_key(&s, PLAY, 1, now) == 1);
    trial_state_check_first(&s); step(1);
    CHECK(trial_state_key(&s, PLAY, 1, now) == 1);  /* repeat of our press */
    CHECK(trial_state_key(&s, PLAY, 0, now) == 1);
    CHECK(trial_state_key(&s, PLAY, 1, now) == 0);

    fresh(1000); trial_state_key(&s, PLAY, 1, now); step(31);
    v.active = false; step(60);
    CHECK(s.mode == TRIAL_NONE && trial_state_key(&s, PLAY, 1, now) == 1);
    CHECK(trial_state_key(&s, PLAY, 0, now) == 1);
    CHECK(trial_state_key(&s, PLAY, 1, now) == 0);

    fresh(1000); trial_state_key(&s, PLAY, 1, now); step(20);
    trial_state_keys_lost(&s); step(20);
    CHECK(confirms == 0 && trial_state_progress(&s, now) == 0);
    CHECK(trial_state_key(&s, PLAY, 1, now) == 1); step(31);
    CHECK(confirms == 1);

    fresh(1000); visible = 0; step(1);              /* something is above it */
    CHECK(trial_state_key(&s, PLAY, 1, now) == 0);
}

static void no_answer(void) {                       /* the daemon refused */
    fresh(1000); trial_state_touch(&s, 1, now); step(30); trial_state_touch(&s, 0, now);
    CHECK(confirms == 1);
    step(28);
    CHECK(trial_state_msg(&s) == TRIAL_MSG_SAVING && !trial_state_can_confirm(&s));
    step(4);
    CHECK(trial_state_msg(&s) == TRIAL_MSG_FAILED && trial_state_can_confirm(&s));
    trial_state_touch(&s, 1, now); step(31);
    CHECK(confirms == 2 && trial_state_msg(&s) == TRIAL_MSG_SAVING);
    v.saving = true; step(60);
    CHECK(trial_state_msg(&s) == TRIAL_MSG_SAVING); /* the script may take long */

    fresh(1000); trial_state_touch(&s, 1, now); step(30); trial_state_touch(&s, 0, now);
    step(32);
    CHECK(trial_state_msg(&s) == TRIAL_MSG_FAILED);
    v.saving = true; step(1); v.saving = false; step(1);    /* Play held in the daemon */
    CHECK(trial_state_msg(&s) == TRIAL_MSG_LEFT);   /* the old refusal is over */
}

static void proof(void) {
    fresh(1000); step(40);                          /* 4 s */
    CHECK(shown >= 7 && shown <= 8 && redraws >= 7);
    trial_state_check_first(&s); step(1);
    CHECK(hidden == 1);
    int n = shown; step(30);
    CHECK(shown == n && hidden == 1);
    trial_state_tap(&s); step(10);
    CHECK(shown > n);
    n = shown; visible = 0; step(30);
    CHECK(shown == n && hidden == 2);

    fresh(1000); drawing = 0; step(40);             /* nothing reaches the panel */
    CHECK(shown == 0 && redraws >= 7);
    fresh(1000); step(20); v.active = false; step(1);
    n = shown; step(20);
    CHECK(hidden == 1 && shown == n);               /* nothing left to confirm */
}

int main(void) {
    modes(); messages(); result(); hold(); keys(); no_answer(); proof();
    printf("trial_state_test: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
