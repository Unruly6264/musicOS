#!/usr/bin/env bash
#
# The NW-A55 image for GitHub Actions: built on the base of a55-ci-base.sh, then
# looked at.  The image stays in build/a55-tree/out/images, only text about it
# comes out, as build/a55-reports.
#
#   a55-ci-image.sh build     build it, check it, write the reports
#   a55-ci-image.sh qemu      after that: start it in QEMU (a55-qemu.py)
#   a55-ci-image.sh mistakes  after that: would a mistake have been noticed?
#                             (a55-mistakes.py)
#   a55-ci-image.sh reports   the names of the reports, a closed list
#
# build runs itself in the container of the base (inside-build), this time with
# the repository writable: the player and the web pages are built from it.  It
# begins with a55-ci-base-check.sh, so no base is used unchecked.
#
# All checks run even when one of them fails, so that one run says everything.
#
# scripts/a55-ci-image-test.sh tests what can be tested without building.

set -euo pipefail

# shellcheck disable=SC1007 # CDPATH is meant to be empty
# shellcheck source=scripts/a55-ci-base.sh
. "$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)/a55-ci-base.sh"

REPORTS=${A55_REPORTS:-$ROOT/build/a55-reports}
WORK=${A55_WORK:-/work-tmp}      # tools and the unpacked image, not in the repository
TOOLS=$WORK/tools
# What docker creates as root in the repository; the runner cleans up as itself.
MADE_HERE="webui/node_modules webui/dist player/third_party"

# Everything that may leave the runner.  a55-image.yml names the same ones.
REPORT_NAMES="summary.txt manifest.txt image-guard.txt files.txt kernel-310-check.txt kernel-310.txt image-check.txt"
QEMU_NAMES="qemu.txt qemu-console.txt"
MISTAKES_NAME=mistakes.txt

NODE_URL=https://nodejs.org/dist/v22.24.0/node-v22.24.0-linux-x64.tar.xz
NODE_SUM=d97f6cf3dcda8aac8401ffc168b0e6b6debb387a10816752e40e4bc88de33fa2
PNPM_URL=https://registry.npmjs.org/pnpm/-/pnpm-10.34.10.tgz
# SHA-512 in base64, as npm gives it.
PNPM_SUM512=0/VP2B0ZRYbSINWus5ieYnqjzQrYomFiuuKkpuCkF41emQVtjTP2MDSwYz2pQsf1n4Q7q6Nxapg3qCbJqqAeSg==
# 1.99.1, the one the authors tested with.
RUST_URL=https://static.rust-lang.org/dist/2026-10-15
RUST_FILES="cargo-1.99.1-x86_64-unknown-linux-gnu.tar.xz:53f3521949404d595efb06a55c12c5658d4ed1c75566f33d3d514eaebe70bd8a
	rustc-1.99.1-x86_64-unknown-linux-gnu.tar.xz:2ff05ff9c08a90861e7f6e4065b40a8b87463b4576186fd613871c3e37f2091f
	rust-std-1.99.1-x86_64-unknown-linux-gnu.tar.xz:109b074225bf5b9ea3820890876bfdf4ed161adbfaf94b2b4b5984c85ee5d958
	rust-std-1.99.1-armv7-unknown-linux-gnueabihf.tar.xz:53fdf6581a24f510def5173813a0d23518a8cde547b9fbf4876499f19feda18c"

# The sum as sha256sum gives it, or for SHA-512 in base64, as npm does.
sum_of() { # sum_of <file> <64 hex digits|base64>
	case ${#2} in
	64) sums "$1" | cut -d' ' -f1 ;;
	*) openssl dgst -sha512 -binary "$1" | openssl base64 -A ;;
	esac
}
get() { # get <url> <sum> <file>
	curl -fsSL --retry 3 -o "$3" "$1" || die "cannot download $1"
	[ "$(sum_of "$3" "$2")" = "$2" ] || die "wrong checksum: $1"
}

get_tools() {
	local f name
	rm -rf "$TOOLS"; mkdir -p "$TOOLS/node" "$TOOLS/pnpm" "$TOOLS/bin" "$TOOLS/unpacked"
	get "$NODE_URL" "$NODE_SUM" "$TOOLS/node.tar.xz"
	tar -C "$TOOLS/node" --strip-components=1 -xf "$TOOLS/node.tar.xz"
	get "$PNPM_URL" "$PNPM_SUM512" "$TOOLS/pnpm.tgz"
	tar -C "$TOOLS/pnpm" --strip-components=1 -xf "$TOOLS/pnpm.tgz"
	printf '#!/bin/sh\nexec node "%s/pnpm/bin/pnpm.cjs" "$@"\n' "$TOOLS" >"$TOOLS/bin/pnpm"
	chmod +x "$TOOLS/bin/pnpm"
	for f in $RUST_FILES; do
		name=${f%%:*}
		get "$RUST_URL/$name" "${f#*:}" "$TOOLS/$name"
		tar -C "$TOOLS/unpacked" -xf "$TOOLS/$name"
		"$TOOLS/unpacked/${name%.tar.xz}/install.sh" --prefix="$TOOLS/rust" --disable-ldconfig >/dev/null ||
			die "cannot install $name"
	done
	rm -rf "$TOOLS/unpacked" "$TOOLS"/*.tar.xz "$TOOLS"/*.tgz
	export PATH="$TOOLS/bin:$TOOLS/node/bin:$TOOLS/rust/bin:$PATH"
	export CARGO_HOME="$WORK/cargo" npm_config_store_dir="$WORK/pnpm-store"
	log "node $(node --version), pnpm $(pnpm --version), $(cargo --version)"
}

# Adds a report and shows it.  A check that fails must not end the script.
bad=0
checked() { # checked <report> <command>
	local report=$1 rc=0; shift
	"$@" >"$REPORTS/$report" 2>&1 || rc=$?
	cat "$REPORTS/$report"
	[ $rc -eq 0 ] || { bad=1; log "$report: exit code $rc"; }
}

check_image() {
	local images=$OUT/images tree=$WORK/image
	rm -rf "$tree"
	cp "$images/musicos-rootfs.manifest" "$REPORTS/manifest.txt" || bad=1
	checked image-guard.txt python3 "$ROOT/scripts/image-guard.py" --image "$images/rootfs-a.ext4" \
		--out "$OUT" --tree "$tree" --list "$REPORTS/files.txt"
	checked kernel-310-check.txt python3 "$ROOT/scripts/kernel-310-check.py" --tree "$tree" \
		--list "$REPORTS/files.txt" --report "$REPORTS/kernel-310.txt"
	checked image-check.txt python3 "$ROOT/scripts/a55-image-check.py" --images "$images" \
		--tree "$tree" --list "$REPORTS/files.txt" --commit "${COMMIT:?}"
	[ $bad -eq 0 ] || die "the image is not good, see the reasons above"
	log "the image is good"
}

inside_build() {
	local d
	# shellcheck disable=SC2086 # a list
	trap 'cd "$ROOT" && for d in $MADE_HERE "$REPORTS"; do [ ! -e "$d" ] || chown -R "$OWNER" "$d"; done' EXIT
	"$ROOT/scripts/a55-ci-base-check.sh" inside-check
	# Its variables ended with it.
	PACKAGES="e2fsprogs openssl" prepare_container
	# post-build.sh writes the commit into the image; the files belong to someone else here.
	export GIT_CONFIG_COUNT=1 GIT_CONFIG_KEY_0=safe.directory GIT_CONFIG_VALUE_0="$ROOT" GIT_OPTIONAL_LOCKS=0
	get_tools
	"$ROOT/player/scripts/fetch-lvgl.sh"
	pnpm --dir "$ROOT/webui" install --frozen-lockfile
	BUILD_DIR="$WORK/br2-work" BR_SRC="$(buildroot_src)" OUT="$OUT" "$ROOT/scripts/buildroot.sh" a55
	check_image
}

# What a report has to say.  Anything missing is an error; "|| die" everywhere,
# because set -e does not work in here (see build).
summary() { # summary <exit code of the build>
	local image=$ROOT/build/a55-tree/out/images/rootfs-a.ext4 info=$ROOT/build/a55-base/info.txt
	local commit changes name sum
	[ -s "$info" ] || die "no $info: the base was refused"
	for name in key built commit container buildroot legal-info; do
		[ "$(grep -c "^$name=." "$info")" = 1 ] || die "the base does not say: $name"
	done
	[ "$(sed -n 's/^key=//p' "$info")" = "$(base_key)" ] || die "$info is of another base"
	[ -n "${CACHED+set}" ] || die "CACHED is not set: was the base in the cache?"
	case $CACHED in true) CACHED=yes ;; *) CACHED="no, built in this run" ;; esac
	[ -s "$image" ] || die "no image"
	commit=$(git -C "$ROOT" rev-parse HEAD) || die "no commit"
	changes=$(git -C "$ROOT" status --porcelain) || die "git status fails"
	[ -z "$changes" ] || die "the tree was changed: $changes"
	[ "${GITHUB_SHA:-$commit}" = "$commit" ] || die "built from $commit, not from $GITHUB_SHA"
	sum=$(sums "$image") || die "no checksum"
	! grep -qx legal-info=failed "$info" || echo "::warning::license texts of the base are incomplete" >&2
	cat <<-EOF
		commit=$commit
		tree=clean
		image sha256=${sum%% *}
		image size=$(wc -c <"$image" | tr -d ' ') bytes
		checks=$([ "$1" = 0 ] && echo passed || echo "NOT passed")
		base from the cache: $CACHED
		--- the base
		$(cat "$info")
	EOF
}

# Text, and only what is on the list.
closed_list() {
	local f name
	for f in "$REPORTS"/* "$REPORTS"/.[!.]*; do
		[ -e "$f" ] || [ -L "$f" ] || continue
		name=${f##*/}
		case " $REPORT_NAMES $QEMU_NAMES $MISTAKES_NAME " in *" $name "*) ;; *) die "$name is not on the list of reports" ;; esac
		[ -f "$f" ] && [ ! -L "$f" ] || die "$name is not a file"
		[ "$(tr -d '\000' <"$f" | wc -c)" -eq "$(wc -c <"$f")" ] || die "$name is not text"
	done
}

build() {
	local w=$ROOT/build commit f rc=0 sum=0
	commit=$(git -C "$ROOT" rev-parse HEAD)
	rm -rf "$REPORTS"
	mkdir -p "$REPORTS" "$w/a55-base" "$w/a55-tree" "$w/a55-tmp" "$w/dl"
	docker run --rm -e COMMIT="$commit" -e OWNER="$(id -u):$(id -g)" \
		-v "$ROOT:/workspace" -v "$w/a55-tree:/opt/musicos-br2" -v "$w/a55-base:/pkg" \
		-v "$w/dl:/dl" -v "$w/a55-tmp:/work-tmp" \
		-w /workspace "$CONTAINER" bash scripts/a55-ci-image.sh inside-build || rc=$?
	# Also when a check failed: then above all.
	(summary $rc) >"$REPORTS/summary.txt" || { sum=1; rm -f "$REPORTS/summary.txt"; }
	if [ $sum = 0 ]; then
		cat "$REPORTS/summary.txt"
		[ -z "${GITHUB_STEP_SUMMARY:-}" ] ||
			{ echo '```'; cat "$REPORTS/summary.txt"; echo '```'; } >>"$GITHUB_STEP_SUMMARY"
	fi
	# The workflow keeps the reports after an error too, so nothing may be left.
	(closed_list) || { rm -rf "$REPORTS"; die "no reports: see above"; }
	[ $rc -eq 0 ] || die "building or checking the image failed ($rc)"
	[ $sum -eq 0 ] || die "no summary"
	for f in $REPORT_NAMES; do [ -s "$REPORTS/$f" ] || die "no report $f"; done
}

# Only an image that passed the checks in this very run goes on: summary.txt says
# so, and names its checksum.
checked_image() { # checked_image <image>
	local sum
	[ -s "$1" ] || die "no image"
	sum=$(sums "$1") || die "no checksum"
	grep -qx checks=passed "$REPORTS/summary.txt" || die "the image has not passed the checks"
	grep -qx "image sha256=${sum%% *}" "$REPORTS/summary.txt" || die "not the image that was checked"
}

# On the runner, not in the container.
in_qemu() {
	local image=$ROOT/build/a55-tree/out/images/rootfs-a.ext4 f rc=0
	checked_image "$image"
	python3 "$ROOT/scripts/a55-qemu.py" --image "$image" --work "$ROOT/build/a55-qemu" \
		--packages "$ROOT/build/a55-debs" \
		--report "$REPORTS/qemu.txt" --console "$REPORTS/qemu-console.txt" || rc=$?
	# A console may say anything; the reports are text.
	if [ -e "$REPORTS/qemu-console.txt" ]; then
		tr -d '\000\r' <"$REPORTS/qemu-console.txt" >"$ROOT/build/a55-console" &&
			mv "$ROOT/build/a55-console" "$REPORTS/qemu-console.txt" || rc=1
	fi
	(closed_list) || { rm -rf "$REPORTS"; die "no reports: see above"; }
	[ $rc -eq 0 ] || die "the image does not work in QEMU ($rc)"
	for f in $QEMU_NAMES; do [ -s "$REPORTS/$f" ] || die "no report $f"; done
}

# Deliberate mistakes, each in a copy of the image that worked in QEMU.  The
# copies are in a folder of their own, which nothing else reads, and are gone
# when this ends, however it ends.  The image must be the same afterwards.
MISTAKES=$ROOT/build/a55-mistakes
in_copies() {
	local out=$ROOT/build/a55-tree/out before after rc=0
	checked_image "$out/images/rootfs-a.ext4"
	rm -rf "$MISTAKES" "${REPORTS:?}/$MISTAKES_NAME"
	trap 'rm -rf "$MISTAKES"' EXIT
	before=$(cd "$out/images" && sums rootfs-a.ext4 rootfs-b.ext4 musicos-rootfs.manifest) || die "no checksums"
	python3 "$ROOT/scripts/a55-mistakes.py" --images "$out/images" --out "$out" \
		--commit "$(git -C "$ROOT" rev-parse HEAD)" --work "$MISTAKES" --packages "$ROOT/build/a55-debs" \
		--qemu-report "$REPORTS/qemu.txt" --report "$REPORTS/$MISTAKES_NAME" || rc=$?
	# It has to say so itself: no report is no proof.
	[ $rc -ne 0 ] || grep -qxE 'mistakes: all [0-9]+ were noticed' "$REPORTS/$MISTAKES_NAME" || rc=1
	after=$(cd "$out/images" && sums rootfs-a.ext4 rootfs-b.ext4 musicos-rootfs.manifest) || after=
	if [ "$after" = "$before" ]; then
		echo "the image afterwards: sha256=${after%% *}, not changed"
	else
		echo "BAD  the image was changed: $after"
	fi | tee -a "$REPORTS/$MISTAKES_NAME"
	(closed_list) || { rm -rf "$REPORTS"; die "no reports: see above"; }
	[ "$after" = "$before" ] || die "the image was changed"
	[ $rc -eq 0 ] || die "a mistake was not noticed as it should be ($rc)"
}

case ${1:-} in
build) build ;;
qemu) in_qemu ;;
mistakes) in_copies ;;
reports) tr ' ' '\n' <<<"$REPORT_NAMES $QEMU_NAMES $MISTAKES_NAME" ;;
inside-build) inside_build ;;
check-image) check_image ;;   # these for the test
summary) summary "${2:-0}" ;;
closed-list) closed_list ;;
get) get "$2" "$3" "$4" ;;
*) die "usage: a55-ci-image.sh build|qemu|mistakes|reports" ;;
esac
