#!/usr/bin/env python3
"""Do the tests notice when the NW-A55 start code is broken on purpose?

  scripts/boot-fallback-test.sh --mutate [what...] [options]

Every entry of scripts/mutations.py is one deliberate mistake.  It is made in a
copy of the working tree and the tests that should notice it are run there; the
working tree itself is never changed.  A mistake nobody notices is a gap in the
tests, one that changes nothing in the file is an error here.

what: boot (start scripts, boot menu, ramdisk, 5 minutes of trial start), player
(screen, daemon and launcher during the trial start), all (default), or a part
of a file name such as init or trial_state.

  --short        a fixed selection, some minutes, for CI
  --only TEXT    only mistakes with TEXT in "file: name"
  --jobs N       that many at a time, default: half of the processors
  --minutes M    start no new ones after M minutes; what is left counts as not done
  --equivalent   also the mistakes known to change nothing, see mutations.py
  --logs DIR     output of the tests, default .tmp/mutate-logs
  --resume       after an interrupted run with the same --logs: only what it did not
                 see noticed; after any change to the code everything again
  --list         show the selection, run nothing

Needs what the tests need, on Linux as in .github/workflows/nw-a55.yml.  On a
Mac: Homebrew with make, pkg-config and the libraries, scripts/mac-shim stands in
for the Linux headers.  If taglib is somewhere else, PKG_CONFIG_PATH.
Do not run other start tests meanwhile: they measure time.

"wrong cases": noticed, but only by all the start tests, which takes ten minutes,
and not by the cases named in mutations.py.  Correct the test or the entry.

Exit code 0: tests pass without a mistake and every mistake was noticed, by its
own cases if it names some.
"""
import argparse
import hashlib
import os
import queue
import re
import shutil
import signal
import subprocess
import sys
import tempfile
import threading
import time
from concurrent.futures import ThreadPoolExecutor

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mutations  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
MAC = sys.platform == "darwin"
MAKE = "gmake" if shutil.which("gmake") else "make"
# Seconds for one run of the tests.  Reaching it is a result of its own, not
# "noticed": a test must say what is wrong.
LIMIT = {"sh": 1200, "trial": 1200, "build": 450, "profile": 240, "table": 600, "menu": 300, "ums": 120,
         "state": 120, "storage": 120, "guard": 300, "out": 180, "audio": 400, "source": 120, "pages": 300, "classic": 60, "jack": 60, "font": 300, "letters": 60, "rpc": 400, "ui": 300, "daemon": 300, "launcher": 300,
         "strings": 120, "polish": 120, "language": 120, "toast": 60, "accents": 120,
         "image": 200, "kernel": 120, "base": 240, "ciimage": 200, "complete": 120,
         "qemu": 600, "ext4": 60, "mistakes": 300}
PLAYER = ("state", "storage", "pages", "toast", "rpc", "ui", "daemon", "launcher")
# A run without this line did not get as far as testing.
FINISHED = {"sh": "boot-fallback-test, a55", "trial": "boot-fallback-test, a55", "build": "boot-unchanged-test, a55",
            "profile": " passed, ", "table": "dac-table-test: ", "font": "a55-font-copy-test: ", "letters": "a55-font-check-test: ", "menu": "passed,", "ums": "ums_test: ",
            "state": "checks, ", "storage": "checks, ", "guard": "dac_guard_test: ", "out": "out_guard_test: ", "audio": "audio_guard_test: ", "source": "dac-source-check: ", "pages": "wireless_ui_test: ", "classic": "classic_settings_test: ", "jack": "jack_test: ", "rpc": "rpc_test: ", "ui": "checks, ", "daemon": "checks, ", "launcher": "launcher_test: ",
            "image": "image-guard-test: ", "kernel": "kernel-310-check-test: ", "base": "a55-ci-base-test: ",
            "ciimage": "a55-ci-image-test: ", "complete": "a55-image-check-test: ",
            "qemu": "a55-qemu-test: ", "ext4": "ext4-options-test: ",
            "mistakes": "a55-mistakes-test: ", "strings": "i18n-check-test: ", "polish": "polish_test: ", "toast": "toast_test: ", "accents": "-test: ",
            "language": "default_lang_test: "}
NOTICED, WRONG, MISSED, SLOW, BROKEN, SKIPPED = "noticed", "wrong cases", "NOT NOTICED", "TIME LIMIT", "NO RESULT", "not done"

print_lock = threading.Lock()
running, running_lock = set(), threading.Lock()


def say(text):
    with print_lock:
        print(time.strftime("%H:%M:%S ") + text, flush=True)


# --- commands ------------------------------------------------------------------
def make_flags(libraries=True):
    if not MAC:
        return []
    brew = os.environ.get("HOMEBREW_PREFIX") or ("/opt/homebrew" if os.path.isdir("/opt/homebrew") else "/usr/local")
    paths = "-I%s/include -L%s/lib" % (brew, brew) if libraries else ""
    return ["HOST_CC=cc -Wno-unused-command-line-argument %s -I../scripts/mac-shim -include ../scripts/mac-shim/shim.h" % paths,
            "HOST_CXX=c++ -std=c++17 " + paths]


def bootui_flags(kind):
    if not MAC:
        return []
    ums = " -include ../scripts/mac-shim/ums.h" if kind == "ums" else ""
    return ["HOST_CC=cc -I../scripts/mac-shim -include ../scripts/mac-shim/shim.h" + ums]


def commands(kind, cases):
    """The runs that may notice a mistake of this kind, fastest first: [(argv, folder, environment)]."""
    player = [MAKE, "-C", "player", "DEVICE=a55"] + make_flags()
    start = "scripts/boot-fallback-test.sh"
    state = (["sh", "-c", "cc -O1 -g -I. -Isdk/include -Ishared/wire/include -o mutate_state "
              "tests/trial_state_test.c frontends/lvgl/page/trial_state.c && ./mutate_state"], "player", {})
    # With made-up libraries: the headers of the real ones would come first.
    fake = [MAKE, "-C", "player", "DEVICE=a55"] + make_flags(libraries=False)
    ui, daemon = (player + ["trial-ui-test"], ".", {}), (player + ["trial-test"], ".", {})
    if kind in ("sh", "trial"):
        # A second try could hide the mistake.
        every = [([start, "a55" if kind == "sh" else "trial"], ".", {"BOOT_TEST_AGAIN": "0"})]
        return ([([start, "a55"], ".", {"BOOT_TEST_CASES": cases, "BOOT_TEST_AGAIN": "0"})] if cases else []) + every
    return {
        "build": [(["scripts/boot-unchanged-test.sh", "a55"], ".", {})],
        "table": [(["python3", "scripts/dac-table-test.py"], ".", {})],
        "font": [(["python3", "scripts/a55-font-copy-test.py"], ".", {})],
        "letters": [(["python3", "scripts/a55-font-check-test.py"], ".", {})],
        "profile": [(["scripts/device-profile-test.sh"], ".", {})],
        "image": [(["python3", "scripts/image-guard-test.py"], ".", {})],   # Linux: a Mac has no debugfs
        "kernel": [(["python3", "scripts/kernel-310-check-test.py"], ".", {})],   # nor an ARM compiler
        "base": [(["scripts/a55-ci-base-test.sh"], ".", {})],
        "ciimage": [(["scripts/a55-ci-image-test.sh"], ".", {})],
        "complete": [(["python3", "scripts/a55-image-check-test.py"], ".", {})],
        "qemu": [(["python3", "scripts/a55-qemu-test.py"], ".", {})],
        "mistakes": [(["python3", "scripts/a55-mistakes-test.py"], ".", {})],   # Linux: debugfs
        "ext4": [(["python3", "scripts/ext4-options-test.py"], ".", {})],   # nor mkfs.ext4: only the text
        "menu": [([MAKE, "-C", "bootui", "timeout-test", "DEVICE=a55"] + bootui_flags(kind), ".", {})],
        "ums": [([MAKE, "-C", "bootui", "test", "DEVICE=a55"] + bootui_flags(kind), ".", {})],
        "state": [state, ui, daemon],
        "storage": [(player + ["ums-storage-test"], ".", {}), daemon],
        "guard": [(fake + ["dac-guard-test"], ".", {})],
        "out": [(fake + ["out-guard-test"], ".", {})],
        "audio": [(fake + ["audio-guard-test"], ".", {})],
        "source": [(fake + ["dac-source-check"], ".", {})],
        "strings": [(["python3", "scripts/i18n-check-test.py"], ".", {})],
        "polish": [(fake + ["polish-test"], ".", {})],
        "language": [(fake + ["default-lang-test"], ".", {})],
        "pages": [(player + ["wireless-ui-test"], ".", {})],
        "toast": [(player + ["toast-test"], ".", {})],
        # Linux: a Mac has no two files with one name.
        "accents": [(player + ["pl-text-test"], ".", {}), (player + ["pl-library-test"], ".", {})],
        "classic": [(fake + ["classic-settings-test"], ".", {})],
        "jack": [(fake + ["jack-test"], ".", {})],
        "rpc": [(player + ["rpc-test"], ".", {})],     # Linux: not all of it passes on a Mac
        "ui": [ui],
        "daemon": [daemon],
        # launcher-test itself also starts the real interfaces, which need a display.
        "launcher": [(["sh", "-c", 'rm -f musicos-launcher; cd .. && "$@" && cd player && '
                       "cc -O1 -g -DMUSICOS_HOST -DMUSICOS_FEATURE_TRIAL=1 -I. -o launcher_test tests/launcher_test.c && "
                       "./launcher_test", "sh"] + player + ["musicos-launcher"], "player", {})],
    }[kind]


def processes():
    """[(pid, command line)]; a small container has no ps."""
    if MAC:
        text = subprocess.run(["ps", "-axo", "pid=,command="], stdout=subprocess.PIPE, text=True, errors="replace").stdout
        return [(int(p), c) for p, _, c in (l.strip().partition(" ") for l in text.splitlines())]
    found = []
    for pid in filter(str.isdigit, os.listdir("/proc")):
        try:
            with open("/proc/%s/cmdline" % pid, "rb") as f:
                found.append((int(pid), f.read().replace(b"\0", b" ").decode(errors="replace")))
        except OSError:
            pass
    return found


def stop(tree, p=None):
    """Only what this run started: its group and whatever names its folder."""
    for sig in (signal.SIGTERM, signal.SIGKILL):
        if p:
            try:
                os.killpg(p.pid, sig)
            except (ProcessLookupError, PermissionError):
                pass
        for pid, command in processes():
            if tree + "/" in command and pid != os.getpid():
                try:
                    os.kill(pid, sig)
                except (ProcessLookupError, PermissionError):
                    pass
        time.sleep(1)
    if p:
        p.wait()


def run(tree, kind, command, log):
    """(result, first complaint)"""
    argv, folder, extra = command
    with open(log, "a") as f:
        begin = f.tell()
        p = subprocess.Popen(argv, cwd=os.path.join(tree, folder), env=dict(os.environ, **extra), stdin=subprocess.DEVNULL,
                             stdout=f, stderr=f, start_new_session=True)
        with running_lock:
            running.add((tree, p))
        try:
            rc = p.wait(LIMIT[kind])
        except subprocess.TimeoutExpired:
            stop(tree, p)
            return SLOW, "after %d s" % LIMIT[kind]
        finally:
            with running_lock:
                running.discard((tree, p))
    with open(log, errors="replace") as f:
        f.seek(begin)
        text = f.read()
    bad = re.findall(r"^(?:\[\w+\] )*(FAIL.*)", text, re.M)
    if bad and rc != 0:
        return NOTICED, "%d, e.g. %s" % (len(bad), re.sub(r"\s+", " ", bad[0])[:130])
    if rc != 0:
        return BROKEN, "exit code %d without a FAIL line, see %s" % (rc, log)
    if FINISHED[kind] not in text:
        return BROKEN, "no summary, see " + log
    again = re.search(r"^passed only at the second try.*", text, re.M)
    return MISSED, again.group() if again else ""


def complaints(log):
    """Everything the tests said, except for what was fine."""
    with open(log, errors="replace") as f:
        return "".join(line for line in f if not line.startswith("ok "))


def attempt(tree, kind, runs, log):
    if os.path.exists(log):
        os.remove(log)
    result = MISSED, ""
    for i, command in enumerate(runs):
        result = run(tree, kind, command, log)
        if result[0] != MISSED:
            if i and kind in ("sh", "trial"):  # these also fail when the computer stalls
                result = WRONG if result[0] == NOTICED else result[0], "ONLY BY ALL CASES, look at the log: " + result[1]
            break
    return result


# --- copies ----------------------------------------------------------------------
def make_base(where, player):
    # A clone, because boot-unchanged-test.sh compares with the authors' commit.
    subprocess.run(["git", "clone", "-q", "--shared", "--no-checkout", ROOT, where], check=True)
    files = subprocess.run(["git", "ls-files", "-z", "-co", "--exclude-standard"], cwd=ROOT, stdout=subprocess.PIPE, check=True).stdout
    for name in filter(None, files.decode().split("\0")):
        source, target = os.path.join(ROOT, name), os.path.join(where, name)
        if not os.path.lexists(source):
            continue  # deleted, not committed yet
        os.makedirs(os.path.dirname(target), exist_ok=True)
        shutil.copy2(source, target, follow_symlinks=False)
    if not player:
        return True
    lvgl = "player/third_party/lvgl"
    if not os.path.exists(os.path.join(ROOT, lvgl, ".fetched")):
        say("LVGL is missing: player/scripts/fetch-lvgl.sh")
        return False
    os.makedirs(os.path.dirname(os.path.join(where, lvgl)), exist_ok=True)
    os.symlink(os.path.join(ROOT, lvgl), os.path.join(where, lvgl))
    log = os.path.join(where, "build.log")
    begin = time.time()
    with open(log, "w") as f:
        for target in ("daemon-host", "ctl", "trial-test", "trial-ui-test"):
            rc = subprocess.run([MAKE, "-C", "player", "-j%d" % (os.cpu_count() or 2), target, "DEVICE=a55"] + make_flags(),
                                cwd=where, stdin=subprocess.DEVNULL, stdout=f, stderr=f).returncode
            if rc != 0:
                f.flush()
                with open(log, errors="replace") as g:
                    print("".join(g.readlines()[-30:]))
                say("%s fails without any mistake" % target)
                return False
    say("player built in %d s" % (time.time() - begin))
    return True


def copy_tree(source, target):  # shares the blocks where the file system can
    subprocess.run(["cp", "-cRp", source, target] if MAC else ["cp", "-a", "--reflink=auto", source, target], check=True)


def remove_tree(path):
    shutil.rmtree(path, ignore_errors=True)
    if os.path.exists(path):  # the tests leave read-only folders behind when they are stopped
        subprocess.run(["chmod", "-R", "u+w", path], stderr=subprocess.DEVNULL)
        shutil.rmtree(path, ignore_errors=True)


def remove_leftovers():
    """Of earlier runs that were killed: their tests go on by themselves."""
    top = os.path.join(ROOT, ".tmp")
    for name in os.listdir(top):
        path = os.path.join(top, name)
        if not name.startswith("mutate.") or not os.path.isfile(os.path.join(path, "pid")):
            continue
        with open(os.path.join(path, "pid")) as f:
            pid = int(f.read() or 0)
        if not any(p == pid and "mutate.py" in c for p, c in processes()):
            say("removing what an interrupted run left behind: " + name)
            stop(path)
            remove_tree(path)


def fingerprint():
    """Of the working tree, except for notes: a result only counts for the code it came from."""
    files = subprocess.run(["git", "ls-files", "-z", "-co", "--exclude-standard"], cwd=ROOT, stdout=subprocess.PIPE, check=True).stdout
    total = hashlib.sha256()
    for name in sorted(filter(None, files.decode().split("\0"))):
        path = os.path.join(ROOT, name)
        if name.endswith(".md") or name.startswith(".github/") or not os.path.isfile(path):
            continue
        with open(path, "rb") as f:
            total.update(b"%s\0%s\0" % (name.encode(), hashlib.sha256(f.read()).digest()))
    return total.hexdigest()


# --- one mistake --------------------------------------------------------------------
def broken_text(m, good):
    """The file with the mistake, or None if it does not fit the file any more."""
    try:
        bad = m.change(good)
    except (AssertionError, ValueError):
        return None
    return None if bad == good else bad


def one(tree, label, m, logs):
    path = os.path.join(tree, m.path)
    with open(path) as f:
        good = f.read()
    begin = time.time()
    try:
        with open(path, "w") as f:
            f.write(broken_text(m, good))
        log = os.path.join(logs, re.sub(r"\W+", "-", "%s-%s" % (os.path.basename(m.path), m.name)) + ".log")
        result, detail = attempt(tree, m.kind, commands(m.kind, m.cases), log)
    finally:
        with open(path, "w") as f:
            f.write(good)
    if m.same:  # expected to go unnoticed; if not, mutations.py is out of date
        result, detail = (NOTICED, "nothing, as expected: " + m.same) if result == MISSED else (MISSED, "but it is said to change nothing: " + detail)
    say("%-11s %s %s (%d s) %s" % (result, label, m, time.time() - begin, detail))
    return result


def select(args):
    chosen = []
    for m in mutations.ALL:
        if args.what and not any(w in ("all", m.group) or w in os.path.basename(m.path) for w in args.what):
            continue
        if (args.short and not m.short) or (args.only and args.only not in str(m)) or (m.same and not args.equivalent):
            continue
        chosen.append(m)
    return chosen


def main():
    parser = argparse.ArgumentParser(prog="boot-fallback-test.sh --mutate", description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("what", nargs="*")
    parser.add_argument("--short", action="store_true")
    parser.add_argument("--only")
    parser.add_argument("--jobs", type=int, default=max(2, (os.cpu_count() or 2) // 2))
    parser.add_argument("--minutes", type=float)
    parser.add_argument("--equivalent", action="store_true")
    parser.add_argument("--logs", default=os.path.join(ROOT, ".tmp", "mutate-logs"))
    parser.add_argument("--resume", action="store_true")
    parser.add_argument("--list", action="store_true")
    args = parser.parse_args()
    todo = select(args)
    if not todo:
        parser.error("nothing selected")

    unfit = []
    for m in todo:
        with open(os.path.join(ROOT, m.path)) as f:
            if broken_text(m, f.read()) is None:
                unfit.append(m)
    for m in unfit:
        print("does not fit the file any more: %s" % m)
    if args.list:
        for m in todo:
            print("%-8s %s%s" % (m.kind, m, "  [changes nothing: %s]" % m.same if m.same else ""))
        print("%d mistakes" % len(todo))
    if args.list or unfit:
        return 2 if unfit else 0

    logs = os.path.abspath(args.logs)
    os.makedirs(logs, exist_ok=True)
    os.makedirs(os.path.join(ROOT, ".tmp"), exist_ok=True)
    for sig in (signal.SIGTERM, signal.SIGHUP):
        signal.signal(sig, lambda *_: sys.exit(1))
    remove_leftovers()
    # The first line is the code, then one line for every mistake that was noticed.
    done_file, code, before = os.path.join(logs, "noticed.txt"), fingerprint(), len(todo)
    done = []
    if args.resume and os.path.exists(done_file):
        with open(done_file) as f:
            done = f.read().splitlines()
        if done[:1] != [code]:
            say("the code has changed since the last run: everything again")
            done = []
    if not done:
        with open(done_file, "w") as f:
            f.write(code + "\n")
    todo = [m for m in todo if str(m) not in done[1:]]
    if before != len(todo):
        say("%d of %d already noticed, not repeated" % (before - len(todo), before))
    if not todo:
        return 0
    # The ending keeps Spotlight away, which otherwise takes two processors.
    work = tempfile.mkdtemp(prefix="mutate.", suffix=".noindex", dir=os.path.join(ROOT, ".tmp"))
    with open(os.path.join(work, "pid"), "w") as f:
        f.write(str(os.getpid()))
    os.chmod(work, 0o755)  # as root the start tests run as another user
    begin = time.time()
    count = dict.fromkeys((NOTICED, WRONG, MISSED, SLOW, BROKEN, SKIPPED), 0)
    stopping = threading.Event()
    say("%d mistakes, %d at a time" % (len(todo), args.jobs))
    try:
        base = os.path.join(work, "base")
        if not make_base(base, any(m.kind in PLAYER for m in todo)):
            return 2
        trees = queue.Queue()
        for i in range(args.jobs):
            copy_tree(base, os.path.join(work, "t%d" % i))
            trees.put(os.path.join(work, "t%d" % i))

        def with_tree(work_on):
            tree = trees.get()
            try:
                return SKIPPED if stopping.is_set() else work_on(tree)
            finally:
                trees.put(tree)

        # Without a mistake everything has to pass, under the same load.
        def control(kind):
            t = time.time()
            cases = "|".join(sorted({m.cases for m in todo if m.kind == kind and m.cases}))
            log = os.path.join(logs, "000-%s.log" % kind)
            runs = commands(kind, cases)[:1] if cases else commands(kind, None)
            if kind in ("sh", "trial"):  # as without --mutate: what fails is tried once more
                runs = [(argv, folder, dict(extra, BOOT_TEST_AGAIN="1")) for argv, folder, extra in runs]
            result, detail = with_tree(lambda tree: attempt(tree, kind, runs, log))
            say("without a mistake, %s: %s (%d s) %s" % (kind, "passes" if result == MISSED else "FAILS", time.time() - t, detail))
            if result != MISSED:
                with print_lock:
                    print(complaints(log), flush=True)
            return result == MISSED

        def job(i, m):
            if args.minutes and time.time() - begin > args.minutes * 60:
                say("%-11s %s" % (SKIPPED, m))
                return SKIPPED
            result = with_tree(lambda tree: one(tree, "%d/%d" % (i, len(todo)), m, logs))
            if result == NOTICED:
                with print_lock, open(done_file, "a") as f:
                    f.write("%s\n" % m)
            return result

        with ThreadPoolExecutor(args.jobs) as pool:
            try:
                if not all(list(pool.map(control, [k for k in LIMIT if any(m.kind == k for m in todo)]))):
                    return 2
                for f in [pool.submit(job, i, m) for i, m in enumerate(todo, 1)]:
                    count[f.result()] += 1
            except BaseException:  # interrupted: let nothing go on in the background
                stopping.set()
                with running_lock:
                    left = list(running)
                for tree, p in left:
                    stop(tree, p)
                raise
    finally:
        remove_tree(work)
    say("%d min: %s" % ((time.time() - begin) / 60, ", ".join("%s %d" % (k, v) for k, v in count.items() if v)))
    return 0 if count[NOTICED] == len(todo) else 1


if __name__ == "__main__":
    sys.exit(main())
