#!/usr/bin/env bash
#
# Tests scripts/a55-ci-image.sh as far as it goes without building: the order,
# that no base is used unchecked, that every check runs and none is forgotten,
# what the reports say and that nothing but them comes out.  Works on a copy with
# stand-ins; needs neither Docker nor Buildroot.  The checks of the image have
# tests of their own.

set -uo pipefail

# shellcheck disable=SC1007 # CDPATH is meant to be empty
ROOT="$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)"
T=$(mktemp -d "${TMPDIR:-/tmp}/a55-image-test.XXXXXX") || exit 2
trap 'rm -rf "${T:?}"' EXIT
T=$(cd "$T" && pwd) # as the script writes it, without //
passed=0 failed=0
ok() { passed=$((passed + 1)); }
bad() { failed=$((failed + 1)); echo "FAIL  $*"; }
check() { local l=$1; shift; if "$@"; then ok; else bad "$l"; [ ! -s "$T/out" ] || tail -n 3 "$T/out" | cut -c1-300; fi; }

C=$T/copy
B=$C/build
export A55_BASE_TREE=$B/a55-tree A55_BASE_PKG=$B/a55-base A55_WORK=$T/work A55_REPORTS=$B/a55-reports
IMAGES=$A55_BASE_TREE/out/images
STEPS=$T/steps
mkdir -p "$C/scripts" "$C/player/scripts" "$C/webui" "$C/.github" "$T/bin"
cp -R "$ROOT/br2-external" "$C/br2-external"
cp -R "$ROOT/.github/docker" "$ROOT/.github/workflows" "$C/.github/"
cp "$ROOT/scripts/a55-ci-base.sh" "$ROOT/scripts/a55-ci-image.sh" "$C/scripts/"
printf 'build/\nwebui/node_modules/\n' >"$C/.gitignore"

# Each stand-in writes down that it was called, and fails when $T/fails-<name> is there.
stand_in() { # stand_in <file> <name> <more>
	printf '#!/bin/bash\necho "%s $*" >>"%s"\n[ ! -e "%s/fails-%s" ] || { echo "%s says no"; exit 1; }\n%s\n' \
		"$2" "$STEPS" "$T" "$2" "$2" "$3" >"$1"
	chmod +x "$1"
}
KEY=$(bash "$C/scripts/a55-ci-base.sh" key)
stand_in "$C/scripts/a55-ci-base-check.sh" base-check "printf 'key=$KEY\nbuilt=2026-12-30T12:00:00Z\ncommit=1\ncontainer=c\nbuildroot=b\nlegal-info=ok\n' >'$A55_BASE_PKG/info.txt'"
stand_in "$C/player/scripts/fetch-lvgl.sh" lvgl ""
# shellcheck disable=SC2016 # for the stand-in
stand_in "$C/scripts/buildroot.sh" buildroot 'echo "in $OUT, $BUILD_DIR, $BR_SRC, git $(git -C "$(dirname "$0")/.." rev-parse HEAD)" >>'"'$STEPS'"'
mkdir -p "$OUT/images"; echo image | tee "$OUT/images/rootfs-a.ext4" >"$OUT/images/rootfs-b.ext4"; echo install=no >"$OUT/images/musicos-rootfs.manifest"'
# shellcheck disable=SC2016 # for the stand-in
lister='while [ $# -gt 0 ]; do case $1 in --list) [ -s "$2" ] || echo list >"$2" ;; --report) [ -e "$A55_REPORTS/../forget" ] || echo report >"$2" ;; esac; shift; done
[ ! -e "$A55_REPORTS/../more" ] || echo x >"$A55_REPORTS/rootfs-a.ext4"; echo fine'
# shellcheck disable=SC2016 # for the stand-in
stand_in "$T/bin/python3" python3 'name=$(basename "$1"); shift
[ ! -e "'"$T"'/fails-$name" ] || rc=1
'"$lister"'; exit ${rc:-0}'
# The tools are not downloaded: every archive is the same small one.
mkdir -p "$T/archive/top/bin"; echo x >"$T/archive/top/file"
for n in cargo-1.99.1-x86_64 rustc-1.99.1-x86_64 rust-std-1.99.1-x86_64 rust-std-1.99.1-armv7; do
	d=$T/archive/$n-unknown-linux-gnu; [ "$n" != rust-std-1.99.1-armv7 ] || d=${d}eabihf
	mkdir -p "$d"; stand_in "$d/install.sh" "install-$n" ""
done
tar -C "$T/archive" -cf "$T/archive.tar" .
# shellcheck disable=SC2016 # for the stand-in
stand_in "$T/bin/curl" curl 'while [ "$1" != -o ]; do shift; done; cp "'"$T"'/archive.tar" "$2"'
stand_in "$T/bin/apt-get" apt-get ""
stand_in "$T/bin/chown" chown ""
for n in node pnpm cargo; do stand_in "$T/bin/$n" "$n" "echo 1"; done
# What docker does here: the same script, without a container.
# shellcheck disable=SC2016 # for the stand-in
stand_in "$T/bin/docker" docker 'printf "%s\n" "$@" >"'"$T"'/docker-args"
while [ $# -gt 0 ]; do case $1 in -e) export "${2?}"; shift ;; esac; shift; done
bash "'"$C"'/scripts/a55-ci-image.sh" inside-build'
sed -i.bak 's/^\(	\[ "$(sum_of .*\)$/	true/; s|^	export PATH="$TOOLS.*|	:|' "$C/scripts/a55-ci-image.sh"
sed -i.bak 's|^	printf .#!/bin/sh.nexec node.*|	:|; s|^	chmod +x "$TOOLS/bin/pnpm"|	:|' "$C/scripts/a55-ci-image.sh"
rm "$C/scripts/a55-ci-image.sh.bak"
export GIT_CONFIG_GLOBAL=/dev/null GIT_CONFIG_SYSTEM=/dev/null
(cd "$C" && git init -q . && git add -A && git -c user.name=t -c user.email=t@t commit -qm t) || exit 2
COMMIT=$(git -C "$C" rev-parse HEAD)
export GITHUB_SHA=$COMMIT CACHED=true GITHUB_STEP_SUMMARY=$T/step-summary
export -n COMMIT

again() { rm -rf "${T:?}"/fails-* "${B:?}" "${A55_WORK:?}" "$STEPS" "$GITHUB_STEP_SUMMARY"; : >"$STEPS"; }
run() { PATH="$T/bin:$PATH" bash "$C/scripts/a55-ci-image.sh" "$@" >"$T/out" 2>&1; }
not_run() { ! run "$@"; }
said() { grep -qF -- "$1" "$T/out"; }
step() { grep -n -- "^$1" "$STEPS" | head -n 1 | cut -d: -f1; }
before() { local a b; a=$(step "$1") b=$(step "$2"); [ -n "$a" ] && [ -n "$b" ] && [ "$a" -lt "$b" ]; }
never() { [ -z "$(step "$1")" ]; }
reports() { (cd "$A55_REPORTS" && ls -A | LC_ALL=C sort | tr '\n' ' '); }
ALL="files.txt image-check.txt image-guard.txt kernel-310-check.txt kernel-310.txt manifest.txt summary.txt "
IN_QEMU="files.txt image-check.txt image-guard.txt kernel-310-check.txt kernel-310.txt manifest.txt qemu-console.txt qemu.txt summary.txt "
NAMES="files.txt image-check.txt image-guard.txt kernel-310-check.txt kernel-310.txt manifest.txt mistakes.txt qemu-console.txt qemu.txt summary.txt "

# --- everything goes well --------------------------------------------------------
again
check "a good image" run build
check "all reports and nothing else" [ "$(reports)" = "$ALL" ]
check "the script names the same reports" [ "$(bash "$C/scripts/a55-ci-image.sh" reports | LC_ALL=C sort | tr '\n' ' ')" = "$NAMES" ]
check "the base is checked before anything uses it" before base-check apt-get
check "and before the tools" before base-check curl
check "LVGL before the image" before lvgl buildroot
check "web pages before the image" before "pnpm --dir $C/webui install --frozen-lockfile" buildroot
check "the profile is a55" grep -qx 'buildroot a55' "$STEPS"
check "built in the tree of the base, not in the repository" grep -qF "in $A55_BASE_TREE/out, $A55_WORK/br2-work, $A55_BASE_TREE/buildroot-" "$STEPS"
check "debugfs is installed" grep -q '^apt-get .*install.* e2fsprogs' "$STEPS"
check "four parts of Rust" [ "$(grep -c '^install-' "$STEPS")" = 4 ]
check "node, pnpm and Rust are downloaded" [ "$(grep -c '^curl ' "$STEPS")" = 6 ]
for n in image-guard.py kernel-310-check.py a55-image-check.py; do
	check "$n was called" [ "$(grep -c "^python3 .*/$n " "$STEPS")" = 1 ]
done
check "the image itself is looked at" grep -q "image-guard.py --image $IMAGES/rootfs-a.ext4 --out $A55_BASE_TREE/out " "$STEPS"
check "the commit is handed on" grep -q "a55-image-check.py .*--commit $COMMIT\$" "$STEPS"
check "the container is the one of the base" grep -qx "$(sed -n 's/^CONTAINER=//p' "$ROOT/scripts/a55-ci-base.sh")" "$T/docker-args"
check "root's files go back to the user" grep -q "^chown -R $(id -u):$(id -g) $A55_REPORTS" "$STEPS"
S=$A55_REPORTS/summary.txt
has() { grep -qx -- "$1" "$S"; }
check "summary: commit" has "commit=$COMMIT"
check "summary: clean" has "tree=clean"
check "summary: SHA-256 of the image" has "image sha256=$( (sha256sum "$IMAGES/rootfs-a.ext4" 2>/dev/null || shasum -a 256 "$IMAGES/rootfs-a.ext4") | cut -d' ' -f1)"
check "summary: checks" has "checks=passed"
check "summary: from the cache" has "base from the cache: yes"
check "summary: key of the base" has "key=$KEY"
check "summary: date of the base" has "built=2026-12-30T12:00:00Z"
check "summary: also on the page of the run" grep -qx "commit=$COMMIT" "$GITHUB_STEP_SUMMARY"

# --- a mistake stops it ----------------------------------------------------------------
again; : >"$T/fails-base-check"
check "a refused base is an error" not_run build
check "a refused base is not used" never buildroot
check "nothing is even downloaded for it" never curl
for n in lvgl pnpm buildroot install-rustc-1.99.1-x86_64; do
	again; : >"$T/fails-$n"
	check "$n fails: an error" not_run build
	check "$n fails: no check says the image is good" never python3
done
for n in image-guard.py kernel-310-check.py a55-image-check.py; do
	again; : >"$T/fails-$n"
	check "$n says no: an error" not_run build
	check "$n says no: the others run all the same" [ "$(grep -c '^python3 ' "$STEPS")" = 3 ]
	check "$n says no: all reports" [ "$(reports)" = "$ALL" ]
	check "$n says no: the summary says so" has "checks=NOT passed"
done

# --- the summary ----------------------------------------------------------------------------
INFO=$A55_BASE_PKG/info.txt
no_summary() { # no_summary <label> <words of the reason>
	if run summary 0; then bad "summary, $1: accepted"
	elif said "$2"; then ok
	else bad "summary, $1: other reason: $(tail -n 1 "$T/out")"; fi
}
again; run build; cp "$INFO" "$T/info"
check "summary: works alone" run summary 0
for n in key built commit container buildroot legal-info; do
	grep -v "^$n=" "$T/info" >"$INFO"; no_summary "no $n" "does not say: $n"
	sed "s/^$n=.*/$n=/" "$T/info" >"$INFO"; no_summary "$n is empty" "does not say: $n"
done
sed 's/^key=.*/key=a55-base-x/' "$T/info" >"$INFO"; no_summary "another base" "another base"
rm "$INFO"; no_summary "no information" "the base was refused"
sed 's/^legal-info=.*/legal-info=failed/' "$T/info" >"$INFO"
check "legal-info failed: still a summary" run summary 0
check "legal-info failed: a warning" said "::warning::"
cp "$T/info" "$INFO"
mv "$IMAGES/rootfs-a.ext4" "$T/image"; no_summary "no image" "no image"; mv "$T/image" "$IMAGES/rootfs-a.ext4"
echo x >"$C/new-file"; no_summary "a new file" "the tree was changed"; rm "$C/new-file"
echo x >>"$C/.gitignore"; no_summary "a changed file" "the tree was changed"; git -C "$C" checkout -q .gitignore
GITHUB_SHA=0123 no_summary "another commit than asked for" "not from 0123"
unset CACHED; no_summary "nobody knows about the cache" "CACHED is not set"; export CACHED=true
CACHED='' run summary 0; check "summary: a new base" said "base from the cache: no, built in this run"
echo x >"$C/new-file"; again
check "a changed tree fails the build" not_run build
check "and has no summary" [ ! -e "$S" ]
rm "$C/new-file"

# --- nothing else comes out ----------------------------------------------------------------------
again; run build
not_listed() { # not_listed <label> <reason>
	if run closed-list; then bad "$1: accepted"; elif said "$2"; then ok; else bad "$1: other reason: $(tail -n 1 "$T/out")"; fi
}
check "the reports are on the list" run closed-list
echo x >"$A55_REPORTS/rootfs-a.ext4"; not_listed "an image among the reports" "not on the list"; rm "$A55_REPORTS/rootfs-a.ext4"
echo x >"$A55_REPORTS/.hidden"; not_listed "a hidden file" "not on the list"; rm "$A55_REPORTS/.hidden"
printf 'a\0b' >"$A55_REPORTS/files.txt"; not_listed "a report that is not text" "is not text"
rm "$A55_REPORTS/files.txt"; ln -s /etc/hosts "$A55_REPORTS/files.txt"; not_listed "a link" "is not a file"
rm "$A55_REPORTS/files.txt"; mkdir "$A55_REPORTS/files.txt"; not_listed "a folder" "is not a file"

again; mkdir -p "$A55_REPORTS"; echo x >"$A55_REPORTS/rootfs-a.ext4"
check "what an earlier run left is gone" run build
check "only the new reports" [ "$(reports)" = "$ALL" ]
again; mkdir -p "$B"; : >"$B/more"
check "a build that leaves an image there is an error" not_run build
check "for that reason" said "rootfs-a.ext4 is not on the list"
check "nothing of it can be kept" [ ! -e "$A55_REPORTS" ]
again; mkdir -p "$B"; : >"$B/forget"
check "a report is missing: an error" not_run build
check "for that reason too" said "no report kernel-310.txt"

# --- started in QEMU --------------------------------------------------------------------------------------
# a55-qemu.py has a test of its own; the stand-in only writes its two files.
# shellcheck disable=SC2016 # for the stand-in
stand_in "$T/bin/python3" python3 'name=$(basename "$1"); shift
[ ! -e "'"$T"'/fails-$name" ] || rc=1
while [ $# -gt 0 ]; do case $1 in --report) [ -e "$A55_REPORTS/../forget" ] || echo report >"$2" ;; --console) printf "a\0b\r\n" >"$2" ;; --list) echo list >"$2" ;; esac; shift; done
[ ! -e "$A55_REPORTS/../more" ] || echo x >"$A55_REPORTS/card.img"; echo fine; exit ${rc:-0}'
built() { again; run build || bad "cannot build for the test of QEMU"; : >"$STEPS"; }
built
check "QEMU: works" run qemu
check "QEMU: all reports and nothing else" [ "$(reports)" = "$IN_QEMU" ]
check "QEMU: with the image that was checked" grep -q "a55-qemu.py --image $IMAGES/rootfs-a.ext4 " "$STEPS"
check "QEMU: what it needs stays out of the reports" grep -q " --work $B/a55-qemu " "$STEPS"
check "QEMU: the console is text" [ "$(cat "$A55_REPORTS/qemu-console.txt")" = ab ]
built; : >"$T/fails-a55-qemu.py"
check "QEMU says no: an error" not_run qemu
check "QEMU says no: for that reason" said "does not work in QEMU"
check "QEMU says no: all reports" [ "$(reports)" = "$IN_QEMU" ]
built; : >"$B/more"
check "QEMU leaves a card among the reports: an error" not_run qemu
check "for that reason, and no reports" eval 'said "card.img is not on the list" && [ ! -e "$A55_REPORTS" ]'
built; : >"$B/forget"
check "QEMU without a report: an error" not_run qemu
check "for that reason alone" said "no report qemu.txt"
refused() { # refused <label> <reason>
	local command
	for command in qemu mistakes; do
		check "$command, $1: an error" not_run $command
		check "$command, $1: for that reason" said "$2"
		check "$command, $1: not started" never python3
	done
}
built; echo x >>"$IMAGES/rootfs-a.ext4"; refused "another image than the one checked" "not the image that was checked"
built; sed -i.bak 's/^checks=.*/checks=NOT passed/' "$S"; rm "$S.bak"; refused "an image that failed the checks" "has not passed"
built; rm "$IMAGES/rootfs-a.ext4"; refused "no image" "no image"
again; mkdir -p "$IMAGES"; echo image >"$IMAGES/rootfs-a.ext4"; refused "nothing was built" "has not passed"

# --- mistakes in copies ------------------------------------------------------------------------------------
# a55-mistakes.py has a test of its own; the stand-in leaves a copy behind and
# does what $B/do says.
# shellcheck disable=SC2016 # for the stand-in
stand_in "$T/bin/python3" python3 'name=$(basename "$1"); shift
[ ! -e "'"$T"'/fails-$name" ] || rc=1
while [ $# -gt 0 ]; do case $1 in --work) work=$2 ;; --report) [ -e "$A55_REPORTS/../forget" ] || echo "mistakes: all 4 were noticed" >"$2" ;; --console) echo console >"$2" ;; --list) echo list >"$2" ;; esac; shift; done
if [ "$name" = a55-mistakes.py ]; then
	[ ! -e "$work" ] || echo "there is something in $work"
	mkdir -p "$work/bad"; echo broken >"$work/bad/rootfs-a.ext4"
	[ ! -e "'"$B"'/do" ] || . "'"$B"'/do"
fi; echo fine; exit ${rc:-0}'
started() { built; run qemu || bad "QEMU does not work for the test of the mistakes"; : >"$STEPS"; }
M=$A55_REPORTS/mistakes.txt
gone() { [ ! -e "$B/a55-mistakes" ]; }
started; mkdir -p "$B/a55-mistakes"
check "mistakes: work" run mistakes
check "mistakes: all reports and nothing else" [ "$(reports)" = "$NAMES" ]
check "mistakes: with the image that was checked, in a folder of their own" grep -qxF \
	"python3 $C/scripts/a55-mistakes.py --images $IMAGES --out $A55_BASE_TREE/out --commit $COMMIT --work $B/a55-mistakes --packages $B/a55-debs --qemu-report $A55_REPORTS/qemu.txt --report $M" "$STEPS"
check "mistakes: nothing there from an earlier run" eval '! said "there is something in"'
check "mistakes: the copies are gone" gone
check "mistakes: the report says that the image is the same" [ "$(cat "$M")" = \
	"mistakes: all 4 were noticed"$'\n'"the image afterwards: $(sed -n 's/^image sha256=/sha256=/p' "$S"), not changed" ]
started; : >"$T/fails-a55-mistakes.py"
check "a mistake is not noticed: an error" not_run mistakes
check "a mistake is not noticed: for that reason" said "a mistake was not noticed"
check "a mistake is not noticed: all reports" [ "$(reports)" = "$NAMES" ]
check "a mistake is not noticed: the copies are gone" gone
started; echo "mistakes: all 4 were noticed" >"$M"; : >"$B/forget"
check "only the report of an earlier run: an error" not_run mistakes
check "only the report of an earlier run: for that reason" said "a mistake was not noticed"
for f in rootfs-a.ext4 rootfs-b.ext4 musicos-rootfs.manifest; do
	started; echo "echo x >>'$IMAGES/$f'" >"$B/do"
	check "$f was changed: an error" not_run mistakes
	check "$f was changed: for that reason" said "a55-ci-image.sh: the image was changed"
	check "$f was changed: the report says so" grep -q "^BAD  the image was changed" "$M"
	check "$f was changed: the copies are gone" gone
done
started; echo "echo x >'$A55_REPORTS/bad.ext4'" >"$B/do"
check "a copy among the reports: an error" not_run mistakes
check "a copy among the reports: for that reason, and no reports" eval 'said "bad.ext4 is not on the list" && [ ! -e "$A55_REPORTS" ]'
check "a copy among the reports: the copies are gone" gone
started; echo "rm '$IMAGES/rootfs-b.ext4'" >"$B/do"
check "a slot is missing afterwards: an error" not_run mistakes
started; rm "$IMAGES/rootfs-b.ext4"
check "a slot is missing before: an error" not_run mistakes
check "a slot is missing before: not started" never python3

# --- downloads: the real function --------------------------------------------------------------------
real() { PATH="$T/bin:$PATH" bash "$ROOT/scripts/a55-ci-image.sh" get https://example.invalid/x "$1" "$T/got" >"$T/out" 2>&1; }
S256=$( (sha256sum "$T/archive.tar" 2>/dev/null || shasum -a 256 "$T/archive.tar") | cut -d' ' -f1)
S512=$(openssl dgst -sha512 -binary "$T/archive.tar" | openssl base64 -A)
rm -f "$T"/fails-*
check "download: right SHA-256" real "$S256"
check "download: right SHA-512" real "$S512"
wrong() { ! real "$1" && said "wrong checksum"; }
check "download: wrong SHA-256" wrong "${S256%?????}00000"
check "download: wrong SHA-512" wrong "AAAAA${S512#?????}"
: >"$T/fails-curl"; check "download: fails" eval '! real "$S256"'; rm "$T/fails-curl"
check "every download has a sum" [ "$(grep -cE '^(NODE|PNPM)_SUM[0-9]*=.{64,}$|:[0-9a-f]{64}"?$' "$ROOT/scripts/a55-ci-image.sh")" = 6 ]

# --- the workflow -----------------------------------------------------------------------------------------
Y=$ROOT/.github/workflows/a55-image.yml
upload=$(awk '/^      - name: / { on = $0 == "      - name: Keep the reports" } on && NF' "$Y")
check "workflow: exactly the reports are kept" [ "$(sed -n 's/^            build\/a55-reports\///p' <<<"$upload" | LC_ALL=C sort | tr '\n' ' ')" = "$NAMES" ]
check "workflow: no other path" [ "$(grep -c '^            ' <<<"$upload")" = 10 ]
order=$(sed -n 's/^      - name: //p' "$Y" | sed -n '/^Build and check the image$/,$p' | tr '\n' ',')
check "workflow: built, started in QEMU, mistakes made, reports kept" [ "$order" = \
	"Build and check the image,Restore the packages of Debian,Start the image in QEMU,Make mistakes in copies of the image,Save the packages of Debian,Keep the reports," ]
# Restored and saved under the names a55-qemu.py looks for, and no others.
debs=$(sed -n 's/^    "[a-z]*": (".*\/\(.*\.deb\)",$/\1/p' "$ROOT/scripts/a55-qemu.py" | LC_ALL=C sort)
check "two packages in a55-qemu.py" [ "$(wc -l <<<"$debs" | tr -d ' ')" = 2 ]
for what in Restore Save; do
	cached=$(awk -v name="      - name: $what the packages of Debian" '/^      - name: / { on = $0 == name } on && NF' "$Y")
	check "workflow: $what the packages: these two" \
		[ "$(sed -n 's/^            build\/a55-debs\///p' <<<"$cached" | LC_ALL=C sort)" = "$debs" ]
	check "workflow: $what the packages: nothing else" [ "$(grep -c '^            ' <<<"$cached")" = 2 ]
	check "workflow: $what the packages: the same key" grep -qx '          key: a55-debs-linux-6.12.117-1-busybox-1.37.0-6+b9' <<<"$cached"
done
qemu=$(awk '/^      - name: / { on = $0 == "      - name: Start the image in QEMU" } on && NF' "$Y")
check "workflow: QEMU only after a good build" [ "$(grep -cE 'if:|continue-on-error|\|\|' <<<"$qemu")" = 0 ]
check "workflow: QEMU is started by the script" grep -qx '          scripts/a55-ci-image.sh qemu' <<<"$qemu"
mistakes=$(awk '/^      - name: / { on = $0 == "      - name: Make mistakes in copies of the image" } on && NF && !/^ *#/' "$Y")
check "workflow: mistakes only after a good start" [ "$mistakes" = \
	"      - name: Make mistakes in copies of the image"$'\n'"        run: scripts/a55-ci-image.sh mistakes" ]
check "workflow: the folder with the copies is not named" eval '! grep -q "build/a55-mistakes" "$Y"'
check "no workflow and no script here builds install=yes" eval '! grep -rn "INSTALL.*yes" "$ROOT/.github/workflows" "$ROOT/scripts/a55-ci-image.sh"'
check "workflow: starts for the part inside QEMU" grep -qxF "      - 'scripts/qemu-a55/**'" "$Y"
check "workflow: CACHED is given" grep -qF 'CACHED: ${{ needs.base.outputs.cached }}' "$Y"
for f in a55-ci-image.sh a55-qemu.py a55-mistakes.py ext4_features.py a55-image-check.py image-guard.py guard-private-files.py kernel-310-check.py kernel-310-exceptions.txt arm_elf.py; do
	check "workflow: starts for $f" grep -qxF "      - 'scripts/$f'" "$Y"
done

echo "a55-ci-image-test: $passed passed, $failed failed"
[ $failed -eq 0 ]
