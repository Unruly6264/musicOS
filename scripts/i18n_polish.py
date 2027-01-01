"""The Polish strings of NW-A55, for i18n-check.py.

player/shared/i18n/pl/pl_*.h against the catalogs in str_*.h:
  - the English text next to a translation is the one in the catalog, so that a
    string changed by the authors is translated again
  - every id exists and is translated once; the same % and {0} in every form
  - no Chinese, nothing empty
  - every pl_*.h is in pl_all.h; where there is a pl_X.h, all of str_X.h is translated
  - three forms (I18N_PL3) only through TRN(), and TRN() only with three forms
  - one form (I18N_PL): no word after a number that would have to change with it
  - the words of pl-glossary.txt, next to this file, translated as it says there
  - one sentence has no full stop at the end, of two and more every one has; "?",
    "!" and "..." stay, and so does the full stop of an abbreviation (SHORT)
"""
from __future__ import annotations

import os
import re

TEXT = r'"((?:[^"\\]|\\.)*)"'
ONE_RE = re.compile(r"I18N_PL\(\s*([A-Z0-9_]+)\s*" + (r",\s*" + TEXT + r"\s*") * 2 + r"\)")
THREE_RE = re.compile(r"I18N_PL3\(\s*([A-Z0-9_]+)\s*" + (r",\s*" + TEXT + r"\s*") * 4 + r"\)")
ENGLISH_RE = re.compile(r"I18N_(?:ENTRY\(\s*([A-Z0-9_]+)|TOKEN\(\s*([A-Z0-9_]+)\s*,\s*\"[^\"]*\")\s*,\s*" + TEXT + r"\s*,\s*" + TEXT + r"\s*\)")
COMMENT_RE = re.compile(r"/\*.*?\*/|//[^\n]*", re.S)
# Every % counts, also a lone one.  "100% of" is no format, so no space flag.
NUMBER = r"%[-+0#]*(?:\d+|\*)?(?:\.(?:\d+|\*))?(?:hh|h|ll|l|z|t|j)?[diuoxXfFeEgGaA]"
SPEC_RE = re.compile(NUMBER + r"|%[-+0#]*(?:\d+|\*)?(?:\.(?:\d+|\*))?[scp]|%%|%")
BRACE_RE = re.compile(r"\{[0-9]\}")
CHINESE_RE = re.compile(r"[\u2e80-\u9fff\uf900-\ufaff\uff00-\uffef]")
COUNTED_RE = re.compile(r"(?:" + NUMBER + r"|\{[0-9]\})[ \u00a0]([^\W\d_]+\.?)")
# After any number the same: units and abbreviations.
SAME = {"Hz", "kHz", "dB", "dBm", "dBFS", "ms", "s", "min", "godz.", "utw.", "B", "KB", "MB", "GB", "bit",
        "kb", "Mb", "Mbps", "kbps", "kan.", "mV", "mA", "h", "poz."}
# Their full stop ends no sentence.  With a capital: only so, "5 min." is an end.
SHORT = {"alb", "cz", "częst", "godz", "kan", "komp", "maks", "med", "normaliz", "np", "opóźn", "poz", "próbk", "przedwzm", "ręcz",
         "ustaw", "utw", "wewn", "wł", "wybr", "wycz", "wyj", "wyk", "wył", "wzm", "zasil", "zewn", "Min", "Połącz", "Zapis"}
STOP_RE = re.compile(r"(\S*?)([.!?…]+)[\"”)]*(?=\s|$)")
LICENCES = "STR_SET_LIC_"       # not ours to change
CODE = ("frontends", "shared", "daemon", "platform", "sdk", "airplayd", "launcher")


def read(path: str) -> str:
    """Without comments, lines kept; a // or /* inside a string stays."""
    with open(path, encoding="utf-8", errors="ignore") as f:
        text = f.read()
    return re.sub(r'"(?:[^"\\\n]|\\.)*"|' + COMMENT_RE.pattern,
                  lambda m: m.group(0) if m.group(0)[0] == '"' else "\n" * m.group(0).count("\n") or " ",
                  text, flags=re.S)


def catalog(folder: str) -> dict[str, tuple[str, str]]:
    """id: (name of str_<name>.h, English text)"""
    found = {}
    for name in sorted(os.listdir(folder)):
        if re.fullmatch(r"str_\w+\.h", name):
            for m in ENGLISH_RE.finditer(read(os.path.join(folder, name))):
                found[m.group(1) or m.group(2)] = (name[4:-2], m.group(4))
    return found


def check_text(sid: str, english: str, forms: list[str]) -> list[str]:
    errors = []
    specs, braces = SPEC_RE.findall(english), sorted(BRACE_RE.findall(english))
    for text in forms:
        if not text.strip() and english.strip():
            errors.append(f"{sid}: empty translation")
        if SPEC_RE.findall(text) != specs:
            errors.append(f"{sid}: not the % of the English text, {specs}: \"{text}\"")
        if sorted(BRACE_RE.findall(text)) != braces:
            errors.append(f"{sid}: not the {{0}} of the English text, {braces}: \"{text}\"")
        if CHINESE_RE.search(text) and not CHINESE_RE.search(english):
            errors.append(f"{sid}: Chinese: \"{text}\"")
    if len(forms) == 1:
        for word in COUNTED_RE.findall(forms[0]):
            if word not in SAME and word.rstrip(".") not in SAME:
                errors.append(f"{sid}: \"{word}\" after a number: three forms (I18N_PL3) or words that fit every number")
    elif not re.search(NUMBER, english):
        errors.append(f"{sid}: three forms, but no number in it")
    return errors


def check_stops(sid: str, forms: list[str]) -> list[str]:
    errors = []
    for form in forms:
        text = form.replace("\\n", "\n").replace('\\"', '"').strip()
        ends = []       # (where, the mark) of every sentence that has one
        for m in STOP_RE.finditer(text):
            word = re.split(r"[·/(„\"]", m.group(1))[-1]
            number = word.isdigit() and text[:m.start()].endswith(("", "\n")[m.start() > 0])      # "1. Do this"
            if m.group(2) != "." or not (not word or number or word in SHORT or word.lower() in SHORT):
                ends.append((m.end(), m.group(2)))
        if not ends or sid.startswith(LICENCES):
            continue
        if ends[0][0] == len(text):
            if ends[0][1] == ".":
                errors.append(f"{sid}: one sentence, no full stop at the end: \"{form}\"")
        elif any(line.strip() and not re.search(r"[.!?…:][\"”)]*$", line.strip()) for line in text.split("\n")):
            errors.append(f"{sid}: more than one sentence, a full stop after each: \"{form}\"")
    return errors


def glossary(path: str) -> tuple[list, dict, list[str]]:
    """([(English words, pattern, needed, forbidden)], {(id, English word): line}, errors)"""
    words, other, errors = [], {}, []
    with open(path, encoding="utf-8") as f:
        lines = f.read().splitlines()
    for number, line in enumerate(lines, 1):
        if not line.strip() or line.startswith("#"):
            continue
        cells = [cell.strip() for cell in line.lstrip("!").split("|")]
        if line.startswith("!") and len(cells) == 3 and all(cells):
            other[cells[0], cells[1]] = number
            continue
        lists = [[word.strip().lower() for word in cell.split(",") if word.strip()] for cell in cells]
        if line.startswith("!") or len(cells) != 5 or not (lists[0] and cells[1] and lists[3]):
            errors.append(f"pl-glossary.txt:{number}: not understood")
            continue
        pattern = re.compile(r"(?<!\w)(?:" + "|".join(map(re.escape, lists[0])) + r")s?(?!\w)")
        words.append((cells[0], pattern, lists[3], lists[4]))
    return words, other, errors


def check_words(sid: str, english: str, forms: list[str], words: list, other: dict, used: set) -> list[str]:
    errors = []
    english = re.sub(r"\\.", " ", english).lower()
    for name, pattern, needed, forbidden in words:
        if not pattern.search(english):
            continue
        for text in forms:
            low = text.lower()
            wrong = [word for word in forbidden if word in low]
            if any(word in low for word in needed) and not wrong:
                continue
            if (sid, name) in other:
                used.add((sid, name))
                continue
            errors.append(f"{sid}: \"{name}\" is " + (f"not \"{wrong[0]}\"" if wrong else f"\"{needed[0]}...\"")
                          + f" in pl-glossary.txt: \"{text}\"")
    return errors


def check_use(player: str, three: set[str]) -> list[str]:
    """Is TRN() used for the strings with three forms, and only for them."""
    errors = []
    for top in CODE:
        for folder, subfolders, names in os.walk(os.path.join(player, top)):
            subfolders[:] = [d for d in subfolders if d not in ("third_party", "i18n", "tests")]
            for name in sorted(names):
                path = os.path.join(folder, name)
                rel = os.path.relpath(path, player)
                if not name.endswith((".c", ".h")) or rel == os.path.join("shared", "i18n.h"):
                    continue
                code = read(path)
                for m in re.finditer(r"\bTRN\(\s*(\w*)|\b(STR_\w+)", code):
                    where = f"{rel}:{code.count(chr(10), 0, m.start()) + 1}"
                    if m.group(2) in three:
                        errors.append(f"{where}: {m.group(2)} has three forms, use TRN()")
                    elif m.group(2) is None and m.group(1) not in three:
                        errors.append(f"{where}: TRN({m.group(1)}) has no three forms (I18N_PL3)")
    return errors


def check(player: str) -> tuple[list[str], list[str]]:
    """(errors, what to say when there are none)"""
    folder = os.path.join(player, "shared", "i18n")
    polish = os.path.join(folder, "pl")
    english = catalog(folder)
    errors: list[str] = []
    seen: dict[str, str] = {}
    three: set[str] = set()
    files = sorted(n for n in os.listdir(polish) if n.endswith(".h") and n != "pl_all.h")
    included = re.findall(r'#include "shared/i18n/pl/([^"]+)"', read(os.path.join(polish, "pl_all.h")))
    for name in sorted(set(files) | set(included)):
        if files.count(name) != 1 or included.count(name) != 1:
            errors.append(f"pl_all.h: {name} included {included.count(name)} times, "
                          f"{'there is' if name in files else 'no'} such file")
    domains = {domain for domain, _ in english.values()}
    complete = {n[3:-2] for n in files} & domains
    words, other, wrong = glossary(os.path.join(os.path.dirname(os.path.abspath(__file__)), "pl-glossary.txt"))
    errors += wrong
    used: set[tuple[str, str]] = set()

    for name in files:
        code = read(os.path.join(polish, name))
        entries = [(m.start(), m.group(1), m.group(2), [m.group(3)]) for m in ONE_RE.finditer(code)]
        entries += [(m.start(), m.group(1), m.group(2), list(m.groups()[2:])) for m in THREE_RE.finditer(code)]
        # What the patterns above do not understand must not pass unseen.
        if len(entries) != code.count("I18N_PL"):
            errors.append(f"{name}: {code.count('I18N_PL')} entries, only {len(entries)} of them readable")
        for _, sid, text, forms in sorted(entries):
            if sid in seen:
                errors.append(f"{name}: {sid} is already in {seen[sid]}")
            seen[sid] = name
            if len(forms) == 3:
                three.add(sid)
            if sid not in english:
                errors.append(f"{name}: {sid} is in no str_*.h")
                continue
            domain, now = english[sid]
            if name[3:-2] in domains and domain != name[3:-2]:
                errors.append(f"{name}: {sid} belongs to str_{domain}.h")
            if text != now:
                errors.append(f"{name}: {sid} was translated from \"{text}\", now it is \"{now}\"")
            errors += [f"{name}: {e}" for e in check_text(sid, now, forms) + check_stops(sid, forms)
                       + check_words(sid, now, forms, words, other, used)]

    for sid, word in sorted(set(other) - used):
        errors.append(f"pl-glossary.txt:{other[sid, word]}: {sid} does not need this line")

    missing: dict[str, list[str]] = {}
    for sid, (domain, text) in english.items():
        if sid not in seen and text:
            missing.setdefault(domain, []).append(sid)
    for domain in sorted(complete & set(missing)):
        names = missing.pop(domain)
        errors.append(f"pl_{domain}.h: {len(names)} without a translation: {' '.join(names[:8])}{' ...' if names[8:] else ''}")
    errors += check_use(player, three)
    left = ", ".join(f"{domain} {len(names)}" for domain, names in sorted(missing.items()))
    return errors, [f"Polish: {len(seen)} of {len(english)} translated" + (f", still in English: {left}" if left else "")]
