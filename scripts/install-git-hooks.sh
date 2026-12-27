#!/bin/sh
#
# Install the pre-commit and pre-push hooks that run guard-private-files.py.
#
#   scripts/install-git-hooks.sh
#
# The hooks run a copy of the script kept in .git/hooks, so checking out a
# branch that does not have it cannot switch the protection off.  Re-run this
# after changing guard-private-files.py.
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$ROOT"

if [ -n "$(git config --get core.hooksPath || true)" ]; then
	echo "install-git-hooks.sh: core.hooksPath is set; Git would ignore .git/hooks" >&2
	exit 1
fi

HOOKS=$(git rev-parse --git-path hooks)
MARK='guard-private-files.py'
mkdir -p "$HOOKS"

for h in pre-commit pre-push; do
	if [ -e "$HOOKS/$h" ] && ! grep -q "$MARK" "$HOOKS/$h"; then
		echo "install-git-hooks.sh: $HOOKS/$h already exists, not overwriting" >&2
		exit 1
	fi
done

cp scripts/guard-private-files.py "$HOOKS/guard-private-files.py"

write_hook() { # write_hook <name> <guard option>
	cat >"$HOOKS/$1" <<EOF
#!/bin/sh
# Installed by scripts/install-git-hooks.sh
exec python3 -I "\$(dirname -- "\$0")/$MARK" $2
EOF
	chmod +x "$HOOKS/$1"
}
write_hook pre-commit --staged
write_hook pre-push --pre-push

echo "installed: $HOOKS/pre-commit, $HOOKS/pre-push"
