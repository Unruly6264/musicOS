#!/bin/sh
#
# Tests for guard-private-files.py and its hooks, with real `git commit` and
# `git push` in a throwaway repository.  Every "vendor" file here is fake.
#
#   scripts/guard-private-files-test.sh
set -eu

SRC=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
mkdir -p "$SRC/../.tmp"
T=$(mktemp -d "$SRC/../.tmp/guard-test.XXXXXX")
trap 'rm -rf "$T"' EXIT
export GIT_CONFIG_GLOBAL=/dev/null GIT_CONFIG_SYSTEM=/dev/null
unset GIT_DIR GIT_WORK_TREE GIT_INDEX_FILE 2>/dev/null || true

git init -q --bare "$T/remote.git"
git init -q "$T/work"
cd "$T/work"
git checkout -q -b main
git config user.name test
git config user.email test@example.invalid
git remote add origin "$T/remote.git"
mkdir scripts
cp "$SRC/guard-private-files.py" "$SRC/install-git-hooks.sh" scripts/
./scripts/install-git-hooks.sh >/dev/null

pass=0 fail=0
ok()  { pass=$((pass + 1)); printf 'ok    %s\n' "$1"; }
bad() { fail=$((fail + 1)); printf 'FAIL  %s\n' "$1"; sed 's/^/      /' "$T/log"; }

allow_commit() { # allow_commit <label>
	git add -f -A
	if git commit -q -m "$1" >"$T/log" 2>&1; then ok "commit allowed: $1"
	else bad "commit allowed: $1"; git reset -q --hard; fi
}
deny_commit() { # deny_commit <label> <expected reason>
	git add -f -A
	if git commit -q -m "$1" >"$T/log" 2>&1; then bad "commit blocked: $1"
	elif grep -q "$2" "$T/log"; then ok "commit blocked: $1"
	else bad "commit blocked for another reason: $1"; fi
	git reset -q --hard
}

echo 'int main(void) { return 0; }' >a.c
echo 'magic = b"ANDROID!"' >mkboot.py
printf '\211PNG\r\n\032\n\0\0small' >shot.png
allow_commit "source, script naming ANDROID!, small PNG"

echo x >rootfs.img;                         deny_commit "*.img forced past .gitignore" "extension .img"
echo x >ov_1291;                            deny_commit "audio table without extension" "audio table"
echo x >tc_1291_cew.TBL;                    deny_commit "audio table, upper case" "audio table"
mkdir private; echo x >private/note.txt;    deny_commit "private/ directory" "is private"
printf 'ANDROID!\0\0' >notes.txt;           deny_commit "renamed boot image" "Android boot image"
printf '\210\026\210\130lk\0' >logo.txt;    deny_commit "renamed MediaTek image" "MediaTek partition header"
printf '\211PNG\r\n\032\n\0ANDROID!' >b.png; deny_commit "boot image inside a PNG" "contains an Android"
printf 'abc\0def' >table.txt;               deny_commit "unknown binary" "unknown binary"
printf '\177ELF\1\1' >tool;                 deny_commit "compiled binary" "ELF"
dd if=/dev/zero bs=1024 count=1100 2>/dev/null | tr '\0' 'a' >big.txt
deny_commit "text over 1 MB" "text file of"
printf -- '-----BEGIN %s KEY-----\n' 'RSA PRIVATE' >k.txt
deny_commit "private key" "private key"

if git push -q origin main >"$T/log" 2>&1; then ok "push allowed: clean history"
else bad "push allowed: clean history"; fi

# pre-push must catch a commit made before the hooks were installed, even when
# a later commit deletes the file again.
mv .git/hooks/pre-commit "$T/pre-commit"
printf 'ANDROID!\0' >p8.txt
git add -f p8.txt; git commit -q -m "leak"
git rm -q p8.txt; git commit -q -m "remove leak"
mv "$T/pre-commit" .git/hooks/pre-commit
if git push -q origin main >"$T/log" 2>&1; then bad "push blocked: leak deleted in a later commit"
elif grep -q "p8.txt: Android boot image" "$T/log"; then ok "push blocked: leak deleted in a later commit"
else bad "push blocked for another reason"; fi

git tag -a v0 -m v0
if git push -q origin v0 >"$T/log" 2>&1; then bad "push blocked: tag carrying the leak"
else ok "push blocked: tag carrying the leak"; fi

git reset -q --hard origin/main
git tag -d v0 >/dev/null

# A branch without scripts/ must not switch the hooks off.
git checkout -q --orphan bare-branch
git rm -r -q -f --cached . ; rm -rf scripts
echo x >dump.bin; git add -f dump.bin
if git commit -q -m x >"$T/log" 2>&1; then bad "hooks active on a branch without scripts/"
else ok "hooks active on a branch without scripts/"; fi

rm .git/hooks/guard-private-files.py
git rm -q -f --cached dump.bin; rm dump.bin; echo y >ok.txt; git add ok.txt
if git commit -q -m x >"$T/log" 2>&1; then bad "commit refused when the guard is missing"
else ok "commit refused when the guard is missing"; fi

echo "guard-private-files-test: $pass passed, $fail failed"
[ "$fail" -eq 0 ]
