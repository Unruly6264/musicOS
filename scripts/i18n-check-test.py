#!/usr/bin/env python3
"""Tests scripts/i18n-check.py and i18n_polish.py with a small made-up catalog.

Exit code 0: everything passed.
"""
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
I18N = "player/shared/i18n/"
WORDS = "scripts/pl-glossary.txt"
LIST, SOME, DAEMON, ALL, CODE = I18N + "str_list.h", I18N + "pl/pl_some.h", I18N + "pl/pl_daemon.h", I18N + "pl/pl_all.h", "player/frontends/lvgl/list.c"
GOOD = {
    WORDS: '# English | Polish | short | needed | forbidden\n# Words\n\nTrack, song | utwór | utw. | Utw | Ścieżk, piosen\n'
           'level | poziom | poz. | poziom, poz. |\nlate | późno | | późn | spóźn\n'
           '! STR_FULL | volume | said otherwise here\nvolume | poziom | | poziom |\n',
    I18N + "str_common.h": '/* I18N_ENTRY(id, zh, en) */\nI18N_ENTRY(STR_EMPTY, "", "")\nI18N_ENTRY(STR_SAVE, "保存", "Save")\n'
                           'I18N_ENTRY(STR_CHINESE, "简体中文", "简体中文")\n',
    LIST: 'I18N_ENTRY(STR_TRACKS, "%d 首", "%d tracks")\nI18N_ENTRY(STR_BANDS, "%d 段%s", "%d bands on%s")\n'
          'I18N_ENTRY(STR_LEVEL, "%d%%", "Level %d%%")\nI18N_ENTRY(STR_FULL, "100% 音量", "100% volume")\n'
          'I18N_ENTRY(STR_LATE, "%d ms", "%d ms late")\nI18N_ENTRY(STR_SIZE, "%s %zu", "%s, %zu bytes")\n',
    I18N + "str_daemon.h": '#if X\nI18N_TOKEN(STR_DM_RATE, "RATE", "{0} Hz {1}", "Rate {0} Hz, not {1}")\n#endif\n'
                           'I18N_TOKEN(STR_DM_BUSY, "BUSY", "忙", "Busy")\n',
    ALL: '/* I18N_PL(id, "English text", "po polsku") */\n#include "shared/i18n/pl/pl_some.h"\n#include "shared/i18n/pl/pl_daemon.h"\n',
    SOME: '/* I18N_PL3(id, ...) for TRN() */\nI18N_PL3(STR_TRACKS, "%d tracks", "%d utwór", "%d utwory", "%d utworów")\n'
          'I18N_PL(STR_BANDS, "%d bands on%s", "Aktywne pasma: %d%s")\nI18N_PL(STR_LEVEL, "Level %d%%", "Poziom: %d%%")\n'
          'I18N_PL(STR_FULL, "100% volume", "100% głośności")\nI18N_PL(STR_LATE, "%d ms late", "%d ms opóźnienia")\n'
          'I18N_PL(STR_CHINESE, "简体中文", "简体中文")\n'
          'I18N_PL3(STR_SIZE, "%s, %zu bytes", "%s, %zu bajt", "%s, %zu bajty", "%s, %zu bajtów")\n',
    DAEMON: 'I18N_PL(STR_DM_RATE, "Rate {0} Hz, not {1}", "Nie {1}, tylko {0} Hz")\nI18N_PL(STR_DM_BUSY, "Busy", "Zajęte")\n',
    CODE: 'a(TRN(STR_TRACKS, n), n); // STR_TRACKS\nb(TR(STR_BANDS), "http://x");\n/* TR(STR_TRACKS)\n */ c(TRN( STR_SIZE, n));\n',
    "player/shared/i18n.h": "#define TRN(id, n) i18n_str_n((id), (long)(n))\n",
}
good = bad = 0


def run(files):
    with tempfile.TemporaryDirectory() as root:
        os.mkdir(os.path.join(root, "scripts"))
        for name in ("i18n-check.py", "i18n_polish.py"):
            shutil.copy(os.path.join(HERE, name), os.path.join(root, "scripts"))
        for name, text in files.items():
            os.makedirs(os.path.dirname(os.path.join(root, name)), exist_ok=True)
            with open(os.path.join(root, name), "w", encoding="utf-8") as f:
                f.write(text)
        p = subprocess.run([sys.executable, os.path.join(root, "scripts", "i18n-check.py"), "--strict-cjk"],
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, encoding="utf-8",
                           env={**os.environ, "PYTHONIOENCODING": "utf-8"})
        return p.returncode, p.stdout


def check(label, ok, more):
    global good, bad
    good, bad = good + bool(ok), bad + (not ok)
    print("%-5s %s%s" % ("ok" if ok else "FAIL", label, "" if ok else "\n" + str(more)))


def changed(edits):
    files = dict(GOOD)
    for path, old, new in edits:
        assert old is None or files[path].count(old) == 1, (path, old)
        files[path] = new if old is None else files[path].replace(old, new)
    return files


def wrong(label, *edits, says, errors=1):
    """Exactly these errors: a check that complains about everything is no check."""
    rc, out = run(changed(edits))
    lines = [line for line in out.splitlines() if line.startswith("ERROR: ")]
    check(label, rc == 1 and len(lines) == errors and any(says in line for line in lines), "exit %d\n%s" % (rc, out))


def fine(label, *edits, says="i18n-check: OK"):
    rc, out = run(changed(edits))
    check(label, rc == 0 and says in out, "exit %d\n%s" % (rc, out))


fine("the catalog as it should be", says="i18n-check: OK (11 catalog entries)")
fine("what is still in English is named", says="Polish: 9 of 11 translated, still in English: common 1\n")
fine("nothing left", (SOME, "I18N_PL(STR_LATE", 'I18N_PL(STR_SAVE, "Save", "Zapisz")\nI18N_PL(STR_LATE'),
     says="Polish: 10 of 11 translated\n")

# The English text and the id
wrong("English text changed by the authors", (LIST, '"Level %d%%"', '"Loudness %d%%"'), says='STR_LEVEL was translated from "Level %d%%", now it is "Loudness %d%%"')
wrong("English text changed, three forms", (LIST, '"%d tracks"', '"%d songs"'), says="STR_TRACKS was translated from")
wrong("English text of a message changed", (I18N + "str_daemon.h", '"Busy"', '"In use"'), says="STR_DM_BUSY was translated from")
wrong("id that does not exist", (SOME, "I18N_PL(STR_LATE", 'I18N_PL(STR_GONE, "Gone", "Nie ma")\nI18N_PL(STR_LATE'), says="STR_GONE is in no str_*.h")
wrong("translated twice in a file", (SOME, "I18N_PL(STR_LATE", 'I18N_PL(STR_LEVEL, "Level %d%%", "Poziom: %d%%")\nI18N_PL(STR_LATE'), says="STR_LEVEL is already in pl_some.h")
wrong("translated twice in two files", (SOME, "I18N_PL(STR_LATE", 'I18N_PL(STR_DM_BUSY, "Busy", "Zajęte")\nI18N_PL(STR_LATE'), says="STR_DM_BUSY is already in pl_daemon.h")
wrong("string of another catalog", (DAEMON, "I18N_PL(STR_DM_BUSY", 'I18N_PL(STR_SAVE, "Save", "Zapisz")\nI18N_PL(STR_DM_BUSY'), says="STR_SAVE belongs to str_common.h")
wrong("entry nobody can read", (DAEMON, '"Zajęte"', '"Za" "jęte"'), says="2 entries, only 1 of them readable", errors=2)
fine("entry over two lines", (DAEMON, '"Busy", ', '"Busy",\n        '))

# % and {0}
wrong("% missing", (SOME, '"Poziom: %d%%"', '"Poziom: %%"'), says="STR_LEVEL: not the % of the English text")
wrong("%% missing", (SOME, '"Poziom: %d%%"', '"Poziom: %d"'), says="STR_LEVEL: not the % of the English text")
wrong("other %", (SOME, '"%d ms opóźnienia"', '"%s ms opóźnienia"'), says="STR_LATE: not the % of the English text")
wrong("other length of a %", (SOME, '"%s, %zu bajty"', '"%s, %d bajty"'), says="STR_SIZE: not the % of the English text")
wrong("% in another order", (SOME, '"Aktywne pasma: %d%s"', '"Aktywne%s pasma: %d"'), says="STR_BANDS: not the % of the English text")
wrong("lone % added", (DAEMON, '"Zajęte"', '"Zajęte w 100%"'), says="STR_DM_BUSY: not the % of the English text")
for k, form in enumerate(('"%d utwór"', '"%d utwory"', '"%d utworów"')):
    wrong("%% missing in form %d" % (k + 1), (SOME, form, form.replace("%d ", "")), says="STR_TRACKS: not the % of the English text")
wrong("{0} missing", (DAEMON, "tylko {0} Hz", "tylko Hz"), says="STR_DM_RATE: not the {0} of the English text")
wrong("{0} twice", (DAEMON, "Nie {1}", "Nie {0}"), says="STR_DM_RATE: not the {0} of the English text")

wrong("{1} missing", (DAEMON, "Nie {1}, tylko", "Tylko"), says="STR_DM_RATE: not the {0} of the English text")
wrong("{0} once more", (DAEMON, "tylko {0} Hz", "tylko {0} Hz, {0}"), says="STR_DM_RATE: not the {0} of the English text")

# The text itself
fine("empty in English too", (SOME, "I18N_PL(STR_LATE", 'I18N_PL(STR_EMPTY, "", "")\nI18N_PL(STR_LATE'))
fine("unit at the end of a sentence", (SOME, '"%d ms opóźnienia"', '"Uwaga! Opóźnienie %d ms."'))
wrong("Chinese, compatibility form", (DAEMON, '"Zajęte"', '"\uf900"'), says="STR_DM_BUSY: Chinese")
wrong("empty", (DAEMON, '"Zajęte"', '""'), says="STR_DM_BUSY: empty translation")
wrong("only a space", (DAEMON, '"Zajęte"', '" "'), says="STR_DM_BUSY: empty translation")
wrong("Chinese", (DAEMON, '"Zajęte"', '"忙"'), says="STR_DM_BUSY: Chinese")
wrong("Chinese punctuation", (DAEMON, '"Zajęte"', '"Zajęte。"'), says="STR_DM_BUSY: Chinese")
wrong("wide punctuation", (DAEMON, '"Zajęte"', '"Zajęte！"'), says="STR_DM_BUSY: Chinese")
wrong("Chinese in the last form", (SOME, '"%d utworów"', '"%d utworów 首"'), says="STR_TRACKS: Chinese")

# Full stops
BUSY = '"Zajęte"'
for text in ("Zajęte.", "Zajęte „teraz”.", "(Zajęte.)", "Zajęte o 10.30.", "Zajęte:\\nteraz.", "Zajęte, 5 min.", "Plik musicos.conf.", "To trwa 10."):
    wrong("one sentence with a full stop: " + text, (DAEMON, BUSY, '"%s"' % text), says="STR_DM_BUSY: one sentence, no full stop")
for text in ("Zajęte?", "Zajęte!", "Zajęte...", "Zajęte…", "Zajęte 2 godz.", "Stan: wył.", "Ekran (wył.)", "Wył.", "Wyk. alb.", "Maks. 5, kan. 3",
             "Min. 5 · Maks. 7", "Bufor/opóźn.", "Cyfry i - _ . ( )", "Wersja 1.0.44", "1. Zajęte", "Nazwa\\n2. Zajęte", "Zajęte\\nteraz"):
    fine("no sentence too much: " + text, (DAEMON, BUSY, '"%s"' % text))
for text in ("Zajęte. Poczekaj", "Zajęte? Poczekaj", "Zajęte... Poczekaj", "Zajęte. musicOS czeka", "Zajęte.\\nPoczekaj", "Zajęte. Czekaj.\\nPotem wróć",
             "Zajęte\\nPoczekaj. Potem wróć.", "Zajęte „teraz”. Poczekaj", "1. Zajęte.\\n2. Poczekaj", "Zajęte, 5 min. Poczekaj", "Ekran wył... Poczekaj"):
    wrong("full stop missing: " + text, (DAEMON, BUSY, '"%s"' % text), says="STR_DM_BUSY: more than one sentence")
for text in ("Zajęte. Poczekaj.", "Zajęte? Poczekaj.", "Zajęte. Poczekać?", "Zajęte. Poczekaj...", "Zajęte.\\n\\nPoczekaj.", "Zajęte. Czekaj 2 godz.",
             "1. Zajęte.\\n2. Poczekaj.", "Zajęte. Poczekaj „chwilę”.", "Zajęte. Do wyboru:\\nPoczekaj.", "Zajęte. Czekaj „chwilę.”\\n(Potem wróć.)"):
    fine("full stops as they should be: " + text, (DAEMON, BUSY, '"%s"' % text))
wrong("full stop in the last form only", (SOME, '"%d utworów"', '"%d utworów."'), says="STR_TRACKS: one sentence, no full stop")
fine("licences keep theirs", (SOME, "I18N_PL(STR_LATE", 'I18N_PL(STR_SET_LIC_X, "Free", "Wolne.")\nI18N_PL(STR_LATE'),
     (LIST, "I18N_ENTRY(STR_LATE", 'I18N_ENTRY(STR_SET_LIC_X, "自由", "Free")\nI18N_ENTRY(STR_LATE'))

# Files and what is missing
wrong("file not included", (ALL, '#include "shared/i18n/pl/pl_some.h"\n', ""), says="pl_some.h included 0 times")
wrong("file included twice", (ALL, '#include "shared/i18n/pl/pl_some.h"\n', '#include "shared/i18n/pl/pl_some.h"\n' * 2), says="pl_some.h included 2 times")
wrong("file only included in a comment", (ALL, '#include "shared/i18n/pl/pl_some.h"\n', '/* #include "shared/i18n/pl/pl_some.h" */\n'), says="pl_some.h included 0 times")
wrong("included file does not exist", (ALL, '#include "shared/i18n/pl/pl_some.h"\n', '#include "shared/i18n/pl/pl_some.h"\n#include "shared/i18n/pl/pl_more.h"\n'), says="pl_more.h included 1 times, no such file")
wrong("catalog with a gap", (DAEMON, 'I18N_PL(STR_DM_BUSY, "Busy", "Zajęte")\n', ""), says="pl_daemon.h: 1 without a translation: STR_DM_BUSY")
wrong("new string in a complete catalog", (I18N + "str_daemon.h", "#endif\n", '#endif\nI18N_TOKEN(STR_DM_NEW, "NEW", "新", "New")\n'), says="pl_daemon.h: 1 without a translation: STR_DM_NEW")
fine("gap filled from another file", (DAEMON, 'I18N_PL(STR_DM_BUSY, "Busy", "Zajęte")\n', ""), (SOME, "I18N_PL(STR_LATE", 'I18N_PL(STR_DM_BUSY, "Busy", "Zajęte")\nI18N_PL(STR_LATE'))

# Three forms and TRN()
wrong("three forms without TRN()", (CODE, "a(TRN(STR_TRACKS, n), n);", "a(TR(STR_TRACKS), n);"), says=CODE[7:] + ":1: STR_TRACKS has three forms, use TRN()")
wrong("three forms, the id in a table", (CODE, 'b(TR(STR_BANDS), "http://x");', 'b(TR(STR_BANDS), "http://x", STR_TRACKS);'), says=CODE[7:] + ":2: STR_TRACKS has three forms, use TRN()")
wrong("line number after a comment of two lines", (CODE, "c(TRN( STR_SIZE, n));", "c(TR(STR_SIZE));"), says=CODE[7:] + ":4: STR_SIZE has three forms")
wrong("TRN() with one form", (CODE, "TR(STR_BANDS)", "TRN(STR_BANDS, n)"), says=CODE[7:] + ":2: TRN(STR_BANDS) has no three forms")
wrong("TRN() without a translation", (CODE, "TR(STR_BANDS)", "TRN(STR_SAVE, n)"), says="TRN(STR_SAVE) has no three forms")
wrong("TRN() of a variable", (CODE, "TR(STR_BANDS)", "TRN(id, n)"), says="TRN(id) has no three forms")
wrong("TRN() in the daemon", ("player/daemon/x.c", None, "TRN(STR_BANDS, n)"), says="daemon/x.c:1: TRN(STR_BANDS)")
fine("tests and other people's code are not looked at", ("player/frontends/tests/x.c", None, "TR(STR_TRACKS)"), ("player/shared/third_party/x.c", None, "TR(STR_TRACKS)"))
wrong("three forms without a number", (LIST, '"100% volume"', '"Volume"'), (SOME, 'I18N_PL(STR_FULL, "100% volume", "100% głośności")', 'I18N_PL3(STR_FULL, "Volume", "a", "b", "c")'), says="STR_FULL: three forms, but no number in it")
wrong("noun after a number", (SOME, '"Aktywne pasma: %d%s"', '"%d pasma aktywne%s"'), says='STR_BANDS: "pasma" after a number')
wrong("noun after a number, hard space", (SOME, '"Aktywne pasma: %d%s"', '"%d\u00a0pasma aktywne%s"'), says='STR_BANDS: "pasma" after a number')
wrong("noun after {0}", (DAEMON, "tylko {0} Hz", "tylko {0} herce"), says='STR_DM_RATE: "herce" after a number')

# The glossary
LEVEL, FULL = '"Poziom: %d%%"', '"100% głośności"'
wrong("word not as in the glossary", (SOME, LEVEL, '"Stopień: %d%%"'), says='STR_LEVEL: "level" is "poziom..." in pl-glossary.txt: "Stopień: %d%%"')
fine("the short form", (SOME, LEVEL, '"Poz. %d%%"'))
fine("upper case", (SOME, LEVEL, '"POZIOM: %d%%"'))
wrong("forbidden word", (SOME, '"%d utwory"', '"%d utwory, ścieżki"'), says='STR_TRACKS: "Track, song" is not "ścieżk" in pl-glossary.txt')
wrong("second forbidden word, upper case", (SOME, '"%d utwory"', '"%d utwory, Piosenki"'), says='is not "piosen"')
wrong("only the last form wrong", (SOME, '"%d utworów"', '"%d numerów"'), says='"Track, song" is "utw..."')
wrong("second English word", (LIST, '"%d tracks"', '"%d songs"'), (SOME, '"%d tracks", "%d utwór"', '"%d songs", "%d numer"'), says='"Track, song" is "utw..."')
wrong("English word after a line break", (LIST, '"Level %d%%"', r'"\nLevel %d%%"'), (SOME, '"Level %d%%", "Poziom', r'"\nLevel %d%%", "Stopień'), says='"level" is "poziom..."')
fine("only a part of an English word", (LIST, '"Level %d%%"', '"Levelled, sublevel %d%%"'), (SOME, '"Level %d%%", "Poziom', '"Levelled, sublevel %d%%", "Stopień'))
wrong("exception is for one string only", (SOME, LEVEL, '"Stopień: %d%%"'), (WORDS, "! STR_FULL | volume", "! STR_LATE | level | other\n! STR_FULL | volume"), says="STR_LEVEL", errors=2)
wrong("exception is for one word only", (SOME, LEVEL, '"Stopień: %d%%"'), (WORDS, "! STR_FULL | volume", "! STR_LEVEL | late | other\n! STR_FULL | volume"), says="STR_LEVEL: ", errors=2)
fine("exception for a forbidden word", (SOME, '"%d ms opóźnienia"', '"%d ms spóźnienia"'), (WORDS, "! STR_FULL | volume", "! STR_LATE | late | other\n! STR_FULL | volume"))
wrong("exception without need", (SOME, FULL, '"100% poziomu"'), says="pl-glossary.txt:7: STR_FULL does not need this line")
wrong("exception without a reason", (WORDS, " | said otherwise here", " |"), says="pl-glossary.txt:7: not understood", errors=2)
wrong("glossary line with a column missing", (WORDS, "level | poziom | poz. | poziom, poz. |", "level | poziom | poziom, poz. |"), says="pl-glossary.txt:5: not understood")
wrong("glossary line with nothing needed", (WORDS, "| poz. | poziom, poz. |", "| poz. | | "), says="pl-glossary.txt:5: not understood")
wrong("glossary line without a translation", (WORDS, "level | poziom | poz. |", "level | | poz. |"), says="pl-glossary.txt:5: not understood")
for label, line in (("exception without !", "STR_FULL | level | other"), ("exception with two columns", "! STR_FULL | level"),
                    ("exception with four columns", "! STR_FULL | level | other | more"), ("word with a ! in front", "! loud | głośno | | głośn |"),
                    ("column too many", "loud | głośno | | głośn | | more"), ("no English word", " | głośno | | głośn |")):
    wrong("glossary line: " + label, (WORDS, "level | poziom", line + "\nlevel | poziom"), says="pl-glossary.txt:5: not understood")
fine("a full stop in the glossary is a full stop", (WORDS, "level | poziom", "lev.l | x | | x |\nlevel | poziom"))

# What was checked before Polish
wrong("Chinese and English differ in %", (LIST, '"%d ms late"', '"late"'), (SOME, '"%d ms late", "%d ms opóźnienia"', '"late", "później"'), says="STR_LATE printf mismatch")

print("i18n-check-test: %d passed, %d failed" % (good, bad))
sys.exit(1 if bad else 0)
