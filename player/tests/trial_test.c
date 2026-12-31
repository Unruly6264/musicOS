/* trial_test.c - the trial start of NW-A55 as the daemon sees it.
 *
 *   make trial-test DEVICE=a55       everything below
 *   make trial-test DEVICE=zx300a    that there is none of it
 *
 * Real module, real RPC dispatch; /run is a throwaway folder and the boot
 * script a stand-in.  Time is an argument, so 5 minutes take no time. */
#define _GNU_SOURCE
#include "daemon/core/trial.h"
#include "daemon/rpc/rpc_internal.h"
#include "daemon/rpc/rpc_inproc.h"
#include "daemon/storage/storage.h"
#include "daemon/storage/ums_policy.h"
#include "shared/hold.h"
#include "shared/platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int failures, checks;
#define CHECK(c) do { checks++; if (!(c)) { \
    printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

static char dir[200];
static uint32_t now = 0xfffff000u;      /* the clock wraps during the test */

static const char *path(const char *name) {
    static char buf[4][300];
    static int n;
    char *p = buf[n++ & 3];
    snprintf(p, sizeof(buf[0]), "%s/%s", dir, name);
    return p;
}
static void put(const char *name, const char *text) {
    FILE *f = fopen(path(name), "w");
    if (!f) { perror(name); exit(2); }
    fputs(text, f);
    fclose(f);
}
/* The file behind loop0. */
static void system_image(const char *image) {
    char text[100];
    mkdir(path("block"), 0755); mkdir(path("block/loop0"), 0755); mkdir(path("block/loop0/loop"), 0755);
    snprintf(text, sizeof(text), "%s\n", image);
    put("block/loop0/loop/backing_file", text);
    storage_ums_policy_setup(path("block"), NULL);
}
static void left(int s) { char b[16]; snprintf(b, sizeof(b), "%d\n", s); put("trial-boot.left", b); }
static int calls(void) {
    FILE *f = fopen(path("calls"), "r");
    int n = 0;
    for (int c; f && (c = fgetc(f)) != EOF;) n += c == '\n';
    if (f) fclose(f);
    return n;
}
static TrialSnapshot snap(void) { TrialSnapshot s; trial_snapshot(&s); return s; }
static void tick(uint32_t ms) { now += ms; trial_tick(now, 1); }
/* Seconds with a working counter and a visible screen. */
static void run(int from, int seconds) {
    for (int i = 0; i < seconds * 10; i++) {
        if (i % 10 == 0) { left(from - i / 10); trial_shown(1, now); }
        tick(100);
    }
}
/* The stand-in is a real process: wait for it without letting time pass. */
static void settle(void) {
    for (int i = 0; i < 500; i++) { trial_tick(now, 1); if (!snap().saving) return; usleep(10000); }
    printf("FAIL the stand-in did not end\n"); failures++;
}
/* One that hangs must have read its mode before the test writes the next one. */
static void wait_hung(void) {
    for (int i = 0; i < 1000; i++) { if (access(path("hung"), F_OK) == 0) return; usleep(10000); }
    printf("FAIL the stand-in did not start\n"); failures++;
}
static void fresh(const char *mode) {   /* a new power-up */
    unlink(path("trial-boot.ok")); unlink(path("trial-boot.end"));
    unlink(path("trial-boot.left")); unlink(path("calls")); unlink(path("hung")); unlink(path("go"));
    put("mode", mode);
    left(300);
    trial_setup(dir, path("script"), NULL);
    now += 100000;
    tick(0);
}

static void test_hold(void) {
    HoldTimer h = {0};
    CHECK(!hold_fire(&h, 5000));
    hold_press(&h, 0xffffff00u);
    CHECK(!hold_fire(&h, 0xffffff00u + 2900));
    CHECK(hold_percent(&h, 0xffffff00u + 1500) == 50);
    hold_press(&h, 0xffffff00u + 2900);             /* key repeat */
    CHECK(hold_fire(&h, 0xffffff00u + 3000));
    CHECK(!hold_fire(&h, 0xffffff00u + 6000));      /* once only */
    hold_release(&h);
    CHECK(hold_percent(&h, 0) == 0);
    hold_press(&h, 5);                              /* newer than the clock of the tick */
    CHECK(hold_percent(&h, 4) == 0 && !hold_fire(&h, 4));
    CHECK(!hold_fire(&h, 3004) && hold_fire(&h, 3005));
}

#if MUSICOS_FEATURE_TRIAL
static void test_state(void) {
    fresh("ok");
    CHECK(snap().active && snap().left == 300 && snap().timer_ok);
    run(299, 20);
    CHECK(snap().left == 280 && snap().timer_ok && !snap().ending);
    /* The counter stops: warn after a few seconds, stay unconfirmed. */
    tick(3000);
    CHECK(snap().timer_ok);
    tick(1500);
    CHECK(!snap().timer_ok && snap().active && !snap().ending);
    left(270); tick(100);
    CHECK(snap().timer_ok && snap().left == 270);
    left(-5); tick(100);                            /* nonsense: the last value stays */
    CHECK(snap().left == 270);
    left(86401); tick(100);
    CHECK(snap().left == 270);
    /* No counter at all. */
    fresh("ok"); unlink(path("trial-boot.left"));
    tick(100); tick(4500);
    CHECK(snap().active && snap().left == -1 && !snap().timer_ok);
    put("trial-boot.left", "");                     /* read while being written */
    tick(100);
    CHECK(snap().active && snap().left == -1);
    /* Confirming is possible without a counter. */
    trial_shown(1, now);
    CHECK(trial_confirm(now) == TRIAL_STARTED);
    settle();
    CHECK(!snap().active);
}

static void test_end(void) {
    fresh("ok");
    run(3, 3);
    CHECK(snap().left == 1 && !snap().ending);      /* the last second is still time */
    CHECK(symlink("restart", path("trial-boot.end")) == 0);
    trial_shown(1, now); tick(100);
    CHECK(snap().ending && snap().timer_ok);
    CHECK(trial_confirm(now) == TRIAL_TOO_LATE && calls() == 0);
    tick(10000);
    CHECK(snap().ending && snap().timer_ok);        /* sync takes its time */
    tick(30000);
    CHECK(!snap().timer_ok && snap().active);       /* nothing restarted */
    /* The same without the link, for example no room for it. */
    fresh("ok");
    run(2, 2); tick(2000);
    CHECK(snap().ending);
    /* The link of a confirmation is not an end. */
    fresh("ok"); put("trial-boot.end.ok", "ok\n");
    CHECK(symlink(path("trial-boot.end.ok"), path("trial-boot.end")) == 0);
    tick(100);
    CHECK(!snap().ending);
}

/* The daemon reads its clock, then the keys, then comes the tick: what a key
 * or a request noted can be some milliseconds newer than the tick. */
static void test_newer(void) {
    fresh("ok"); run(299, 1);
    trial_shown(1, now + 2);
    CHECK(trial_play_key(1, now + 3) == 1);
    trial_tick(now, 1);
    CHECK(!snap().saving && snap().hold == 0 && trial_busy());
    tick(1500); trial_shown(1, now);
    CHECK(!snap().saving && snap().hold == 49);
    tick(1502);
    CHECK(!snap().saving);
    tick(1);
    CHECK(snap().saving);                           /* 3 s after the press */
    settle();
    CHECK(calls() == 1 && !snap().active);

    fresh("hang"); run(299, 1);
    trial_shown(1, now + 2);
    CHECK(trial_confirm(now + 3) == TRIAL_STARTED);
    trial_tick(now, 1);
    CHECK(snap().saving && !snap().failed);
    wait_hung();
    tick(15100);
    CHECK(!snap().saving && snap().failed);
}

static void test_confirm(void) {
    /* A quick script could be done before the second press: this one waits. */
    fresh("wait"); run(299, 1);
    CHECK(trial_active());
    CHECK(trial_confirm(now) == TRIAL_STARTED);
    CHECK(snap().saving && snap().active && trial_busy());
    CHECK(trial_confirm(now) == TRIAL_STARTED);     /* pressed twice: one script */
    put("go", "");
    settle();
    CHECK(calls() == 1);
    CHECK(!snap().active && !snap().failed && !trial_active());
    CHECK(trial_confirm(now) == TRIAL_ALREADY);
    /* A new daemon in the same boot knows it from the file. */
    trial_setup(dir, path("script"), NULL); tick(0);
    CHECK(!snap().active);

    fresh("fail"); run(299, 1);
    CHECK(trial_confirm(now) == TRIAL_STARTED);
    settle();
    CHECK(snap().active && snap().failed && !snap().saving);
    run(290, 1);
    CHECK(snap().failed);                           /* until the next try */
    put("mode", "ok");
    CHECK(trial_confirm(now) == TRIAL_STARTED);
    CHECK(!snap().failed);
    settle();
    CHECK(!snap().active && calls() == 2);

    fresh("lie"); run(299, 1);                      /* exit code 0, no file */
    CHECK(trial_confirm(now) == TRIAL_STARTED);
    settle();
    CHECK(snap().active && snap().failed);

    fresh("fail"); run(299, 1);                     /* saved after all */
    CHECK(trial_confirm(now) == TRIAL_STARTED);
    settle();
    CHECK(snap().failed);
    put("trial-boot.ok", "ok\n"); tick(100);
    CHECK(!snap().active && !snap().failed);

    fresh("hang"); run(299, 1);
    CHECK(trial_confirm(now) == TRIAL_STARTED);
    wait_hung();
    tick(14000);
    CHECK(snap().saving);
    tick(1500);
    CHECK(!snap().saving && snap().failed && snap().active);
    put("mode", "ok"); trial_shown(1, now);
    CHECK(trial_confirm(now) == TRIAL_STARTED);
    settle();
    CHECK(!snap().active);

    fresh("ok"); run(299, 1);                       /* the script is not there */
    trial_setup(dir, path("nothing"), NULL); tick(0); trial_shown(1, now);
    CHECK(trial_confirm(now) == TRIAL_NO_SCRIPT);
    CHECK(snap().active && snap().failed && !snap().saving);
}

static void test_shown(void) {
    fresh("ok");
    CHECK(trial_confirm(now) == TRIAL_NOT_SHOWN);
    trial_shown(1, now); now += 1900;
    CHECK(trial_play_key(1, now) == 1);
    trial_play_key(0, now); now += 200;
    CHECK(trial_confirm(now) == TRIAL_NOT_SHOWN);
    trial_shown(1, now); trial_shown(0, now);       /* made small */
    CHECK(trial_confirm(now) == TRIAL_NOT_SHOWN);
    trial_shown(1, now); trial_tick(now, 0);        /* panel off */
    CHECK(trial_confirm(now) == TRIAL_NOT_SHOWN);
    CHECK(calls() == 0 && snap().active);
}

static void test_play(void) {
    /* Not visible: Play belongs to the player. */
    fresh("ok");
    CHECK(trial_play_key(1, now) == 0 && trial_play_key(0, now) == 0);
    CHECK(!trial_busy());
    /* Short press on the screen: nothing at all. */
    trial_shown(1, now);
    CHECK(trial_play_key(1, now) == 1);
    tick(500);
    CHECK(trial_busy() && snap().hold == 16);
    CHECK(trial_play_key(0, now) == 1);
    tick(100);
    CHECK(snap().hold == 0 && calls() == 0);
    /* 2.9 s: no.  Released in between: starts over. */
    trial_shown(1, now); trial_play_key(1, now);
    for (int i = 0; i < 29; i++) { trial_shown(1, now); tick(100); }
    CHECK(!snap().saving);
    trial_play_key(0, now); trial_play_key(1, now);
    for (int i = 0; i < 29; i++) { trial_shown(1, now); tick(100); }
    CHECK(!snap().saving && calls() == 0);
    trial_shown(1, now); tick(100);                 /* 3 s: yes */
    CHECK(snap().saving);
    settle();
    CHECK(!snap().active && calls() == 1);
    CHECK(!trial_busy());                           /* held, but nothing to count */
    CHECK(trial_play_key(0, now) == 1);             /* the release is ours too */
    CHECK(trial_play_key(1, now) == 0);             /* normal from now on */
    CHECK(trial_play_key(0, now) == 0);
    /* The screen disappears while the key is held. */
    fresh("ok"); trial_shown(1, now); trial_play_key(1, now);
    tick(1000); trial_shown(0, now); tick(100);
    CHECK(snap().hold == 0);
    trial_shown(1, now);
    for (int i = 0; i < 40; i++) { trial_shown(1, now); tick(100); }
    CHECK(!snap().saving && calls() == 0);
    CHECK(trial_play_key(0, now) == 1);
    /* The frontend dies. */
    fresh("ok"); trial_shown(1, now); trial_play_key(1, now);
    for (int i = 0; i < 40; i++) tick(100);
    CHECK(!snap().saving && calls() == 0);
    trial_play_key(0, now);
    /* The key went down before the screen was there: not a confirmation. */
    fresh("ok");
    CHECK(trial_play_key(1, now) == 0);
    for (int i = 0; i < 40; i++) { trial_shown(1, now); tick(100); }
    CHECK(!snap().saving && calls() == 0);
    CHECK(trial_play_key(0, now) == 0);
}
#endif

/* ---- through the RPC dispatch ------------------------------------------ */
static char buf[1 << 17];
static size_t len;
static RpcServer *srv;
static RpcInproc *ip;

static const char *ask(const char *line) {
    len = 0;
    rpc_inproc_write(ip, line, strlen(line));
    for (ssize_t r; len < sizeof(buf) - 1 &&
                    (r = rpc_inproc_read(ip, buf + len, sizeof(buf) - 1 - len)) > 0;) len += (size_t)r;
    buf[len] = 0;
    return buf;
}
static char gen[128];   /* the session every change has to name */
static const char *ask_method(const char *method, const char *params) {
    char line[600];
    size_t n = strlen(params);
    snprintf(line, sizeof(line), "{\"id\":7,\"method\":\"%s\",\"params\":%.*s%s%s}}\n", method,
             (int)(n - 1), params, gen[0] && n > 2 ? "," : "", gen);
    return ask(line);
}
#define ASK(m, p) ask_method(m, p)
static int says(const char *text) { return strstr(buf, text) != NULL; }

static void test_rpc(void) {
    static PlayerCore core;
    memset(&core, 0, sizeof(core));
    srv = rpc_server_create(&core);
    ip = srv ? rpc_server_open_inproc(srv) : NULL;
    CHECK(ip != NULL);
    if (!ip) return;
    ASK("session.hello", "{\"protocol_version\":2,\"client\":\"t\",\"role\":\"primary\",\"subscribe\":[\"*\"]}");
    CHECK(says("\"result\""));
    const char *g = strstr(buf, "\"session_generation\":{"), *e = g ? strchr(g, '}') : NULL;
    CHECK(e != NULL);
    if (e) snprintf(gen, sizeof(gen), "%.*s", (int)(e + 1 - g), g);
#if MUSICOS_FEATURE_TRIAL
    fresh("ok"); now = core_now_ms();               /* the clock of the dispatch */
    trial_setup(dir, path("script"), NULL); trial_tick(now, 1);
    ASK("trial.get", "{}");
    CHECK(says("\"active\":true") && says("\"left\":300") && says("\"timer_ok\":true"));
    ASK("trial.confirm", "{\"op_id\":\"a1\"}");
    CHECK(says("\"error\"") && calls() == 0);       /* nothing shown */

    /* USB mode: refused before the music stops or webd is told to be quiet. */
    CHECK(storage_ums_refusal() != NULL);
    ASK("storage.ums", "{\"on\":true,\"op_id\":\"u1\"}");
    CHECK(says("\"BUSY\"") && says("TRIAL_CONFIRM_FIRST") && !says("web.changed"));
    ASK("storage.ums", "{\"on\":true,\"op_id\":\"u1\"}");
    CHECK(says("TRIAL_CONFIRM_FIRST"));                     /* the op is recorded */
    ASK("storage.ums", "{\"on\":false,\"op_id\":\"u2\"}");
    CHECK(!says("TRIAL_CONFIRM_FIRST"));                    /* off is always allowed */
    JsonWriter w; char doc[256]; const char *code = NULL, *msg = NULL;
    JsonVal nodes[16];
    json_init(&w, doc, sizeof(doc));
    JsonVal *on = json_parse("{\"on\":true}", 11, nodes, 16);
    CHECK(rpc_find_method("storage.ums")->fn(srv, &srv->clients[0], on, &w, &code, &msg) != 0);
    CHECK(msg && strstr(msg, "TRIAL_CONFIRM_FIRST"));
    char err[128] = "";
    CHECK(storage_ums_start(err, sizeof(err)) != 0 && !strcmp(err, "@i18n:TRIAL_CONFIRM_FIRST"));
    ASK("system.switch_frontend", "{\"id\":\"classic\",\"op_id\":\"f1\"}");
    CHECK(says("\"BUSY\"") && says("TRIAL_CONFIRM_FIRST"));

    /* Someone in the network can neither look nor confirm. */
    ASK("trial.shown", "{\"on\":true}");
    CHECK(says("\"result\""));
    srv->clients[0].role = RPC_ROLE_WEBD;
    ASK("trial.confirm", "{\"op_id\":\"a2\"}");
    CHECK(says("ROLE_TAKEN") && calls() == 0);
    ASK("trial.shown", "{\"on\":true}");
    CHECK(says("ROLE_TAKEN"));
    srv->clients[0].role = RPC_ROLE_OBSERVER;
    ASK("trial.confirm", "{\"op_id\":\"a3\"}");
    CHECK(says("ROLE_TAKEN") && calls() == 0);
    ASK("trial.shown", "{\"on\":true}");
    CHECK(says("ROLE_TAKEN"));
    srv->clients[0].role = RPC_ROLE_PRIMARY;

    ASK("trial.shown", "{}");
    CHECK(says("BAD_PARAMS"));
    ASK("trial.shown", "{\"on\":1}");
    CHECK(says("BAD_PARAMS"));
    /* Every refusal is an error, not a result. */
    ASK("trial.shown", "{\"on\":true}");
    CHECK(symlink("restart", path("trial-boot.end")) == 0);
    ASK("trial.confirm", "{\"op_id\":\"e1\"}");
    CHECK(says("\"BUSY\"") && says("too late") && calls() == 0);
    unlink(path("trial-boot.end"));
    trial_setup(dir, path("nothing"), NULL); trial_tick(now, 1);
    ASK("trial.shown", "{\"on\":true}");
    ASK("trial.confirm", "{\"op_id\":\"e2\"}");
    CHECK(says("IO_ERROR") && calls() == 0);
    trial_setup(dir, path("script"), NULL); trial_tick(now, 1);

    unsigned seen = srv->request_seq;               /* frames are not the user */
    ASK("trial.shown", "{\"on\":true}");
    ASK("trial.get", "{}");
    CHECK(srv->request_seq == seen);
    ASK("trial.confirm", "{\"op_id\":\"a4\"}");
    CHECK(says("\"saving\":true"));
    settle();
    ASK("trial.get", "{}");
    CHECK(says("\"active\":false"));
    CHECK(!storage_ums_refusal());
    ASK("storage.ums", "{\"on\":true,\"op_id\":\"u3\"}");
    CHECK(!says("TRIAL_CONFIRM_FIRST"));
    CHECK(storage_ums_start(err, sizeof(err)) != 0 && !strstr(err, "TRIAL"));
    ASK("system.switch_frontend", "{\"id\":\"none\",\"op_id\":\"f2\"}");
    CHECK(says("NOT_FOUND"));
    unlink(path("trial-boot.ok"));
    CHECK(storage_ums_refusal() != NULL);           /* the file, not memory */
    put("trial-boot.ok", "ok");

    /* The same when musicOS itself runs from the storage it would share. */
    ASK("storage.get", "{}");
    CHECK(says("\"ums_active\"") && !says("ums_in_menu"));
    system_image("/contents/musicOS/rootfs-a.ext4");
    ASK("storage.get", "{}");
    CHECK(says("\"ums_in_menu\":true"));
    ASK("storage.ums", "{\"on\":true,\"op_id\":\"m1\"}");
    CHECK(says("\"BUSY\"") && says("STOR_UMS_IN_MENU") && !says("web.changed"));
    ASK("storage.ums", "{\"on\":true,\"op_id\":\"m1\"}");
    CHECK(says("STOR_UMS_IN_MENU"));
    ASK("storage.ums", "{\"on\":false,\"op_id\":\"m2\"}");
    CHECK(!says("STOR_UMS_IN_MENU"));
    json_init(&w, doc, sizeof(doc)); code = msg = NULL;
    CHECK(rpc_find_method("storage.ums")->fn(srv, &srv->clients[0], on, &w, &code, &msg) != 0);
    CHECK(msg && !strcmp(msg, "@i18n:STOR_UMS_IN_MENU"));
    CHECK(storage_ums_start(err, sizeof(err)) != 0 && !strcmp(err, "@i18n:STOR_UMS_IN_MENU"));
    system_image("/opt3/musicOS/rootfs-a.ext4");
    ASK("storage.get", "{}");
    CHECK(says("\"ums_active\"") && !says("ums_in_menu"));
    ASK("storage.ums", "{\"on\":true,\"op_id\":\"m3\"}");
    CHECK(!says("STOR_UMS_IN_MENU"));
    storage_ums_policy_setup(NULL, NULL);
#else
    trial_setup(dir, path("script"), NULL);
    ASK("trial.get", "{}"); CHECK(says("METHOD_NOT_FOUND"));
    ASK("trial.shown", "{\"on\":true}"); CHECK(says("METHOD_NOT_FOUND"));
    ASK("trial.confirm", "{\"op_id\":\"a1\"}"); CHECK(says("METHOD_NOT_FOUND"));
    ASK("storage.ums", "{\"on\":true,\"op_id\":\"u1\"}"); CHECK(!says("TRIAL_CONFIRM_FIRST"));
    CHECK(!trial_active() && !snap().active);
    system_image("/contents/musicOS/rootfs-a.ext4");
    CHECK(!storage_ums_refusal());
    ASK("storage.get", "{}"); CHECK(says("\"ums_active\"") && !says("ums_in_menu"));
    ASK("storage.ums", "{\"on\":true,\"op_id\":\"m1\"}"); CHECK(!says("STOR_UMS_IN_MENU"));
    CHECK(!trial_play_key(1, now) && !trial_play_key(0, now));
#endif
    rpc_inproc_close(ip);
    rpc_server_close(srv);
}

int main(void) {
    snprintf(dir, sizeof(dir), "/tmp/trial-test.XXXXXX");
    if (!mkdtemp(dir)) return 2;
    char text[700];
    snprintf(text, sizeof(text),
             "#!/bin/sh\ncd '%s' || exit 9\n[ \"$1\" = confirm ] || exit 2\necho x >> calls\n"
             "case $(cat mode) in\nok) echo ok > trial-boot.ok ;;\nfail) exit 1 ;;\nlie) ;;\n"
             "hang) echo x > hung; exec sleep 5 ;;\n"
             "wait) i=0; until [ -e go ] || [ $i -ge 1000 ]; do i=$((i + 1)); sleep 0.01; done; echo ok > trial-boot.ok ;;\n"
             "esac\n", dir);
    put("script", text);
    chmod(path("script"), 0755);
    CHECK(!trial_active() && !storage_ums_refusal());   /* desktop default: none */
    test_hold();
#if MUSICOS_FEATURE_TRIAL
    test_state(); test_end(); test_newer(); test_confirm(); test_shown(); test_play();
#endif
    test_rpc();
    snprintf(text, sizeof(text), "rm -rf '%s'", dir);
    if (system(text) != 0) failures++;
    printf("trial_test: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
