#!/usr/bin/env python3
"""Build the small music library that rpc-test and mf-test expect.

Both tests copy player/build/dump-fixtures/library.db into a private daemon.
Without that file they start with an empty library and fail wherever they need
a real track.  The generator already exists in player/scripts/dump-regress.py;
this only runs its two steps without a desktop shell and, unlike it, fails when
the result is not usable.

Needs ffmpeg (sine tones, nothing copyrighted) and the host binaries:

    make -C player daemon-host ctl
    python3 scripts/make-test-library.py [player directory]
"""
import importlib.util
import os
import shutil
import sqlite3
import sys

TRACKS = 11   # 9 on the internal root, 2 on the SD root


def main() -> int:
    here = os.path.dirname(os.path.abspath(__file__))
    player = os.path.abspath(sys.argv[1] if len(sys.argv) > 1
                             else os.path.join(here, "..", "player"))
    spec = importlib.util.spec_from_file_location(
        "dump_regress", os.path.join(player, "scripts", "dump-regress.py"))
    regress = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(regress)

    for tool in (shutil.which("ffmpeg"), regress.DAEMON_BIN, regress.CTL_BIN):
        if not tool or not os.path.exists(tool):
            print("make-test-library: needs ffmpeg, musicosd-host and "
                  "musicos-ctl", file=sys.stderr)
            return 1

    root = os.path.join(player, "build", "dump-fixtures")
    # Keep the daemon away from the settings of whoever runs this.
    os.environ["HOME"] = os.environ["XDG_CONFIG_HOME"] = os.path.join(root, "home")
    os.makedirs(os.environ["HOME"], exist_ok=True)
    music, db = regress.make_fixtures(root)
    regress.scan_fixtures(regress.env_for((music, db)))

    found = 0
    if os.path.exists(db):
        con = sqlite3.connect(db)
        found = con.execute(
            "SELECT COUNT(*) FROM tracks t JOIN roots r ON r.id=t.root_id "
            "WHERE t.metadata_state=1 AND r.present=1 AND t.uid<>''").fetchone()[0]
        con.close()
    if found != TRACKS:
        print(f"make-test-library: {found} of {TRACKS} tracks in {db}",
              file=sys.stderr)
        return 1
    print(f"make-test-library: OK, {found} tracks")
    return 0


if __name__ == "__main__":
    sys.exit(main())
