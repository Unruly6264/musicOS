"""Deliberate mistakes for scripts/mutate.py, which explains what they are for.

    mistake("name", "text in the file", "text instead")

The text must occur exactly once, so that a mistake which no longer fits the
file is reported instead of quietly doing nothing.  Options:

    cases="REGEX"  the cases of boot-fallback-test.sh that can notice it, tried
                   first; if none does, all of them run
    same="WHY"     known to change nothing, because something else catches it.
                   Left out unless --equivalent is given

After a change to one of these files: scripts/boot-fallback-test.sh --mutate FILE
"""
ALL = []


class Mistake:
    def __init__(self, name, change, cases=None, same=None):
        self.name, self.change, self.cases, self.same = name, change, cases, same
        self.path = self.kind = self.group = None
        self.short = False

    def __str__(self):
        return "%s: %s" % (self.path.replace("player/", "", 1).replace("frontends/lvgl/", ""), self.name)


def change(*pairs):
    def apply(text):
        for old, new in pairs:
            assert text.count(old) == 1
            text = text.replace(old, new)
        return text
    return apply


def everywhere(old, new):
    return lambda text: text.replace(old, new)


def mistake(name, old, new=None, **options):
    return Mistake(name, old if callable(old) else change((old, new)), **options)


def in_file(path, kind, mistakes, cases=None):
    """kind: which tests are meant to notice, see commands() in mutate.py."""
    for m in mistakes:
        m.path, m.kind, m.cases = path, kind, m.cases or cases
        m.group = "player" if path.startswith("player/") else "boot"
        assert str(m) not in map(str, ALL), "%s twice" % m
        ALL.append(m)


def ums_page(text):
    """The UMS page as on ZX300A, with the whole eMMC in it; ums.c still refuses."""
    only_others = "#ifndef MUSICOS_DEVICE_A55\n"
    begin, end = text.index("    UMS_ROW_INTERNAL,\n"), text.index("static void on_key(")
    page = text[begin:end]
    for row in ("    UMS_ROW_EMMC,", "    } else if (row == UMS_ROW_EMMC)", "    ums_draw_check_row(UMS_ROW_EMMC"):
        assert page.count(only_others + row) == 1
        page = page.replace(only_others + row, "#if 1\n" + row)
    page = page.replace("{124, UMS_SD_TOP,", "{124, 180, UMS_SD_TOP,").replace("UMS_SD_TOP = 210", "UMS_SD_TOP = 266")
    return text[:begin] + page + text[end:]


# Short cases about the menu and the images, for the scripts that init starts.
QUICK = "c_(files|slot|menu_(prepared|without|broken)|image|choose|shutdown|bootui_|contents_(late|second|fails|broken))"

in_file("initramfs/root-a55/menu.sh", "sh", cases=QUICK, mistakes=[
    mistake("exit code always 0", "exit $RC", "exit 0"),
    mistake("exit code always 1", "exit $RC", "exit 1"),
    mistake("bootui in the background", "\n/bootui\n", "\n/bootui &\n"),
    mistake("bootui not started", "\n/bootui\n", "\n"),
    mistake("bootui started twice", "\n/bootui\n", "\n/bootui\n/bootui\n"),
    mistake("a crash of bootui chooses musicOS", "\n/bootui\n", "\n/bootui || { echo a > /tmp/boot.choice; true; }\n"),
    mistake("/system not mounted", "mount_system || logi \"system mount failed\"", ":"),
    mistake("/system writable", "-t ext4 -o ro /dev/block/mmcblk0p19", "-t ext4 -o rw /dev/block/mmcblk0p19"),
    mistake("no lcd.ko", "\nload_module lcd.ko\n", "\n"),
    mistake("no wm_key.ko", "load_module wm_key.ko eint_num_key_wake=6", ":"),
    mistake("wm_key.ko without its parameter", "load_module wm_key.ko eint_num_key_wake=6", "load_module wm_key.ko"),
    mistake("no ueventd", "/sbin/ueventd < / &", ":"),
    mistake("ueventd blocks", "/sbin/ueventd < / &", "/sbin/ueventd < /"),
    mistake("no p27", "$BB mount -t ext4 -o ro /dev/block/mmcblk0p27 /opt3 2>/dev/null", "false"),
    mistake("p27 writable", "-o ro /dev/block/mmcblk0p27", "-o rw /dev/block/mmcblk0p27"),
    mistake("a p27 error ends the menu", "logi \"opt3 mount failed\"", "exit 1"),
    mistake("serial number in keydiag", "> /tmp/keydiag.txt 2>&1", "> /contents/musicOS/keydiag.txt 2>&1", cases="c_(choose_sony|logs_menu)"),
    mistake("no key report in the log", "key_report > /tmp/keydiag.txt 2>&1\n", "", cases="c_logs_menu"),
    mistake("messages not in the log", "; echo \"menu: $*\" >> /tmp/log.boot", "", cases="c_logs_menu"),
    mistake("stages not in the log", "    echo \"$up menu: $*\" >> /tmp/stage.log\n", "", cases="c_logs_(menu|ums)"),
])

in_file("initramfs/root-a55/start-musicos.sh", "sh", cases=QUICK, mistakes=[
    mistake("no image counts as success", "log \"no usable rootfs for slot=$SLOT\"\nexit 1", "log \"no usable rootfs for slot=$SLOT\"\nexit 0", same="init looks at newroot.init as well"),
    mistake("ready, but exit code 1", "echo \"$NEWINIT\" > /tmp/newroot.init\n        exit 0", "echo \"$NEWINIT\" > /tmp/newroot.init\n        exit 1"),
    mistake("no name of the program", "echo \"$NEWINIT\" > /tmp/newroot.init", ":"),
    mistake("no name of the image", "echo \"$img\" > /tmp/newroot.image", ":"),
    mistake("init not checked", "if [ -x /newroot/sbin/init ]; then", "if true; then"),
    mistake("image error ignored", "try_rootfs \"$img\" || continue", "try_rootfs \"$img\"", same="the check of /newroot/sbin/init finds it"),
    mistake("p27 not searched", "for dir in /opt3/musicOS /contents/musicOS; do", "for dir in /contents/musicOS; do"),
    mistake("/contents not searched", "for dir in /opt3/musicOS /contents/musicOS; do", "for dir in /opt3/musicOS; do"),
    mistake("/contents before p27", "for dir in /opt3/musicOS /contents/musicOS; do", "for dir in /contents/musicOS /opt3/musicOS; do"),
    mistake("no spare image for a", "a) CANDIDATES=\"rootfs-a.ext4 rootfs-b.ext4 rootfs.ext4\"", "a) CANDIDATES=\"rootfs-a.ext4\""),
    mistake("slots swapped", "a) CANDIDATES=\"rootfs-a.ext4 rootfs-b.ext4 rootfs.ext4\"", "a) CANDIDATES=\"rootfs-b.ext4 rootfs-a.ext4 rootfs.ext4\""),
    mistake("unknown slot means a", "*) log \"unknown slot\"; exit 2 ;;", "*) CANDIDATES=\"rootfs-a.ext4\" ;;", same="init has already refused an unknown choice"),
    mistake("slot not remembered", "rootfs-a.ext4) echo a > /contents/musicOS/boot.default ;;", "rootfs-a.ext4) ;;"),
    mistake("wrong slot remembered", "rootfs-a.ext4) echo a >", "rootfs-a.ext4) echo b >"),
    mistake("p27 not made writable", "$BB mount -o remount,rw /opt3 2>/dev/null || log \"opt3 remount rw failed\"", ":"),
    mistake("nothing cleaned up after an image without init", "trying next candidate\"\n            cleanup_newroot", "trying next candidate\"", same="try_rootfs cleans up before the next one"),
    mistake("deletes the marker", "$BB rm -f /tmp/newroot.init /tmp/newroot.image", "$BB rm -f /tmp/newroot.init /tmp/newroot.image /contents/musicOS/boot.menu"),
    mistake("restarts by itself", "log \"no usable rootfs for slot=$SLOT\"\nexit 1", "$BB reboot -n -f\nexit 1"),
    mistake("messages not in the log", "    echo \"musicos-boot: $*\" >> /tmp/log.boot\n", "", cases="c_logs_for_musicos"),
    mistake("losetup without -r", "losetup -r /dev/loop0", "losetup /dev/loop0"),
    mistake("no /proc in the new system", "$BB mount -t proc proc $R/proc ||", "true ||"),
    mistake("no /contents in the new system", "$BB mount -o bind /contents $R/contents 2>/dev/null", "true"),
    # An image that is not for this player, or may not be installed, is refused.
    *[mistake("allowed: " + name, old, new, cases=cases) for name, cases, old, new in [
        ("image not asked", "^c_refused .install=no'", 'allowed "$img" || { cleanup_newroot; continue; }', ':'),
        ("answer about the image ignored", "^c_refused .install=no'", 'allowed "$img" || { cleanup_newroot; continue; }', 'allowed "$img"'),
        ("image asked after it is remembered", "^c_refused .install=no'", change(
            ('        allowed "$img" || { cleanup_newroot; continue; }\n', ''),
            ('        log "ready: $img -> $NEWINIT"', '        allowed "$img" || { cleanup_newroot; continue; }\n        log "ready: $img -> $NEWINIT"')), None),
        ("a refused image ends the search", "^c_refused_next", 'allowed "$img" || { cleanup_newroot; continue; }', 'allowed "$img" || { cleanup_newroot; exit 1; }'),
        ("release file may be a link", "^c_refused .a link'", '[ -L $RELEASE ] || [ ! -f $RELEASE ]', '[ ! -f $RELEASE ]'),
        ("release file not looked for", "^c_refused .no file'", '[ -L $RELEASE ] || [ ! -f $RELEASE ]', '[ -L $RELEASE ]'),
        ("no release file is good enough", "^c_refused .no file'", '        return 1\n    fi\n    devices=0', '        return 0\n    fi\n    devices=0'),
        ("last line without an end not read", "^c_refused .contradiction without a line end'", ' || [ -n "$line" ]; do', '; do'),
        ("spaces around a line dropped", "^c_refused .space (before|after) install'", 'IFS= read -r line', 'read -r line'),
        ("backslashes read away", "^c_refused .backslash'", 'IFS= read -r line', 'IFS= read line'),
        ("device= only at the start of a line", "^c_refused .a second device inside a line'", '*device=*)', 'device=*)'),
        ("install= only at the start of a line", "^c_refused .a second install inside a line'", '*install=*)', 'install=*)'),
        ("device lines not counted", "^c_refused .two devices, a55 first'", 'devices=$((devices + 1))', 'devices=1'),
        ("install lines not counted", "^c_refused .install yes and no'", 'installs=$((installs + 1))', 'installs=1'),
        ("device=a55 matches the beginning", "^c_refused .CR after device'", '[ "$line" != device=a55 ] || a55=$((a55 + 1))', 'case $line in device=a55*) a55=$((a55 + 1)) ;; esac'),
        ("install=yes matches the beginning", "^c_refused .CR after install'", '[ "$line" != install=yes ] || yes=$((yes + 1))', 'case $line in install=yes*) yes=$((yes + 1)) ;; esac'),
        ("device=a55 lines not counted", "^c_refused .device twice'", 'a55=$((a55 + 1))', 'a55=1'),
        ("install=yes lines not counted", "^c_refused .install twice'", 'yes=$((yes + 1))', 'yes=1'),
        ("number of device lines not looked at", "^c_refused .two devices, a55 first'", '"$devices $a55 $installs $yes" != "1 1 1 1"', '"$a55 $installs $yes" != "1 1 1"'),
        ("device=a55 not looked at", "^c_refused .for NW-ZX300A'", '"$devices $a55 $installs $yes" != "1 1 1 1"', '"$devices $installs $yes" != "1 1 1"'),
        ("number of install lines not looked at", "^c_refused .install yes and no'", '"$devices $a55 $installs $yes" != "1 1 1 1"', '"$devices $a55 $yes" != "1 1 1"'),
        ("install=yes not looked at", "^c_refused .install=no'", '"$devices $a55 $installs $yes" != "1 1 1 1"', '"$devices $a55 $installs" != "1 1 1"'),
        ("every release file is good enough", "^c_refused .install=no'", '[ "$devices $a55 $installs $yes" != "1 1 1 1" ] || return 0', 'return 0'),
        ("refused, but says allowed", "^c_refused .install=no'", 'of $installs"\n    return 1\n}', 'of $installs"\n    return 0\n}'),
        ("no word about a refused release file", "^c_refused .install=no'", 'log "refused $1: device=a55 $a55 of $devices lines, install=yes $yes of $installs"', ':'),
        ("no word about a missing release file", "^c_refused .no file'", 'log "refused $1: musicos-release is missing or a link"', ':'),
    ]],
    mistake("nothing cleaned up after a refused image", 'allowed "$img" || { cleanup_newroot; continue; }', 'allowed "$img" || continue',
            same="try_rootfs cleans up before the next one, and after the last one init restarts"),
])

in_file("initramfs/root-a55/bootlog.sh", "sh", cases="^c_log_", mistakes=[
    mistake("serial number stays", " | $BB grep -vF \"${serial:-androidboot.serialno}\"", ""),
    mistake("lines about the serial number stay", "$BB grep -viE 'command line|serial' | ", ""),
    mistake("MAC addresses stay", "    -e 's/[0-9A-Fa-f]\\{2\\}\\([:-]", "    -e 's/[g]\\{2\\}\\([:-]"),
    mistake("MAC addresses only with colons", "\\([:-][0-9A-Fa-f]", "\\([:][0-9A-Fa-f]"),
    mistake("IPv4 addresses stay", "'s/[0-9]\\{1,3\\}\\(\\.", "'s/[g]\\{1,3\\}\\(\\."),
    mistake("long IPv6 addresses stay", "\\{7\\}/[ip]/g'", "\\{9\\}/[ip]/g'"),
    mistake("short IPv6 addresses stay", "\\)*::[0-9A-Fa-f:]*/[ip]/g'", "\\)*::::/[ip]/g'"),
    mistake("kernel log not cleaned", "$BB tail -n +$from $L/dmesg | clean", "$BB tail -n +$from $L/dmesg"),
    mistake("messages not cleaned", "    done | clean > $L/boot.txt", "    done > $L/boot.txt"),
    mistake("last_kmsg not cleaned", "/proc/last_kmsg | clean", "/proc/last_kmsg"),
    mistake("first line of last_kmsg stays", "$BB tail -n +2 /proc/last_kmsg", "$BB tail -n +1 /proc/last_kmsg"),
    mistake("everything again each time", "echo $((n + $($BB wc -l < $L/new))) >", "echo 0 >"),
    mistake("kernel log again each time", "*) from=$((n + 1)) ;;", "*) ;;"),
    mistake("last kernel line twice", "*) from=$((n + 1)) ;;", "*) from=$n ;;"),
    mistake("lost kernel lines not noted", "[ -z \"$gap\" ] || echo \"$gap\"", ":"),
    mistake("only new kernel lines after a gap", "''|*[!0-9]*) gap=\"== gap: the kernel has dropped lines\" ;;", "''|*[!0-9]*) gap=\"== gap: the kernel has dropped lines\"; from=999 ;;"),
    mistake("no bootui.log", "log.boot keydiag.txt bootui.log ums.log", "log.boot keydiag.txt ums.log"),
    mistake("no ums.log", "log.boot keydiag.txt bootui.log ums.log", "log.boot keydiag.txt bootui.log"),
    mistake("no sign of life", "stage_part || echo \"$UP alive, $STAGE\" > $L/stage.txt", "stage_part"),
    mistake("sign of life without the stage", "$UP alive, $STAGE", "$UP alive"),
    mistake("state every time", "[ \"$before\" != \"$STAGE\" ] || return 0", ""),
    mistake("mounted or not does not matter", "mounted /contents && [ -d \"$DIR\" ] && room ||", "[ -d \"$DIR\" ] && room ||"),
    mistake("folder there or not does not matter", "mounted /contents && [ -d \"$DIR\" ] && room ||", "mounted /contents && $BB mkdir -p \"$DIR\" && room ||"),
    mistake("space not looked at later on", "mounted /contents && [ -d \"$DIR\" ] && room ||", "mounted /contents && [ -d \"$DIR\" ] ||"),
    mistake("space not looked at", "    room || give_up \"less than 50", "    true || give_up \"less than 50"),
    mistake("other limit for the space", "ROOM=51200 ", "ROOM=51100 "),
    mistake("total size taken for the free space", "        before=$w\n", "        before=${before:-$w}\n"),
    mistake("space unknown means enough", "case $free in ''|*[!0-9]*) return 1 ;; esac", "case $free in ''|*[!0-9]*) return 0 ;; esac", same="df always answers in the tests"),
    mistake("folder without being mounted", "mounted /contents && $BB mkdir -p $LOGS ||", "$BB mkdir -p $LOGS ||"),
    mistake("nothing deleted", "        $BB rm -rf \"$d\"\n", ""),
    mistake("eleven folders", "[ $COUNT -ge $KEEP ] || break", "[ $COUNT -gt $KEEP ] || break"),
    mistake("all folders deleted", "[ $COUNT -ge $KEEP ] || break", ":"),
    mistake("a file counts as a folder", "        LAST=${d##*/}\n        [ -d \"$d\" ] || continue\n", "        LAST=${d##*/}\n"),
    mistake("a file with such a name overlooked", "        [ -e \"$d\" ] || continue\n        LAST=${d##*/}\n        [ -d \"$d\" ] || continue\n", "        [ -d \"$d\" ] || continue\n        LAST=${d##*/}\n"),
    mistake("number read as octal", "while :; do case $n in 0?*) n=${n#0} ;; *) break ;; esac; done", ":"),
    mistake("number not filled up", "?) n=000$n ;;", "?) ;;"),
    mistake("number 10000", "*) give_up \"no number left\" ;;", "*) ;;"),
    mistake("next start not noted", "    note_in_last \"$MODE\"\n", ""),
    mistake("start to Sony not noted", "    note_in_last \"straight to Sony, $MODE\"\n", "    DIR=$BEFORE\n"),
    mistake("start to Sony makes a folder", "    [ -n \"$BEFORE\" ] || return 0\n    room || return 0\n", "    [ -n \"$BEFORE\" ] || { new; return; }\n    room || return 0\n"),
    mistake("start to Sony without last_kmsg", "straight to Sony, $MODE\"\n    last_kmsg\n", "straight to Sony, $MODE\"\n"),
    mistake("new folder without last_kmsg", "    append_all\n    last_kmsg\n    saved\n    read", "    append_all\n    saved\n    read"),
    mistake("no sync for a new folder", "    $BB sync\n    SYNC=\n", "    SYNC=\n"),
    mistake("no sync after a new file", "saved() { [ -z \"$SYNC\" ] || $BB sync; }", "saved() { :; }"),
    mistake("sync every time", "saved() { [ -z \"$SYNC\" ] || $BB sync; }", "saved() { $BB sync; }"),
    mistake("no fsync", "echo fsync > $L/dd", ":"),
    mistake("fsync taken for granted", "2>/dev/null >> $L/tried && [ -s $L/tried ] && echo", "2>/dev/null >> $L/tried; echo"),
    mistake("no limit for a file", "    cut_middle \"$DIR/$1\" $2\n", ""),
    mistake("the newest is cut", "skip=$((bytes / 1024 - $2 / 4))", "skip=$(($2 * 3 / 4)) count=$(($2 / 4))"),
    mistake("the beginning is cut", "$BB dd if=\"$1\" bs=1024 count=$(($2 / 2)) && echo &&", "echo &&"),
    mistake("without dd a file is lost", "    $BB rm -f \"$1.new\"\n", "    $BB mv \"$1.new\" \"$1\"\n"),
    mistake("without dd a file grows on", "    echo full > \"$L/full.${1##*/}\"\n", ""),
    mistake("half a file left behind", "    $BB rm -f \"$1.new\"\n", "", same="without dd only an empty file, and only on a busybox without dd"),
    mistake("a full file of the last folder counts for the new one", "    $BB rm -f $L/full.stage.txt # that was the last folder, not the new one\n", ""),
    mistake("boot.log never put aside", "-gt 262144 ]", "-gt 26214400 ]"),
    mistake("boot.log always put aside", "-gt 262144 ]", "-gt 0 ]"),
    mistake("no number for musicOS", "$BB cp $L/folder $L/last /newroot", "$BB cp $L/last /newroot"),
    mistake("no kernel line for musicOS", "$BB cp $L/folder $L/last /newroot", "$BB cp $L/folder /newroot"),
])

in_file("bootui/bootui.c", "menu", mistakes=[
    mistake("no 10 s limit", "QUIET_MS = 10000", "QUIET_MS = 1000000"),
    mistake("no 60 s limit", "TOTAL_MS = 60000", "TOTAL_MS = 6000000"),
    mistake("a reaction does not renew the limit", "if (ev->type == EV_KEY) reacted = 1;", ""),
    mistake("any event renews the limit", "if (ev->type == EV_KEY) reacted = 1;", "reacted = 1;"),
    mistake("the end of the time takes the selected entry", "if (deadline && now_ms() >= deadline) end_in_sony();", "if (deadline && now_ms() >= deadline) choose(sel);"),
    mistake("the end of the time changes boot.default", "    write_choice(\"sony\");\n", "    write_choice(\"sony\");\n    write_default(2);\n"),
    mistake("limit only in the menu itself", "if (deadline && now_ms() >= deadline) end_in_sony();", "if (mode == MODE_MENU && deadline && now_ms() >= deadline) end_in_sony();"),
    mistake("limit also during UMS", "deadline = suspended ? 0 :", "(void)suspended; deadline ="),
    mistake("no sign of life", "        sign_of_life(frames);\n", "        if (0) sign_of_life(frames);\n"),
    mistake("sign of life never changes", "sign_of_life(frames);", "sign_of_life(1);"),
    mistake("first frame in the log every time", "if (frames == 1) stage_first_frame();", "stage_first_frame();"),
    mistake("first frame not in the log", "        if (frames == 1) stage_first_frame();\n", ""),
    mistake("bootui.log on /contents", "#ifdef MUSICOS_DEVICE_A55\n    FILE *f = fopen(\"/tmp/bootui.log\", \"a\");", "#ifdef MUSICOS_DEVICE_A55\n    FILE *f = fopen(\"/contents/musicOS/bootui.log\", \"a\");"),
    mistake("sign of life before the first frame", "#ifdef MUSICOS_DEVICE_A55\n    restart_limits();\n#endif\n    for (;;)", "#ifdef MUSICOS_DEVICE_A55\n    restart_limits(); sign_of_life(0);\n#endif\n    for (;;)"),
    mistake("UMS without its flag", "write_tmp(UMS_FLAG, \"on\\n\") != 0", "0"),
    mistake("UMS does not wait for init", change(("uint64_t until = now_ms() + INIT_BUSY_MS;\n", "uint64_t until = now_ms() + INIT_BUSY_MS;\n    if (until) goto go;\n"),
           ("    if (unlink(\"/tmp/marker.ok\") != 0", "    go:\n    if (unlink(\"/tmp/marker.ok\") != 0"))),
    mistake("UMS leaves marker.ok", "if (unlink(\"/tmp/marker.ok\") != 0 && errno != ENOENT)", "if (0)"),
    mistake("a refused UMS leaves the flag", "            unlink(UMS_FLAG);\n            ums_status(\"internal storage is busy\");", "            ums_status(\"internal storage is busy\");"),
    mistake("a failed UMS start leaves the flag", "            return;\n        }\n        unlink(UMS_FLAG);\n#endif", "            return;\n        }\n#endif"),
    mistake("a failed UMS start that stays on is over", "        if (ums_active()) {\n            write_tmp", "        if (0) {\n            write_tmp"),
    mistake("a failed UMS start that stays on: nobody told", "            write_tmp(UMS_FLAG, \"stopping\\n\");\n            ums_ui.active = 1;", "            ums_ui.active = 1;"),
    mistake("a failed UMS start that stays on: no button", "            ums_ui.active = 1;\n            return;", "            return;"),
    mistake("no \"stopping\"", "of it. */\n        write_tmp(UMS_FLAG, \"stopping\\n\");\n", "of it. */\n"),
    mistake("flag gone before UMS is stopped", "of it. */\n        write_tmp(UMS_FLAG, \"stopping\\n\");\n", "of it. */\n        write_tmp(UMS_FLAG, \"stopping\\n\"); unlink(UMS_FLAG);\n"),
    mistake("flag left after UMS", "        unlink(UMS_FLAG); /* last", "        /* last"),
    mistake("60 s not renewed after UMS", "/init's again */\n        restart_limits();", "/init's again */"),
    mistake("musicOS selected at first", "def = ITEM_SONY;", "def = 0;"),
    mistake("eMMC: UMS page as on ZX300A", ums_page),
    mistake("eMMC: only the text on the screen", "    int ly = UMS_SD_TOP + 64;\n", "    int ly = UMS_SD_TOP + 64;\n    draw_text(24, 420, \"Whole eMMC\", C_DIM, 2);\n"),
    mistake("eMMC: small text on the screen", "    int ly = UMS_SD_TOP + 64;\n", "    int ly = UMS_SD_TOP + 64;\n    draw_text(24, 420, \"raw mmcblk0\", C_DIM, 1);\n"),
    mistake("eMMC: together with the internal storage", "if (ums_ui.internal) ums_ui.emmc = 0;", "ums_ui.emmc = 1;"),
    mistake("eMMC: together with the SD card", "        ums_ui.sd = !ums_ui.sd;\n", "        ums_ui.sd = !ums_ui.sd; ums_ui.emmc = 1;\n"),
    mistake("eMMC: the button asks for it", "ums_start(ums_ui.internal, ums_ui.emmc,", "ums_start(ums_ui.internal, 1,"),
])

in_file("bootui/ums.c", "ums", mistakes=[
    mistake("eMMC: not refused", "    if (emmc) { set_err(err, errlen, \"whole eMMC", "    if (0) { set_err(err, errlen, \"whole eMMC"),
    mistake("eMMC: refused only on its own", "    if (emmc) { set_err(err, errlen, \"whole eMMC", "    if (emmc && !internal && !sd) { set_err(err, errlen, \"whole eMMC"),
    mistake("eMMC: refused without a message", "{ set_err(err, errlen, \"whole eMMC not allowed on NW-A55\"); return -1; }", "return -1;"),
    mistake("eMMC: refused after touching the gadget", "    if (emmc) { set_err(err, errlen, \"whole eMMC", "    if (emmc) { clear_luns(); set_err(err, errlen, \"whole eMMC"),
    mistake("eMMC: refused after unmounting", "    if (emmc) { set_err(err, errlen, \"whole eMMC", "    if (emmc) { g_dropped_contents = 1; set_err(err, errlen, \"whole eMMC"),
    mistake("eMMC: reported as available", "if (has_emmc) *has_emmc = 0;", "if (has_emmc) *has_emmc = 1;"),
    mistake("p29: not looked at", "if (internal && !p29_released(dev_internal))", "if (0)"),
    mistake("p29: looked at for the SD card too", "if (internal && !p29_released(dev_internal))", "if (!p29_released(dev_internal))"),
    mistake("p29: only looked at, still shared", "        ulog(\"p29 is still in use\");\n        goto fail;\n", "        ulog(\"p29 is still in use\");\n"),
    mistake("p29: looked at after switching on", "    write_attr(\"functions\", \"mass_storage\");\n#ifdef", "    write_attr(\"functions\", \"mass_storage\"); write_attr(\"enable\", \"1\");\n#ifdef"),
    mistake("p29: no table means free", "    if (!f) return 0;\n    char line[4096]", "    if (!f) return 1;\n    char line[4096]"),
    mistake("p29: empty table means free", "if (!gone || !lines) return 0;", "if (!gone) return 0;"),
    mistake("p29: table not looked at", "if (!gone || !lines) return 0;", "if (!lines) return 0;"),
    mistake("p29: cut off line is good enough", "if (!strchr(line, '\\n') || ", "if ("),
    mistake("p29: nonsense in the table is good enough", "sscanf(line, \"%4095s %4095s\", src, tgt) != 2 ||", "sscanf(line, \"%4095s %4095s\", src, tgt) == 99 ||"),
    mistake("p29: mounted elsewhere overlooked", "strcmp(src, UMS_DEV_INTERNAL) == 0 || ", ""),
    mistake("p29: something on /contents overlooked", " || strcmp(tgt, SYS_CONTENTS) == 0)", ")"),
    mistake("p29: last line decides", "while (gone && fgets(line, sizeof line, f)) {\n        lines++;", "while (fgets(line, sizeof line, f)) {\n        lines++; gone = 1;"),
    mistake("p29: broken table", "    if (ferror(f)) gone = 0;\n", "", same="reading in the tests does not fail"),
    mistake("p29: kernel not asked", "    int fd = open(dev, O_RDONLY | O_EXCL | O_CLOEXEC);\n    if (fd < 0) return 0;\n    close(fd);\n    return 1;", "    return 1;"),
    mistake("p29: opened like any file", "O_RDONLY | O_EXCL | O_CLOEXEC", "O_RDONLY | O_CLOEXEC"),
    mistake("p29: only busy counts", "    if (fd < 0) return 0;\n    close(fd);\n    return 1;", "    if (fd < 0) return errno != EBUSY;\n    close(fd);\n    return 1;"),
    mistake("p29: stays open", "    if (fd < 0) return 0;\n    close(fd);\n    return 1;", "    if (fd < 0) return 0;\n    return 1;"),
    mistake("USB: off taken for granted", "        if (usb_is_off()) return 0;\n", "        return 0;\n"),
    mistake("USB: tried only once", "for (int i = 0; i < 5; i++) {\n        if (i) usleep(500", "for (int i = 0; i < 1; i++) {\n        if (i) usleep(500"),
    mistake("USB: enable not read back", "if (read_attr(\"enable\", now, sizeof now) != 0 || strcmp(now, \"0\") != 0) return 0;", ""),
    mistake("USB: enable unreadable means off", "if (read_attr(\"enable\", now, sizeof now) != 0 || strcmp(now, \"0\") != 0) return 0;", "if (read_attr(\"enable\", now, sizeof now) == 0 && strcmp(now, \"0\") != 0) return 0;"),
    mistake("USB: medium not read back", "        if (now[0]) return 0;\n", ""),
    mistake("USB: medium unreadable means out", "            if (errno == ENOENT) continue;\n            return 0;\n", "            continue;\n"),
    mistake("USB: every LUN has to exist", "            if (errno == ENOENT) continue;\n", ""),
    mistake("USB: medium left in", "        usleep(300 * 1000);\n        clear_luns();\n        usleep(200", "        usleep(300 * 1000);\n        usleep(200"),
    mistake("USB: on from before", "    if (usb_off() != 0) return still_on(err, errlen);\n#else\n    write_attr(\"enable\", \"0\");\n    clear_luns();\n    usleep(100", "    usb_off();\n#else\n    write_attr(\"enable\", \"0\");\n    clear_luns();\n    usleep(100"),
    mistake("USB: failed start mounts anyway", "fail:\n#ifdef MUSICOS_DEVICE_A55\n    if (usb_off() != 0) return still_on(err, errlen);", "fail:\n#ifdef MUSICOS_DEVICE_A55\n    usb_off();"),
    mistake("USB: Stop mounts anyway", "    if (usb_off() != 0) return still_on(err, errlen);\n    if (!skip_mount()) sync();", "    usb_off();\n    if (!skip_mount()) sync();"),
    mistake("USB: Stop works only once", "    g_active = 1;\n    set_err(err, errlen, \"USB does not", "    g_active = 0;\n    set_err(err, errlen, \"USB does not"),
])

in_file("initramfs/build.sh", "build", mistakes=[
    mistake("unknown DEVICE accepted", "    *) die \"unknown DEVICE '$DEVICE': a55, zx300a or wm1a\" ;;\n", "    *) ;;\n"),
    mistake("empty DEVICE accepted", "[ -n \"${DEVICE+set}\" ]", "[ -n \"${DEVICE:-}\" ]"),
    mistake("panel height of WM1A accepted", "[ \"${PANEL_H:-800}\" = 800 ] || die", "[ \"${PANEL_H:-800}\" = 800 ] || echo"),
    mistake("shared output folder", "OUT=${OUT:-\"$HERE/out/a55\"}", ":"),
    mistake("old image left behind", "    rm -f \"$OUT/boot-initramfs.img\" \"$OUT/boot-initramfs-16m.img\"\n", ""),
    mistake("scripts not checked", "[ \"$DEVICE\" != a55 ] || check_a55_scripts", ":"),
    mistake("syntax not checked", "|| die \"syntax error in $s, found by $shell\"", "|| :"),
    mistake("syntax checked in init only", "            $shell -n \"$s\"", "            [ $f != init ] || $shell -n \"$s\""),
    mistake("first line not checked", "[ \"$(head -n 1 \"$s\")\" = \"#!/sbin/busybox sh\" ] ||", "true ||"),
    mistake("missing script not noticed", "[ -s \"$s\" ] || die \"missing or empty: $s\"", "[ -s \"$s\" ] || continue"),
    mistake("menu.sh not in the list", "A55_FILES=\"init menu.sh start-musicos.sh bootlog.sh\"", "A55_FILES=\"init start-musicos.sh bootlog.sh\""),
    mistake("base ramdisk not checked", "    check_a55_root\n", ""),
    mistake("init.real may be empty", "&& [ -s \"$r/init.real\" ] ||", "||"),
    mistake("init.real may be a link", "&& [ ! -L \"$r/init.real\" ]", ""),
    mistake("our init as init.real", "    ! grep -q 'init\\.real' \"$r/init.real\" ||", "    true ||"),
    mistake("busybox may be a link", "&& [ ! -L \"$r/sbin/busybox\" ]", ""),
    mistake("busybox not executable", "&& [ -x \"$r/sbin/busybox\" ] ||", "||"),
    mistake("commands not checked", "die \"/sbin/busybox does not fit", "echo \"/sbin/busybox does not fit"),
    mistake("only the commands of init checked", "check \"$r/sbin/busybox\" $A55_FILES)", "check \"$r/sbin/busybox\" init)"),
    mistake("boot.sh and bootshow stay", "    rm -f \"$BUILD/root/boot.sh\" \"$BUILD/root/bootshow\"\n", ""),
    mistake("bootshow built for A55 too", "if [ \"$DEVICE\" != a55 ]; then\n    \"$ZIG\"", "if true; then\n    \"$ZIG\""),
    mistake("the authors' files instead of root-a55", "cp \"$HERE/root-a55/$f\" \"$BUILD/root/$f\"", "cp \"$HERE/root/init\" \"$BUILD/root/$f\""),
    mistake("scripts not executable", "        chmod 755 \"$BUILD/root/$f\"\n", "        chmod 644 \"$BUILD/root/$f\"\n"),
    mistake("menu for ZX300A", "CROSS_CC=\"$CC\" PANEL_H=\"$PANEL_H\"\n", "CROSS_CC=\"$CC\" PANEL_H=\"$PANEL_H\" DEVICE=zx300a\n"),
    mistake("ramdisk not compared", "if [ \"$DEVICE\" = a55 ]; then\n    MKBOOT_A55=--a55\n", "if [ \"$DEVICE\" = a55 ]; then MKBOOT_A55=--a55; fi\nif false; then\n"),
    mistake("a different ramdisk does not stop the build", "die \"the ramdisk is not", "echo \"the ramdisk is not"),
    mistake("mkboot without --a55", "    MKBOOT_A55=--a55\n", ""),
    mistake("no -R 0:0", " -R 0:0", ""),
])

in_file("initramfs/mkboot.py", "build", mistakes=[
    mistake("p8 not checked", "    if a55:\n        ramdisk_at(data, \"original p8\")\n", "", same="the check of the finished image finds it"),
    mistake("finished image not checked", "            check_finished(data, rd, out, out16)\n", "            pass\n"),
    mistake("bad image stays on the disk", "            os.remove(out)\n            os.remove(out16)\n", ""),
    mistake("gzip not checked", "if data[start + MTK_SIZE:start + MTK_SIZE + 3] != b\"\\x1f\\x8b\\x08\":", "if False:"),
    mistake("magic not checked", "if head[:4] != MTK_MAGIC:", "if False:"),
    mistake("ROOTFS not checked", "if head[8:40].split(b\"\\0\")[0] != b\"ROOTFS\":", "if False:"),
    mistake("kernel size not compared", "if data[8:12] != stock[8:12] or ", "if "),
    mistake("kernel not compared", " or data[page:start] != stock[page:page + kernel_size].ljust(start - page, b\"\\0\"):", ":"),
    mistake("size in the Android header not checked", "if in_header != MTK_SIZE + len(rd) or in_mtk", "if in_mtk"),
    mistake("size in the MediaTek header not checked", " or in_mtk != len(rd):", ":"),
    mistake("header not compared", "if data[:16] + data[20:page] != stock[:16] + stock[20:page]:", "if False:"),
    mistake("rest of the MediaTek header not compared", "if data[start + 8:body] != stock[start + 8:body]:", "if False:"),
    mistake("ramdisk not compared", "if data[body:body + len(rd)] != rd or data", "if data"),
    mistake("padding after the ramdisk not checked", " or data[body + len(rd):].strip(b\"\\0\"):", ":"),
    mistake("16 MiB file not checked", "if len(data) > LIMIT or open(out16", "if False and open(out16"),
])

in_file("initramfs/ramdisk-a55.py", "build", mistakes=[
    mistake("data after gzip", "if unzip.unused_data.strip(b\"\\0\"):", "if False:"),
    mistake("gzip cut off", "if not unzip.eof:", "if False:"),
    mistake("data after the archive", "if c[p:].strip(b\"\\0\"):", "if False:"),
    mistake("a name twice", "if name in entries:", "if False:"),
    mistake("a p8 that was used before", "for name in (\"init.real\", \"bootui\") + START_FILES[1:]:", "for name in ():"),
    mistake("rights of the root folder", "if root and root.rights != 0o755:", "if False:"),
    mistake("deleted files not listed", "        print(f\"    deleted  {name}\")\n", ""),
    mistake("owners not listed", "print(\"    %d:%d -> 0:0", "(\"    %d:%d -> 0:0"),
    mistake("missing files", "return [\"missing\"]", "return []"),
    mistake("additional files", "return [\"not in the original\"]", "return []"),
    mistake("file type", "if want.type != have.type:", "if False:"),
    mistake("rights", "if want.rights != have.rights and want.type != 0o12:", "if False:"),
    mistake("rights of links count", " and want.type != 0o12:", ":"),
    mistake("owners", "if have.owner != (0, 0):", "if False:"),
    mistake("device numbers", "if want.device != have.device:", "if False:"),
    mistake("contents", "if want.data != have.data:", "if False:"),
    mistake("hard links", "if (want.group or {name}) != (have.group or {name}):", "if False:"),
    mistake("only the first difference", "print(\"\\n\".join(bad) if bad", "print(bad[0] if bad"),
    mistake("exit code always 0", "return 1 if bad else 0", "return 0"),
    mistake("init.real with Sony's rights", "sony.type << 12 | 0o700", "sony.mode"),
])

in_file("initramfs/busybox-needs.py", "build", mistakes=[
    mistake("a missing command is no error", "            bad = 1\n    # Without", "            bad = 0\n    # Without"),
    mistake("any word instead of the list", "    return {s.decode() for s in best}", "    return {s.decode() for s in open(path, \"rb\").read().split(b\"\\0\") if word.match(s)}"),
    mistake("everything optional", "OPTIONAL = {\"usleep\"}", "OPTIONAL = {\"usleep\", \"sync\", \"umount\"}"),
    mistake("commands of the log required", "    return name in OPTIONAL or set().union(*calls.values()) == {FOR_THE_LOG}", "    return name in OPTIONAL"),
    mistake("everything the log uses is optional", "set().union(*calls.values()) == {FOR_THE_LOG}", "FOR_THE_LOG in set().union(*calls.values())"),
    mistake("usleep required", "OPTIONAL = {\"usleep\"}", "OPTIONAL = set()"),
    mistake("a command without $BB accepted", "file=sys.stderr)\n                    bad = 1", "file=sys.stderr)"),
    mistake("a file without a list accepted", "        sys.exit(f\"cannot find the list of commands in {path}\")", "        return {\"cat\"}"),
    mistake("only the first command of a line", "for m in call.finditer(line):", "for m in list(call.finditer(line))[:1]:"),
    mistake("lines with a # in them skipped", "line.lstrip().startswith(\"#\")", "\"#\" in line"),
])

in_file("initramfs/root-a55/init", "sh", mistakes=[
    mistake("menu limit too long", "MENU=90", "MENU=9000", cases="c_menu_endless"),
    mistake("mount not repeated", "        [ $n -lt $IO ] || return 1\n        $BB sleep 1", "        return 1\n        $BB sleep 1", cases="c_contents_(late|second|fails)"),
    mistake("mount repeated without a pause", "        [ $n -lt $IO ] || return 1\n        $BB sleep 1\n", "        [ $n -lt $IO ] || return 1\n", cases="c_contents_(late|second|fails)"),
    mistake("mount repeated for ever, no limit", "limit $IO look_for_marker", "limit 9000 look_for_marker", cases="c_(step3_hang|contents)"),
    mistake("mount repeated only twice", "[ $n -lt $IO ] || return 1", "[ $n -lt 2 ] || return 1", cases="c_contents_(late|second|fails)"),
    mistake("a failed mount restarts", "*) to_sony \"/contents not usable\" ;;", "*) $BB reboot -n -f ;;", cases="c_contents"),
    # Start mode
    mistake("any boot_mode is a normal start", "\"boot_mode=0 icx_boot_option=0 bootreason=power_key\")", "\"boot_mode=\"*\" icx_boot_option=0 bootreason=power_key\")", cases="c_mode"),
    mistake("any icx_boot_option is a normal start", "\"boot_mode=0 icx_boot_option=0 bootreason=power_key\")", "\"boot_mode=0 icx_boot_option=\"*\" bootreason=power_key\")", cases="c_option"),
    mistake("any bootreason is a normal start", "\"boot_mode=0 icx_boot_option=0 bootreason=power_key\")", "\"boot_mode=0 icx_boot_option=0 bootreason=\"*)", cases="c_reason"),
    mistake("start mode ignored", "    limit $IO log_start_mode\n    to_sony \"start mode\"\n", "    :\n", cases="c_(mode|option|reason)"),
    mistake("start mode not logged", "    limit $IO log_start_mode\n", "", cases="c_mode"),
    mistake("whole command line in the log", "say \"$($BB date) $MODE\"", "say \"$($BB date) $MODE $($BB cat /proc/cmdline)\"", cases="c_mode"),
    # Restart only with a confirmed marker
    mistake("step 2 restarts", "    to_sony \"start mode\"\n", "    $BB reboot -n -f; $BB sleep 99\n", cases="c_(mode|option|reason)"),
    mistake("step 4 restarts", "confirm_marker || to_sony \"marker cannot be kept\"", "confirm_marker || { $BB reboot -n -f; $BB sleep 99; }", cases="c_(no_marker_possible|step4_hang)"),
    mistake("step 4 shows the menu anyway", "confirm_marker || to_sony \"marker cannot be kept\"", "confirm_marker || echo ok > $CONFIRMED", cases="c_(no_marker_possible|step4_hang)"),
    mistake("gives up without looking at the marker", "    [ -e $CONFIRMED ] || to_sony \"$*, marker not confirmed\"\n", "", cases="c_ums"),
    mistake("watchdog restarts without a marker", "[ $quiet -ge $QUIET ] && [ -e $CONFIRMED ] || continue", "[ $quiet -ge $QUIET ] || continue", cases="c_ums_init_hangs"),
    # The marker
    mistake("marker not read back", "    mount_contents && [ -e $MARKER ]\n", "    mount_contents\n", cases="c_no_marker_possible"),
    mistake("marker read from memory", "    while mounted /contents; do\n", "    while false; do\n", cases="c_no_marker_possible"),
    mistake("empty marker does not count", "[ ! -e $MARKER ] || return 3", "[ ! -s $MARKER ] || return 3", cases="c_(choose_sony|marker)"),
    mistake("boot.once ignored", "[ \"$($BB cat /contents/musicOS/boot.once 2>/dev/null | $BB tr -d '\\r\\n')\" != sony ] || return 3\n", "return 0\n", cases="c_once"),
    mistake("marker never removed", "    $BB rm -f $MARKER\n", "    :\n", cases="c_(choose_sony|marker)"),
    mistake("shutdown leaves the marker", "    limit $IO remove_marker && last_log \"END shutdown\"\n    stop_processes\n", "    stop_processes\n", cases="c_shutdown"),
    # Limits
    mistake("limit without an end", "        [ $left -gt 0 ] || return 124\n", "", cases="c_(step._hang|log_hang)"),
    mistake("reading the marker without a limit", "limit $IO write_marker", "limit 9000 write_marker", cases="c_(step4|sync)_hang"),
    mistake("removing the marker without a limit", "    limit $IO remove_marker && limit 2 $BB sh /bootlog.sh sony\n", "    limit 9000 remove_marker\n", cases="c_rm_hang"),
    mistake("logging the start mode without a limit", "limit $IO log_start_mode", "limit 9000 log_start_mode", cases="c_(step2|log)_hang"),
    mistake("unmounting without a limit", "limit $IO drop_mount \"$top\"", "limit 9000 drop_mount \"$top\"", cases="c_umount_hang"),
    mistake("no limit for the first frame", "[ $quiet -lt $FIRST_FRAME ] ||", "true ||", cases="c_first_frame"),
    mistake("no limit for a frozen menu", "[ $quiet -lt $FROZEN ] ||", "true ||", cases="c_menu_freezes"),
    mistake("no limit for stopping UMS", "[ $stopping -lt $UMS_STOP ] ||", "true ||", cases="c_ums_stop_hangs"),
    mistake("no limit for the image", "limit $IMAGE $BB sh", "limit 9000 $BB sh", cases="c_image_hang"),
    # UMS
    mistake("limits go on during UMS", "        if [ -e $UMS ]; then # no limits", "        if false; then # no limits", cases="c_ums"),
    mistake("marker not written again after UMS", "            confirm_marker || [ -e $UMS ] ||", "            echo ok > $CONFIRMED || [ -e $UMS ] ||", cases="c_ums"),
    # The watchdog and kernel.panic
    mistake("no watchdog", "watchdog < / &", "$BB sleep 9999 < / &", cases="c_init_hangs"),
    mistake("watchdog not stopped for Sony", everywhere("stop_processes || dirty=1", "stop_processes \"$DOG\" || dirty=1"), cases="c_(watchdog_immortal|restart_dead)"),
    mistake("watchdog not stopped for musicOS", everywhere("stop_processes || return 1", "stop_processes \"$DOG\" || return 1"), cases="c_(watchdog_immortal|choose_music)"),
    mistake("kernel.panic not set", "echo 10 > /proc/sys/kernel/panic\n", "", cases="c_init_dies"),
    mistake("kernel.panic not restored", "    [ -z \"$PANIC\" ] || echo \"$PANIC\" > /proc/sys/kernel/panic\n", "", cases="c_restart_dead"),
    # The choice
    mistake("exit code of the menu ignored", "[ \"$MENU_RC\" = 0 ] || give_up", "true || give_up", cases="c_bootui_ends"),
    mistake("unknown choice means musicOS", "*) give_up \"no valid choice\" ;;", "*) CHOICE=a ;;", cases="c_bootui_ends"),
    mistake("choice not checked", "*) give_up \"no valid choice\" ;;", "*) ;;", cases="c_bootui_ends", same="start-musicos.sh refuses an unknown slot"),
    # Cleaning up before Sony or musicOS start
    mistake("mounts left for Sony", "    drop_mounts || dirty=1\n", "", cases="c_(mode|restart_dead)"),
    mistake("processes left for Sony", everywhere("    stop_processes || dirty=1\n", ""), cases="c_(mode|restart_dead)"),
    mistake("USB left on for Sony", "    limit 30 stop_usb || {", "    true || {", cases="c_(ums|usb)"),
    mistake("USB only looked at with the flag of bootui", "    limit 30 stop_usb || {", "    [ ! -e $UMS ] || limit 30 stop_usb || {", cases="c_(ums|usb)"),
    mistake("USB left on for a restart", "    limit $IO stop_usb || kmsg \"USB is still on\"\n", "", cases="c_usb_left"),
    mistake("USB left on when the watchdog restarts", "        stop_usb < / & # may hang\n", "", cases="c_usb_left"),
    mistake("watchdog waits for USB for ever", "        stop_usb < / & # may hang\n", "        stop_usb < /\n", cases="c_usb_dog"),
    mistake("USB off, but the medium left in", "|| echo 2>/dev/null > \"$f\"; done", "|| true; done", cases="c_(ums|usb)"),
    mistake("USB switched off only once", "[ $n -lt 5 ] || return 1", "[ $n -lt 1 ] || return 1", cases="c_usb_late"),
    mistake("Sony started although USB is on", "    [ -z \"$shared\" ] || wait_for_user\n", "", cases="c_usb_stays_on"),
    mistake("USB that cannot be asked keeps Sony away", "[ ! -e $UMS ] || shared=1", "shared=1", cases="c_usb_unreadable"),
    mistake("looking at USB without a limit", "    limit 30 stop_usb || {", "    stop_usb || {", cases="c_usb_(stays_on|unreadable)"),
    mistake("dirty state does not stop Sony", "    [ -z \"$dirty\" ] || [ -z \"$confirmed\" ] || wait_for_user\n", "", cases="c_restart_dead"),
    mistake("processes left for musicOS", everywhere("stop_processes || return 1", ":"), cases="c_(watchdog_immortal|choose_music)"),
    # The log of a start
    mistake("log job without a limit", "    limit 2 log_job \"$1\" || LOGS=", "    log_job \"$1\" || LOGS=", cases="c_logs_(stuck|late)"),
    mistake("log job with a long limit", "    limit 2 log_job \"$1\" || LOGS=", "    limit 60 log_job \"$1\" || LOGS=", cases="c_logs_late"),
    mistake("log of a start to Sony without a limit", "&& limit 2 $BB sh /bootlog.sh sony", "&& $BB sh /bootlog.sh sony", cases="c_logs_late_sony"),
    mistake("log before the marker is confirmed", "LOGS= LOGJOB=", "LOGS=1 LOGJOB=", cases="c_logs_other_mode"),
    mistake("log although the marker cannot be kept", "confirm_marker || to_sony \"marker cannot be kept\"\nLOGS=1\n", "LOGS=1\nconfirm_marker || to_sony \"marker cannot be kept\"\n", cases="c_logs_other_mode"),
    mistake("no log at all", "\nLOGS=1\n", "\n", cases="c_logs_menu"),
    mistake("a log job during UMS", "        if [ -e $UMS ]; then # no limits, except for stopping it\n", "        if [ -e $UMS ]; then # no limits, except for stopping it\n            ( $BB sh /bootlog.sh write ) < / &\n", cases="c_logs_ums"),
    mistake("UMS not told about a log job", "    echo busy > /tmp/init.contents\n    [ -e $UMS ] || return 0\n", "    [ -e $UMS ] || return 0\n", cases="c_logs_(ums|late)"),
    mistake("UMS allowed again when a log job takes too long", "    limit 2 log_job \"$1\" || LOGS=", "    limit 2 log_job \"$1\" || { LOGS=; $BB rm -f /tmp/init.contents; }", cases="c_logs_late"),
    mistake("UMS never allowed again after a log job", "    rc=$?\n    $BB rm -f /tmp/init.contents\n", "    rc=$?\n", cases="c_logs_(ums|late_ends)"),
    mistake("goes on after a log job that takes too long", "    limit 2 log_job \"$1\" || LOGS=", "    limit 2 log_job \"$1\"", cases="c_logs_late"),
    mistake("does not look whether a log job is running", "    [ -z \"$LOGJOB\" ] || log_ended || return 0\n", "    log_ended\n", cases="c_logs_late"),
    mistake("does not wait for a log job before leaving", "    if [ -n \"$LOGJOB\" ]; then limit 2 wait_log && log_ended || LOGS=; fi\n", "", cases="c_logs_(wait|late)"),
    mistake("waits for a log job without a limit", "limit 2 wait_log && log_ended", "wait_log && log_ended", cases="c_logs_late"),
    mistake("a log job left running before a restart", "    stop_processes \"$DOG\"\n    limit $IO stop_usb", "    limit $IO stop_usb", cases="c_logs_late"),
    mistake("a log job left running before switching off", "last_log \"END shutdown\"\n    stop_processes\n", "last_log \"END shutdown\"\n", cases="c_logs_late"),
    mistake("a log job left running before Sony", everywhere("    stop_processes || dirty=1\n", ""), cases="c_logs_late_sony"),
    mistake("a log job left running before musicOS", "    # The watchdog too: it would restart a running musicOS.\n    stop_processes || return 1\n", "", cases="c_logs_late"),
    mistake("the end is not in the log", "    stage \"$1\"\n    keep_log write\n", "    stage \"$1\"\n", cases="c_logs_menu"),
    mistake("nothing written in the menu", "        log_tick\n", "", cases="c_logs_ums"),
    mistake("no signs of life", " || [ $TICKS -ge 10 ] || return 0", " || return 0", cases="c_logs_ums"),
    mistake("next step not on the disk before it begins", "keep_log new\n( $BB sh /menu.sh", "( keep_log new; $BB sh /menu.sh", cases="c_logs_(menu|stuck)"),
    mistake("start to Sony not in the log", " && limit 2 $BB sh /bootlog.sh sony", "", cases="c_logs_sony"),
    mistake("what init says is not in the log", " echo \"init: $*\" >> /tmp/log.boot;", "", cases="c_logs_menu"),
])

in_file("br2-external/board/musicos/a55/S00a55-trial", "trial", cases="c_trial$", mistakes=[
    mistake("counter not in the background", "start) count & ;;", "start) count ;;"),
    mistake("counter never starts", "start) count & ;;", "start) ;;"),
    mistake("does not count", "while [ $left -gt 0 ]; do", "while [ $left -gt 9999 ]; do"),
    mistake("299 s instead of 300", "TRIAL=300", "TRIAL=299"),
    mistake("sync without a limit", "( sync; reboot -n -f ) &", "sync; reboot -n -f &", cases="c_trial_(sync|all)_hangs$"),
    mistake("no sync", "( sync; reboot -n -f ) &", "reboot -n -f &"),
    mistake("second reboot blocks", "\t\treboot -n -f &\n", "\t\treboot -n -f\n", cases="c_trial_(reboot|all)"),
    mistake("no second reboot", "\t\treboot -n -f &\n", "", cases="c_trial_(sync|all)_hangs$"),
    mistake("no -n", "\t\treboot -n -f &\n", "\t\treboot -f &\n", cases="c_trial_(sync|all)_hangs$"),
    mistake("no sysrq", "\t\techo b > /proc/sysrq-trigger\n", "", cases="c_trial_(reboot|all)"),
    mistake("no EXIT trap", "\ttrap 'echo b > /proc/sysrq-trigger' EXIT\n", "", cases="c_trial_counter_dies$"),
    mistake("signals not ignored", "\ttrap '' HUP INT QUIT TERM\n", "", cases="c_trial_signals$"),
    mistake("input and output of rcS kept", "[ ! -c /dev/null ] || exec < /dev/null > /dev/null 2>&1", ":"),
    mistake("no oom protection", "\techo -1000 > /proc/self/oom_score_adj\n", ""),
    mistake("no wake lock", "\techo $LOCK > /sys/power/wake_lock\n", ""),
    mistake("wake lock stays", "\techo $LOCK > /sys/power/wake_unlock\n", "", cases="c_trial_confirmed$"),
    mistake("a confirmation looks like a crash", "\ttrap - EXIT\n", "", cases="c_trial_confirmed$"),
    mistake("the counter does not look for a confirmation", "\t\t[ ! -e $OK ] || confirmed\n", "", cases="c_trial_confirmed$"),
    mistake("a missing marker counts as confirmed", "\t\t[ ! -e $OK ] || confirmed\n", "\t\t[ ! -e $OK ] || confirmed\n\t\t[ ! -e /contents/musicOS ] || [ -e $MARKER ] || confirmed\n", cases="c_trial_marker_deleted$"),
    mistake("the counter deletes the marker", "\tsay \"not confirmed, restart\"\n", "\tsay \"not confirmed, restart\"\n\trm -f $MARKER\n", cases="c_trial$|c_trial_file$"),
    mistake("a file on /contents kept open", "\tleft=$TRIAL\n", "\tleft=$TRIAL\n\texec 9< /contents/.\n", cases="c_trial$|c_trial_file$"),
    mistake("seconds left not written", "\t\techo $left > $LEFT # fails until /run is mounted\n", ""),
    mistake("stop ends the counter", "stop) ;;", "stop) echo ok > $OK ;;"),
    mistake("mount of /contents not checked", "contents_mounted || { say \"/contents is not mounted\"; return 1; }", ":", cases="c_trial_refused '/contents is not", same="the last check in remove_marker finds it"),
    mistake("no sync when confirming", "\tmv -f $MARKER $DONE || return 1\n\tsync\n", "\tmv -f $MARKER $DONE || return 1\n", cases="c_trial_confirmed$|c_trial_refused"),
    mistake("marker read from memory", "\techo 3 > /proc/sys/vm/drop_caches || return 1\n", "", cases="c_trial_refused '(writes|sync)"),
    mistake("marker still there, accepted", "\tcase $names in *\" ${MARKER##*/} \"*) return 1 ;; esac\n", "", cases="c_trial_refused 'writes"),
    mistake("unreadable folder accepted", "\tcase $names in *\" ${DONE##*/} \"*) ;; *) return 1 ;; esac\n", "", cases="c_trial_refused 'the folder"),
    mistake("confirming without a limit", "\tremove_marker < / &\n", "\tremove_marker < /\n", cases="c_trial_refused '(sync|renaming)"),
    mistake("always successful", "\t\t\treturn 1\n\t\tfi", "\t\t\treturn 0\n\t\tfi", cases="c_trial_refused"),
    mistake("marker not put back", "\t\t\tput_marker_back < / &\n", "", cases="c_trial_refused"),
    # A confirmation at the very end of the time
    mistake("the counter does not look at the last word", "\t[ ! -e $END ] || confirmed\n", "", cases="c_trial_last"),
    mistake("the restart does not take the last word", "if [ $left -eq 1 ]; then ln -s restart $END & fi", ":", cases="c_trial_last"),
    mistake("the last word blocks the counter", "ln -s restart $END & fi", "ln -s restart $END; fi", cases="c_trial_last_word"),
    mistake("any last word is a confirmation", "\t[ ! -e $END ] || confirmed\n", "\t[ ! -h $END ] || confirmed\n", cases="c_trial_last"),
    mistake("confirmed although the last word was taken", "ln -s $END.ok $END || { put_marker_back; return 1; }", "ln -s $END.ok $END", cases="c_trial_last"),
    mistake("too late is not noticed", "too_late() { [ -h $END ] && [ ! -e $END ]; }", "too_late() { false; }", cases="c_trial_last"),
])

in_file("br2-external/board/musicos/a55/S00b-a55log", "sh", cases="^c_svc_", mistakes=[
    # Copied from bootlog.sh, whose own mistakes are above
    mistake("a function not as in bootlog.sh", "-e 's/[0-9]\\{1,3\\}\\(\\.[0-9]\\{1,3\\}\\)\\{3\\}/[ip]/g' \\\n", "\\\n", cases="c_svc_file"),
    # When /contents may be used
    mistake("/contents always counts as mounted", "\t[ -n \"$MOUNT\" ]\n", "\t:\n", cases="c_svc_unmounted"),
    mistake("any process is a service", "[ \"${2:-}\" = \"$RCS\" ] && ", "", cases="c_svc_(usb|stages)"),
    mistake("what is left of a service still runs", " && [ \"$1\" != Z ]", "", cases="c_svc_(stages|hang)", same="rcS clears it away at once"),
    mistake("writes while musicos-shutdown makes it read-only", "&& [ \"$phase\" != stopped ] || return 1", "|| return 1", cases="c_svc_(shutdown|stopped)"),
    mistake("writes everything during the shutdown", "\t\t[ \"$STAGE\" = \"END shutdown\" ] && [ \"$phase\" != stopped ] || return 1\n", "", cases="c_svc_(shutdown|stopped|not_down)"),
    mistake("S00musicos goes on, not noticed", "\t\tis_service \"$HUNG\" && [ \"$MOUNT\" = \"$HUNG_MOUNT\" ] || return 1\n", "\t\t:\n", cases="c_svc_s00_slow"),
    mistake("S00musicos goes on, mount not compared", "is_service \"$HUNG\" && [ \"$MOUNT\" = \"$HUNG_MOUNT\" ]", "is_service \"$HUNG\"", cases="c_svc_s00_slow", same="mounted anew it may be used as well"),
    mistake("S00musicos goes on, only the mount compared", "is_service \"$HUNG\" && [ \"$MOUNT\" = \"$HUNG_MOUNT\" ]", "[ \"$MOUNT\" = \"$HUNG_MOUNT\" ]", cases="c_svc_s00_slow", same="once it is over the mount is another one or gone"),
    mistake("writes during USB", "\t[ ! -e $UMS ]\n}", "\t:\n}", cases="c_svc_usb"),
    mistake("no look before asking for the space", "\t[ -s \"$L/$1\" ] || return 0\n\tmay_write || return 1\n", "\t[ -s \"$L/$1\" ] || return 0\n", cases="c_svc_(usb|shutdown|not_down)"),
    mistake("no look between the space and the write", "\tROOMY=1\n\tmay_write || return 1\n", "\tROOMY=1\n", cases="c_svc_(s00_slow|usb)"),
    mistake("no look before the size", "\tlocal bytes f=$DIR/$1\n\tmay_write || return 1\n", "\tlocal bytes f=$DIR/$1\n", cases="c_svc_usb"),
    mistake("no look before reading a full file", "|| return 0\n\tmay_write || return 1\n\t{\n", "|| return 0\n\t{\n", cases="c_svc_(usb|limits)", same="only for the moment since the last look"),
    mistake("no look before writing a full file", "\tmay_write || return 1\n\tdd if=$L/cut", "\tdd if=$L/cut", cases="c_svc_(usb|limits)", same="only for the moment since the last look"),
    mistake("no look before rootfs.log", "\tcase $1 in */rootfs.log) may_write || return 0 ;; esac\n", "", cases="c_svc_usb", same="only for the moment since the last look"),
    mistake("rootfs.log during USB", "\t! may_write || files=", "\tfiles=", cases="c_svc_usb"),
    # Errors
    mistake("silent about an error", "\tsay \"$*, no log from here on\"\n", "", cases="c_svc_ends"),
    mistake("tries again after an error", "\techo \"$JOB failed\" > $L/done\n", "\techo $JOB > $L/done\n", cases="c_svc_ends"),
    mistake("the loop does not see an error", "\t[ \"$result\" != failed ] || exit 0\n", "", cases="c_svc_ends"),
    mistake("USB counts as an error", "closed_or() { may_write && fail \"$*\"; return 1; }", "closed_or() { fail \"$*\"; }", cases="c_svc_usb"),
    mistake("space not looked at", "[ -n \"$ROOMY\" ] || room || closed_or \"less than 50 MiB free\" || return 1", ":", cases="c_svc_ends"),
    mistake("less space is enough", "ROOM=51200 ", "ROOM=10240 ", cases="c_svc_ends"),
    mistake("folder not looked at", "\t[ -d \"$DIR\" ] || closed_or \"folder is gone\" || return 1\n", "", cases="c_svc_ends", same="writing into a missing folder is an error anyway"),
    mistake("makes a folder", "\t[ -d \"$DIR\" ] || closed_or \"folder is gone\" || return 1\n", "\tmkdir -p \"$DIR\"\n", cases="c_svc_(file|ends)"),
    # A write
    mistake("no fsync", "dd if=\"$L/$1\" conv=fsync >>", "dd if=\"$L/$1\" >>", cases="c_svc_(hang|stages)"),
    mistake("overwrites the file", "conv=fsync >> \"$DIR/$1\"", "conv=fsync > \"$DIR/$1\"", cases="c_svc_stages"),
    mistake("written again and again", "\trm -f \"${L:?}/${1:?}\"\n", "", cases="c_svc_stages"),
    mistake("no limit for a file", "\tcut_middle \"$1\" $2\n}\n# The beginning and the newest end stay.  Put", "}\n# The beginning and the newest end stay.  Put", cases="c_svc_limits"),
    mistake("cut without need", "\tset -- \"$1\" $2 $(ls -ln \"$f\")\n\tbytes=${7:-0}\n\t[ $bytes -gt $(($2 * 1024)) ] || return 0\n", "\tset -- \"$1\" $2 $(ls -ln \"$f\")\n\tbytes=${7:-0}\n", cases="c_svc_(stages|limits)"),
    mistake("cut file not on the disk", "dd if=$L/cut of=\"$f\" conv=fsync", "dd if=$L/cut of=\"$f\"", cases="c_svc_limits"),
    mistake("cut file loses its end", "\t\t\tdd if=\"$f\" bs=1024 skip=$((bytes / 1024 - $2 / 4))\n", "\t\t\t:\n", cases="c_svc_limits"),
    mistake("cut file loses its beginning", "dd if=\"$f\" bs=1024 count=$(($2 / 2)) && echo && echo \"== cut ==\" &&", "echo \"== cut ==\" &&", cases="c_svc_limits"),
    # What is taken from the logs
    mistake("a flood of the kernel is taken whole", "\t[ -s \"$L/$1\" ] && [ $(size \"$L/$1\") -gt $MOST ] || return 0\n", "\treturn 0\n", cases="c_svc_flood"),
    mistake("half a line after a flood of the kernel", "tail -c $MOST \"$L/$1\" | tail -n +2;", "tail -c $MOST \"$L/$1\";", cases="c_svc_flood"),
    mistake("earlier starts", "\t\t[ -e $L/opt3 ] || { echo $2 > \"$L/at.$name\"; return; }\n", "\t\t:\n", cases="c_svc_(logs|opt3_late)"),
    mistake("never knows /opt3", "\t[ -z \"$known\" ] || echo known > $L/opt3\n", "", cases="c_svc_(logs|opt3_late)"),
    mistake("/opt3 known before it is mounted", "\tif mounted /opt3; then\n", "\tif :; then\n", cases="c_svc_opt3_late"),
    mistake("all of rootfs.log read", "\t*/rootfs.log) [ -n \"$at\" ] || most=16384 ;;\n", "", cases="c_svc_logs", same="only more to read, awk leaves out the rest"),
    mistake("earlier starts from rootfs.log", "\t\tawk '/S00 start/ {t = \"\"} {t = t $0 \"\\n\"} END {printf \"%s\", t}' $L/new\n", "\t\tcat $L/new\n", cases="c_svc_logs"),
    mistake("nothing after a log was begun anew", "\t[ $from -le $2 ] || from=0 # begun anew\n", "", cases="c_svc_logs"),
    mistake("a log without anything new is noted", "\t[ $from -lt $2 ] || return 0\n", "", cases="c_svc_(confirmed|logs)", same="tail finds nothing then"),
    mistake("a flood is taken whole", "\t[ $(($2 - from)) -le $most ] || from=$(($2 - most)) cut=1\n", "", cases="c_svc_logs"),
    mistake("half a line after a flood", "\t\ttail -n +$((${cut:-0} + 1)) $L/new\n", "\t\tcat $L/new\n", cases="c_svc_logs"),
    mistake("a cut is not marked", "\t[ -z \"$cut\" ] || echo \"== cut ==\"\n", "", cases="c_svc_logs"),
    mistake("half a line", "\tif [ -n \"$(tail -c 1 $L/new)\" ]; then\n", "\tif false; then\n", cases="c_svc_logs"),
    mistake("a log is taken again and again", "\techo $((from + $(size $L/new))) > \"$L/at.$name\"\n", "", cases="c_svc_logs"),
    mistake("half a line is lost", "\techo $((from + $(size $L/new))) > \"$L/at.$name\"\n", "\techo $2 > \"$L/at.$name\"\n", cases="c_svc_logs"),
    mistake("logs of the services not cleaned", "\tdone < $L/sizes | clean > $L/services.txt\n", "\tdone < $L/sizes > $L/services.txt\n", cases="c_svc_logs"),
    mistake("screen shown not noticed", "|| ! grep -q 'screen shown' $L/new || echo shown > $L/shown", "|| :", cases="c_svc_logs"),
    mistake("looks for other words", "grep -q 'screen shown'", "grep -q 'screen was shown'", cases="c_svc_(file|logs)"),
    # A job
    mistake("writes although forced", "\t\t! forced || { echo $JOB > $L/done; return; }\n", "", cases="c_svc_shutdown.*force"),
    mistake("always takes it for forced", "\tcase $(cat /proc/[0-9]*/cmdline | tr '\\0' ' ') in *\"musicos-shutdown \"*\" --force \"*) return 0 ;; esac\n\treturn 1\n", "\treturn 0\n", cases="c_svc_shutdown"),
    mistake("musicos-shutdown has to wait for it", "\t\tlook\n\t\tsleep 1 || exit 0\n", "\t\tlook\n\t\t[ ! -e $DOWN ] || [ -n \"$HELD\" ] || { HELD=1; ( cd /data && sleep 3 ) & }\n\t\tsleep 1 || exit 0\n", cases="c_svc_shutdown"),
    mistake("last words wait for the space", "\t\tROOMY=1 # no time to look\n", "", cases="c_svc_shutdown"),
    mistake("last words not the only ones", "\tif [ ! -e $DOWN ]; then\n\t\t# What", "\tif :; then\n\t\t# What", cases="c_svc_shutdown"),
    mistake("stage after everything else", "\tappend stage.txt 64\n\tif [ ! -e $DOWN ]; then\n", "\tif [ ! -e $DOWN ]; then\n", cases="c_svc_(dmesg_hangs|stages)"),
    mistake("stage waits for dmesg", "\t# Where it stands goes first: whatever comes next may be too late.\n", "\tkernel_part\n", cases="c_svc_dmesg_hangs"),
    mistake("no signs of life", "\telif [ -z \"$CONFIRMED\" ]; then echo \"$UP alive, $STAGE\" >> $L/stage.txt; fi\n", "\tfi\n", cases="c_svc_(stages|hang)"),
    mistake("signs of life after confirming", "\telif [ -z \"$CONFIRMED\" ]; then echo", "\telse echo", cases="c_svc_confirmed"),
    mistake("kernel lines lost during USB", "[ -s $L/kernel.txt ] || { kernel_part; newest kernel.txt; }", "kernel_part; newest kernel.txt", cases="c_svc_usb"),
    mistake("lines of services lost during USB", "[ -s $L/services.txt ] || { services_part; newest services.txt; }", "services_part; newest services.txt", cases="c_svc_usb"),
    mistake("state lost during USB", "[ -s $L/state.txt ] || state_part", "state_part", cases="c_svc_usb"),
    mistake("logs of the services not written", "append kernel.txt 1024 && append services.txt 512 && ", "append kernel.txt 1024 && ", cases="c_svc_logs"),
    mistake("state not written", " && append state.txt 64\n", "\n", cases="c_svc_stages"),
    mistake("memory not given back", "\t\trm -f \"${L:?}/dmesg\" \"${L:?}/new\" \"${L:?}/sizes\" \"${L:?}/cut\"\n", "", cases="c_svc_trial_end"),
    # Stages
    mistake("only the last stage", "\tNEWS=\"${NEWS:+$NEWS\n}$UP $STAGE\"\n", "\tNEWS=\"$UP $STAGE\"\n", cases="c_svc_(slow_write|s00_slow|usb)"),
    mistake("end of the services not noticed", "\t\tstage \"musicos: services done\"\n", "", cases="c_svc_stages"),
    mistake("end of the services again and again", "\t\tRCS= SETTLED=1\n", "\t\tSETTLED=1\n", cases="c_svc_stages"),
    mistake("a service again and again", "is_service \"$CHILD\"; then WAITED=$((WAITED + 1)); return; fi", "is_service \"$CHILD\"; then WAITED=$((WAITED + 1)); fi", cases="c_svc_(stages|s00_hangs)"),
    mistake("S00musicos hangs, not in the log", "then WAITED=$((WAITED + 1)); return; fi", "then return; fi", cases="c_svc_s00_hangs"),
    mistake("does not wait long enough for S00musicos", "HANGS=20 ", "HANGS=5 ", cases="c_svc_s00_hangs"),
    mistake("counter and log are services", "\t\tcase $name in S00[ab]*) continue ;; esac # over in a moment\n", "", cases="c_svc_hang"),
    mistake("does not wait for S00musicos", "\t\t[ \"$name\" = S00musicos ] || SETTLED=1\n", "\t\tSETTLED=1\n", cases="c_svc_(s00_hangs|stages)"),
    mistake("only the new mount counts", "\t\t[ \"$name\" = S00musicos ] || SETTLED=1\n", "", cases="c_svc_no_gid"),
    mistake("the new mount does not count", "\tcase $MOUNT in *gid=3010*) SETTLED=1; return 0 ;; esac\n", "", cases="c_svc_s00_hangs"),
    mistake("jobs during USB", "\tcontents && [ ! -e $UMS ] || return 1\n", "\tcontents || return 1\n", cases="c_svc_usb", same="the player unmounts it half a second later, and the job looks again"),
    mistake("jobs whatever happens to /contents", "\tcontents && [ ! -e $UMS ] || return 1\n", "\tcontents\n", cases="c_svc_usb"),
    mistake("jobs without /contents", "\tcontents && [ ! -e $UMS ] || return 1\n", "\tcontents; [ ! -e $UMS ] || return 1\n", cases="c_svc_(unmounted|usb)", same="the job looks again and writes nothing"),
    mistake("shutdown not in the log", "\t\t[ \"$STAGE\" = \"END shutdown\" ] || stage \"END shutdown\"\n", "\t\t:\n", cases="c_svc_(shutdown|not_down)"),
    mistake("shutdown again and again", "\t\t[ \"$STAGE\" = \"END shutdown\" ] || stage \"END shutdown\"\n", "\t\tstage \"END shutdown\"\n", cases="c_svc_(shutdown|not_down)"),
    mistake("silent after a shutdown that failed", "\t\t[ \"$STAGE\" != \"END shutdown\" ] || stage \"musicos: not switched off, goes on\"\n", "", cases="c_svc_not_down"),
    mistake("confirmation not noticed", "\t\telif [ -e $OK ]; then\n", "\t\telif false; then\n", cases="c_svc_(confirmed|trial_end)"),
    mistake("confirmation again and again", "\t\tif [ -n \"$CONFIRMED\" ]; then :\n\t\telif", "\t\tif", cases="c_svc_confirmed"),
    mistake("as often after confirming", " EVERY=$CONFIRMED_EVERY\n", "\n", cases="c_svc_confirmed"),
    mistake("end of the 5 minutes not in the log", "if [ \"${left:-99}\" -le $LAST_WORDS ]; then", "if false; then", cases="c_svc_trial_end"),
    mistake("end of the 5 minutes too late", "LAST_WORDS=5\n", "LAST_WORDS=0\n", cases="c_svc_trial_end"),
    mistake("end of the 5 minutes too early", "LAST_WORDS=5\n", "LAST_WORDS=6\n", cases="c_svc_trial_end"),
    mistake("end of the 5 minutes again and again", "\t\t\t\t[ \"$STAGE\" = \"END trial timeout\" ] || stage", "\t\t\t\tstage", cases="c_svc_trial_end"),
    mistake("goes on after the end", "\t\tcase $STAGE in END*) return 0 ;; esac\n", "", cases="c_svc_(trial_end|not_down)"),
    mistake("screen shown again and again", "\t\t\t\t\tSHOWN=1\n", "", cases="c_svc_logs"),
    # One job at a time
    mistake("a second job while one hangs", "\t[ \"$DONE\" = $JOB ] || return 0 # still at it, or stuck for good\n", "", cases="c_svc_dd_hangs"),
    mistake("a job every second", "[ -n \"$SETTLED\" ] && [ $SINCE -ge $EVERY ] || return 0", "[ -n \"$SETTLED\" ] || return 0", cases="c_svc_hang$"),
    mistake("only new stages are written", "\t\t[ -n \"$SETTLED\" ] && [ $SINCE -ge $EVERY ] || return 0\n", "\t\treturn 0\n", cases="c_svc_(hang|stages)"),
    mistake("asks for a job before S00musicos", "[ -n \"$SETTLED\" ] && [ $SINCE -ge $EVERY ]", "[ $SINCE -ge $EVERY ]", cases="c_svc_s00_hangs"),
    mistake("the loop waits for a job", "\t( job & ) # not our child", "\t( job ) # not our child", cases="c_svc_slow_write"),
    mistake("a job is our child", "\t( job & ) # not our child", "\tjob & # not our child", cases="c_svc_(stages|dd_hangs)", same="only its remains stay a little longer"),
    mistake("a stage again and again", "for us to clear away\n\tNEWS=\n", "for us to clear away\n", cases="c_svc_stages"),
    # The loop
    mistake("ended by a signal", "\ttrap '' HUP INT QUIT TERM\n", "", cases="c_svc_signals"),
    mistake("current folder of rcS kept", "\tcd /\n", "", cases="c_svc_usb", same="rcS works in / as well"),
    mistake("input and output of rcS kept", "\t[ ! -c /dev/null ] || exec < /dev/null > /dev/null 2>&1\n", "", cases="c_trial$"),
    mistake("others can read the serial number", "\tumask 077\n", "", cases="c_svc_stages"),
    mistake("junk for a folder accepted", "in [0-9][0-9][0-9][0-9]) ;; *) exit 0 ;; esac", "in ?*) ;; *) exit 0 ;; esac", cases="c_svc_ends"),
    mistake("goes on without a folder", "in [0-9][0-9][0-9][0-9]) ;; *) exit 0 ;; esac", "in '') ;; [0-9][0-9][0-9][0-9]) ;; *) exit 0 ;; esac", cases="c_svc_ends"),
    mistake("does not know rcS", "\tRCS=$PPID CHILD=", "\tRCS= CHILD=", cases="c_svc_stages"),
    mistake("no first job", "\techo 0 > $L/done\n", "", cases="c_svc_stages"),
    mistake("runs hot when sleep fails", "sleep 1 || exit 0", "sleep 1", cases="c_svc_ends .sleep"),
    mistake("rcS waits for it", "start) run & ;;", "start) run ;;", cases="c_svc_stages"),
    mistake("never starts", "start) run & ;;", "start) ;;", cases="c_svc_stages"),
])

in_file("br2-external/board/musicos/post-build.sh", "profile", mistakes=[
    mistake("no counter in the image", "\tinstall -m 0755 \"$BOARD_DIR/a55/S00a55-trial\" \"$TARGET_DIR/etc/init.d/S00a55-trial\"\n", "\t:\n"),
    mistake("counter as S99", "\"$TARGET_DIR/etc/init.d/S00a55-trial\"\n\t#", "\"$TARGET_DIR/etc/init.d/S99a55-trial\"\n\t#"),
    mistake("counter not executable", "install -m 0755 \"$BOARD_DIR/a55/S00a55", "install -m 0644 \"$BOARD_DIR/a55/S00a55"),
    mistake("counter stays for ZX300A", "\trm -f \"$TARGET_DIR/etc/init.d/S00a55-trial\" ", "\trm -f "),
    mistake("counter for ZX300A too", "\trm -f \"$TARGET_DIR/etc/init.d/S00a55-trial\" ", "\tinstall -m 0755 \"$BOARD_DIR/a55/S00a55-trial\" \"$TARGET_DIR/etc/init.d/S00a55-trial\"\n\trm -f "),
    mistake("no log in the image", "\tinstall -m 0755 \"$BOARD_DIR/a55/S00b-a55log\" \"$TARGET_DIR/etc/init.d/S00b-a55log\"\n", ""),
    mistake("log before the counter", "\"$TARGET_DIR/etc/init.d/S00b-a55log\"\nelse", "\"$TARGET_DIR/etc/init.d/S00-a55log\"\nelse"),
    mistake("log after S00musicos", "\"$TARGET_DIR/etc/init.d/S00b-a55log\"\nelse", "\"$TARGET_DIR/etc/init.d/S01-a55log\"\nelse"),
    mistake("log not executable", "install -m 0755 \"$BOARD_DIR/a55/S00b", "install -m 0644 \"$BOARD_DIR/a55/S00b"),
    mistake("log stays for ZX300A", " \"$TARGET_DIR/etc/init.d/S00b-a55log\"\nfi", "\nfi"),
    mistake("log for ZX300A too", " \"$TARGET_DIR/etc/init.d/S00b-a55log\"\nfi", "\n\tinstall -m 0755 \"$BOARD_DIR/a55/S00b-a55log\" \"$TARGET_DIR/etc/init.d/S00b-a55log\"\nfi"),
])

in_file("br2-external/board/musicos/post-build.sh", "profile", mistakes=[
    mistake("S17dac of ZX300A in the image", "\tinstall -m 0755 \"$BOARD_DIR/a55/S17dac\" \"$TARGET_DIR/etc/init.d/S17dac\"\n", ""),
    mistake("S17dac not executable", "install -m 0755 \"$BOARD_DIR/a55/S17dac", "install -m 0644 \"$BOARD_DIR/a55/S17dac"),
    mistake("sound programs stay", "\t\trm -f \"$TARGET_DIR/bin/$p\"", "\t\t: \"$TARGET_DIR/bin/$p\""),
    mistake("amixer not in the list", "aplay arecord amixer ", "aplay arecord "),
    mistake("alsactl not in the list", " alsactl ", " "),
    mistake("sound programs in sbin stay", ' "$TARGET_DIR/usr/sbin/$p"\n', "\n"),
    mistake("greeting of ZX300A", '\techo "musicOS (NW-A55)" > "$TARGET_DIR/etc/issue"\n', ""),
    mistake("fsck.ext4 stays in the image", ' "$TARGET_DIR/sbin/fsck.ext4" ', " "),
    mistake("locale archive stays in the image", ' "$TARGET_DIR/usr/lib/locale/locale-archive"\n', "\n"),
    mistake("mkfs.ext4 removed instead of fsck.ext4", '"$TARGET_DIR/sbin/fsck.ext4"', '"$TARGET_DIR/sbin/mkfs.ext4"'),
    mistake("sound programs not looked for", "\t\t\tfail=1\n\t\t}\n", "\t\t}\n"),
    mistake("missing program is no error", "echo \"post-build: missing /$f\" >&2\n\t\tfail=1\n", "echo \"post-build: missing /$f\" >&2\n"),
    mistake("sound programs looked for in usr/bin only", "find \"$TARGET_DIR\" -name \"$p\"", "find \"$TARGET_DIR/usr/bin\" -name \"$p\""),
    mistake("aplay needed on NW-A55, sha256sum on the others", "[ \"$DEVICE\" = \"a55\" ] && own=", "[ \"$DEVICE\" != \"a55\" ] && own="),
    mistake("lists not checked", "! python3 \"$MUSICOS_DIR/scripts/dac-table-test.py\" --lists >&2", "false"),
    mistake("wrong lists do not stop the image", "(S17dac, dac_guard.c)\" >&2\n\texit 1\n", "(S17dac, dac_guard.c)\" >&2\n"),
    mistake("lists checked for ZX300A and WM1A too", "if [ \"$DEVICE\" = \"a55\" ] && ! python3", "if ! python3"),
    mistake("lists checked for the others instead of NW-A55", "if [ \"$DEVICE\" = \"a55\" ] && ! python3", "if [ \"$DEVICE\" != \"a55\" ] && ! python3"),
])

in_file("br2-external/board/musicos/post-build.sh", "profile", mistakes=[
    mistake("to be installed unless told otherwise", "${MUSICOS_A55_INSTALL:-no}", "${MUSICOS_A55_INSTALL:-yes}"),
    mistake("always to be installed", "INSTALL=\"${MUSICOS_A55_INSTALL:-no}\"", "INSTALL=yes"),
    mistake("never to be installed", "INSTALL=\"${MUSICOS_A55_INSTALL:-no}\"", "INSTALL=no"),
    mistake("any value goes into the image", "\t\tyes|no) ;;\n", "\t\t*) ;;\n"),
    mistake("wrong value does not stop the image", "(got '$INSTALL')\" >&2\n\t\t\texit 1\n", "(got '$INSTALL')\" >&2\n"),
    mistake("ZX300A and WM1A marked too", "INSTALL=\nif [ \"$DEVICE\" = \"a55\" ]; then", "INSTALL=\nif true; then"),
    mistake("mark not in the image", "[ -z \"$INSTALL\" ] || echo \"install=$INSTALL\" >> \"$TARGET_DIR/etc/musicos-release\"\n", ""),
    mistake("mark twice in the image", "|| echo \"install=$INSTALL\" >> \"$TARGET_DIR/etc", "|| printf 'install=%s\\n' $INSTALL $INSTALL >> \"$TARGET_DIR/etc"),
    mistake("mark not in the manifest", "\t\t[ -z \"$INSTALL\" ] || echo \"install=$INSTALL\"\n", ""),
])

in_file("br2-external/board/musicos/post-build.sh", "profile", mistakes=[
    mistake("S40bluetoothd stays", "S36wifi S40bluetoothd S40btaddr", "S36wifi S40btaddr"),
    mistake("S36wifi stays", "S36wifi S40bluetoothd S40btaddr", "S40bluetoothd S40btaddr"),
    mistake("unknown service does not stop the image", "tr '\\n' ' ')\" >&2\n\t\tfail=1\n", "tr '\\n' ' ')\" >&2\n"),
    mistake("only names that start with S", "-mindepth 1 | sed", "-mindepth 1 -name 'S*' | sed"),
    mistake("only files", "-mindepth 1 | sed", "-mindepth 1 -type f | sed"),
    mistake("part of a name is enough", "grep -vxF \"$allowed\"", "grep -vF \"$allowed\""),
])

# ov_1291_cew.tbl and tc_1291.tbl, the approved ones; ov_1291.tbl, the louder one, is not.
CEW_SUM = "b298b76752a2bc194bb13fa37953e493c1647bfc00451b387a7490711df530c5"
TONE_SUM = "3dfd8d0c30624b2cb9be81699c4fbe717fb2454ea8f7b83839a411ce90971ff7"
LOUDER_SUM = "3000a4edb25f30f54f2e6e930db507fb984faea3d08dd4c39580da73512ea890"


def c_sum(digest):
    return ", ".join("0x" + digest[i:i + 2] for i in range(0, 64, 2))


def c_list(name, digest):
    """As the list is written in dac_guard.c."""
    half = ["    " + c_sum(digest)[i:i + 96].rstrip() for i in (0, 96)]
    return "#define DAC_GUARD_%s   { { \\\n%s \\\n%s } }" % (name, half[0], half[1])


in_file("br2-external/board/musicos/a55/S17dac", "table", mistakes=[
    mistake("no volume table approved", "OVT_SUMS=\"\n" + CEW_SUM + "\n", "OVT_SUMS=\"\n"),
    mistake("no tone table approved", "TCT_SUMS=\"\n" + TONE_SUM + "\n", "TCT_SUMS=\"\n"),
    mistake("one digit of the volume table", CEW_SUM, CEW_SUM[:-1] + "6"),
    mistake("one digit of the tone table", TONE_SUM, TONE_SUM[:-1] + "6"),
    mistake("the louder table instead", CEW_SUM, LOUDER_SUM),
    mistake("the louder table too", CEW_SUM, CEW_SUM + "\n" + LOUDER_SUM),
    mistake("a sum only here", "OVT_SUMS=\"\n", "OVT_SUMS=\"\n" + "ab" * 32 + "\n"),
    mistake("a tone table only here", "TCT_SUMS=\"\n", "TCT_SUMS=\"\n" + "ab" * 32 + "\n"),
    mistake("size not looked at", "\t[ \"$bytes\" -eq \"$2\" ] || return 1\n", ""),
    mistake("folder counts as a file", "\t[ -f \"$1\" ] || return 1\n", ""),
    mistake("failed sha256sum believed", "line=$(sha256sum <\"$1\") || return 1", "line=$(sha256sum <\"$1\")"),
    mistake("rest of the line not looked at", "[ \"$line\" = \"$sum  -\" ] && ", ""),
    mistake("length of the sum not looked at", " && [ ${#sum} -eq 64 ]", ""),
    mistake("signs of the sum not looked at", "\tcase $sum in *[!0-9a-f]*) return 1 ;; esac\n", ""),
    mistake("sum not compared", "[ \"$sum\" != \"$known\" ] || return 0", "return 0"),
    mistake("any sum is good", "SHA-256 $sum\"\n\treturn 1", "SHA-256 $sum\"\n\treturn 0"),
    mistake("wrong table stays", "\t\tgone \"$to\" || return\n", "\t\treturn\n"),
    mistake("wrong table that cannot be removed ignored", "\t\tgone \"$to\" || return\n", "\t\tgone \"$to\"\n"),
    mistake("half a copy stays", "\tgone \"$to.new\" || return\n\tif", "\tif"),
    mistake("copy that is not used stays", "\t\t\tgone \"$to.new\" || return\n", ""),
    mistake("only files are removed", "rm -rf \"${1:?}\"", "rm -f \"${1:?}\""),
    mistake("dead link not seen", "\tif [ -e \"$to\" ] || [ -L \"$to\" ]; then", "\tif [ -e \"$to\" ]; then"),
    mistake("copied straight into place", "cp \"$from\" \"$to.new\" && good \"$to.new\"", "cp \"$from\" \"$to\" && cp \"$to\" \"$to.new\" && good \"$to.new\""),
    mistake("the original is checked, not the copy", "good \"$to.new\" \"$bytes_wanted\"", "good \"$from\" \"$bytes_wanted\""),
    mistake("copy not checked", " && good \"$to.new\" \"$bytes_wanted\" \"$sums\"", ""),
    mistake("failed copying ignored", "cp \"$from\" \"$to.new\" && good", "cp \"$from\" \"$to.new\"; good", same="the copy is checked anyway"),
    mistake("only root may read them", "chmod 644", "chmod 600"),
    mistake("failed new name counts", "chmod 644 \"$to.new\" && mv \"$to.new\" \"$to\"", "chmod 644 \"$to.new\" && { mv \"$to.new\" \"$to\" || :; }"),
    mistake("no sync", "\t[ -z \"$NEW\" ] || sync\n", ""),
    mistake("sync at every start", "\t[ -z \"$NEW\" ] || sync\n", "\tsync\n"),
    mistake("louder table first", "ov_1291_cew.tbl ov_1291.tbl", "ov_1291.tbl ov_1291_cew.tbl"),
    mistake("table of ZX300A as a last resort", "ov_1291_cew.tbl ov_1291.tbl", "ov_1291_cew.tbl ov_1291.tbl ov_1290.tbl"),
    mistake("/contents first", "in \"$SONY/$name\" \"$OWN/$name\"", "in \"$OWN/$name\" \"$SONY/$name\""),
    mistake("/contents forgotten", "in \"$SONY/$name\" \"$OWN/$name\"", "in \"$SONY/$name\""),
    mistake("lists mixed up", "table tct.bin 2888 \"$TCT_SUMS\"", "table tct.bin 2888 \"$OVT_SUMS\""),
    mistake("without /opt3 too", "\tmountpoint -q /opt3 || { log \"no /opt3, the player stays silent\"; return; }\n", ""),
    mistake("p19 writable", "mount -t ext4 -o ro ", "mount -t ext4 "),
    mistake("p19 mounted twice", "mountpoint -q /system || mount", "mount"),
    mistake("gives up without p19", "/system || log \"no /system\"", "/system || return"),
    mistake("the start waits", "tables; } &\n", "tables; }\n"),
    mistake("keeps the output open", "{ exec </dev/null >/dev/null 2>&1; tables; } &\n", "tables &\n"),
    mistake("runs at stop too", "[ \"${1:-start}\" = start ] || exit 0\n", ""),
    mistake("reason not in dac.log", "\techo \"dac: $*\" >>\"$LOG\"\n", ""),
    mistake("reason not in the kernel log", "\techo \"musicos-dac: $*\" >/dev/kmsg\n", ""),
    mistake("does not say that nothing is approved", "*) log \"no table is approved yet\" ;; esac", "*) ;; esac"),
    mistake("does not say that there is no table", "\tlog \"no ${to##*/}, the player stays silent\"\n", ""),
])

in_file("player/daemon/audio/dac_guard.c", "table", mistakes=[
    mistake("list: no volume table", c_list("OVT_SUMS", CEW_SUM), "#define DAC_GUARD_OVT_SUMS   { { 0 } }"),
    mistake("list: no tone table", c_list("TCT_SUMS", TONE_SUM), "#define DAC_GUARD_TCT_SUMS   { { 0 } }"),
    mistake("list: one byte of the volume table", "0xb2, 0x98", "0xb3, 0x98"),
    mistake("list: one byte of the tone table", "0x3d, 0xfd", "0x3c, 0xfd"),
    mistake("list: a volume table that S17dac does not have", "0x30, 0xc5 } }", "0x30, 0xc5 }, { " + "0xab, " * 32 + "} }"),
    mistake("list: a tone table that S17dac does not have", "0x1f, 0xf7 } }", "0x1f, 0xf7 }, { " + "0xab, " * 32 + "} }"),
    mistake("list: the louder table instead", c_list("OVT_SUMS", CEW_SUM), c_list("OVT_SUMS", LOUDER_SUM)),
])

# The test of the lists, which post-build.sh now relies on.
in_file("scripts/dac-table-test.py", "table", mistakes=[
    mistake("lists not compared", "if a == b else", "if True else"),
    mistake("what is different ignored", "    if why:\n        return why\n", ""),
    mistake("empty list allowed", "if len(sums) != 1:", "if len(sums) > 1:"),
    mistake("two tables allowed", "if len(sums) != 1:", "if len(sums) < 1:"),
    mistake("the louder table allowed", "if LOUDER in sums:", "if False:"),
    mistake("another sum for the louder table", "LOUDER = \"3000a4", "LOUDER = \"3000a5", same="only Sony's own file can show that, and it is never in the repository"),
    mistake("none counts as a table", "if numbers == [0]:", "if False:"),
    mistake("list twice in S17dac allowed", "if len(values) != 1:\n            raise ValueError(\"%s: %d times in S17dac\"", "if False:\n            raise ValueError(\"%s: %d times in S17dac\""),
    mistake("list twice in dac_guard.c allowed", "if len(values) != 1:\n            raise ValueError(\"%s: %d times in dac_guard.c\"", "if False:\n            raise ValueError(\"%s: %d times in dac_guard.c\""),
])

in_file("scripts/dac-table-test.py", "profile", mistakes=[
    mistake("--lists always passes", "        return 1 if why else 0\n", "        return 0\n"),
    mistake("--lists always fails", "        return 1 if why else 0\n", "        return 1\n"),
])

# NW-A55: the copy of the font to /opt3, and the check of the font itself.
A55_IF = "if grep -qx device=a55 /etc/musicos-release 2>/dev/null; then"
in_file("br2-external/board/musicos/rootfs-overlay/etc/init.d/S91musicos-ui", "font", mistakes=[
    mistake("font: for ZX300A instead of A55", A55_IF, A55_IF.replace("device=a55", "device=zx300a")),
    mistake("font: on every player", A55_IF, "if :; then"),
    mistake("font: never", A55_IF, "if false; then"),
    mistake("font: half a copy from before stays", "\t\trm -f \"$FONT.new\"\n\t\tif [ -s", "\t\tif [ -s"),
    mistake("font: no source copied too", "[ -s \"$SRC\" ] && ", "true && "),
    mistake("font: empty source copied", "[ -s \"$SRC\" ]", "[ -e \"$SRC\" ]"),
    mistake("font: always copied", "! cmp -s \"$SRC\" \"$FONT\" 2>/dev/null", "true"),
    mistake("font: never copied", "! cmp -s \"$SRC\" \"$FONT\" 2>/dev/null", "false"),
    mistake("font: dates compared", "! cmp -s \"$SRC\" \"$FONT\" 2>/dev/null", "[ \"$SRC\" -nt \"$FONT\" ]"),
    mistake("font: only sizes compared", "! cmp -s \"$SRC\" \"$FONT\" 2>/dev/null", "[ $(wc -c <\"$SRC\") -ne $(cat \"$FONT\" 2>/dev/null | wc -c) ]"),
    mistake("font: copied straight into place", "cp \"$SRC\" \"$FONT.new\" 2>/dev/null", "cp \"$SRC\" \"$FONT\" 2>/dev/null && cp \"$FONT\" \"$FONT.new\""),
    mistake("font: copy not compared", "cmp -s \"$SRC\" \"$FONT.new\" && sync", "sync"),
    mistake("font: no sync before mv", "\"$FONT.new\" && sync &&\n", "\"$FONT.new\" &&\n"),
    mistake("font: no sync after mv", "\t\t\t\tsync\n\t\t\telse\n", "\t\t\t\t:\n\t\t\telse\n"),
    mistake("font: sync only after mv", change(("\"$FONT.new\" && sync &&\n", "\"$FONT.new\" &&\n"),
                                              ("mv -f \"$FONT.new\" \"$FONT\"; then", "mv -f \"$FONT.new\" \"$FONT\" && sync; then"))),
    mistake("font: failed cp ignored", "cp \"$SRC\" \"$FONT.new\" 2>/dev/null &&", "{ cp \"$SRC\" \"$FONT.new\" 2>/dev/null || :; } &&", same="the comparison after it finds every copy that is not whole"),
    mistake("font: failed sync ignored", "&& sync &&\n", "&& { sync || :; } &&\n"),
    mistake("font: failed mv ignored", "mv -f \"$FONT.new\" \"$FONT\"; then", "{ mv -f \"$FONT.new\" \"$FONT\" || :; }; then"),
    mistake("font: half a copy stays", "\t\t\t\trm -f \"$FONT.new\"\n", ""),
    mistake("font: old font removed after a failure", "\t\t\t\trm -f \"$FONT.new\"\n", "\t\t\t\trm -f \"$FONT.new\" \"$FONT\"\n"),
    mistake("font: failure not in the kernel log", "echo \"S91musicos-ui: font.otf not copied, $free KB free, $need needed\" >/dev/kmsg", ":"),
    mistake("font: no room to spare", "/ 1024 + 4096))", "/ 1024))"),
    mistake("font: just enough room refused", "-ge \"$need\"", "-gt \"$need\""),
    mistake("font: room not looked at", "[ \"${free:-$need}\" -ge \"$need\" ] &&", "true &&"),
    mistake("font: unknown room is none", "${free:-$need}", "${free:-0}"),
    mistake("font: bytes taken for KB", "<\"$SRC\") / 1024 + 4096", "<\"$SRC\") + 4096"),
    mistake("font: used space read as free", "print $4 }", "print $3 }"),
    mistake("font: failed copy stops the interface", "needed\" >/dev/kmsg\n", "needed\" >/dev/kmsg\n\t\t\t\texit 1\n"),
    mistake("font: the authors' copy on A55 too", change(("\telse\n\t# NW-A55 end\n", "\tfi\n\t# NW-A55 end\n"),
                                                        ("\t# NW-A55: the end of that else\n\tfi\n", "\t# NW-A55: the end of that else\n"))),
])

in_file("scripts/a55-font-check.py", "letters", mistakes=[
    mistake("one Polish letter forgotten", "ŁŃÓŚŹŻ\"", "ŁŃÓŚŹ\""),
    mistake("one digit of the sum", "SHA256 = \"37723401", "SHA256 = \"37723402", same="only the real font can show that, and it is not in the repository"),
    mistake("exact file only with --any-file", "not any_file and digest", "any_file and digest"),
    mistake("--any-file ignored", "not any_file and digest", "digest"),
    mistake("quotation marks not asked for", "    (\"Polish quotation marks and dashes\", \"„”–—…\"),\n", ""),
    mistake("empty glyph counts as drawn", "return end > start", "return end >= start"),
    mistake("no glyph counts as drawn", "if not glyph:\n            return False", "if not glyph:\n            return True"),
    mistake("unreadable counts as good", "return 2\n", "return 0\n"),
    mistake("unreadable counts as wrong font", "return 2\n", "return 1\n"),
    mistake("missing characters give 0", "    if wrong:\n        return 1\n", "    if wrong:\n        return 0\n"),
    mistake("cut off table not seen", "if off + length > len(data):", "if False:"),
    mistake("format 4: delta not added", "(glyph + deltas[i]) & 0xFFFF", "glyph & 0xFFFF"),
    mistake("format 4: table of glyphs not used", "if ranges[i]:", "if False:"),
    mistake("format 12: one glyph further", "glyph + c - first", "glyph + c - first + 1"),
    mistake("GB 2312: one row less", "range(0xB0, 0xF8)", "range(0xB0, 0xF7)"),
    mistake("short loca read as long", "if struct.unpack_from(\">h\", self.data, self._table(b\"head\") + 50)[0]:", "if True:"),
])

# NW-A55: Polish, the third language.
in_file("player/shared/i18n.c", "polish", mistakes=[
    mistake("bare code unknown", "if (!strcasecmp(name, \"pl\") ||", "if (0 ||"),
    mistake("underscore form unknown", "!strncasecmp(name, \"pl_\", 3) || ", ""),
    mistake("hyphen form unknown", " || !strncasecmp(name, \"pl-\", 3)) {", ") {"),
    mistake("bare code only in small letters", "!strcasecmp(name, \"pl\")", "!strcmp(name, \"pl\")"),
    mistake("underscore form only in small letters", "!strncasecmp(name, \"pl_\", 3)", "!strncmp(name, \"pl_\", 3)"),
    mistake("hyphen form only in small letters", "!strncasecmp(name, \"pl-\", 3)", "!strncmp(name, \"pl-\", 3)"),
    mistake("underscore form: two letters are enough", "\"pl_\", 3)", "\"pl_\", 2)"),
    mistake("hyphen form: two letters are enough", "\"pl-\", 3)", "\"pl-\", 2)"),
    mistake("Polish name gives English", "*out = I18N_LANG_PL_PL;", "*out = I18N_LANG_EN_US;"),
    mistake("Polish name refused", "*out = I18N_LANG_PL_PL;\n        return 0;", "*out = I18N_LANG_PL_PL;\n        return -1;"),
    mistake("code of Polish is en_US", "return \"pl_PL\";", "return \"en_US\";"),
    mistake("code of Polish is pl", "return \"pl_PL\";", "return \"pl\";"),
    mistake("own name of Polish in English", "return \"Polski\";", "return \"Polish\";"),
    mistake("no translation gives Chinese", "        lang = I18N_LANG_EN_US;\n    }\n#endif", "        lang = I18N_LANG_ZH_CN;\n    }\n#endif"),
    mistake("no translation gives nothing", "        lang = I18N_LANG_EN_US;\n    }\n#endif", "        return \"\";\n    }\n#endif"),
    mistake("translation never used", "if (k_polish[id].form[2]) return", "if (0) return"),
    mistake("first form without a number", "return k_polish[id].form[2];", "return k_polish[id].form[0];"),
    mistake("one: every number ending in 1", "if (n == 1) return 0;", "if (n % 10 == 1) return 0;"),
    mistake("one: zero too", "if (n == 1) return 0;", "if (n <= 1) return 0;"),
    mistake("few: from 1", "ten >= 2 &&", "ten >= 1 &&"),
    mistake("few: up to 5", "ten <= 4 &&", "ten <= 5 &&"),
    mistake("few: up to 3", "ten <= 4 &&", "ten <= 3 &&"),
    mistake("few: 12 too", "hundred < 12 ||", "hundred < 13 ||"),
    mistake("few: 14 too", "hundred > 14)", "hundred > 13)"),
    mistake("teens up to 15", "hundred > 14)", "hundred > 15)", same="15 ends in 5, so it is not few anyway"),
    mistake("teens from 11", "hundred < 12 ||", "hundred < 11 ||", same="11 ends in 1, so it is not few anyway"),
    mistake("12-14 not excepted", " && (hundred < 12 || hundred > 14)", ""),
    mistake("teens looked for in the thousand", "hundred = n % 100;", "hundred = n % 1000;"),
    mistake("few and many swapped", "? 1 : 2;", "? 2 : 1;"),
    mistake("form of the number ignored", ".form[polish_form(n)];", ".form[2];"),
    mistake("Polish numbers in every language", "if (i18n_lang() == I18N_LANG_PL_PL &&\n", "if (\n"),
    mistake("no translation with a number gives nothing", "if (s) return s;\n", "return s ? s : \"\";\n"),
    mistake("one form only in the first place", "{ { pl, pl, pl } },", "{ { pl } },"),
    mistake("forms few and many swapped in the table", "{ { one, few, many } },", "{ { one, many, few } },"),
    mistake("forms one and few swapped in the table", "{ { one, few, many } },", "{ { few, one, many } },"),
])

in_file("player/shared/i18n.h", "polish", mistakes=[
    mistake("i18n_tr() gives Chinese to Polish", "i18n_lang() != I18N_LANG_ZH_CN ?", "i18n_lang() == I18N_LANG_EN_US ?"),
])

in_file("player/shared/region_config.c", "polish", mistakes=[
    mistake("unknown language saved as nothing", "    else\n        snprintf(cfg->locale, sizeof(cfg->locale), \"%s\", I18N_LANG_DEFAULT_CODE);",
            "    else\n        snprintf(cfg->locale, sizeof(cfg->locale), \"%s\", \"\");"),
    mistake("name in the file not normalized", "                snprintf(cfg->locale, sizeof(cfg->locale), \"%s\",\n                         i18n_lang_code(lang));",
            "                snprintf(cfg->locale, sizeof(cfg->locale), \"%s\",\n                         val);",
            same="region_config_load() ends with region_config_clamp(), which normalizes the name"),
    mistake("name not normalized before saving", "        snprintf(cfg->locale, sizeof(cfg->locale), \"%s\", i18n_lang_code(lang));\n    else",
            "        (void)0;\n    else"),
])

in_file("player/shared/i18n/pl/pl_count.h", "language", mistakes=[
    mistake("\"utwory\" and \"utworów\" of the track count swapped",
            "\"%d tracks\", \"%d utwór\", \"%d utwory\", \"%d utworów\")\nI18N_PL3(STR_BR_COUNT_FILES",
            "\"%d tracks\", \"%d utwór\", \"%d utworów\", \"%d utwory\")\nI18N_PL3(STR_BR_COUNT_FILES"),
])

A55_PL = "{ I18N_LANG_PL_PL, \"pl_PL\" },"
A55_EN = "{ I18N_LANG_EN_US, \"en_US\" },"
in_file("player/frontends/lvgl/settings/page_region.c", "pages", mistakes=[
    mistake("language list: Chinese instead of English", A55_EN, "{ I18N_LANG_ZH_CN, \"zh_CN\" },"),
    mistake("language list: no Polish", A55_PL, A55_EN),
    mistake("language list: English first", change((A55_PL + "\n        " + A55_EN, A55_EN + "\n        " + A55_PL))),
    mistake("language list: wrong code under Polski", A55_PL, "{ I18N_LANG_PL_PL, \"en_US\" },"),
    mistake("language list: tick at every row", "active ? \"✓\" : \"\"", "\"✓\""),
    mistake("language list: no tick", "active ? \"✓\" : \"\"", "\"\""),
    mistake("language list: tick at the other row", "(cur == k_langs[i].lang)", "(cur != k_langs[i].lang)"),
    mistake("language list: code instead of the name", "i18n_lang_native_name(k_langs[i].lang)", "i18n_lang_code(k_langs[i].lang)"),
    mistake("language list: row number taken for the language", "(void *)(intptr_t)k_langs[i].lang", "(void *)(intptr_t)i"),
    mistake("language kept after a failed save", "        show_toast(s, TR(STR_SET_REGION_TOAST_LANG_ERR));\n        return;\n    }\n    snprintf(s->region.locale",
            "        show_toast(s, TR(STR_SET_REGION_TOAST_LANG_ERR));\n    }\n    snprintf(s->region.locale"),
    mistake("chosen language not remembered", "    snprintf(s->region.locale, sizeof(s->region.locale), \"%s\", code);\n", ""),
    mistake("last language cannot be chosen", "idx >= I18N_LANG_COUNT)", "idx >= I18N_LANG_COUNT - 1)"),
    mistake("saved language not looked at", "(void)i18n_parse_lang(s->region.locale, &cur);", "(void)0;"),
])

in_file("scripts/i18n_polish.py", "strings", mistakes=[
    mistake("empty translation allowed", "if not text.strip() and english.strip():", "if False:"),
    mistake("spaces count as a translation", "if not text.strip() and english.strip():", "if not text and english.strip():"),
    mistake("empty refused also for empty English", "if not text.strip() and english.strip():", "if not text.strip():"),
    mistake("% not compared", "if SPEC_RE.findall(text) != specs:", "if False:"),
    mistake("% compared as a set", "if SPEC_RE.findall(text) != specs:", "if set(SPEC_RE.findall(text)) != set(specs):"),
    mistake("{0} not compared", "if sorted(BRACE_RE.findall(text)) != braces:", "if False:"),
    mistake("{0} compared as a set", "if sorted(BRACE_RE.findall(text)) != braces:", "if set(BRACE_RE.findall(text)) != set(braces):"),
    mistake("Chinese allowed", "if CHINESE_RE.search(text) and not CHINESE_RE.search(english):", "if False:"),
    mistake("Chinese refused also where English has it", "if CHINESE_RE.search(text) and not CHINESE_RE.search(english):", "if CHINESE_RE.search(text):"),
    mistake("only the first form checked", "for text in forms:\n        if not text", "for text in forms[:1]:\n        if not text"),
    mistake("word after a number not looked for", "if len(forms) == 1:", "if len(forms) == 0:"),
    mistake("every word after a number allowed", "if word not in SAME and word.rstrip(\".\") not in SAME:", "if False:"),
    mistake("unit with a full stop refused", "word not in SAME and word.rstrip(\".\") not in SAME", "word not in SAME"),
    mistake("three forms without a number allowed", "elif not re.search(NUMBER, english):", "elif False:"),
    mistake("three forms without TRN() allowed", "if m.group(2) in three:", "if False:"),
    mistake("TRN() with one form allowed", "elif m.group(2) is None and m.group(1) not in three:", "elif False:"),
    mistake("TRN() of a variable allowed", "m.group(1) not in three:", "m.group(1).startswith(\"STR_\") and m.group(1) not in three:"),
    mistake("daemon not looked at", "\"shared\", \"daemon\", ", "\"shared\", "),
    mistake("tests looked at", "(\"third_party\", \"i18n\", \"tests\")", "(\"third_party\", \"i18n\")"),
    mistake("other people's code looked at", "(\"third_party\", \"i18n\", \"tests\")", "(\"i18n\", \"tests\")"),
    mistake("catalogs looked at for TRN()", "(\"third_party\", \"i18n\", \"tests\")", "(\"third_party\", \"tests\")"),
    mistake("i18n.h looked at", " or rel == os.path.join(\"shared\", \"i18n.h\")", ""),
    mistake("comments of the code looked at", "code = read(path)\n", "code = open(path, encoding=\"utf-8\").read()\n"),
    mistake("comments kept", "COMMENT_RE = re.compile(r\"/\\*.*?\\*/|//[^\\n]*\", re.S)", "COMMENT_RE = re.compile(r\"(?!x)x\")"),
    mistake("comments cut inside strings too", "r'\"(?:[^\"\\\\\\n]|\\\\.)*\"|' + COMMENT_RE.pattern", "COMMENT_RE.pattern"),
    mistake("comments over several lines kept", "text, flags=re.S)", "text)"),
    mistake("lines of a comment lost", "\"\\n\" * m.group(0).count(\"\\n\") or \" \"", "\" \""),
    mistake("include not checked", "if files.count(name) != 1 or included.count(name) != 1:", "if False:"),
    mistake("included twice allowed", "included.count(name) != 1:", "included.count(name) == 0:"),
    mistake("included file may be missing", "if files.count(name) != 1 or ", "if "),
    mistake("only files that exist checked", "sorted(set(files) | set(included))", "files"),
    mistake("unreadable entries not reported", "if len(entries) != code.count(\"I18N_PL\"):", "if False:"),
    mistake("translated twice allowed", "if sid in seen:", "if False:"),
    mistake("unknown id allowed", "errors.append(f\"{name}: {sid} is in no str_*.h\")", "pass"),
    mistake("string of another catalog allowed", "if name[3:-2] in domains and domain != name[3:-2]:", "if False:"),
    mistake("changed English text allowed", "if text != now:", "if False:"),
    mistake("texts not checked", "for e in check_text(sid, now, forms) + ", "for e in "),
    mistake("three forms not noted", "if len(forms) == 3:", "if False:"),
    mistake("empty English counts as missing", "if sid not in seen and text:", "if sid not in seen:"),
    mistake("gap in a complete catalog allowed", "for domain in sorted(complete & set(missing)):", "for domain in []:"),
    mistake("use of TRN() not checked", "errors += check_use(player, three)", "check_use(player, three)"),
    mistake("what is still in English not named", "(f\", still in English: {left}\" if left else \"\")", "\"\""),
    mistake("errors of the Polish check dropped", "return errors, [f\"Polish: ", "return [], [f\"Polish: "),
    mistake("a lone % not counted", "|%%|%\")", "|%%\")"),
    mistake("only {0} counted", "BRACE_RE = re.compile(r\"\\{[0-9]\\}\")", "BRACE_RE = re.compile(r\"\\{0\\}\")"),
    mistake("Chinese: ideographs not seen", r"\u2e80-\u9fff", ""),
    mistake("Chinese: compatibility ideographs not seen", r"\uf900-\ufaff", ""),
    mistake("Chinese: wide punctuation not seen", r"\uff00-\uffef", ""),
    mistake("hard space after a number not seen", r"[ \u00a0]([^\W", r"[ ]([^\W"),
    mistake("word after {0} not looked for", r"""r"|\{[0-9]\})[ \u00a0]""", r"""r")[ \u00a0]"""),
    mistake("glossary: empty line read as a word", "not line.strip() or line.startswith(\"#\")", "line.startswith(\"#\")"),
    mistake("glossary: comment read as a word", "not line.strip() or line.startswith(\"#\")", "not line.strip()"),
    mistake("glossary: exception without the !", "line.startswith(\"!\") and len(cells) == 3", "len(cells) == 3"),
    mistake("glossary: exception with any number of columns", "len(cells) == 3 and all(cells)", "len(cells) >= 2 and all(cells)"),
    mistake("glossary: exception without a reason taken", "len(cells) == 3 and all(cells)", "len(cells) == 3"),
    mistake("glossary: exception not kept", "other[cells[0], cells[1]] = number", "pass"),
    mistake("glossary: exception read on as a word", "= number\n            continue\n", "= number\n"),
    mistake("glossary: upper case in the glossary kept", "word.strip().lower() for word", "word.strip() for word"),
    mistake("glossary: bad exception line taken as a word", "if line.startswith(\"!\") or len(cells) != 5", "if len(cells) != 5"),
    mistake("glossary: extra columns taken", "len(cells) != 5 or", "len(cells) < 5 or"),
    mistake("glossary: no English word taken", "not (lists[0] and cells[1] and lists[3])", "not (cells[1] and lists[3])"),
    mistake("glossary: no translation taken", "not (lists[0] and cells[1] and lists[3])", "not (lists[0] and lists[3])"),
    mistake("glossary: nothing needed taken", "not (lists[0] and cells[1] and lists[3])", "not (lists[0] and cells[1])"),
    mistake("glossary: bad line not reported", "errors.append(f\"pl-glossary.txt:{number}: not understood\")", "pass"),
    mistake("glossary: English word not escaped", "map(re.escape, lists[0])", "lists[0]"),
    mistake("glossary: end of a longer word matches", "r\"(?<!\\w)(?:\"", "r\"(?:\""),
    mistake("glossary: start of a longer word matches", "r\")s?(?!\\w)\"", "r\")s?\""),
    mistake("glossary: no s at the end", "r\")s?(?!\\w)\"", "r\")(?!\\w)\""),
    mistake("glossary: needed from the short column", "lists[3], lists[4]))", "lists[2], lists[4]))"),
    mistake("glossary: nothing forbidden", "lists[3], lists[4]))", "lists[3], []))"),
    mistake("words: line break not a space", "re.sub(r\"\\\\.\", \" \", english).lower()", "english.lower()"),
    mistake("words: upper case English not found", "english).lower()", "english)"),
    mistake("words: looked for in every string", "if not pattern.search(english):", "if False:"),
    mistake("words: only the first form", "for text in forms:\n            low", "for text in forms[:1]:\n            low"),
    mistake("words: upper case Polish not found", "low = text.lower()", "low = text"),
    mistake("words: forbidden not looked for", "[word for word in forbidden if word in low]", "[]"),
    mistake("words: only the first forbidden", "for word in forbidden if word in low", "for word in forbidden[:1] if word in low"),
    mistake("words: only the first needed", "any(word in low for word in needed)", "any(word in low for word in needed[:1])"),
    mistake("words: needed word hides a forbidden one", "for word in needed) and not wrong:", "for word in needed):"),
    mistake("words: needed word not needed", "if any(word in low for word in needed) and not wrong:", "if not wrong:"),
    mistake("words: exception for the whole string", "if (sid, name) in other:", "if any(s == sid for s, _ in other):"),
    mistake("words: exception for every string", "if (sid, name) in other:", "if any(w == name for _, w in other):"),
    mistake("words: exception not noted as used", "used.add((sid, name))", "pass"),
    mistake("words: error not reported", "errors.append(f\"{sid}: \\\"{name}\\\" is \"", "(f\"{sid}: \\\"{name}\\\" is \""),
    mistake("glossary errors dropped", "errors += wrong\n    used", "used"),
    mistake("words not checked", " + check_words(sid, now, forms, words, other, used)]", "]"),
    mistake("exceptions without need allowed", "sorted(set(other) - used)", "[]"),
    mistake("every exception called needless", "sorted(set(other) - used)", "sorted(set(other))"),
    mistake("glossary: line numbers from 0", "enumerate(lines, 1)", "enumerate(lines)"),
    mistake("full stops not checked", " + check_stops(sid, forms)", ""),
    mistake("full stops: licences not excepted", "if not ends or sid.startswith(LICENCES):", "if not ends:"),
    mistake("full stops: ... taken for a full stop", "if m.group(2) != \".\" or not", "if m.group(2) not in (\".\", \"...\") or not"),
    mistake("full stops: ? and ... not a sentence", "if m.group(2) != \".\" or not", "if m.group(2) == \".\" and not"),
    mistake("full stops: abbreviations not known", "or word in SHORT or word.lower() in SHORT", ""),
    mistake("full stops: abbreviation with a capital not known", "or word.lower() in SHORT", ""),
    mistake("full stops: capital abbreviation not known", "word in SHORT or word.lower()", "word.lower()"),
    mistake("full stops: a lone dot is an end", "not (not word or number", "not (number"),
    mistake("full stops: list number is an end", "or number or word in SHORT", "or word in SHORT"),
    mistake("full stops: any number before a dot is no end", "word.isdigit() and text[:m.start()].endswith((\"\", \"\\n\")[m.start() > 0])", "word.isdigit()"),
    mistake("full stops: word not split at ( and /", "word = re.split(r\"[·/(„\\\"]\", m.group(1))[-1]", "word = m.group(1)"),
    mistake("full stops: \\n of C not a new line", "form.replace(\"\\\\n\", \"\\n\")", "form"),
    mistake("full stops: only the first form", "for form in forms:\n        text = form", "for form in forms[:1]:\n        text = form"),
    mistake("full stops: one sentence also in the middle", "if ends[0][0] == len(text):", "if len(ends) == 1:"),
    mistake("full stops: only the last line looked at", "for line in text.split(\"\\n\"))", "for line in text.split(\"\\n\")[-1:])"),
    mistake("full stops: colon not an end of a line", "[.!?…:][\\\"”)]*$", "[.!?…][\\\"”)]*$"),
    mistake("full stops: quote after the stop not seen", "([.!?…]+)[\\\"”)]*(?=", "([.!?…]+)(?="),
    mistake("full stops: quote after the last stop of a line not seen", "[.!?…:][\\\"”)]*$", "[.!?…:]$"),
])

in_file("scripts/i18n-check.py", "strings", mistakes=[
    mistake("Polish errors not added", "    errors += polish_errors\n", ""),
    mistake("errors give 0", "catalog entries)\", file=sys.stderr)\n        return 1\n", "catalog entries)\", file=sys.stderr)\n        return 0\n"),
    mistake("% of Chinese and English not compared", "if printf_specs(zh) != printf_specs(en):", "if False:"),
])

in_file("br2-external/board/musicos/rootfs-overlay/usr/bin/musicos-shutdown", "sh", cases="^c_down", mistakes=[
    mistake("on every player", " && grep -qx device=a55 /etc/musicos-release; then", "; then"),
    mistake("without the marker", "if [ -e \"$RUN/dac-table\" ] && grep", "if grep"),
    mistake("never", "if [ -e \"$RUN/dac-table\" ] && grep", "if false && grep"),
    mistake("waits for it", "echo b > /proc/sysrq-trigger ) &\n\tfi", "echo b > /proc/sysrq-trigger )\n\tfi"),
    mistake("at once", "sleep 10; echo b", "echo b"),
    mistake("after 60 s", "sleep 10; echo b", "sleep 60; echo b"),
    mistake("reboot instead of sysrq", "sleep 10; echo b > /proc/sysrq-trigger ) &", "sleep 10; reboot -f ) &"),
    mistake("switches off instead", "sleep 10; echo b > /proc/sysrq-trigger ) &", "sleep 10; echo o > /proc/sysrq-trigger ) &"),
    mistake("does not say so", "\t\tkmsg \"a volume table has not arrived, restart in 10 s if $MODE hangs\"\n", ""),
])

in_file("player/frontends/lvgl/page/trial_state.c", "state", mistakes=[
    mistake("confirms while covered", "s->online && s->visible && s->view.active", "s->online && s->view.active"),
    mistake("confirms without the daemon", "s->mode == TRIAL_FULL && s->online && s->visible", "s->mode == TRIAL_FULL && s->visible"),
    mistake("confirms from the bar", "return s->mode == TRIAL_FULL && s->online", "return s->online"),
    mistake("confirms after the end of the time", "!s->view.ending && !s->view.saving && !s->waiting", "!s->view.saving && !s->waiting"),
    mistake("confirms while saving", "!s->view.ending && !s->view.saving && !s->waiting", "!s->view.ending && !s->waiting"),
    mistake("confirms again before the answer", "!s->view.saving && !s->waiting;\n}\n\nint trial_state_can_check", "!s->view.saving;\n}\n\nint trial_state_can_check"),
    mistake("check first while saving", "return s->mode == TRIAL_FULL && !s->view.saving && !s->waiting;", "return s->mode == TRIAL_FULL && !s->waiting;"),
    mistake("check first right after confirming", "return s->mode == TRIAL_FULL && !s->view.saving && !s->waiting;", "return s->mode == TRIAL_FULL && !s->view.saving;"),
    mistake("old frames are proof", "    s->commits = commits;       /* older frames prove nothing */\n", ""),
    mistake("an empty view after connecting means confirmed", "s->online = online && v->present;", "s->online = online;"),
    mistake("the last minute opens nothing", "if (s->mode == TRIAL_BAR) open_full(s, commits, now);", ""),
    mistake("the last minute opens again and again", "                s->last_minute = 1;\n", ""),
    mistake("the last minute a second late", "v->left <= TRIAL_LAST_S", "v->left < TRIAL_LAST_S"),
    mistake("an unknown time is the last minute", "v->left >= 0 && v->left <=", "v->left <="),
    mistake("no result screen", "            s->mode = TRIAL_RESULT;\n", "            s->mode = TRIAL_NONE;\n"),
    mistake("the result never goes away", "now - s->result_at >= TRIAL_RESULT_MS", "0"),
    mistake("no answer is no error", "            s->refused = 1;\n", ""),
    mistake("waits for ever", "now - s->asked_at >= TRIAL_ANSWER_MS", "0"),
    mistake("waits although it is saving", "if (s->view.saving || !s->view.active) {", "if (!s->view.active) {"),
    mistake("old error after a successful try", "    if (s->view.saving) s->refused = 0;\n", ""),
    mistake("hold goes on while covered (key)", "        if (!s->key.fired) hold_release(&s->key);\n", ""),
    mistake("hold goes on while covered (finger)", "        if (!s->touch.fired) hold_release(&s->touch);\n", ""),
    mistake("counts anew after confirming (finger; for the key play_down does the same)", "if (!s->touch.fired) hold_release(&s->touch);", "hold_release(&s->touch);"),
    mistake("finger does not confirm", "hold_fire(&s->key, now) || hold_fire(&s->touch, now)", "hold_fire(&s->key, now)"),
    mistake("key does not confirm", "hold_fire(&s->key, now) || hold_fire(&s->touch, now)", "hold_fire(&s->touch, now)"),
    mistake("a second hold confirms right after the first", "        s->key.fired = s->key.down;\n        s->touch.fired = s->touch.down;\n", ""),
    mistake("reports without new frames", "if (commits != s->commits) {", "{"),
    mistake("reports a covered screen", "if (s->mode == TRIAL_FULL && s->visible) {\n        if (now", "if (s->mode == TRIAL_FULL) {\n        if (now"),
    mistake("asks for no frame", "            todo |= TRIAL_DO_REDRAW;\n", ""),
    mistake("does not take the report back", "            todo |= TRIAL_DO_HIDDEN;\n", ""),
    mistake("reports too rarely", "now - s->report_at >= TRIAL_REPORT_MS", "now - s->report_at >= 5 * TRIAL_REPORT_MS"),
    mistake("no KEY_ENTER", "keycode == 28 /* KEY_ENTER */ || ", ""),
    mistake("no KEY_PLAYPAUSE", "keycode == 164 /* KEY_PLAYPAUSE */ ||", ""),
    mistake("no KEY_PLAY", " ||\n           keycode == 207 /* KEY_PLAY */", ""),
    mistake("release does not cancel", "        hold_release(&s->key);\n        return ours;\n", "        return ours;\n"),
    mistake("key repeat starts over", "    if (s->play_down) return ours;      /* key repeat */\n", ""),
    mistake("Play belongs to the screen when it is a bar", "if (s->mode != TRIAL_FULL || !s->visible) return 0;", "if (s->mode == TRIAL_NONE) return 0;"),
    mistake("covering does not give Play back", "if (s->mode != TRIAL_FULL || !s->visible) return 0;", "if (s->mode != TRIAL_FULL) return 0;"),
    mistake("release of Play reaches the player", "    s->play_ours = 1;\n", ""),
    mistake("keys taken away keep holding", "void trial_state_keys_lost(TrialState *s) {\n    s->play_down = s->play_ours = 0;\n    hold_release(&s->key);", "void trial_state_keys_lost(TrialState *s) {\n    s->play_down = s->play_ours = 0;"),
    mistake("keys taken away: Play stays pressed", "void trial_state_keys_lost(TrialState *s) {\n    s->play_down = s->play_ours = 0;", "void trial_state_keys_lost(TrialState *s) {"),
    mistake("folding to the bar does not cancel the hold", "    s->mode = TRIAL_BAR;\n    drop_holds(s);", "    s->mode = TRIAL_BAR;"),
    mistake("a tap on the bar does not open", "if (s->mode == TRIAL_BAR) s->mode = TRIAL_FULL;", "if (0) ;"),
    mistake("progress without the key of the daemon", "return s->view.hold > p ? (int)s->view.hold : p;", "return p;"),
    mistake("old seconds without a connection", "int t = s->online ? (int)s->view.left : -1;", "int t = (int)s->view.left;"),
    mistake("an error hides the end of the time", "    if (s->view.ending) return TRIAL_MSG_ENDING;\n", ""),
    mistake("no warning about the counter", "    if (!s->view.timer_ok) return TRIAL_MSG_NO_TIMER;\n", ""),
    mistake("no message about an error", "if (s->view.failed || s->refused)", "if (s->refused)"),
])

in_file("player/shared/hold.h", "state", mistakes=[
    mistake("3 s are 2.5 s", "#define TRIAL_HOLD_MS 3000u", "#define TRIAL_HOLD_MS 2500u"),
    mistake("3 s are 3.5 s", "#define TRIAL_HOLD_MS 3000u", "#define TRIAL_HOLD_MS 3500u"),
    mistake("repeat starts over", "    if (h->down) return;        /* key repeat must not start over */\n", ""),
    mistake("confirms again and again", "    h->fired = 1;\n", ""),
    mistake("a newer time is 49 days", "return t > INT32_MAX ? 0 : t;", "return t;"),
])

in_file("player/daemon/core/trial.c", "daemon", mistakes=[
    mistake("a newer report of the screen is 49 days", "ms_since(now, g_shown_ms)", "(uint32_t)(now - g_shown_ms)"),
    mistake("a newer save is 49 days", "ms_since(now, g_saving_ms)", "(uint32_t)(now - g_saving_ms)"),
    mistake("no ok file means confirmed", "file_path(p, sizeof(p), \"ok\") && stat(p, &st) != 0;", "file_path(p, sizeof(p), \"ok\") && stat(p, &st) == 0;"),
    mistake("an empty time file is 0", "return end == b || v < 0 || v > 86400 ? last : (int)v;", "return v < 0 || v > 86400 ? last : (int)v;"),
    mistake("negative time", "end == b || v < 0 || v > 86400", "end == b || v > 86400"),
    mistake("time without an upper limit", "end == b || v < 0 || v > 86400", "end == b || v < 0"),
    mistake("end of the time unknown", "return lstat(p, &st) == 0 && stat(p, &st) != 0;", "return 0;"),
    mistake("the entry of the confirmation is a restart", "return lstat(p, &st) == 0 && stat(p, &st) != 0;", "return lstat(p, &st) == 0;"),
    mistake("an old report is enough", "return g_shown && ms_since(now, g_shown_ms) < TRIAL_SHOWN_MS;", "return g_shown;"),
    mistake("a dark screen does not take the report back", "    if (!screen_on) g_shown = 0;\n", ""),
    mistake("hold survives the confirmation", "        memset(s, 0, sizeof(*s));\n        hold_release(&g_hold);", "        memset(s, 0, sizeof(*s));"),
    mistake("counter always fine", "s->timer_ok = still < (s->ending ? TRIAL_END_MS : TRIAL_STALL_MS);", "s->timer_ok = 1;"),
    mistake("warning right after the end of the time", "(s->ending ? TRIAL_END_MS : TRIAL_STALL_MS)", "TRIAL_STALL_MS"),
    mistake("end of the time only from the entry", "restart_begun() || (left >= 0 && left <= 1 && still > 1500)", "restart_begun()"),
    mistake("end of the time already at 1 s", " && still > 1500)", ")"),
    mistake("script ended without a result, still saving", "    if (s->saving && !running)\n        end_saving(1);\n    else if", "    if"),
    mistake("saving without a limit", "ms_since(now, g_saving_ms) >= TRIAL_SAVE_MS", "0"),
    mistake("failure hidden", "    g_snap.failed = failed;\n", ""),
    mistake("hold without a visible screen", "    if (g_hold.down && !shown_now(now)) hold_release(&g_hold);\n", ""),
    mistake("hold in the daemon does not confirm", "        (void)trial_confirm(now);\n", ""),
    mistake("second script while saving", "    if (g_snap.saving) return TRIAL_STARTED;\n", ""),
    mistake("confirms without the screen", "    if (!shown_now(now)) return TRIAL_NOT_SHOWN;\n", ""),
    mistake("confirms after the end", "    if (restart_begun()) return TRIAL_TOO_LATE;\n", ""),
    mistake("no script means success", "        g_snap.failed = 1;\n        return TRIAL_NO_SCRIPT;", "        return TRIAL_STARTED;"),
    mistake("Play not taken", "        g_swallow = 0;\n        hold_release(&g_hold);\n        return ours;", "        g_swallow = 0;\n        hold_release(&g_hold);\n        return 0;"),
    mistake("Play taken without the screen", "if (!trial_active() || !shown_now(now)) return 0;", "if (!trial_active()) return 0;"),
    mistake("Play taken after confirming", "if (!trial_active() || !shown_now(now)) return 0;", "if (!shown_now(now)) return 0;"),
    mistake("release of Play does not cancel", "        g_swallow = 0;\n        hold_release(&g_hold);", "        g_swallow = 0;"),
    mistake("a hanging script blocks the next try", "        if (slot == ASIDE) return -1;\n", "        return -1;\n"),
    mistake("script called with another command", "g_script, \"confirm\", NULL", "g_script, \"start\", NULL"),
    mistake("finished script still running", "    if (waitpid(g_pid, &st, WNOHANG) == 0) return 1;\n", "    if (waitpid(g_pid, &st, WNOHANG) == 0 || 1) return 1;\n"),
    mistake("not busy while saving", "return g_snap.saving || g_hold.down;", "return g_hold.down;"),
    mistake("change of state not reported", "    return memcmp(&old, s, sizeof(old)) != 0;\n}\n\nvoid trial_snapshot", "    return 0;\n}\n\nvoid trial_snapshot"),
    mistake("confirmation not reported", "        g_seen = 1;\n        return memcmp(&old, s, sizeof(old)) != 0;", "        g_seen = 1;\n        return 0;"),
])

in_file("player/frontends/lvgl/page/trial.c", "ui", mistakes=[
    mistake("pressing the button does nothing", "lv_event_get_code(e) == LV_EVENT_PRESSED", "0"),
    mistake("finger slid off the button", "    lv_obj_add_event_cb(t->hold, hold_cb, LV_EVENT_PRESS_LOST, t);\n", ""),
    mistake("released button keeps holding", "    lv_obj_add_event_cb(t->hold, hold_cb, LV_EVENT_RELEASED, t);\n", ""),
    mistake("a tap does not close the result", "    lv_obj_add_event_cb(ov, tap_cb, LV_EVENT_CLICKED, t);\n", ""),
    mistake("a toast counts as covering", "            lv_obj_has_flag(o, LV_OBJ_FLAG_CLICKABLE)) return 1;", "            1) return 1;"),
    mistake("a dark screen counts", "int visible = panel_on && ", "int visible = "),
    mistake("the shutdown window does not cover", "!hidden_by_younger(t->overlay) &&\n                  ", ""),
    mistake("the volume does not cover", " &&\n                  !hidden_by_younger(lv_obj_get_parent(t->overlay))", ""),
    mistake("screen below another page", "            lv_obj_move_foreground(t->overlay);\n", ""),
    mistake("opening closes nothing", "            t->hooks.opened(t->hooks.ctx);\n", ""),
    mistake("screen never visible", "        show(t->overlay, open);\n", ""),
    mistake("no bar", "    draw_bar(t);\n", ""),
    mistake("bar without the warning about the counter", "if (trial_state_msg(&t->st) == TRIAL_MSG_NO_TIMER)\n            snprintf", "if (0)\n            snprintf"),
    mistake("bar stays with the full screen", "if (t->st.mode == TRIAL_BAR) {\n        char time", "if (t->st.mode != TRIAL_NONE) {\n        char time"),
    mistake("daemon not told to confirm", "    if (todo & TRIAL_DO_CONFIRM) t->hooks.confirm(t->hooks.ctx);\n", ""),
    mistake("always reported as visible", "(todo & TRIAL_DO_SHOWN) != 0);", "1);"),
    mistake("screen shown not in the log", "        LOG_I(\"trial\", \"screen shown\\n\");  /* a55/S00b-a55log looks for it */\n", ""),
    mistake("screen shown in the log again and again", "        t->logged = 1;\n", ""),
    mistake("screen in the log before it is visible", "if ((todo & TRIAL_DO_SHOWN) && !t->logged) {", "if (open && !t->logged) {"),
    mistake("a tap on the bar does nothing", "if (t && t->st.mode == TRIAL_BAR) trial_state_tap(&t->st);", "(void)t;"),
    mistake("frame not redrawn", "    if (todo & TRIAL_DO_REDRAW) lv_obj_invalidate(t->clock);\n", ""),
    mistake("button visible with the result", "    show(t->hold, full);\n", "    show(t->hold, 1);\n"),
    mistake("check first always visible", "show(t->check, trial_state_can_check(&t->st));", "show(t->check, 1);"),
    mistake("progress bar does not move", "        lv_obj_set_width(t->fill, INNER_W * p / 100);\n", ""),
    mistake("error without the time in it", "if (m == TRIAL_MSG_FAILED) snprintf(text, sizeof(text), TR(STR_TRIAL_FAILED_FMT), time);\n    else ", ""),
])

in_file("player/frontends/lvgl/page/toast_a55.c", "toast", mistakes=[
    mistake('other TOAST_W', '#define TOAST_W       440', '#define TOAST_W       470'),
    mistake('other TOAST_MIN_MS', '#define TOAST_MIN_MS  1700', '#define TOAST_MIN_MS  2000'),
    mistake('other TOAST_MAX_MS', '#define TOAST_MAX_MS  12000', '#define TOAST_MAX_MS  8000'),
    mistake('other TOAST_BASE_MS', '#define TOAST_BASE_MS 250', '#define TOAST_BASE_MS 500'),
    mistake('other TOAST_CHAR_MS', '#define TOAST_CHAR_MS 75', '#define TOAST_CHAR_MS 60'),
    mistake('other TOAST_REST_MS', '#define TOAST_REST_MS 2000', '#define TOAST_REST_MS 0'),
    mistake('no table is no warning', 'STR_DM_DAC_NO_TABLE, ', ''),
    mistake('stuck sound chip is no warning', 'STR_DM_DAC_STUCK, ', ''),
    mistake('refused table is no warning', ', STR_DM_DAC_REFUSED,', ','),
    mistake('USB start error is no warning', '    STR_SET_STOR_UMS_START_ERR, ', '    '),
    mistake('missing card is no warning', 'STR_DM_STOR_NO_SD, ', ''),
    mistake('nothing is a warning', 'return 1;\n    return 0;', 'return 0;\n    return 0;'),
    mistake('everything is a warning', 'return 1;\n    return 0;', 'return 1;\n    return 1;'),
    mistake('bytes counted, not characters', 'chars += ((unsigned char)*text & 0xC0) != 0x80;', 'chars++;'),
    mistake('no shortest time', 'LV_CLAMP(TOAST_MIN_MS, ms, TOAST_MAX_MS)', 'LV_MIN(ms, TOAST_MAX_MS)'),
    mistake('half a letter kept', ' n > 0 && ((unsigned char)text[n] & 0xC0) == 0x80; n--', ' 0; n--'),
    mistake('width measured without the edge', 'ui_sz(TOAST_W) - edge,', 'ui_sz(TOAST_W),'),
    mistake('not aligned again', '    lv_obj_align(t->label, LV_ALIGN_BOTTOM_MID, 0, -22);\n', ''),
    mistake('other distance from the bottom', 'LV_ALIGN_BOTTOM_MID, 0, -22', 'LV_ALIGN_BOTTOM_MID, 0, -40'),
    mistake('repeated not forgotten', '    t->repeated = 0;\n', ''),
    mistake('warning not remembered', 't->warning = is_warning(t->now);', 't->warning = 0;'),
    mistake('time not set', '    lv_timer_set_period(t->timer, reading_ms(t->now));\n', ''),
    mistake('waiting warnings not shown', 'if (t->waiting > 0) {', 'if (0) {'),
    mistake('last text not shown', '} else if (t->last[0]) {', '} else if (0) {'),
    mistake('last text not forgotten', "        t->last[0] = '\\0';\n", ''),
    mistake('waiting not counted down', '        t->waiting--;\n', ''),
    mistake('last text before the warnings', 'if (t->waiting > 0) {', 'if (t->waiting > 0 && !t->last[0]) {'),
    mistake('time of hiding not kept', '        t->hidden_at = lv_tick_get();\n', ''),
    mistake('other text during a warning lost', '        copy_text(t->last, text);\n', ''),
    mistake('first other text kept, not the newest', 'copy_text(t->last, text);', 'if (!t->last[0]) copy_text(t->last, text);'),
    mistake('warning queued twice', 'if (!strcmp(t->next[i], text)) return;', 'if (0) return;'),
    mistake("one warning too few waits", "if (t->waiting < TOAST_WAITING)", "if (t->waiting < TOAST_WAITING - 1)"),
    mistake('empty text shown', ' || !text[0]) return;', ') return;'),
    mistake('same text restarts the time', 'if (t->shown && same) {', 'if (0) {'),
    mistake('repeat not remembered', '        t->repeated = 1;\n', ''),
    mistake('warning covered by the next one', 'if (t->shown && t->warning) wait_for_turn', 'if (0) wait_for_turn'),
    mistake('ordinary toast not replaced at once', 'if (t->shown && t->warning) wait_for_turn', 'if (t->shown) wait_for_turn'),
    mistake('long text cut instead of wrapped', 'LV_LABEL_LONG_WRAP', 'LV_LABEL_LONG_CLIP'),
    mistake('timer not deleted', '    lv_timer_delete(t->timer);\n', ''),
])

in_file("player/frontends/lvgl/app/shell_trial.c", "ui", mistakes=[
    mistake("volume stays on top", "    if (volume_pop_is_open(ui->volume_pop)) volume_pop_close(ui->volume_pop);\n", ""),
    mistake("visualizer stays on top", "    visualizer_ui_close_full(ui->visualizer);\n", ""),
    mistake("shutdown window underneath", "        lv_obj_move_foreground(power_ui_obj(ui->power_dialog));\n", "        ;\n"),
    mistake("status bar does not come back", "    if (!text) ui_refresh_status(ui);\n", ""),
    mistake("screen without a connection", "if (!online || !v->active || !g_ui.content) return;", "if (!v->active || !g_ui.content) return;"),
    mistake("screen without a trial start", "if (!online || !v->active || !g_ui.content) return;", "if (!online || !g_ui.content) return;"),
    mistake("screen before the interface is ready", "if (!g_mf || !g_ui_ready) return;", "if (!g_mf) return;"),
    mistake("a dark screen counts", "!g_screen_off, display_commits()", "1, display_commits()"),
    mistake("release of a key lost", "    (void)shell_trial_key(keycode, 0);\n", ""),
    mistake("refuses after confirming", "return g_mf && mf_view(g_mf)->trial.active;", "return g_mf != 0;"),
    mistake("never refuses", "return g_mf && mf_view(g_mf)->trial.active;", "return 0;"),
    mistake("lost keys ignored", "void shell_trial_keys_lost(void) { trial_ui_keys_lost(g_ui.trial); }", "void shell_trial_keys_lost(void) {}"),
])

in_file("player/frontends/lvgl/app/shell_ui_events.c", "ui", mistakes=[
    mistake("Play always goes to the player", "    if (shell_trial_key(keycode, 1)) return;\n", ""),
])

in_file("player/frontends/lvgl/page/statusbar.c", "ui", mistakes=[
    mistake("bar cannot be touched", "    lv_obj_set_clickable(b->state_label, text[0] != 0);\n", ""),
])

in_file("player/frontends/lvgl/settings/page_storage.c", "ui", mistakes=[
    mistake("USB mode not refused", "    if (settings_trial_refuses(s)) return;\n", ""),
    mistake("refused although confirmed", "    if (s->hooks.get_status) s->hooks.get_status(s->hooks.ctx, &s->status);\n    if (!s->status.trial_active) return 0;\n    show_toast(s, TR(STR_DM_TRIAL", "    show_toast(s, TR(STR_DM_TRIAL"),
    mistake("refused without a message", "    show_toast(s, TR(STR_DM_TRIAL_CONFIRM_FIRST));\n", ""),
    mistake("system on p29 not refused", "if (st->ums_in_menu && !st->ums_active) {", "if (0) {"),
    mistake("system on p29: the row looks ready", "!st->ums_supported || st->ums_in_menu)\n            value", "!st->ums_supported)\n            value"),
    mistake("system on p29: dead row", "disabled && !st->ums_in_menu && !st->trial_active", "disabled && !st->trial_active"),
    mistake("trial start: dead row", "disabled && !st->ums_in_menu && !st->trial_active", "disabled && !st->ums_in_menu"),
    mistake("row never disabled", "disabled && !st->ums_in_menu && !st->trial_active", "0"),
])

in_file("player/frontends/lvgl/settings/page_system.c", "ui", mistakes=[
    mistake("Classic not refused", "    if (settings_trial_refuses(s)) return;\n", ""),
])

in_file("player/frontends/lvgl/app/app_settings_wiring.c", "ui", mistakes=[
    mistake("settings do not know about the trial start", "    st->trial_active = shell_trial_active();\n", ""),
    mistake("settings do not know where the system is", "    st->ums_in_menu = ui_storage_ums_in_menu();\n", ""),
])

in_file("player/frontends/lvgl/visualizer/ui.c", "ui", mistakes=[
    mistake("chooser of the visualizer stays", "    if (!v) return;\n    chooser_close(v);\n    if (!v->full_open) return;", "    if (!v) return;\n    if (!v->full_open) return;"),
])

in_file("player/tools/launcher/musicos_launcher.c", "launcher", mistakes=[
    mistake("launcher does not look for the confirmation", "if (!ok || !*ok || access(ok, F_OK) == 0) return -1;", "return -1;"),
    mistake("launcher holds on after confirming", "if (!ok || !*ok || access(ok, F_OK) == 0) return -1;", "if (!ok || !*ok) return -1;"),
    mistake("crashes switch to another interface", "    if (shell >= 0) return shell;\n", ""),
    mistake("starts with the default one", "    int index = trial_shell(&o);\n    if (index < 0) index = 0;", "    int index = 0;"),
    mistake("the switch command works", "            have_target = 0;\n            g_switch_requested = 0;\n        }\n", "        }\n"),
])

in_file("player/daemon/rpc/rpc_trial.c", "daemon", mistakes=[
    mistake("an observer reports the screen", "    if (c->role == RPC_ROLE_OBSERVER)\n        return fail(code, msg, \"ROLE_TAKEN\", \"observer role is read-only\");\n", ""),
    mistake("report without a parameter", "    if (!on || on->type != JSON_BOOL)\n        return fail(code, msg, \"BAD_PARAMS\", \"on must be a boolean\");\n    trial_shown(on->bval", "    trial_shown(on && on->bval"),
    mistake("invisible screen is no error", "    if (r == TRIAL_NOT_SHOWN)\n        return fail(code, msg, \"BUSY\", \"the trial screen is not visible\");\n", ""),
    mistake("too late is no error", "    if (r == TRIAL_TOO_LATE)\n        return fail(code, msg, \"BUSY\", \"too late, the restart has begun\");\n", ""),
    mistake("missing script is no error", "    if (r == TRIAL_NO_SCRIPT)\n        return fail(code, msg, \"IO_ERROR\", \"cannot start the boot script\");\n", ""),
    mistake("no event about the change", "if (srv && json_done(&w)) rpc_server_emit(srv, \"trial.changed\", doc);", "(void)srv;"),
])

in_file("player/daemon/rpc/rpc_media_async.c", "daemon", mistakes=[
    mistake("USB: refused only after the music stopped", "ums_on ? storage_ums_refusal() : NULL", "NULL"),
    mistake("USB: switching off refused too", "ums_on ? storage_ums_refusal() : NULL", "storage_ums_refusal()"),
])

in_file("player/daemon/rpc/rpc_storage.c", "daemon", mistakes=[
    mistake("USB: older way open", "want_on ? storage_ums_refusal() : NULL", "NULL"),
    mistake("USB: nobody told where the system is", "    if (storage_ums_in_menu()) json_bool(out, \"ums_in_menu\", 1);\n", ""),
    mistake("USB: field also where it is not needed", "if (storage_ums_in_menu()) json_bool(out, \"ums_in_menu\", 1)", "json_bool(out, \"ums_in_menu\", storage_ums_in_menu())"),
])

in_file("player/daemon/storage/storage.c", "storage", mistakes=[
    mistake("USB: last barrier without a reason", "why ? why : \"@i18n:STOR_HOST_NA\"", "\"@i18n:STOR_HOST_NA\""),
    mistake("USB: last barrier open", "    if (why) {\n        ums_log(\"start refused: %s\", why);", "    if (0) {\n        ums_log(\"start refused: %s\", why);"),
    mistake("p29: no second look", "if (!why && !storage_ums_released())", "if (0)"),
    mistake("p29: second look without effect", "if (unsafe || why) {", "if (unsafe) {"),
    mistake("p29: only half of the second look", "if (unsafe || why) {", "if (why) {"),
    mistake("p29: wrong reason", "why ? why : \"@i18n:STOR_UMS_CFG_ERR\"", "\"@i18n:STOR_UMS_CFG_ERR\""),
    mistake("p29: read-only export is back", "if (MUSICOS_FEATURE_UMS_STRICT) {", "if (0) {"),
    mistake("p29: card alone without p29", "has_internal ? ums_take_internal(internal) : \"@i18n:STOR_UMS_CFG_ERR\"", "has_internal ? ums_take_internal(internal) : NULL"),
    mistake("p29: busy, shared anyway", "if (ums_free_contents(NULL, 0) != 0) return \"@i18n:STOR_INTERNAL_BUSY\";", "(void)ums_free_contents(NULL, 0);",
            same="whatever is busy is mounted again, and the second look sees it"),
    mistake("p29: write protection not written", "ums_write(UMS_LUN1_RO, \"0\") != 0 ||", "0 ||"),
    mistake("p29: write protection not read back", "ums_read(UMS_LUN1_RO, ro, sizeof(ro)) != 0 || strcmp(ro, \"0\") != 0 ||", "0 ||"),
    mistake("p29: missing in the gadget", "        ums_write(UMS_LUN1_FILE, internal) != 0)\n", "        0)\n"),
    mistake("p29: failure of the gadget ignored", "        ums_write(UMS_LUN1_FILE, internal) != 0)\n", "        (ums_write(UMS_LUN1_FILE, internal), 0))\n"),
])

in_file("player/daemon/storage/ums_policy.c", "storage", mistakes=[
    mistake("trial start not refused", "    if (trial_active()) return \"@i18n:TRIAL_CONFIRM_FIRST\";\n", ""),
    mistake("system on p29 not refused", "    if (storage_ums_in_menu()) return \"@i18n:STOR_UMS_IN_MENU\";\n", ""),
    mistake("p27 without the slash", "#define ON_P27     \"/opt3/\"", "#define ON_P27     \"/opt3\""),
    mistake("p27 anywhere in the path", "!strncmp(file, ON_P27, strlen(ON_P27))", "strstr(file, ON_P27)"),
    mistake("only the system is looked at", "        if (!is_loop(e->d_name)) continue;\n", "        if (strcmp(e->d_name, \"loop0\")) continue;\n"),
    mistake("only loops with one digit", "strspn(name + 4, \"0123456789\") == strlen(name + 4)", "!name[5]"),
    mistake("everything called loop is one", "strspn(name + 4, \"0123456789\") == strlen(name + 4)", "1"),
    mistake("system need not be there", "return ok && system_seen;", "return ok;"),
    mistake("any loop is the system", "if (!strcmp(e->d_name, \"loop0\")) system_seen = 1;", "system_seen = 1;"),
    mistake("unreadable means free", "    if (fd < 0) return -1;\n    ssize_t n = read", "    if (fd < 0) return 0;\n    ssize_t n = read"),
    mistake("empty or cut off means free", "if (n < 2 || out[n - 1] != '\\n') return -1;", "if (n < 2 || out[n - 1] != '\\n') return 0;"),
    mistake("cut off is good enough", "if (n < 2 || out[n - 1] != '\\n') return -1;", "if (n < 2) return -1;"),
    mistake("empty is good enough", "if (n < 2 || out[n - 1] != '\\n') return -1;", "if (n < 1 || out[n - 1] != '\\n') return -1;",
            same="an empty path is on no list of good ones"),
    mistake("free loop is unknown", "return errno == ENOENT ? 0 : -1;", "return -1;"),
    mistake("unknown loop is free", "return errno == ENOENT ? 0 : -1;", "return 0;"),
    mistake("no list means nothing in use", "    if (!d) return 0;\n", "    if (!d) return 1;\n"),
    mistake("list ends early", "    if (errno) ok = 0;\n", "", same="readdir() of the tests does not fail"),
    mistake("data.ext4 refused", "found > 0 && !released && !strcmp(e->d_name, \"loop1\") &&\n             !strcmp(file, DATA_IMAGE);", "0;"),
    mistake("data.ext4 still attached at the end", "found > 0 && !released && ", "found > 0 && "),
    mistake("data.ext4 on any loop", "!strcmp(e->d_name, \"loop1\") &&\n", "1 &&\n"),
    mistake("any file on loop1", "!strcmp(e->d_name, \"loop1\") &&\n             !strcmp(file, DATA_IMAGE);", "!strcmp(e->d_name, \"loop1\");"),
    mistake("unknown file is data.ext4", "ok = found > 0 && !released", "ok = !released"),
    mistake("last loop decides", "while (ok && (errno = 0,", "while ((errno = 0,"),
    mistake("mounts not looked at", "loops_ok(1) && mounts_gone()", "loops_ok(1)"),
    mistake("loops not looked at again", "loops_ok(1) && mounts_gone()", "mounts_gone()"),
    mistake("second look like the first", "loops_ok(1) && mounts_gone()", "loops_ok(0) && mounts_gone()"),
    mistake("no mount table means free", "    if (!f) return 0;\n", "    if (!f) return 1;\n"),
    mistake("empty mount table means free", "return gone && lines > 0;", "return gone;"),
    mistake("mount of /contents overlooked", "!strcmp(target, \"/contents\") || ", ""),
    mistake("mount of /data overlooked", " || !strcmp(target, \"/data\")", ""),
    mistake("cut off mount line is good enough", "if (!strchr(line, '\\n') ||\n            sscanf", "if (sscanf"),
    mistake("nonsense in the mount table skipped", "            gone = 0;\n            break;\n", "            continue;\n"),
    mistake("p29 not asked for", " && p29_free()", ""),
    mistake("p29 opened like any file", "O_RDONLY | O_EXCL | O_CLOEXEC", "O_RDONLY | O_CLOEXEC"),
    mistake("p29: only busy counts", "    if (fd < 0) return 0;\n    close(fd);", "    if (fd < 0) return errno != EBUSY;\n    close(fd);"),
    mistake("p29 stays open", "    close(fd);\n    return 1;\n}\n\nint storage_ums_in_menu", "    return 1;\n}\n\nint storage_ums_in_menu"),
    mistake("broken mount table", "    if (ferror(f)) gone = 0;\n", "", same="reading in the tests does not fail"),
])

in_file("player/daemon/audio/out_alsa_guard.h", "out", mistakes=[
    mistake("always good", "#define OUTPUT_OK() dac_guard_ok()", "#define OUTPUT_OK() 1"),
    mistake("never off", "#define OUTPUT_OFF() dac_guard_close()", "#define OUTPUT_OFF() ((void)0)"),
    mistake("goes on after sleep", "#define RECOVERABLE(err) ((err) != -ESTRPIPE)", "#define RECOVERABLE(err) 1"),
    mistake("no hardware volume", "static int out_volume_table_ready(void) { return 0; }", "static int out_volume_table_ready(void) { return -1; }"),
    mistake("volume 0 with a trim is heard", "volume > 0 ? volume + trim_steps : 0", "volume + trim_steps", same="a trim is never above 0, and dac_guard.c makes 0 of anything below"),
    mistake("trim lost", "volume > 0 ? volume + trim_steps : 0", "volume"),
    mistake("volume below 0 with a trim", "    volume = audio_clamp_volume(volume);\n", ""),
    mistake("trim makes it louder", "    if (trim_steps > 0) trim_steps = 0;\n", ""),
    mistake("calibration writes", "static void out_hw_volume_raw_set(int raw) { (void)raw; }", "static void out_hw_volume_raw_set(int raw) { dac_guard_set_volume(raw); }"),
    mistake("full queue of a suspended PCM", "#define WRITE_OK() (dac_guard_ok() && snd_pcm_state(g_pcm) != SND_PCM_STATE_SUSPENDED)", "#define WRITE_OK() dac_guard_ok()"),
    mistake("asks an output that is not good", "    if (!OUTPUT_OK()) return 0;     /* also after sleep */\n", ""),
    mistake("only the PCM is asked before a write", "#define WRITE_OK() (dac_guard_ok() && snd_pcm_state(g_pcm) != SND_PCM_STATE_SUSPENDED)", "#define WRITE_OK() (snd_pcm_state(g_pcm) != SND_PCM_STATE_SUSPENDED)"),
])

in_file("player/daemon/audio/out_alsa.c", "out", mistakes=[
    mistake("open and not good is good", "    if (g_pcm) return OUTPUT_OK() ? 0 : -1;", "    if (g_pcm) return 0;"),
    mistake("any device", "strcmp(g_eng.pcm_device, DAC_GUARD_PCM) != 0", "0"),
    mistake("opens although refused", "        if (dac_guard_prepare() != 0) return -1;\n", "        (void)dac_guard_prepare();\n"),
    mistake("opens although closed meanwhile", "        if (!dac_guard_armed()) { failed++; continue; }\n", ""),
    mistake("again and again when closed meanwhile", "{ failed++; continue; }", "{ continue; }"),
    mistake("plays without unmute", "        if (dac_guard_unmute() == 0) {", "        {"),
    mistake("unmute does not count", "if (dac_guard_unmute() == 0) {", "if (dac_guard_unmute() <= 0) {"),
    mistake("again and again when changed", "        failed++;\n        snd_pcm_close", "        snd_pcm_close"),
    mistake("no second chance", "failed < 2;", "failed < 1;"),
    mistake("three chances", "failed < 2;", "failed < 3;"),
    mistake("S16 of S16", "if (force16 || want.bits <= 16) return -1;", "if (force16) return -1;"),
    mistake("S16 again and again", "if (force16 || want.bits <= 16) return -1;", "if (want.bits <= 16) return -1;"),
    mistake("never S16", "            force16 = 1;\n", "            return -1;\n"),
    mistake("second chance only in S16", "        failed++;\n        snd_pcm_close", "        failed++;\n        force16 = 1;\n        snd_pcm_close"),
    mistake("what the first attempt left of the format", "        *spec = want;\n", "", same="open_attempt() changes the format only when it goes well"),
    mistake("refused PCM stays open", "        failed++;\n        snd_pcm_close(g_pcm);\n        g_pcm = NULL;\n", "        failed++;\n        g_pcm = NULL;\n"),
    mistake("PCM not opened: guard stays armed", "    if (err < 0) {\n        OUTPUT_OFF();\n", "    if (err < 0) {\n"),
    mistake("opening fails: closed while on", "    g_scratch = NULL;\n    OUTPUT_OFF();\n    if (g_pcm) {", "    g_scratch = NULL;\n    if (g_pcm) {"),
    mistake("drains although off", "drain && !pcm_is_bt() && OUTPUT_OK()", "drain && !pcm_is_bt()"),
    mistake("closed while on, after the end", "        OUTPUT_OFF();\n    } else {", "    } else {"),
    mistake("closed while on", "    } else {\n        OUTPUT_OFF();\n        snd_pcm_drop(g_pcm);", "    } else {\n        snd_pcm_drop(g_pcm);"),
    mistake("off only after drop", "        OUTPUT_OFF();\n        snd_pcm_drop(g_pcm);\n    }", "        snd_pcm_drop(g_pcm);\n        OUTPUT_OFF();\n    }"),
    mistake("end cut off", "    if (drain && !pcm_is_bt() && OUTPUT_OK()) {", "    if (drain && !pcm_is_bt() && OUTPUT_OK()) {\n        OUTPUT_OFF();"),
    mistake("prepare although lost", "static int out_prepare(void) {\n    if (!g_pcm || !OUTPUT_OK())", "static int out_prepare(void) {\n    if (!g_pcm)"),
    mistake("start although lost", "static int out_start(void) {\n    if (!g_pcm || !OUTPUT_OK())", "static int out_start(void) {\n    if (!g_pcm)"),
    mistake("pause although lost", "!g_can_pause || !OUTPUT_OK()", "!g_can_pause"),
    mistake("writes although lost", "        if (!WRITE_OK()) { OUTPUT_OFF(); return -1; }\n", ""),
    mistake("sleep seen before writing: stays on", "snd_pcm_recover(g_pcm, (int)avail, 1) < 0) {\n                OUTPUT_OFF();\n", "snd_pcm_recover(g_pcm, (int)avail, 1) < 0) {\n"),
    mistake("sleep seen while writing: stays on", "snd_pcm_recover(g_pcm, (int)w, 1) < 0) {\n                OUTPUT_OFF();\n", "snd_pcm_recover(g_pcm, (int)w, 1) < 0) {\n"),
    mistake("recovers after sleep, before writing", "!RECOVERABLE(avail) || ", ""),
    mistake("recovers after sleep, while writing", "!RECOVERABLE(w) || ", ""),
    mistake("write error: stays on", "        if (w < 0) {\n            OUTPUT_OFF();\n", "        if (w < 0) {\n"),
    mistake("lost before writing: stays on", "if (!WRITE_OK()) { OUTPUT_OFF(); return -1; }", "if (!WRITE_OK()) return -1;"),
])

in_file("player/daemon/audio/mix_guard.h", "audio", mistakes=[
    mistake("mutex held while opening", "    pthread_mutex_unlock(&g_mu);\n    int rc = audio_out_ops.open(spec);\n    pthread_mutex_lock(&g_mu);\n", "    int rc = audio_out_ops.open(spec);\n"),
    mistake("opening not marked", "    g_opening = 1;\n", ""),
    mistake("old stop not forgotten", "    g_open_stopped = 0;\n", ""),
    mistake("stopped open counts", "if (g_open_stopped && rc == 0)", "if (0)"),
    mistake("stopped output stays open", "        audio_out_ops.close(0);\n", ""),
    mistake("stopped open says it went well", "        rc = -1;\n", ""),
    mistake("end of opening not told", "    g_opening = 0;\n    pthread_cond_broadcast(&g_cv);\n", "    g_opening = 0;\n"),
    mistake("stop not noted", "    g_open_stopped = 1;\n", ""),
    mistake("opening not cancelled", change(("    dac_guard_cancel(1);\n    while", "    while"), ("    dac_guard_cancel(0);\n}", "}"))),
    mistake("cancel stays raised", "    dac_guard_cancel(0);\n}", "}"),
    mistake("stop does not wait for the opening", "    while (g_opening) pthread_cond_wait(&g_cv, &g_mu);\n", ""),
    mistake("nobody waits for a close", "    while (g_closing) pthread_cond_wait(&g_cv, &g_mu);\n", ""),
    mistake("two closes at once", "static void session_close_begin(void) {\n    session_close_wait();\n", "static void session_close_begin(void) {\n"),
    mistake("close not marked", "    g_closing = 1;\n", ""),
    mistake("closing for ever", "    g_closing = 0;\n", ""),
    mistake("end of close not told", "    g_closing = 0;\n    pthread_cond_broadcast(&g_cv);\n", "    g_closing = 0;\n"),
    mistake("never opening", "#define SESSION_OPENING() g_opening", "#define SESSION_OPENING() 0"),
])

# The delay asked while another thread closes, "sounds/mix, asked while closing".
in_file("player/daemon/audio/out_alsa_guard.h", "audio", mistakes=[
    mistake("delay asked without the lock", change(
        ("    pthread_mutex_lock(&g_ask_mu);\n    if (!g_ask_pcm", "    if (!g_ask_pcm"),
        ("delay = 0;\n    pthread_mutex_unlock(&g_ask_mu);\n", "delay = 0;\n"))),
    mistake("PCM to ask changed without the lock", "    pthread_mutex_lock(&g_ask_mu);\n    g_ask_pcm = pcm;\n    pthread_mutex_unlock(&g_ask_mu);\n", "    g_ask_pcm = pcm;\n"),
    mistake("asks although there is nothing to ask", "if (!g_ask_pcm || ", "if ("),
])

in_file("player/daemon/audio/out_alsa.c", "audio", mistakes=[
    mistake("closed PCM still asked", "    ASK_FROM(NULL);\n", ""),
    mistake("PCM withdrawn only after closing", "    ASK_FROM(NULL);\n    snd_pcm_close(g_pcm);\n", "    snd_pcm_close(g_pcm);\n    ASK_FROM(NULL);\n"),
    mistake("closes under the lock of the question", "    ASK_FROM(NULL);\n    snd_pcm_close(g_pcm);\n",
            "    pthread_mutex_lock(&g_ask_mu);\n    g_ask_pcm = NULL;\n    snd_pcm_close(g_pcm);\n    pthread_mutex_unlock(&g_ask_mu);\n"),
    mistake("open PCM never asked", "            ASK_FROM(g_pcm);\n", ""),
    mistake("output looks closed while closing", "    ASK_FROM(NULL);\n    snd_pcm_close(g_pcm);\n    g_pcm = NULL;\n",
            "    ASK_FROM(NULL);\n    snd_pcm_t *closing = g_pcm;\n    g_pcm = NULL;\n    snd_pcm_close(closing);\n"),
])

in_file("player/daemon/audio/mix.c", "audio", mistakes=[
    mistake("open does not wait for close", "    session_close_wait();\n    if (g_running", "    if (g_running"),
    mistake("second open while opening", "if (g_running || SESSION_OPENING())", "if (g_running)"),
    mistake("second open while open", "if (g_running || SESSION_OPENING())", "if (SESSION_OPENING())"),
    mistake("close not announced", "    session_close_begin();\n", ""),
    mistake("close does not stop the opening", "    if (SESSION_OPENING()) session_open_stop();\n", ""),
    mistake("close of nothing does not end", "if (!g_running) { session_close_end(); ", "if (!g_running) { "),
    mistake("close never ends", "    session_closed();\n", ""),
    mistake("closed before the output is", "    audio_out_ops.close(0);\n    session_closed();\n", "    session_closed();\n    audio_out_ops.close(0);\n"),
])

in_file("player/daemon/audio/internal.h", "audio", mistakes=[
    mistake("join does not cancel", "    dac_guard_cancel(1);\n    pthread_join(t, NULL);\n    dac_guard_cancel(0);\n", "    pthread_join(t, NULL);\n"),
    mistake("join leaves the cancel raised", "    pthread_join(t, NULL);\n    dac_guard_cancel(0);\n", "    pthread_join(t, NULL);\n"),
    mistake("join only lowers the cancel", "    dac_guard_cancel(1);\n    pthread_join(t, NULL);\n", "    pthread_join(t, NULL);\n"),
    mistake("cancel over before the join", "    pthread_join(t, NULL);\n    dac_guard_cancel(0);\n", "    dac_guard_cancel(0);\n    pthread_join(t, NULL);\n"),
])

in_file("player/daemon/audio/sfx.c", "audio", mistakes=[
    mistake("refused sound stays in the ring", "        if (g_sfx && !atomic_load_explicit(&g_idle_stop, memory_order_acquire))\n            sfx_shm_discard(g_sfx);\n", ""),
    mistake("preempted sound thrown away", "if (g_sfx && !atomic_load_explicit(&g_idle_stop, memory_order_acquire))", "if (g_sfx)"),
    mistake("preempt does not cancel", "if (join_it) output_thread_join(th);", "if (join_it) pthread_join(th, NULL);"),
])

in_file("player/daemon/audio/jack.c", "audio", mistakes=[
    mistake("asks although refused", "if (!dac_guard_codec_enter()) return -1;", "(void)dac_guard_codec_enter();"),
    mistake("codec never left", "    dac_guard_codec_leave();\n", ""),
    mistake("guard passed by", "#define ctl_read_enum ctl_read_enum_guarded\n", ""),
    mistake("refused counts as read", "if (!dac_guard_codec_enter()) return -1;", "if (!dac_guard_codec_enter()) return 0;", same="the value stays -1, which is no position of the switch"),
])

in_file("player/daemon/audio/jack.c", "jack", mistakes=[
    mistake("no raw code is of the 4.4 mm jack", "(!MUSICOS_FEATURE_BALANCED && ((raw) == 3 || (raw) == 4))", "0"),
    mistake("only raw 3 is of the 4.4 mm jack", "((raw) == 3 || (raw) == 4)", "((raw) == 3)"),
    mistake("only raw 4 is of the 4.4 mm jack", "((raw) == 3 || (raw) == 4)", "((raw) == 4)"),
    mistake("host ports made from a 4.4 mm code", "if (raw < 0 || RAW_OF_BTL(raw)) return -1;", "if (raw < 0) return -1;"),
    mistake("4.4 mm status counts without balanced", "        if (!MUSICOS_FEATURE_BALANCED) ports.btl = JACK_BTL_NONE;\n", ""),
    mistake("route from a 4.4 mm code", "if (raw < 0 || RAW_OF_BTL(raw)) return JACK_ROUTE_UNKNOWN;", "if (raw < 0) return JACK_ROUTE_UNKNOWN;"),
    mistake("a 4.4 mm code means no jack", "if (raw < 0 || RAW_OF_BTL(raw)) return JACK_ROUTE_UNKNOWN;", "if (raw < 0 || RAW_OF_BTL(raw)) return JACK_ROUTE_NONE;"),
])

in_file("player/daemon/audio/jack.c", "audio", mistakes=[
    mistake("asks about the 4.4 mm jack without balanced", "#if MUSICOS_FEATURE_BALANCED\n", "#if 1\n"),
])

in_file("player/daemon/audio/volume.c", "audio", mistakes=[
    mistake("balanced calibration without balanced", "audio_high_gain(), MUSICOS_FEATURE_BALANCED && ", "audio_high_gain(), ", same="nothing asks for the calibration without MUSICOS_FEATURE_HIGH_GAIN"),
    mistake("balanced gain step without balanced", "int btl = MUSICOS_FEATURE_BALANCED && ", "int btl = "),
    mistake("starts at 42", "int g_volume = MUSICOS_VOLUME_START;", "int g_volume = 42;"),
    mistake("volume has no upper limit", "    if (v > MUSICOS_VOLUME_MAX) return MUSICOS_VOLUME_MAX;\n", ""),
    mistake("volume ends at 120", "if (v > MUSICOS_VOLUME_MAX) return MUSICOS_VOLUME_MAX;", "if (v > 120) return 120;"),
    mistake("EQ trim may make it louder", "    if (db > 0.0) db = 0.0;     /* a trim may only make it quieter */\n", ""),
    mistake("calibration curve without high gain", "MUSICOS_FEATURE_HIGH_GAIN && in->hw_volume", "in->hw_volume"),
    mistake("calibration ready without high gain", "    if (!MUSICOS_FEATURE_HIGH_GAIN) return 0;\n", ""),
    mistake("raw step without high gain", "    if (!MUSICOS_FEATURE_HIGH_GAIN && raw >= 0) return -1;\n", ""),
    mistake("raw step cannot be left without high gain", "!MUSICOS_FEATURE_HIGH_GAIN && raw >= 0", "!MUSICOS_FEATURE_HIGH_GAIN"),
])

in_file("player/daemon/audio/volume_state.c", "audio", mistakes=[
    mistake("saved volume counts behind the guard", "            if (MUSICOS_FEATURE_DAC_GUARD) continue;    /* starts with the default */\n", ""),
])

in_file("player/daemon/audio/volume_state.h", "audio", mistakes=[
    mistake("default 42 behind the guard", "#define VOLUME_STATE_DEFAULT MUSICOS_VOLUME_START", "#define VOLUME_STATE_DEFAULT 42"),
])

in_file("player/daemon/audio/audio_settings.c", "audio", mistakes=[
    mistake("saved high gain counts", "if (MUSICOS_FEATURE_HIGH_GAIN && end != value", "if (end != value"),
    mistake("high gain may be set", "    if (!MUSICOS_FEATURE_HIGH_GAIN && on) return -1;\n", ""),
    mistake("high gain cannot even be turned off", "!MUSICOS_FEATURE_HIGH_GAIN && on", "!MUSICOS_FEATURE_HIGH_GAIN"),
])

in_file("player/daemon/core/route.c", "audio", mistakes=[
    mistake("core has no upper limit", "    if (value > MUSICOS_VOLUME_MAX) value = MUSICOS_VOLUME_MAX;\n", ""),
    mistake("core ends at 120", "if (value > MUSICOS_VOLUME_MAX) value = MUSICOS_VOLUME_MAX;", "if (value > 120) value = 120;"),
])

in_file("player/shared/platform.h", "audio", mistakes=[
    mistake("limit 41 behind the guard", "#define MUSICOS_VOLUME_MAX          40", "#define MUSICOS_VOLUME_MAX          41"),
    mistake("start 6 behind the guard", "#define MUSICOS_VOLUME_START        5\n", "#define MUSICOS_VOLUME_START        6\n"),
])

in_file("player/daemon/usbdac/stub.c", "audio", mistakes=[
    mistake("USB DAC text of the desktop build", 'MUSICOS_FEATURE_DAC_GUARD ? "@i18n:UAC_NONE" : "@i18n:UAC_STUB"', '"@i18n:UAC_STUB"'),
])

in_file("player/frontends/classic/classic_lists.c", "classic", mistakes=[
    mistake("rows not moved without high gain", "#define settings_row(row) ((row) >= 3 ? (row) + 1 : (row))", "#define settings_row(row) (row)"),
    mistake("rows moved from the fifth on", "((row) >= 3 ? (row) + 1 : (row))", "((row) >= 4 ? (row) + 1 : (row))"),
    mistake("nine rows without high gain", "return MUSICOS_FEATURE_HIGH_GAIN ? 9 : 8;", "return 9;"),
    mistake("row text of another setting", "        row = settings_row(row);\n", ""),
    mistake("click reaches another setting", "activate_settings(app, settings_row(row), now_ms);", "activate_settings(app, row, now_ms);"),
])

in_file("player/frontends/lvgl/settings/page_sound.c", "pages", mistakes=[
    mistake("high gain row although left out", everywhere("#if MUSICOS_FEATURE_HIGH_GAIN", "#if 1")),
])

in_file("player/daemon/core/settings_defaults.c", "rpc", mistakes=[
    mistake("high gain setting although left out", everywhere("#if MUSICOS_FEATURE_HIGH_GAIN", "#if 1")),
])

in_file("player/daemon/audio/audio.c", "audio", mistakes=[
    mistake("mix session although guarded", "if (!spec || MUSICOS_FEATURE_DAC_GUARD) return -1;", "if (!spec) return -1;"),
    mistake("stop does not cancel", "output_thread_join(g_eng.wr_thread)", "pthread_join(g_eng.wr_thread, NULL)"),
])

in_file("player/daemon/core/playback.c", "audio", mistakes=[
    mistake("general output error text", "#define OUTPUT_ERROR_TEXT dac_guard_message()", "#define OUTPUT_ERROR_TEXT \"@i18n:PLAY_OUT_INTERRUPTED\""),
    mistake("still playing after an output error", "            core->playback.playing = 0;\n            LOG_I(\"audio\", \"output error", "            LOG_I(\"audio\", \"output error"),
    mistake("output error not told", "            toast(core, OUTPUT_ERROR_TEXT);\n", ""),
    mistake("goes on after an output error", "        }\n        return;\n    }\n\n    char changed[", "        }\n    }\n\n    char changed["),
])

in_file("player/daemon/eq/eq_backend.c", "source", mistakes=[
    mistake("equaliser writes past the guard", "#elif !MUSICOS_FEATURE_DAC_GUARD   /* otherwise only dac_guard.c writes there */", "#else"),
])

in_file("player/Makefile", "source", mistakes=[
    mistake("USB DAC built for A55", "NOT_IN_A55   := daemon/btsink/% daemon/usbdac/%", "NOT_IN_A55   := daemon/btsink/%"),
    mistake("Bluetooth sink built for A55", "NOT_IN_A55   := daemon/btsink/% daemon/usbdac/%", "NOT_IN_A55   := daemon/usbdac/%"),
    mistake("guard not built for A55", "A55_CORESRCS := daemon/audio/dac_guard.c ", "A55_CORESRCS := "),
])

in_file("player/daemon/audio/volume.c", "source", mistakes=[
    mistake("runs amixer past the guard", "static VolumeCalRoute current_cal_route(void) {\n", "static VolumeCalRoute current_cal_route(void) {\n    (void)system(\"amixer -c 0 sset 'output device' headphone\");\n"),
])

in_file("player/daemon/audio/dac_clock.h", "guard", mistakes=[
    mistake("no look forwards", "if (lo > atomic_load(&g_awake_mark[i].hi) + CLOCK_SLACK_NS ||\n            hi", "if (hi"),
    mistake("no look back", " ||\n            hi < atomic_load(&g_awake_mark[i].lo) - CLOCK_SLACK_NS)", ")"),
    mistake("no slack", "#define CLOCK_SLACK_NS 5000000", "#define CLOCK_SLACK_NS 0"),
    mistake("slack of 5 s", "#define CLOCK_SLACK_NS 5000000", "#define CLOCK_SLACK_NS 5000000000"),
    mistake("never slept", "            return 1;\n    }\n    return 0;", "            return 0;\n    }\n    return 0;"),
    mistake("always slept", "            return 1;\n    }\n    return 0;", "            return 1;\n    }\n    return 1;"),
    mistake("ranges taken for points", "atomic_load(&g_awake_mark[i].hi) + CLOCK_SLACK_NS", "atomic_load(&g_awake_mark[i].lo) + CLOCK_SLACK_NS"),
    mistake("both monotonic readings before the clock", "int64_t before = clock_ns(CLOCK_MONOTONIC), t = clock_ns(id);\n    *lo = t - clock_ns(CLOCK_MONOTONIC);", "int64_t before = clock_ns(CLOCK_MONOTONIC), after = clock_ns(CLOCK_MONOTONIC), t = clock_ns(id);\n    *lo = t - after;"),
    mistake("both monotonic readings after the clock", "int64_t before = clock_ns(CLOCK_MONOTONIC), t = clock_ns(id);\n    *lo = t - clock_ns(CLOCK_MONOTONIC);", "int64_t t = clock_ns(id), before = clock_ns(CLOCK_MONOTONIC);\n    *lo = t - clock_ns(CLOCK_MONOTONIC);"),
    mistake("mark not stored", "        atomic_store(&g_awake_mark[i].lo, lo);\n        atomic_store(&g_awake_mark[i].hi, hi);\n", "        (void)lo; (void)hi;\n"),
    mistake("only the first clock marked", "static void sleep_mark(void) {\n    for (size_t i = 0; i < CLOCKS; i++)", "static void sleep_mark(void) {\n    for (size_t i = 0; i < 1; i++)"),
    mistake("only the first clock looked at", "static int slept(void) {\n    for (size_t i = 0; i < CLOCKS; i++)", "static int slept(void) {\n    for (size_t i = 0; i < 1; i++)"),
    mistake("no wall clock", "    CLOCK_REALTIME,\n", ""),
])

in_file("player/daemon/audio/dac_guard.c", "guard", mistakes=[
    mistake("a sum of zeros counts", "memcmp(t->sums[i], none, sizeof(none)) != 0 &&\n                      ", "", same="no table has a sum of zeros"),
    mistake("sum not compared", "memcmp(t->sums[i], sum, sizeof(sum)) == 0;", "1;"),
    mistake("only the first half of the sum", "memcmp(t->sums[i], sum, sizeof(sum)) == 0;", "memcmp(t->sums[i], sum, 1) == 0;", same="needs a table with the same first byte of the sum"),
    mistake("only the first sum of the list", "i < t->nsums; i++", "i < 1; i++"),
    mistake("size of the file not checked", "st.st_size == (off_t)t->size && (buf", "(buf"),
    mistake("waits for a pipe instead of the file", "O_RDONLY | O_CLOEXEC | O_NONBLOCK", "O_RDONLY | O_CLOEXEC"),
    mistake("wrong table used all the same", "    if (ok) return buf;\n", "    if (buf) return buf;\n"),
    mistake("no volume table: goes on", "if (!buf[0]) (void)refuse(\"no verified volume table\");", "if (!buf[0]) rc = 0;"),
    mistake("no tone table: goes on", "else if (!buf[1]) (void)refuse(\"no verified tone table\");", "else if (!buf[1]) rc = 0;"),
    mistake("files of the daemon stay open", "        if (fd != out) close(fd);\n", "        (void)out;\n"),
    mistake("second table after the first failed", "i < TABLES && !r.wrong && !r.locked", "i < TABLES && !r.locked", same="r.wrong stays 1, and it is a table that was checked"),
    mistake("second table after half of the first", "i < TABLES && !r.wrong && !r.locked", "i < TABLES && !r.wrong"),
    mistake("only one table written", "for (int i = 0; i < TABLES && !r.wrong", "for (int i = 0; i < 1 && !r.wrong"),
    mistake("no such file in /proc ignored", "if (fd < 0) { r.wrong = 1; break; }", "if (fd < 0) continue;"),
    mistake("error of the write ignored", "        if (n < 0) r.wrong = 1;\n", "        if (n < 0) r.wrong = 0;\n"),
    mistake("half a table counts", "r.locked = 1;\n        close(fd);", "r.wrong = 0;\n        close(fd);"),
    mistake("half a table is only wrong", "r.locked = 1;\n        close(fd);", "r.wrong = 1;\n        close(fd);"),
    mistake("mark removed after half a table", "if (!r.locked) unlink(DAC_GUARD_MARK);", "unlink(DAC_GUARD_MARK);"),
    mistake("mark stays", "if (!r.locked) unlink(DAC_GUARD_MARK);", ""),
    mistake("waits for ever", "if (now_ms() < g_deadline) return 1;", "return 1;"),
    mistake("does not wait at all", "if (now_ms() < g_deadline) return 1;", ""),
    mistake("no answer is not stuck", "return 1;\n        g_stuck = 1;", "return 1;\n        r.wrong = 1;"),
    mistake("half a table is not stuck", "|| r.locked) {", ") {"),
    mistake("still busy after the tables", "    g_pipe = -1;\n    g_busy = 0;", "    g_pipe = -1;"),
    mistake("table not taken: goes on", "return g_stuck || r.wrong ? -1 : 0;", "return g_stuck ? -1 : 0;"),
    mistake("count: below 0", "while ((on || n > 0) && !atomic", "while (!atomic"),
    mistake("count: never down", "on ? n + 1 : n - 1", "on ? n + 1 : n"),
    mistake("count: no count", "on ? n + 1 : n - 1", "on ? 1 : 0"),
    mistake("message: always the general one", "if (!why[0] || strstr(why, \"slept\")) return", "return"),
    mistake("message: stuck not told", "    if (strstr(why, \"stuck\")) return \"@i18n:DAC_STUCK\";\n", ""),
    mistake("message: no table not told", "strstr(why, \"no verified\") ? ", "0 ? "),
    mistake("cancel ignored while a table is written", "        if (atomic_load(&g_cancel)) return -2;\n", ""),
    mistake("others inherit the pipe", change(("return pipe2(p, O_CLOEXEC);", "return pipe2(p, 0);"), ("    (void)fcntl(p[0], F_SETFD, FD_CLOEXEC);\n", ""))),
    mistake("no mark", "    if (mark < 0) return -1;\n    close(mark);\n", "    if (mark >= 0) { close(mark); unlink(DAC_GUARD_MARK); }\n"),
    mistake("mark stays when there is no pipe", "!= 0) { unlink(DAC_GUARD_MARK); return -1; }", "!= 0) return -1;"),
    mistake("waits for the writer", "        pid_t writer = fork();\n", "        pid_t writer = 0;\n"),
    mistake("the pipe blocks", "    (void)fcntl(p[0], F_SETFL, O_NONBLOCK);\n", ""),
    mistake("does not wait for its own last table", "    if (table_wait() == -2) return refuse(\"cancelled\");\n", "",
            same="the mark is there just as long, and output_off() looks at the result"),
    mistake("mark of an older daemon ignored", "!stuck() && marked(); usleep(5000)", "0; usleep(5000)"),
    mistake("waits again although it is stuck", "!stuck() && marked(); usleep(5000)", "marked(); usleep(5000)"),
    mistake("cancel ignored while a mark is there", "        if (atomic_load(&g_cancel)) return refuse(\"cancelled\");\n", ""),
    mistake("never comes back from an old mark", "        pthread_mutex_unlock(&g_codec_mu);\n        break;\n", "        pthread_mutex_unlock(&g_codec_mu);\n        continue;\n", same="the loop asks stuck() as well"),
    mistake("an old mark is not stuck", "        g_stuck = 1;\n        pthread_mutex_unlock(&g_codec_mu);\n        break;", "        pthread_mutex_unlock(&g_codec_mu);\n        break;"),
    mistake("neither stuck nor back: the mistake of ead6f45", change(("!stuck() && marked(); usleep(5000)", "marked(); usleep(5000)"), ("        pthread_mutex_unlock(&g_codec_mu);\n        break;\n", "        pthread_mutex_unlock(&g_codec_mu);\n"))),
    mistake("stuck: goes on", "return stuck() ? refuse(\"the codec is stuck\") : 0;", "return 0;", same="output_off() may not ask a stuck codec either"),
    mistake("others may ask while a table is written", "    g_busy = 1;\n", ""),
    mistake("writes while somebody asks", "    if (!alone) return refuse(\"codec busy\");\n", ""),
    mistake("does not wait for who asks", "while (g_users > 0 && now_ms() < end", "while (0 && now_ms() < end"),
    mistake("waits for ever for who asks", "while (g_users > 0 && now_ms() < end && ", "while (g_users > 0 && "),
    mistake("cancel ignored while somebody asks", "now_ms() < end && !atomic_load(&g_cancel)", "now_ms() < end"),
    mistake("busy for ever after somebody asked", "    if (!alone) g_busy = 0;\n", ""),
    mistake("busy for ever after a failed start", "    if (table_start(buf) != 0) {\n        pthread_mutex_lock(&g_codec_mu);\n        g_busy = 0;\n", "    if (table_start(buf) != 0) {\n        pthread_mutex_lock(&g_codec_mu);\n"),
    mistake("failed start ignored", "return refuse(\"cannot start writing the tables\");", "return 0;"),
    mistake("tables not taken ignored", "return rc == 0 ? 0 : refuse(\"the codec did not take the tables\");", "return 0;"),
    mistake("nobody notices that the tables are done", "    if (g_pipe >= 0) (void)table_poll();\n", ""),
    mistake("asks a stuck codec", "int ok = !g_stuck && !g_busy && !marked();", "int ok = !g_busy && !marked();"),
    mistake("asks a busy codec", "int ok = !g_stuck && !g_busy && !marked();", "int ok = !g_stuck && !marked();"),
    mistake("asks although an older daemon left a mark", "int ok = !g_stuck && !g_busy && !marked();", "int ok = !g_stuck && !g_busy;"),
    mistake("users not counted", "    if (ok) g_users++;\n", ""),
    mistake("reason: a later one instead of stuck", "    if (stuck()) why = \"the codec is stuck, restart the player\";\n", ""),
    mistake("output line", "\"output device\", \"headphone\", 0", "\"output device\", \"line\", 0"),
    mistake("output fixedline", "\"output device\", \"headphone\", 0", "\"output device\", \"fixedline\", 0"),
    mistake("off is speaker", "\"output device\", \"off\", 0", "\"output device\", \"speaker\", 0"),
    mistake("asleep counts as awake", "\"standby\", NULL, 0", "\"standby\", NULL, 1"),
] + [mistake("setting left out: " + name, "    { \"%s\", %s, 0 },\n" % (name, item), "") for name, item in (
    ("l balance volume", "NULL"), ("r balance volume", "NULL"), ("headphone amp", "\"smaster-se\""),
    ("headphone smaster se gain mode", "\"normal\""), ("headphone smaster btl gain mode", "\"normal\""),
    ("sound effect", "NULL"), ("noise cancel mode", "\"off\""), ("analog input device", "\"off\""),
    ("playback latency", "\"normal\""))] + [
    mistake("high gain", "\"headphone smaster se gain mode\", \"normal\"", "\"headphone smaster se gain mode\", \"high\""),
    mistake("4.4 mm amplifier", "\"smaster-se\"", "\"smaster-btl\""),
    mistake("control with two values", "    if (snd_ctl_elem_info_get_count(info) != 1) return -1;\n", ""),
    mistake("number instead of a list", "    if (*list != (c->item != NULL)) return -1;\n", ""),
    mistake("last item if none fits", "    }\n    return -1;\n}\n\nstatic int control_is", "    }\n    return 0;\n}\n\nstatic int control_is"),
    mistake("error of a read ignored", "    if (snd_ctl_elem_read(g_ctl, v) < 0) return 0;\n", "    if (snd_ctl_elem_read(g_ctl, v) < 0) return 1;\n"),
    mistake("control that is not there is right", "    if (control_find(c, v, &list, &num) != 0) return 0;\n", "    if (control_find(c, v, &list, &num) != 0) return 1;\n"),
    mistake("error of a write ignored", "return snd_ctl_elem_write(g_ctl, v) < 0 ? -1 : 0;", "(void)snd_ctl_elem_write(g_ctl, v);\n    return 0;"),
    mistake("value not read back", "return control_write(c) == 0 && control_is(c) ? 0 : -1;", "return control_write(c) == 0 ? 0 : -1;"),
    mistake("failed volume ignored", "    if (control_set(&c) != 0) return -1;\n    g_step", "    (void)control_set(&c);\n    g_step"),
    mistake("state open while off", "    int rc = -1;\n    atomic_store(&g_state, SILENT);\n", "    int rc = -1;\n"),
    mistake("closes only with mute", change(("    (void)control_set(&k_off);          /* awake: silent from here on */\n", ""), ("    if (control_write(&k_awake) != 0 || control_set(&k_off) != 0) return -1;\n", "    if (control_write(&k_awake) != 0) return -1;\n"), ("    if (control_write(&k_awake) != 0 || !control_is(&k_off)) return -1;\n", "    if (control_write(&k_awake) != 0) return -1;\n"))),
    mistake("closes without mute", change(("    if (control_set(&k_mute) != 0 || volume_set(0) != 0) return -1;\n", "    if (volume_set(0) != 0) return -1;\n"), ("    return control_is(&k_mute) ? 0 : -1;\n", "    return 0;\n"))),
    mistake("failed mute ignored", change(("    if (control_set(&k_mute) != 0 || volume_set(0) != 0) return -1;\n", "    (void)control_set(&k_mute);\n    if (volume_set(0) != 0) return -1;\n"), ("    return control_is(&k_mute) ? 0 : -1;\n", "    (void)control_is(&k_mute);\n    return 0;\n"))),
    mistake("old handle kept", "        snd_ctl_close(g_ctl);\n        g_ctl = NULL;\n", ""),
    mistake("asks without looking whether it may", "    if (!dac_guard_codec_enter()) return -1;\n    for", "    (void)dac_guard_codec_enter();\n    for"),
    mistake("settings not looked at again", "        if (!control_is(&k_fixed[i])) return 0;\n", ""),
    mistake("volume not looked at again", "    return control_is(&volume);", "    return 1 || control_is(&volume);"),
    mistake("switching on: no look before", "    if (!control_is(&k_awake) || !control_is(&k_off) || !controls_good())\n        return -1;\n", ""),
    mistake("switching on: no look after", "    if (!control_is(&k_awake) || !controls_good()) return -1;\n", ""),
    mistake("switching on: sleeps after all", "if (!control_is(&k_awake) || !controls_good()) return -1;", "if (!controls_good()) return -1;", same="a sleeping codec reads \"off\" when headphone was written"),
    mistake("switching on: still muted", "if (control_set(&k_unmute) != 0 || control_set(&k_headphone) != 0)", "if (control_set(&k_headphone) != 0)"),
    mistake("switching on: headphone before unmute", "if (control_set(&k_unmute) != 0 || control_set(&k_headphone) != 0)", "if (control_set(&k_headphone) != 0 || control_set(&k_unmute) != 0)"),
    mistake("volume 0 leaves the output on", "        if (control_set(&k_off) != 0) return -1;\n        g_out_on = 0;\n", "        ;\n"),
    mistake("volume 0: off not checked", "        if (control_set(&k_off) != 0) return -1;\n", "        (void)control_set(&k_off);\n"),
    mistake("volume 0 switches on", "return step > 0 && !g_out_on ? output_on() : 0;", "return !g_out_on ? output_on() : 0;"),
    mistake("stays off after volume 0", "return step > 0 && !g_out_on ? output_on() : 0;", "return 0;"),
    mistake("volume written again and again", "    if (step == g_step && g_out_on == (step > 0)) return 0;\n", ""),
    mistake("prepares an open output", "    if (atomic_load(&g_state) != SILENT) return refuse(\"output already open\");\n", ""),
    mistake("nobody looks for older tables", "    if (tables_idle() != 0) return -1;\n", ""),
    mistake("cannot turn off: goes on", "may not outlive sleep */\n    if (output_off() != 0) return refuse(\"cannot turn the output off\");\n", "may not outlive sleep */\n    (void)output_off();\n"),
    mistake("tables: result ignored", "    if (rc != 0) return -1;\n", ""),
    mistake("settings not written", "rc = control_set(&k_fixed[i]);", "rc = 0;"),
    mistake("volume not written", "if (rc == 0) rc = volume_set(atomic_load(&g_want));", "g_step = atomic_load(&g_want);"),
    mistake("no look before the PCM is opened", "    if (rc == 0 && (!control_is(&k_off) || !controls_good())) rc = -1;\n", "", same="every setting was read back when it was written"),
    mistake("wrong setting: goes on", "        return refuse(\"a control of the codec did not take its value\");\n", "        ;\n"),
    mistake("old reason stays", "    atomic_store(&g_reason, \"\");\n", ""),
    mistake("volume while opening is lost", "    pthread_mutex_unlock(&g_mu);\n    volume_catch_up();\n    return rc;", "    pthread_mutex_unlock(&g_mu);\n    return rc;"),
    mistake("volume from two threads is lost", "        if (want == atomic_load(&g_want)) break;\n", "        break;\n"),
    mistake("volume error ignored", "if (rc != 0 && atomic_load(&g_state) == OPEN) {", "if (0 && rc != 0 && atomic_load(&g_state) == OPEN) {"),
    mistake("volume waits for the tables", "pthread_mutex_trylock(&g_mu) == 0", "pthread_mutex_lock(&g_mu) == 0"),
    mistake("volume while nothing is open", "    while (atomic_load(&g_state) == OPEN && pthread", "    while (pthread", same="looked at again with the lock"),
    mistake("opens without prepare()", "if (atomic_load(&g_state) == ARMED && !late && dac_guard_codec_enter()) {", "if (!late && dac_guard_codec_enter()) {"),
    mistake("no look after hw_params", "        if (control_is(&k_awake) && control_is(&k_off) && controls_good())\n            rc", "            rc"),
    mistake("after hw_params: asleep is fine", "if (control_is(&k_awake) && control_is(&k_off) && controls_good())\n            rc", "if (control_is(&k_off) && controls_good())\n            rc"),
    mistake("after hw_params: on is fine", "if (control_is(&k_awake) && control_is(&k_off) && controls_good())\n            rc", "if (control_is(&k_awake) && controls_good())\n            rc"),
    mistake("changed: the output stays as it is", "        (void)output_off();\n        (void)refuse(late ?", "        (void)refuse(late ?"),
    mistake("close does nothing", "void dac_guard_close(void) {\n    pthread_mutex_lock(&g_mu);\n    (void)silence();\n", "void dac_guard_close(void) {\n    pthread_mutex_lock(&g_mu);\n"),
    mistake("close: failure not said", "if (output_off() != 0) return refuse(\"cannot turn the output off\");\n    if (late)", "if (output_off() != 0) return -1;\n    if (late)"),
    mistake("volume below 0", "    if (step < 0) step = 0;\n", ""),
    mistake("volume above the limit", "    if (step > MUSICOS_VOLUME_MAX) step = MUSICOS_VOLUME_MAX;\n", ""),
    mistake("limit of 120 behind the guard", "    if (step > MUSICOS_VOLUME_MAX) step = MUSICOS_VOLUME_MAX;\n", "    if (step > 120) step = 120;\n"),
    mistake("closing: no first off", "    (void)control_set(&k_off);          /* awake: silent from here on */\n", ""),
    mistake("closing: volume stays", "    if (control_set(&k_mute) != 0 || volume_set(0) != 0) return -1;\n", "    if (control_set(&k_mute) != 0) return -1;\n"),
    mistake("closing: error of volume 0 ignored", "    if (control_set(&k_mute) != 0 || volume_set(0) != 0) return -1;\n", "    if (control_set(&k_mute) != 0) return -1;\n    (void)volume_set(0);\n"),
    mistake("closing: no first standby", "    if (control_write(&k_awake) != 0 || control_set(&k_off) != 0) return -1;\n", "    if (control_set(&k_off) != 0) return -1;\n"),
    mistake("closing: error of the first standby ignored", "    if (control_write(&k_awake) != 0 || control_set(&k_off) != 0) return -1;\n", "    (void)control_write(&k_awake);\n    if (control_set(&k_off) != 0) return -1;\n", same="the second standby and the look at off after it decide"),
    mistake("closing: no second off", "    if (control_write(&k_awake) != 0 || control_set(&k_off) != 0) return -1;\n", "    if (control_write(&k_awake) != 0) return -1;\n"),
    mistake("closing: error of the second off ignored", "    if (control_write(&k_awake) != 0 || control_set(&k_off) != 0) return -1;\n", "    if (control_write(&k_awake) != 0) return -1;\n    (void)control_set(&k_off);\n"),
    mistake("closing: no second standby", "    if (control_write(&k_awake) != 0 || !control_is(&k_off)) return -1;\n", "    if (!control_is(&k_off)) return -1;\n"),
    mistake("closing: error of the second standby ignored", "    if (control_write(&k_awake) != 0 || !control_is(&k_off)) return -1;\n", "    (void)control_write(&k_awake);\n    if (!control_is(&k_off)) return -1;\n"),
    mistake("closing: no last look at off", "    if (control_write(&k_awake) != 0 || !control_is(&k_off)) return -1;\n", "    if (control_write(&k_awake) != 0) return -1;\n"),
    mistake("closing: no last look at mute", "    return control_is(&k_mute) ? 0 : -1;\n", "    return 0;\n"),
    mistake("closing: standby before mute and volume", "    if (control_set(&k_mute) != 0 || volume_set(0) != 0) return -1;\n    if (control_write(&k_awake) != 0 || control_set(&k_off) != 0) return -1;\n", "    if (control_write(&k_awake) != 0) return -1;\n    if (control_set(&k_mute) != 0 || volume_set(0) != 0) return -1;\n    if (control_set(&k_off) != 0) return -1;\n"),
    mistake("closing: always a success", "rc = off_once();", "rc = (off_once(), 0);"),
    mistake("closing: one attempt", "i < 2 && rc != 0", "i < 1 && rc != 0"),
    mistake("closing: three attempts", "i < 2 && rc != 0", "i < 3 && rc != 0"),
    mistake("output counts as on after closing", "    atomic_store(&g_state, SILENT);\n    g_out_on = 0;\n", "    atomic_store(&g_state, SILENT);\n"),
    mistake("closing: codec never left", "    dac_guard_codec_leave();\n    return rc;\n", "    return rc;\n"),
    mistake("closing: no second attempt after a failure", "        g_ctl = NULL;\n    }\n", "        g_ctl = NULL;\n        break;\n    }\n"),
    mistake("closing: no handle returns without leave", "if (!g_ctl) continue;", "if (!g_ctl) return -1;"),
    mistake("never late when closing", "int late = atomic_load(&g_state) == OPEN && slept();", "int late = 0;"),
    mistake("late also when not open", "int late = atomic_load(&g_state) == OPEN && slept();", "int late = slept();"),
    mistake("output that stays on counts as off", "if (output_off() != 0) return refuse(\"cannot turn the output off\");\n    if (late)", "(void)output_off();\n    if (late)"),
    mistake("sleep not said", "    if (late) (void)refuse(\"the device slept\");\n", "    (void)late;\n"),
    mistake("sleep not marked", "    sleep_mark();       /* before the tables: they may not outlive sleep */\n", ""),
    mistake("sleep marked after the tables", change(("    sleep_mark();       /* before the tables: they may not outlive sleep */\n", ""), ("    if (!dac_guard_codec_enter()) return refuse(\"codec busy\");\n    for (size_t i", "    sleep_mark();\n    if (!dac_guard_codec_enter()) return refuse(\"codec busy\");\n    for (size_t i"))),
    mistake("unmute: never late", "int late = slept();\n    if", "int late = 0;\n    if"),
    mistake("unmute after sleep opens", "ARMED && !late && dac_guard", "ARMED && dac_guard"),
    mistake("unmute: sleep not the reason", "(void)refuse(late ? \"the device slept\" : \"the codec changed while the output was opened\");", "(void)late;\n        (void)refuse(\"the codec changed while the output was opened\");"),
    mistake("volume: sleep not seen", "if (slept()) {", "if (0) {"),
    mistake("volume after sleep: stays open", "                (void)silence();\n            } else if", "                ;\n            } else if"),
    mistake("volume error after closing said again", "if (rc != 0 && atomic_load(&g_state) == OPEN) {", "if (rc != 0) {"),
    mistake("poll does nothing", "if (dac_guard_ok() || atomic_load(&g_state) != OPEN) return;", "return;"),
    mistake("poll waits for the lock", "if (pthread_mutex_trylock(&g_mu) != 0) return;", "pthread_mutex_lock(&g_mu);"),
    mistake("poll: no second look at sleep", "if (atomic_load(&g_state) == OPEN && slept()) (void)silence();", "if (atomic_load(&g_state) == OPEN) (void)silence();"),
    mistake("poll also when not open", "if (dac_guard_ok() || atomic_load(&g_state) != OPEN) return;", "if (dac_guard_ok()) return;", same="looked at again with the lock"),
    mistake("good although slept", "== OPEN && !slept(); }", "== OPEN; }"),
    mistake("good although not open", "return atomic_load(&g_state) == OPEN && !slept(); }", "return !slept(); }"),
    mistake("suspend does not cancel", "    dac_guard_cancel(1);\n    pthread_mutex_lock(&g_mu);\n    dac_guard_cancel(0);\n", "    pthread_mutex_lock(&g_mu);\n"),
    mistake("suspend leaves the cancel raised", "    dac_guard_cancel(1);\n    pthread_mutex_lock(&g_mu);\n    dac_guard_cancel(0);\n", "    dac_guard_cancel(1);\n    pthread_mutex_lock(&g_mu);\n"),
    mistake("suspend: cancel over before the lock", "    dac_guard_cancel(1);\n    pthread_mutex_lock(&g_mu);\n    dac_guard_cancel(0);\n", "    dac_guard_cancel(1);\n    dac_guard_cancel(0);\n    pthread_mutex_lock(&g_mu);\n"),
    mistake("suspend does not wait for the tables", "DAC_GUARD_TIMEOUT_MS / 5; now_ms() < end;", "DAC_GUARD_TIMEOUT_MS / 5; 0 && now_ms() < end;"),
    mistake("suspend waits for a stuck codec", "            if (stuck()) break;\n", ""),
    mistake("suspend waits for ever", "DAC_GUARD_TIMEOUT_MS / 5; now_ms() < end;", "DAC_GUARD_TIMEOUT_MS / 5; end != 0;"),
    mistake("suspend: codec never left", "        dac_guard_codec_leave();\n        break;\n    }\n", "        break;\n    }\n"),
    mistake("suspend always succeeds", "    int rc = silence();\n    pthread_mutex_unlock(&g_mu);\n    return rc;\n", "    int rc = silence();\n    pthread_mutex_unlock(&g_mu);\n    return rc * 0;\n"),
    mistake("suspend does not close", "    int rc = silence();\n    pthread_mutex_unlock(&g_mu);\n    return rc;\n", "    int rc = 0;\n    pthread_mutex_unlock(&g_mu);\n    return rc;\n"),
    mistake("suspend hardly waits", "DAC_GUARD_TIMEOUT_MS / 5;", "DAC_GUARD_TIMEOUT_MS / 5000;"),
    mistake("start: no time for the old table", "    if (marked()) g_old_deadline = now_ms() + DAC_GUARD_TIMEOUT_MS;\n", ""),
    mistake("start: time for an old table without a mark", "if (marked()) g_old_deadline = now_ms() + DAC_GUARD_TIMEOUT_MS;", "g_old_deadline = now_ms() + DAC_GUARD_TIMEOUT_MS;", same="later only its own table leaves a mark, and then g_busy is set"),
    mistake("start does not close", "    pthread_mutex_unlock(&g_codec_mu);\n    dac_guard_close();\n", "    pthread_mutex_unlock(&g_codec_mu);\n"),
    mistake("old table never stuck", "    if (g_old_deadline && !g_busy && marked() && now_ms() >= g_old_deadline) g_stuck = 1;\n", ""),
    mistake("own table counts as an old one", "g_old_deadline && !g_busy && ", "g_old_deadline && "),
    mistake("old table stuck without a mark", "!g_busy && marked() && now_ms", "!g_busy && now_ms"),
    mistake("old table stuck at once", "marked() && now_ms() >= g_old_deadline)", "marked())"),
    mistake("never says stuck", "    if (!dac_guard_codec_enter()) return stuck();\n    dac_guard_codec_leave();\n    return 0;\n", "    return 0;\n"),
    mistake("asking whether stuck: codec never left", "    if (!dac_guard_codec_enter()) return stuck();\n    dac_guard_codec_leave();\n    return 0;\n", "    if (!dac_guard_codec_enter()) return stuck();\n    return 0;\n"),
    mistake("stuck without a look at the codec", "    if (!dac_guard_codec_enter()) return stuck();\n    dac_guard_codec_leave();\n    return 0;\n", "    return stuck();\n"),
    mistake("message: sleep not told", "if (!why[0] || strstr(why, \"slept\")) return", "if (!why[0]) return"),
])

def guard_after_radios(text):
    """The DAC guard in ph_prepare_suspend only after Wi-Fi and hci0 are down."""
    begin = text.index("#if MUSICOS_FEATURE_DAC_GUARD\n    /* Before Wi-Fi")
    end = text.index("#endif\n", begin) + len("#endif\n")
    block, text = text[begin:end], text[:begin] + text[end:]
    after = "        d->bt_hci_down = 1;\n"
    assert text.count(after) == 1
    return text.replace(after, after + block)


in_file("player/daemon/core/daemon_power.c", "audio", mistakes=[
    mistake("suspend: guard not asked", "if (dac_guard_suspend() != 0) {", "if (0) {"),
    mistake("suspend: refusal ignored", "              dac_guard_reason());\n        return 1;\n", "              dac_guard_reason());\n"),
    mistake("suspend: refusal counts as ready", "              dac_guard_reason());\n        return 1;\n", "              dac_guard_reason());\n        return 0;\n"),
    mistake("suspend: music not stopped first", "    core_suspend_audio(&d->core);\n    if (dac_guard_suspend", "    if (dac_guard_suspend"),
    mistake("suspend: sounds not preempted first", "    audio_sfx_idle_preempt();\n    audio_sfx_discard();\n    core_suspend_audio(&d->core);\n    if (dac_guard_suspend", "    audio_sfx_discard();\n    core_suspend_audio(&d->core);\n    if (dac_guard_suspend"),
    mistake("suspend: sounds not discarded first", "    audio_sfx_idle_preempt();\n    audio_sfx_discard();\n    core_suspend_audio(&d->core);\n    if (dac_guard_suspend", "    audio_sfx_idle_preempt();\n    core_suspend_audio(&d->core);\n    if (dac_guard_suspend"),
    mistake("suspend: music stopped after the guard", change(("    core_suspend_audio(&d->core);\n    if (dac_guard_suspend", "    if (dac_guard_suspend"), ("              dac_guard_reason());\n        return 1;\n    }\n", "              dac_guard_reason());\n        return 1;\n    }\n    core_suspend_audio(&d->core);\n"))),
    mistake("suspend: guard asked after Wi-Fi and hci0 are down", guard_after_radios),
    mistake("stuck codec: no reminder", "if (state == POWER_ACTIVE && was_off && dac_guard_stuck())", "if (0 && state == POWER_ACTIVE && was_off && dac_guard_stuck())"),
    mistake("stuck codec: reminder without the screen off", "state == POWER_ACTIVE && was_off && dac_guard_stuck()", "state == POWER_ACTIVE && dac_guard_stuck()"),
    mistake("stuck codec: reminder after dim too", "was_off = state == POWER_SCREEN_OFF;", "was_off = state != POWER_ACTIVE;"),
    mistake("stuck codec: reminder although not stuck", "was_off && dac_guard_stuck())", "was_off)"),
    mistake("stuck codec: reminder never called", "    stuck_codec_reminder(d, state);\n", "    (void)stuck_codec_reminder;\n"),
])

in_file("player/daemon/musicosd_main.c", "audio", mistakes=[
    mistake("guard not started", "    dac_guard_start();      /* before anything else, also without audio */\n", ""),
    mistake("guard started after the daemon", change(("    dac_guard_start();      /* before anything else, also without audio */\n", ""), ("    if (!d) return 1;\n", "    if (!d) return 1;\n    dac_guard_start();\n"))),
])

in_file("player/daemon/core/daemon_poll.c", "source", mistakes=[
    mistake("nobody looks whether it slept", "    dac_guard_poll();\n", ""),
])

in_file("player/daemon/audio/audio.c", "source", mistakes=[
    mistake("sets the clock", "void audio_set_bt_rate(int rate) {\n", "void audio_set_bt_rate(int rate) {\n    (void)settimeofday(NULL, NULL);\n"),
])

in_file("player/daemon/audio/sha256.c", "guard", mistakes=[
    mistake("wrong constant", "0xc67178f2", "0xc67178f3"),
    mistake("length only up to 55 bytes in one block", "left < 56 ? 64 : 128", "left < 57 ? 64 : 128"),
    mistake("length not counted", "(uint8_t)(bits >> (8 * i))", "0"),
])

in_file("player/daemon/rpc/rpc_power.c", "daemon", mistakes=[
    mistake("interface may be changed", "    if (trial_active()) {", "    if (0) {"),
])

in_file("player/sdk/src/mf_domains.c", "daemon", mistakes=[
    mistake("place of the system unknown", "json_boolv(obj, \"ums_in_menu\", false)", "false"),
    mistake("missing field ums_in_menu keeps the old value", "json_boolv(obj, \"ums_in_menu\", false)", "json_boolv(obj, \"ums_in_menu\", out->ums_in_menu)"),
])

in_file("player/sdk/src/mf_trial.c", "daemon", mistakes=[
    mistake("missing field active means confirmed", "\"active\", true)", "\"active\", false)"),
    mistake("missing field timer_ok means a good counter", "\"timer_ok\", false)", "\"timer_ok\", true)"),
    mistake("missing field left means 0", "json_get(root, \"left\"), -1)", "json_get(root, \"left\"), 0)"),
    mistake("no event for the interface", "    mf__emit_ext(mf, MF_EXT_TRIAL, MF_DIRTY_TRIAL);\n", ""),
    mistake("report turned round", "on ? \"{\\\"on\\\":true}\" : \"{\\\"on\\\":false}\"", "on ? \"{\\\"on\\\":false}\" : \"{\\\"on\\\":true}\""),
])

# The check of what is in the finished image.
in_file("scripts/image-guard.py", "image", mistakes=[
    mistake("MADE: any ending", r're.compile(pattern + r"\Z")', r're.compile(pattern)'),
    mistake("MADE: any hostname", r"etc/(?:hostname|issue|shells)", r"etc/(?:hostname\w*|issue|shells)"),
    mistake("MADE: locale anywhere below", r"usr/lib/locale/[A-Za-z_]+(?:\.utf8|\.UTF-8)/(?:LC_[A-Z]+|LC_MESSAGES/SYS_LC_MESSAGES)", r"usr/lib/locale/.+"),
    mistake("MADE: gconv subfolders", r"[A-Za-z0-9_-]+\.so|gconv-modules", r".+\.so|gconv-modules"),
    mistake("MADE: any buildroot license file", r"manifest\.csv|licenses/.+", r".+"),
    mistake("links not compared", "os.readlink(where) == LINKS[e.path]", "True"),
    mistake("a file instead of a link passes", 'e.kind == "link" and os.readlink(where) == LINKS[e.path]', 'e.kind != "link" or os.readlink(where) == LINKS[e.path]'),
    mistake("services not looked at", 'bad_name(e, who), bad_service(e, allowed)]', 'bad_name(e, who)]'),
    mistake("services: only without an origin", 'bad_service(e, allowed)]', 'why and bad_service(e, allowed)]'),
    mistake("services: only names with S", 'and name not in allowed', 'and name[0] == "S" and name not in allowed'),
    mistake("services: only right in the folder", 'and name not in allowed', 'and "/" not in name and name not in allowed'),
    mistake("services: last part of the name counts", 'and name not in allowed', 'and name.split("/")[-1] not in allowed'),
    mistake("services: start of the name counts", 'and name not in allowed', 'and not name.startswith(tuple(allowed))'),
    mistake("services: in any folder", 'if not folder and name and', 'if name and'),
    mistake("services: list may be empty", 'if "rcS" not in names:', 'if False:'),
    mistake("services: rcS may be missing", 'problems.append(("/etc/init.d/rcS", "is missing"))', 'pass'),
    mistake("S17dac not taken from a55", '"S00b-a55log", "S17dac")', '"S00b-a55log")'),
    mistake("only so allowed also for others", 'guard.DENY_EXT - {"so"}', 'guard.DENY_EXT - {"so", "a"}'),
    mistake("any sound of alsa-utils", r"usr/share/sounds/alsa/[A-Za-z_]+\.wav\Z", r".*\.wav\Z"),
    mistake("sounds of any package", 'who == "alsa-utils" and SOUNDS', "SOUNDS"),
    mistake("Mali allowed", 'r"libmali|fdk-aac', 'r"fdk-aac'),
    mistake("fdk-aac name allowed", 'r"libmali|fdk-aac|', 'r"libmali|'),
    mistake("EGL allowed", r"lib(?:egl|glesv\d\w*)\.so", r"lib(?:glesv\d\w*)\.so"),
    mistake("GLES allowed", r"lib(?:egl|glesv\d\w*)\.so", r"lib(?:egl)\.so"),
    mistake("library names with case", r'\.so", re.I)', r'\.so")'),
    mistake("package mali-blob allowed", '("mali-blob", "sony-adbd", "fdk-aac")', '("sony-adbd", "fdk-aac")'),
    mistake("package sony-adbd allowed", '"mali-blob", "sony-adbd", ', '"mali-blob", '),
    mistake("package fdk-aac allowed", '"sony-adbd", "fdk-aac")', '"sony-adbd")'),
    mistake("option FDK_AAC allowed", "(?:FDK_AAC|", "(?:"),
    mistake("option BLUEZ_ALSA_AAC allowed", "|MUSICOS_BLUEZ_ALSA_AAC", ""),
    mistake("option FFMPEG_NONFREE allowed", "|FFMPEG_NONFREE", ""),
    mistake("option FFMPEG_GPL allowed", "|FFMPEG_GPL", ""),
    mistake("option MALI_BLOB allowed", '|MALI_BLOB|', "|"),
    mistake("option SONY_ADBD allowed", "|SONY_ADBD)", ")"),
    mistake("options anywhere in a line", 'r"^BR2_PACKAGE_', 'r"BR2_PACKAGE_'),
    mistake("options with any ending", '|SONY_ADBD)=y$"', '|SONY_ADBD)=y"'),
    mistake("empty serial number counts", r'serialno=[0-9A-Za-z]")', r'serialno=")'),
    mistake("key header alone in a program", r'\s*[A-Za-z0-9+/=]{40}"', r'"'),
    mistake("key with a header line missed", r"(?:[A-Za-z-]+: [^\n]*\n)*", ""),
    mistake("token gh in a program missed", r'rb"|\bgh[pousr]_[A-Za-z0-9]{36}|', 'rb"|'),
    mistake("token github_pat in a program missed", r'|\bgithub_pat_[A-Za-z0-9_]{40}")', '")'),
    mistake("debugfs exit code ignored", "r.returncode != 0 or said", "said"),
    mistake("debugfs stderr ignored", "r.returncode != 0 or said", "r.returncode != 0"),
    mistake("every line of stderr harmless", "not (harmless and harmless.search(line))", "not harmless"),
    mistake("any file name", "if not NAME.match(name):", "if False:"),
    mistake("fields not counted", "folder is None or len(field) != 8", "folder is None"),
    mistake("an unlisted folder passes", "if next(asked, None) is not None:", "if False:"),
    mistake("an empty image passes", "if not entries:", "if False:"),
    mistake("folders not entered", "                below.append(e.path)\n", "                pass\n"),
    mistake("unpacks into a full folder", "os.path.exists(tree) and os.listdir(tree)", "False"),
    mistake("a file not unpacked passes", "(got is None or got.kind", "got is not None and (got.kind"),
    mistake("kind not compared", "got.kind != e.kind or ", ""),
    mistake("size not compared", ' or e.kind == "file" and got.size != e.size', ""),
    mistake("extra files pass", "    if there:\n", "    if False:\n"),
    mistake("no ext4 magic", r'raw[0x438:0x43a] != b"\x53\xef"', "False", same="debugfs refuses such a file before"),
    mistake("files without a name pass", "inodes - free != first - 1 + named", "False"),
    mistake("raw image not searched for a serial", "SERIAL.search(raw)", "False"),
    mistake("headers anywhere in a sector", "at >= 0 and at % 512", "False"),
    mistake("only the first hit of a header", "                at = raw.find(magic, at + 1)\n", "                at = -1\n"),
    mistake("one sum is enough", "len(sums) < 2", "len(sums) < 1"),
    mistake("no louder sum needed", "len(louder) != 1 or louder[0] in sums", "False"),
    mistake("louder table not refused", "return sums | set(louder)", "return sums"),
    mistake("strange line in the package list", 'if not path.startswith("./"):', "if False:"),
    mistake("empty package list", "if not found:", "if False:"),
    mistake("overlay not compared", "return own if os.path.lexists(own) else None", "return None"),
    mistake("licenses not compared", "own = license_source(e.path[len(LICENSES):])", "own = None"),
    mistake("special files anywhere", 'e.path.startswith("dev/") and stat', "stat"),
    mistake("any special file in /dev", "stat.S_IFMT(e.mode) in (stat.S_IFCHR, stat.S_IFBLK)", "True"),
    mistake("link instead of a repository file", 'e.kind == "file" and read(where) == read(own)', "read(where) == read(own)"),
    mistake("content of repository files not compared", "read(where) == read(own)", "True"),
    mistake("packages come before the repository", "    own = same_as_repository(e.path)\n", "    if e.path in installed:\n        return installed[e.path], None\n    own = same_as_repository(e.path)\n"),
    mistake("unknown origin passes", 'return None, "of unknown origin"', 'return "?", None'),
    mistake("bad library names pass", "DENY_NAME.search(os.path.basename(e.path))", "False"),
    mistake("an empty folder is not judged", 'parts if e.kind == "dir" else parts[:-1]', "parts[:-1]"),
    mistake("bad folders pass", "if d in guard.DENY_DIRS and not (", "if False and not ("),
    mistake("Sony names pass", "guard.DENY_NAME.match(parts[-1])", "False"),
    mistake("extension with case", 'e.path.lower().split("/")', 'e.path.split("/")'),
    mistake("forbidden extensions pass", "ext in DENY_EXT and", "False and"),
    mistake("volume table passes", "hashlib.sha256(data).hexdigest() in tables", "False"),
    mistake("serial number in a file passes", "if SERIAL.search(data):", "if False:"),
    mistake("headers inside binary files pass", "if magic in data:", "if False:"),
    mistake("headers anywhere also in texts", 'if b"\\0" in data:\n        for', 'if True:\n        for'),
    mistake("short program passes", "len(data) < 52 or ", ""),
    mistake("any class and byte order", r'data[4:6] != b"\1\1" or ', ""),
    mistake("any machine", 'struct.unpack_from("<H", data, 18)[0] != ARM', "False"),
    mistake("kernel modules pass", "not in (ET_EXEC, ET_DYN)", "not in (1, ET_EXEC, ET_DYN)"),
    mistake("fdk-aac user passes", "FDK_AAC.search(data)", "False"),
    mistake("FFmpeg without fdk-aac refused", "(?<!--disable-)", ""),
    mistake("any option with fdk-aac passes", "(?<!--disable-)", "(?<!able-)"),
    mistake("folder of OpenSSL refused", ' and not (e.kind == "dir" and e.path == EMPTY_FOLDER)', ""),
    mistake("mkfs.ext4 refused", '\n                                or who == "e2fsprogs" and e.kind == "link" and e.path == MAKES_EXT4', ""),
    mistake("mkfs.ext4 of any package", 'who == "e2fsprogs" and e.kind', "e.kind"),
    mistake("mkfs.ext4 need not be a link", ' and e.kind == "link" and e.path == MAKES_EXT4', " and e.path == MAKES_EXT4"),
    mistake("any link of e2fsprogs", ' and e.path == MAKES_EXT4)', ")"),
    mistake("any path that ends with mkfs.ext4", "e.path == MAKES_EXT4", 'e.path.endswith("mkfs.ext4")'),
    mistake("files in the folder of OpenSSL pass", '(e.kind == "dir" and e.path == EMPTY_FOLDER)', "e.path.startswith(EMPTY_FOLDER)"),
    mistake("folder private allowed anywhere", 'e.kind == "dir" and e.path == EMPTY_FOLDER', 'e.kind == "dir"'),
    mistake("secrets in programs pass", "SECRET_IN_PROGRAM.search(data)", "False"),
    mistake("programs as texts pass", 'None if who not in TEXT_ONLY else "program where only text belongs"', "None"),
    mistake("headers at the start pass", "data[offset:offset + len(magic)] == magic", "False"),
    mistake("secrets in texts pass", "guard.SECRET.search(data)", "False"),
    mistake("binary texts pass", 'who in TEXT_ONLY and b"\\0" in data', "False"),
    mistake("legal-info may be binary", 'TEXT_ONLY = ("post-build", "legal-info")', 'TEXT_ONLY = ("post-build",)'),
    mistake("options not reported", 'problems += [(".config", option) for option in options]', "pass"),
    mistake("packages not reported", "& set(DENY_PACKAGES)", "& set()"),
    mistake("raw image not looked at", "        problems += look_at_image(args.image, entries)\n", ""),
    mistake("blocked ends with 0", "        return 1\n", "        return 0\n"),
    mistake("cannot check ends with 0", "sys.exit(2)", "sys.exit(0)"),
    mistake("any packed file of webd", r"\.(?:html|js|css|svg))\.gz\Z", r"\.\w+)\.gz\Z"),
    mistake("packed files anywhere", '(r"(usr/share/musicos/web/.+', '(r"(usr/share/.+'),
    mistake("packed pages of every package", 'who == "musicos-webd" and PACKED', "PACKED"),
    mistake("packed page not compared", "return None if same else", "return None if True else"),
    mistake("packed page: cut off", " and unpack.eof and", " and"),
    mistake("packed page: something after it", " and not unpack.unused_data", ""),
    mistake("packed page: an error is fine", "        same = False\n", "        same = True\n"),
])

in_file("scripts/kernel-310-check.py", "kernel", mistakes=[
    mistake("kernel 3.11 accepted", "KERNEL = (3, 10, 0)", "KERNEL = (3, 11, 0)"),
    mistake("player not ours", 'OWN = ("musicos-player", "musicos-webd")', 'OWN = ("musicos-webd",)'),
    mistake("webd not ours", 'OWN = ("musicos-player", "musicos-webd")', 'OWN = ("musicos-player",)'),
    mistake("last old call one higher", "LAST, PRIVATE = 379, 0xf0000", "LAST, PRIVATE = 380, 0xf0000"),
    mistake("last old call one lower", "LAST, PRIVATE = 379, 0xf0000", "LAST, PRIVATE = 378, 0xf0000"),
    mistake("private calls count", "LAST, PRIVATE = 379, 0xf0000", "LAST, PRIVATE = 379, 0x100000000"),
    mistake("last old call is new", "if LAST < n < PRIVATE:", "if LAST <= n < PRIVATE:"),
    mistake("first private call is new", "if LAST < n < PRIVATE:", "if LAST < n <= PRIVATE:"),
    mistake("names of calls from 380 shifted", ".split(), 380))", ".split(), 381))"),
    mistake("names of calls from 403 shifted", '.split(), 403))', '.split(), 404))'),
    mistake("function statx forgotten", "pkey_alloc pkey_free statx pidfd_send_signal", "pkey_alloc pkey_free pidfd_send_signal"),
    mistake("function getrandom forgotten", "renameat2 getrandom memfd_create execveat", "renameat2 memfd_create execveat"),
    mistake("function memfd_create forgotten", "getrandom memfd_create execveat", "getrandom execveat"),
    mistake("getentropy forgotten", 'FUNCTIONS.update(getentropy="getrandom", ', "FUNCTIONS.update("),
    mistake("pidfd_spawn forgotten", 'pidfd_spawn="clone3",\n                 ', ""),
    mistake("text without its end", r'rb")\0")', 'rb")")'),
    mistake("texts not searched", "if section.type == arm_elf.SHT_PROGBITS:", "if False:"),
    mistake("texts also in names of symbols", "if section.type == arm_elf.SHT_PROGBITS:", "if True:"),
    mistake("imported functions ignored", 'self.add(FUNCTIONS[name], how + " " + name)', "pass"),
    mistake("text found but not added", 'self.add(FUNCTIONS[name.decode()], "text " + name.decode())', "pass"),
    mistake("number found but not added", 'self.add(number_name(n), "%s %d at 0x%x" % (how, n, address))', "pass"),
    mistake("perhaps not counted", "self.maybe += 1", "pass"),
    mistake("not determined not counted", "self.unclear += 1", "pass"),
    mistake("known not counted", "self.known += 1", "pass"),
    mistake("any None makes a call known", "elif None in values:", "elif values == {None}:"),
    mistake("list: fields not counted", 'len(field) != 6 or not field[5].startswith("/")', 'not field[-1].startswith("/")'),
    mistake("list: any path", ' or not field[5].startswith("/"):', ":"),
    mistake("exceptions: comments read", 'if not line.strip() or line.startswith("#"):', "if not line.strip():"),
    mistake("exceptions: four fields not needed", "if len(field) != 4 or not all(field) or len(where) != 2:", "if not all(field) or len(where) != 2:"),
    mistake("exceptions: empty field passes", "if len(field) != 4 or not all(field) or len(where) != 2:", "if len(field) != 4 or len(where) != 2:"),
    mistake("exceptions: place without a text passes", "or not all(field) or len(where) != 2:\n            raise", "or not all(field):\n            raise"),
    mistake("exceptions: twice passes", "if (field[0], field[1]) in found:", "if False:"),
    mistake("exceptions: missing file passes", "if not os.path.isfile(source) or where[1]", "if os.path.isfile(source) and where[1]"),
    mistake("exceptions: text not looked for", " or where[1] not in read(source).decode():", ":"),
    mistake("started: scripts not read", 'words |= set(WORD.findall(data.decode("latin-1")))', "pass"),
    mistake("started: only init.d is a script", 'data[:2] == b"#!" or ', ""),
    mistake("started: init.d needs #!", ' or path.startswith("/etc/init.d/"):', ":"),
    mistake("started: links not followed", 'if target.startswith("-> "):', "if False:"),
    mistake("started: libraries not followed", "todo += [q for library in p.elf.libraries for q in by_name.get(library, [])]", "pass"),
    mistake("started: busybox not started", ' or p.name == "busybox"]', "]"),
    mistake("started: our programs not started", 'if p.own or p.name == "busybox"]', 'if p.name == "busybox"]'),
    mistake("files of any mode looked at", 'if not mode.startswith("10"):\n            continue', "if False:\n            continue"),
    mistake("damaged file not an error", 'errors.append("%s: cannot be read: %s" % (path, e))', "pass"),
    mistake("an image without our programs passes", "if not any(p.own for p in programs):", "if False:"),
    mistake("program without a kernel passes", 'errors.append("%s: does not say for which kernel it is" % p.path)', "pass"),
    mistake("library without a kernel not listed", "silent.append(p.path)", "pass"),
    mistake("library without a kernel is an error", "            if p.elf.program:\n                errors", "            if True:\n                errors"),
    mistake("newer kernel passes", 'errors.append("%s: made for Linux %s or newer" % (p.path, version(kernel)))', "pass"),
    mistake("same kernel refused", "elif kernel > KERNEL:", "elif kernel >= KERNEL:"),
    mistake("only major and minor compared", "elif kernel > KERNEL:", "elif kernel[:2] > KERNEL[:2]:"),
    mistake("exceptions never used", "used.add((p.name, name))", "pass"),
    mistake("exception for any program", "if (p.name, name) in allowed:", "if name in [n for _, n in allowed]:"),
    mistake("new call of ours passes", 'errors.append("%s: %s is newer than 3.10 (%s)" % (p.path, name, ", ".join(p.new[name][:3])))', "pass"),
    mistake("new calls of others are errors", "        if p.own:\n            for name", "        if True:\n            for name"),
    mistake("unused exception passes", 'errors.append("kernel-310-exceptions.txt: %s does not contain %s" % (program, name))', "pass"),
    mistake("report: unclear not shown", "if always or p.new or p.unclear:", "if always or p.new:"),
    mistake("report: ours only with findings", '[p for p in programs if p.own], True)', '[p for p in programs if p.own])'),
    mistake("report: started and not mixed", "if not p.own and p.path in on_a55])", "if not p.own])"),
    mistake("report: exceptions missing", 'lines += ["%s, %s: %s" % (program, name, allowed[program, name]) for program, name in sorted(used)]', "pass"),
    mistake("errors end with 0", "        return 1\n", "        return 0\n"),
    mistake("cannot check ends with 1", "sys.exit(2)", "sys.exit(1)"),
])

in_file("scripts/kernel-310-exceptions.txt", "kernel", mistakes=[
    mistake("no exception for statx of webd",
            "musicos-webd | statx | scripts/a55-ci-image.sh: rustc-1.99.1-x86_64 | std tries it once more with a null pointer, sees that it is not there and uses stat64 from then on\n", ""),
    mistake("exception for statx read in another Rust", "rustc-1.99.1-x86_64", "rustc-1.99.0-x86_64"),
])

in_file("scripts/arm_elf.py", "kernel", mistakes=[
    mistake("any magic", r'data[:6] != b"\x7fELF\1\1" or ', ""),
    mistake("short file accepted", "len(data) < 52 or ", ""),
    mistake("any machine", " or u16(data, 18) != EM_ARM", ""),
    mistake("damage not caught", "except (struct.error, ValueError, IndexError) as e:", "except (ValueError, IndexError) as e:"),
    mistake("no sections accepted", "if not shoff or not shnum:", "if False:"),
    mistake("NOBITS has data", 'b"" if self.type == 8 else ', ""),
    mistake("needed libraries not read", "self.libraries.append(text(strings, value))", "pass"),
    mistake("every import is weak", '"weak" if info >> 4 == 2 else "import"', '"weak"'),
    mistake("no import is weak", '"weak" if info >> 4 == 2 else "import"', '"import"'),
    mistake("defined symbols are imports", "if where == 0 and name:", "if name:"),
    mistake("program: not by type", "self.type == ET_EXEC or ", ""),
    mistake("program: interpreter not needed", "(PT_INTERP in kinds and not", "(not"),
    mistake("program: libc is one", ' and not any(s.name == ".gnu.version_d" for s in self.sections))', ")"),
    mistake("note not read", "if kind == PT_NOTE:", "if False:"),
    mistake("two sections of a kind accepted", "if len(found) > 1:", "if False:"),
    mistake("note of another kind", 'if kind == 1 and note', 'if kind == 3 and note'),
    mistake("note of another owner", r'== b"GNU\0":', r'!= b"XXX\0":'),
    mistake("another system accepted", "if system != 0:", "if False:"),
    mistake("note body not aligned", "body = at + 12 + (name + 3 & ~3)", "body = at + 12 + name"),
    mistake("svc with a condition missed", r'\x8f\x9f\xaf\xbf\xcf\xdf\xef]', r'\x8f\x9f\xaf\xbf\xcf\xdf]'),
    mistake("only svc always", r'[\x0f\x1f\x2f\x3f\x4f\x5f\x6f\x7f\x8f\x9f\xaf\xbf\xcf\xdf\xef]', r'\xef'),
    mistake("ARM svc at any address", "if (s.addr + m.start()) % 4 == 0:", "if True:"),
    mistake("Thumb svc at any address", "if (s.addr + m.start()) % 2 == 0:", "if True:"),
    mistake("Thumb svc only at 4", "if (s.addr + m.start()) % 2 == 0:", "if (s.addr + m.start()) % 4 == 0:"),
    mistake("no perhaps", '"svc?" if values == {None} else "svc"', '"svc"'),
    mistake("perhaps whenever not determined", '"svc?" if values == {None} else "svc"', '"svc?" if None in values else "svc"',
            same="_thumb never gives a number and None together"),
    mistake("syscall() not looked for", 'if "syscall" in self.imports:', "if False:"),
    mistake("syscall() from ARM missed", "for at in self._arm_calls(s, stubs)]", "for at in []]"),
    mistake("syscall() from Thumb missed", "for at in self._thumb_calls(s, stubs)]", "for at in []]"),
    mistake("syscall() number from r7", "self._arm(s, at, 0)) for at", "self._arm(s, at, 7)) for at"),
    mistake("syscall() number from r7 in Thumb", "self._thumb(s, at, 0)) for at", "self._thumb(s, at, 7)) for at"),
    mistake("syscall through a pointer missed", 'found.append((address, "syscall()", {None}))', "pass"),
    mistake("pointer: only GLOB_DAT", '(R_ARM_ABS32, R_ARM_GLOB_DAT)):', '(R_ARM_GLOB_DAT,)):'),
    mistake("pointer: only ABS32", '(R_ARM_ABS32, R_ARM_GLOB_DAT)):', '(R_ARM_ABS32,)):'),
    mistake("syscall without call sites is nothing", 'found.append((0, "syscall()", {None}))', "pass"),
    mistake("slots of any relocation type", "info & 255 in kinds and ", ""),
    mistake("slots of any symbol", " and self.symbols[info >> 8] == name", ""),
    mistake("stubs in any section", 'if not s.name.startswith(".plt"):', "if False:"),
    mistake("stub: add ip, ip ignored", "address, next_ = address + immediate(u32(s.data, next_)), next_ + 4", "next_ = next_ + 4"),
    mistake("stub: ldr offset ignored", "(address + (u32(s.data, next_) & 0xfff)) & 0xffffffff in slots", "address & 0xffffffff in slots"),
    mistake("stub: slot not compared", "& 0xfff)) & 0xffffffff in slots:", "& 0xfff)) & 0xffffffff:"),
    mistake("stub: no entry from Thumb", "stubs |= {s.addr + at, s.addr + at - 4}", "stubs |= {s.addr + at}"),
    mistake("ARM calls: only bl", "if w & 0x0e000000 == 0x0a000000:", "if w & 0x0f000000 == 0x0b000000:"),
    mistake("ARM calls: no sign", "(w & 0xffffff ^ 0x800000) - 0x800000 << 2", "(w & 0xffffff) << 2"),
    mistake("Thumb calls: conditional form too", " and (b & 0x5000 or not b & 1):", ":"),
    mistake("Thumb calls: only bl", "(b & 0x5000 or not b & 1)", "b & 0x5000 == 0x5000"),
    mistake("Thumb calls: no sign", " - (sign << 24)", ""),
    mistake("Thumb calls: i1 and i2 not turned", "i1, i2 = 1 ^ (b >> 13 & 1) ^ sign, 1 ^ (b >> 11 & 1) ^ sign", "i1, i2 = (b >> 13 & 1), (b >> 11 & 1)"),
    mistake("Thumb calls: blx not aligned", "pc &= ~3                                         # blx", "pass                                             # blx"),
    mistake("constant: only at the start of a section", "s.addr <= address and address + 4", "s.addr == address and address + 4"),
    mistake("ARM: looks one instruction back", "FAR = 48 ", "FAR = 1 "),
    mistake("looks too far back", "FAR = 48 ", "FAR = 480 "),
    mistake("function call clobbers nothing", "CLOBBERED = (0, 1, 2, 3, 12, 14)", "CLOBBERED = ()"),
    mistake("function call keeps r3", "CLOBBERED = (0, 1, 2, 3, 12, 14)", "CLOBBERED = (0, 1, 2, 12, 14)"),
    mistake("function call clobbers r7", "CLOBBERED = (0, 1, 2, 3, 12, 14)", "CLOBBERED = (0, 1, 2, 3, 7, 12, 14)"),
    mistake("ARM: condition ignored", "always = w >> 28 == 14", "always = True"),
    mistake("ARM: blx immediate unknown", "if w >> 25 == 0x7d:", "if False:"),
    mistake("ARM: bl is a jump", "if w >> 24 & 1:\n                    if reg", "if False:\n                    if reg"),
    mistake("ARM: bl passes", "if w >> 24 & 1:\n                    if reg in CLOBBERED:", "if w >> 24 & 1:\n                    if False:"),
    mistake("ARM: jump passes", "                elif always:\n                    break\n                continue\n            d, n", "                elif False:\n                    break\n                continue\n            d, n"),
    mistake("ARM: conditional jump stops", "                elif always:\n                    break\n                continue\n            d, n", "                else:\n                    break\n                continue\n            d, n"),
    mistake("ARM: blx register passes", "            if w & 0x0ffffff0 == 0x012fff30:                         # blx register\n                if reg in CLOBBERED:", "            if w & 0x0ffffff0 == 0x012fff30:                         # blx register\n                if False:"),
    mistake("ARM: return by bx passes", "            if w & 0x0ffffff0 == 0x012fff10:                         # bx\n                if always:", "            if w & 0x0ffffff0 == 0x012fff10:                         # bx\n                if False:"),
    mistake("ARM: movw without the top bits", "(w >> 4 & 0xf000) | w & 0xfff", "w & 0xfff"),
    mistake("ARM: mov # not turned", "value, writes = immediate(w), (d,)", "value, writes = w & 255, (d,)"),
    mistake("ARM: mvn not inverted", "~immediate(w) & 0xffffffff", "immediate(w)"),
    mistake("ARM: mov register unknown", "source, writes = w & 15, (d,)", "writes = (d,)"),
    mistake("ARM: constant before read as after", "(1 if w >> 23 & 1 else -1)", "1"),
    mistake("ARM: ldm not seen", "if w >> 20 & 1 and w >> reg & 1 or", "if False or"),
    mistake("ARM: write back of ldm not seen", " or w >> 21 & 1 and n == reg:", ":"),
    mistake("ARM: pop pc passes", "elif w >> 20 & 1 and w >> 15 & 1 and always:", "elif False:"),
    mistake("ARM: compares write", "                continue                                             # tst", "                writes = (d,)                                        # tst"),
    mistake("ARM: multiply is like the rest", "elif kind in (0, 1) and w & 0x90 != 0x90 or kind == 1:\n                writes = (d,)", "elif kind in (0, 1):\n                writes = (d,)"),
    mistake("ARM: loads not seen", "writes = ((d,) if w >> 20 & 1 else ())", "writes = ()"),
    mistake("ARM: write back of ldr not seen", "+ ((n,) if not w >> 24 & 1 or w >> 21 & 1 else ())", "+ ()"),
    mistake("ARM: mov pc passes", "if 15 in writes and always and", "if False and"),
    mistake("ARM: conditional mov followed", "if source is not None and always:", "if source is not None:"),
    mistake("ARM: conditional value is the only one", "            if always:\n                return values\n", "            return values\n"),
    mistake("ARM: nothing found is nothing", "                return values\n        return values | {None}", "                return values\n        return values"),
    mistake("Thumb: only from an address of 4", "range(max(at - FAR * 2, s.addr & 1), at, 2)", "range(max(at - FAR * 2, s.addr & 1), at, 4)"),
    mistake("Thumb: all instructions short", "wide = u16(s.data, here) >> 11 in (0x1d, 0x1e, 0x1f)", "wide = False"),
    mistake("Thumb: constants not aligned", "pc = (s.addr + here + 4) & ~3", "pc = s.addr + here + 4"),
    mistake("Thumb: bl passes", "                    if b & 0x4000:\n                        if reg in CLOBBERED:", "                    if b & 0x4000:\n                        if False:"),
    mistake("Thumb: wide jump passes", "elif b & 0x1000:\n                        break", "elif False:\n                        break"),
    mistake("Thumb: movw without the top bits", "(a & 15) << 12 | low", "low"),
    mistake("Thumb: mov.w not expanded", "value, writes = thumb_immediate(low), (d,)", "value, writes = low, (d,)"),
    mistake("Thumb: ldr.w before read as after", "(1 if a & 0x80 else -1)", "1"),
    mistake("Thumb: ldr.w constant unknown", "value = self._load(pc + (b & 0xfff) * (1 if a & 0x80 else -1))", "value = None"),
    mistake("Thumb: pop.w with pc passes", "elif a & 0xffd0 == 0xe890 and b >> 15:", "elif False:"),
    mistake("Thumb: wide ldm not seen", "writes = tuple(r for r in range(16) if b >> r & 1) if a & 16 else ()", "writes = ()"),
    mistake("Thumb: write back of wide ldm not seen", "writes += (a & 15,) if a & 32 else ()", "writes += ()"),
    mistake("Thumb: other wide instructions write nothing", "writes = (d, b >> 12, a & 15)", "writes = ()"),
    mistake("Thumb: movs # unknown", "value, writes = a & 255, (a >> 8 & 7,)", "writes = (a >> 8 & 7,)"),
    mistake("Thumb: mov register, high target", "source, writes = a >> 3 & 15, (a >> 4 & 8 | a & 7,)", "source, writes = a >> 3 & 15, (a & 7,)"),
    mistake("Thumb: movs register unknown", "source, writes = a >> 3 & 7, (a & 7,)", "writes = (a & 7,)"),
    mistake("Thumb: constant unknown", "value, writes = self._load(pc + (a & 255) * 4), (a >> 8 & 7,)", "writes = (a >> 8 & 7,)"),
    mistake("Thumb: blx register passes", "            elif a & 0xff80 == 0x4780:                               # blx register\n                if reg in CLOBBERED:", "            elif a & 0xff80 == 0x4780:                               # blx register\n                if False:"),
    mistake("Thumb: bx passes", "a & 0xff80 == 0x4700 or ", ""),
    mistake("Thumb: pop with pc passes", "a & 0xff00 == 0xbd00 or ", ""),
    mistake("Thumb: jump passes", " or a & 0xf800 == 0xe000:", ":"),
    mistake("Thumb: compares write", "writes = () if a & 0xff80 == 0x4280 or a & 0xffc0 in (0x4200, 0x42c0) else (a & 7,)", "writes = (a & 7,)"),
    mistake("Thumb: arithmetic writes nothing", "writes = () if a & 0xff80 == 0x4280 or a & 0xffc0 in (0x4200, 0x42c0) else (a & 7,)", "writes = ()"),
    mistake("Thumb: add # writes nothing", "elif a & 0xf000 == 0x3000 or a & 0xf000 == 0xa000:", "elif a & 0xf000 == 0xa000:"),
    mistake("Thumb: add from sp writes nothing", "elif a & 0xf000 == 0x3000 or a & 0xf000 == 0xa000:", "elif a & 0xf000 == 0x3000:"),
    mistake("Thumb: add register writes nothing", "elif a & 0xff00 == 0x4400:", "elif False:"),
    mistake("Thumb: loads write nothing", "elif 0x5600 <= a < 0x6000 or 0x6000 <= a < 0x9000 and a & 0x800:", "elif False:"),
    mistake("Thumb: load from sp writes nothing", "elif a & 0xf800 == 0x9800:", "elif False:"),
    mistake("Thumb: pop and ldm write nothing", "writes = tuple(r for r in range(8) if a >> r & 1) if a & 0xf800 != 0xc000 else ()", "writes = ()"),
    mistake("Thumb: write back of ldm not seen", "writes += (a >> 8 & 7,) if a & 0xf000 == 0xc000 else ()", "writes += ()"),
    mistake("Thumb: mov register not followed", "            if source is not None:\n                reg = source", "            if False:\n                reg = source"),
    mistake("immediate not turned", "if turn else value", "if False else value"),
    mistake("immediate turned once", "(w >> 8 & 15) * 2", "(w >> 8 & 15)"),
    mistake("Thumb immediate: repeated forms", "(value, value * 0x10001, value * 0x1000100, value * 0x1010101)[low >> 8]", "value"),
    mistake("Thumb immediate: without the top one", "value & 127 | 128", "value & 127"),
])

# The check of the base of the image, and the script that builds it.  The name of
# the packed base is split here: a test looks for the files that know it.
PACKED = "base.tar" ".zst"

in_file("scripts/a55-ci-base-check.sh", "base", mistakes=[
    mistake("sysroot is out/staging", "SYSROOT=$OUT/host/arm-buildroot-linux-gnueabihf/sysroot", "SYSROOT=$OUT/staging"),
    mistake("no information is no error", '[ -f "$INFO" ] || die "not a base: no $INFO"', ":"),
    mistake("any key", '[ "$has" = "$key" ] || die', ": || die"),
    mistake("date not needed", """grep -qE '^built=[0-9-]+T[0-9:]+Z$' "$INFO" || die""", ": || die"),
    mistake("Buildroot not needed", '[ -d "$(buildroot_src)" ] || die', ": || die"),
    mistake("busybox not needed", '[ -x "$OUT/target/bin/busybox" ] || die', ": || die"),
    mistake("compiler not tried", '"$CROSS-gcc" --version >/dev/null || die', ": || die"),
    mistake("options not looked at", '\tcheck_options "$OUT/.config"\n', ""),
    mistake("sysroot not needed", '[ -d "$SYSROOT/usr/lib" ] || die "no $SYSROOT/usr/lib"', ":"),
    mistake("fdk-aac looked for in target only", """find "$OUT/target" "$SYSROOT" -iname""", """find "$OUT/target" -iname"""),
    mistake("fdk-aac looked for in the sysroot only", """find "$OUT/target" "$SYSROOT" -iname""", """find "$SYSROOT" -iname"""),
    mistake("fdk-aac found is no error", '[ -z "$found" ] || die', ": || die"),
    mistake("error of the search ignored", '|| die "cannot search for fdk-aac"', "|| true"),
    mistake("fdk-aac names with case", "-iname '*fdk-aac*'", "-name '*fdk-aac*'"),
    mistake("bluealsa not looked at", 'for f in "$OUT"/target/usr/bin/bluealsa* "$OUT"', 'for f in "$OUT"'),
    mistake("libavcodec not looked at", ' "$OUT"/target/usr/lib/libavcodec.so*; do', "; do"),
    mistake("missing file passes", '[ -e "$f" ] || die "no $f"', ":"),
    mistake("error of readelf ignored", '|| die "readelf cannot read $f"', "|| true"),
    mistake("link to fdk-aac passes", 'die "$f links fdk-aac" ;;', ": ;;"),
    mistake("link to fdk-aac only in small letters", "*[Ff][Dd][Kk]-[Aa][Aa][Cc]*", "*fdk-aac*"),
    mistake("scripts alone are enough", '[ $programs -gt 0 ] || die', ": || die"),
    mistake("error of make for the options ignored", '|| die "cannot make the options again"', "|| true"),
    mistake("other options pass", 'diff "$OUT/.config" "$again/.config" >&2 ||', 'diff "$OUT/.config" "$again/.config" >&2 || true ||'),
    mistake("old info.txt stays", '\trm -f "$PKG/info.txt"\n', ""),
    mistake("packed base not needed", '[ -s "$PKG/' + PACKED + '" ] || die "no $PKG/' + PACKED + '"', ":"),
    mistake("unpacked over an older tree", "\tempty_tree\n", '\tmkdir -p "$TREE"\n'),
    mistake("tree not cleared after an error", """\ttrap 'find "$TREE" -mindepth 1 -maxdepth 1 -exec rm -rf {} +' EXIT\n""", ""),
    mistake("unpacked base not checked", "\tcheck_tree\n\tcheck_config\n", "\tcheck_config\n"),
    mistake("options of the unpacked base not checked", "\tcheck_tree\n\tcheck_config\n", "\tcheck_tree\n"),
    mistake("tree cleared also when the base fits", "\ttrap - EXIT\n", ""),
    mistake("info.txt not copied", '\tcp "$INFO" "$PKG/info.txt"\n\tchown "$OWNER" "$PKG/info.txt"\n', ""),
    mistake("info.txt stays root's", '\tchown "$OWNER" "$PKG/info.txt"\n', ""),
])

in_file("scripts/a55-ci-base.sh", "base", mistakes=[
    mistake("files stay root's", """\ttrap 'chown -R "$OWNER" "$PKG" /dl /download || true' EXIT\n""", ""),
    mistake("player in the key", " \\\n\t\t! -path 'br2-external/package/musicos-player/*'", " \\\n\t\t"),
    mistake("webd in the key", " ! -path 'br2-external/package/musicos-webd/*'\n", "\n"),
    mistake("key without the names", 'do sums "$f"; done)', """do sums "$f" | cut -d' ' -f1; done)"""),
    mistake("options not looked at before building", 'check_options "$OUT/.config" # now', ": # now"),
    mistake("failed legal-info not written down", 'echo "legal-info=$legal"', 'echo "legal-info=ok"'),
    mistake("tree not cleared after packing", '\tls -l "$PKG"\n\tfind "$TREE" -mindepth 1 -maxdepth 1 -exec rm -rf {} +\n', '\tls -l "$PKG"\n'),
    mistake("builds over an older tree", '[ -z "$(ls -A "$TREE")" ] || die "$TREE is not empty"; ', ""),
])

# The check that the finished image is complete.
SOUND_END = '"alsamixer alsactl alsaloop alsaucm aserver tinyplay tinymix").split()\n'
RADIO_END = 'S41bluealsa S89eq".split()\n'

in_file("scripts/a55-image-check.py", "complete", mistakes=[
    mistake("a and b not compared", 'if sums["a"] != sums["b"]:', "if False:"),
    mistake("sum of the manifest not compared", "if named != [sums[slot]]:", "if False:"),
    mistake("sum compared for a only", "if named != [sums[slot]]:", 'if slot == "a" and named != [sums[slot]]:'),
    mistake("sum compared for b only", "if named != [sums[slot]]:", 'if slot == "b" and named != [sums[slot]]:'),
    mistake("device not checked", '(("device", "a55"), ("install", "no"))', '(("install", "no"),)'),
    mistake("install not checked", '(("device", "a55"), ("install", "no"))', '(("device", "a55"),)'),
    mistake("one right value among others is enough", "if found != [wanted]:", "if wanted not in found:"),
    mistake("changes after the commit pass", "re.fullmatch(r\"(?:.*-g)?", "re.match(r\"(?:.*-g)?"),
    mistake("any commit", "if not short or not commit.startswith(short.group(1)):", "if not short:"),
    mistake("one digit is a commit", "([0-9a-f]{7,40})", "([0-9a-f]{1,40})"),
    mistake("several git lines", "if len(git) == 1 else None", "if git else None"),
    mistake("EGL not from the player", 'FROM_PLAYER = {"libEGL.so", ', "FROM_PLAYER = {"),
    mistake("GLES not from the player", ', "libGLESv2.so"}', "}"),
    mistake("Mali itself from the player", '"libGLESv2.so"}', '"libGLESv2.so", "libMali.so"}'),
    mistake("/lib not looked in", 'FOLDERS = ("/lib", "/usr/lib")', 'FOLDERS = ("/usr/lib",)'),
    mistake("/usr/lib not looked in", 'FOLDERS = ("/lib", "/usr/lib")', 'FOLDERS = ("/lib",)'),
    mistake("links of folders not followed", "if done in self.links:", "if done in self.links and i == len(parts) - 1:"),
    mistake("whole path of a link as a part", "self.links[done], *parts", 'self.links[done].lstrip("/"), *parts'),
    mistake("one link only", "range(40)", "range(1)"),
    mistake("missing library is no error", 'errors.append("%s needs %s, which is not in the image" % (path, library))', "pass"),
    mistake("damaged program is no error", 'errors.append("%s: cannot be read: %s" % (path, e))', "pass"),
    mistake("no programs is no error", 'errors.append("no programs in the image")', "pass"),
] + [mistake("radio: %s forgotten" % n, RADIO_END, RADIO_END + 'RADIO.remove("%s")\n' % n)
     for n in "S34wmt S35bt S36wifi S40bluetoothd S40btaddr S41bluealsa S89eq".split()] + [
    mistake("radio: in any folder", 'if folder == "/etc/init.d" and name in RADIO:', "if name in RADIO:"),
] + [mistake("sound: %s forgotten" % n, SOUND_END, SOUND_END + 'SOUND.remove("%s")\n' % n)
     for n in ("aplay arecord amixer speaker-test bluealsa-aplay mpg123 out123 "
               "alsamixer alsactl alsaloop alsaucm aserver tinyplay tinymix").split()] + [
    mistake("sound: links not looked at", "image.files | set(image.links)", "image.files"),
    mistake("list: wrong line skipped", 'raise ValueError("%s: not a list of image-guard.py: %r" % (listing, line))', "continue"),
    mistake("list: may be empty", "if not self.files:", "if False:"),
    mistake("commit of the caller not checked", 'if not re.fullmatch(r"[0-9a-f]{40}", args.commit):', "if False:"),
    mistake("file system: not looked at", "    check_file_system(args.images, errors)\n", ""),
    mistake("file system: unreadable is no error", 'errors.append("%s: %s" % (name, e))', "pass"),
    mistake("file system: no extents is no error", 'errors.append("%s: not ext4, it has no extents" % name)', "pass"),
    mistake("file system: unknown feature is no error",
            'errors.append("%s: Linux 3.10 does not know %s" % (name, feature))', "pass"),
    mistake("file system: taken as mounted", "ext4_features.forbidden(words):", "ext4_features.forbidden(words, mounted=True):"),
    mistake("errors end with 0", "        return 1\n", "        return 0\n"),
    mistake("cannot check ends with 0", "sys.exit(2)", "sys.exit(0)"),
])

# The build of the image on GitHub.
CHECK_GUARD = """\tchecked image-guard.txt python3 "$ROOT/scripts/image-guard.py" --image "$images/rootfs-a.ext4" \\
\t\t--out "$OUT" --tree "$tree" --list "$REPORTS/files.txt"
"""
CHECK_KERNEL = """\tchecked kernel-310-check.txt python3 "$ROOT/scripts/kernel-310-check.py" --tree "$tree" \\
\t\t--list "$REPORTS/files.txt" --report "$REPORTS/kernel-310.txt"
"""
CHECK_COMPLETE = """\tchecked image-check.txt python3 "$ROOT/scripts/a55-image-check.py" --images "$images" \\
\t\t--tree "$tree" --list "$REPORTS/files.txt" --commit "${COMMIT:?}"
"""
LEFT = "\t# The workflow keeps the reports after an error too, so nothing may be left.\n\t"
LIST = '(closed_list) || { rm -rf "$REPORTS"; die "no reports: see above"; }'
BASE_CHECK = '\t"$ROOT/scripts/a55-ci-base-check.sh" inside-check\n'

in_file("scripts/a55-ci-image.sh", "ciimage", mistakes=[
    mistake("download not compared", '[ "$(sum_of "$3" "$2")" = "$2" ] || die', ": || die"),
    mistake("failed download goes on", '|| die "cannot download $1"', "|| true"),
    mistake("exit code of a check ignored", '"$@" >"$REPORTS/$report" 2>&1 || rc=$?', '"$@" >"$REPORTS/$report" 2>&1 || true'),
    mistake("failed check not remembered", "{ bad=1; log", "{ log"),
    mistake("no image-guard", CHECK_GUARD, ""),
    mistake("no kernel check", CHECK_KERNEL, ""),
    mistake("no check of completeness", CHECK_COMPLETE, ""),
    mistake("bad image is no error", '[ $bad -eq 0 ] || die "the image is not good, see the reasons above"', ":"),
    mistake("manifest not copied", 'cp "$images/musicos-rootfs.manifest" "$REPORTS/manifest.txt" || bad=1', ":"),
    mistake("base not checked", BASE_CHECK, ""),
    mistake("base checked after the tools", change((BASE_CHECK, ""), ("\tget_tools\n", "\tget_tools\n" + BASE_CHECK))),
    mistake("refused base used", '"$ROOT/scripts/a55-ci-base-check.sh" inside-check', '"$ROOT/scripts/a55-ci-base-check.sh" inside-check || true'),
    mistake("no e2fsprogs", 'PACKAGES="e2fsprogs openssl"', 'PACKAGES="openssl"'),
    mistake("no LVGL", '\t"$ROOT/player/scripts/fetch-lvgl.sh"\n', ""),
    mistake("web packages not installed", '\tpnpm --dir "$ROOT/webui" install --frozen-lockfile\n', ""),
    mistake("lockfile may change", " install --frozen-lockfile", " install"),
    mistake("image of ZX300A", '"$ROOT/scripts/buildroot.sh" a55', '"$ROOT/scripts/buildroot.sh" zx300a'),
    mistake("image not checked", "\tcheck_image\n}", "}"),
    mistake("files stay root's", """\ttrap 'cd "$ROOT" && for d in $MADE_HERE "$REPORTS"; do [ ! -e "$d" ] || chown -R "$OWNER" "$d"; done' EXIT\n""", ""),
    mistake("summary: refused base", '[ -s "$info" ] || die', ": || die"),
    mistake("summary: base may leave things out", """[ "$(grep -c "^$name=." "$info")" = 1 ] || die""", ": || die"),
    mistake("summary: any base", """[ "$(sed -n 's/^key=//p' "$info")" = "$(base_key)" ] || die""", ": || die"),
    mistake("summary: CACHED not needed", '[ -n "${CACHED+set}" ] || die', ": || die"),
    mistake("summary: no image passes", '[ -s "$image" ] || die "no image"\n\tcommit=', "\tcommit="),
    mistake("summary: changed tree passes", '[ -z "$changes" ] || die', ": || die"),
    mistake("summary: any commit", '[ "${GITHUB_SHA:-$commit}" = "$commit" ] || die', ": || die"),
    mistake("summary: no warning about licenses", """! grep -qx legal-info=failed "$info" || echo "::warning::""", """true || echo "::warning::"""),
    mistake("summary: always passed", '"$1" = 0 ] && echo passed', "0 = 0 ] && echo passed"),
    mistake("summary: cache the other way round", "case $CACHED in true)", "case $CACHED in false|'')"),
    mistake("report not on the list passes", '*) die "$name is not on the list of reports" ;;', "*) ;;"),
    mistake("hidden files not looked at", '"$REPORTS"/* "$REPORTS"/.[!.]*; do', '"$REPORTS"/*; do'),
    mistake("link as a report", '[ -f "$f" ] && [ ! -L "$f" ] || die', '[ -f "$f" ] || die'),
    mistake("report with NUL", """[ "$(tr -d '\\000' <"$f" | wc -c)" -eq "$(wc -c <"$f")" ] || die""", ": || die"),
    mistake("failed build ends well", '[ $rc -eq 0 ] || die "building', ': || die "building'),
    mistake("no summary ends well", '[ $sum -eq 0 ] || die "no summary"', ":", same="without a summary the list of reports is not complete"),
    mistake("list of reports not enforced", LEFT + LIST, LEFT + ":"),
    mistake("refused reports stay", LEFT + LIST, LEFT + LIST.replace('rm -rf "$REPORTS"; ', "")),
    mistake("missing report passes", '\tfor f in $REPORT_NAMES; do [ -s "$REPORTS/$f" ] || die "no report $f"; done\n', ""),
    mistake("old reports stay", '\trm -rf "$REPORTS"\n', ""),
    mistake("in_qemu: no image passes", '[ -s "$1" ] || die "no image"\n\tsum=', "\tsum="),
    mistake("in_qemu: checks not needed", 'grep -qx checks=passed "$REPORTS/summary.txt" || die', ": || die"),
    mistake("in_qemu: sum of the image not compared", 'grep -qx "image sha256=${sum%% *}" "$REPORTS/summary.txt" || die', ": || die"),
    mistake("in_qemu: exit code of the test ignored", '--console "$REPORTS/qemu-console.txt" || rc=$?',
            '--console "$REPORTS/qemu-console.txt" || true'),
    mistake("in_qemu: NUL stays in the console", r"tr -d '\000\r'", r"tr -d '\r'"),
    mistake("in_qemu: CR stays in the console", r"tr -d '\000\r'", r"tr -d '\000'"),
    mistake("in_qemu: list of reports not enforced", "fi\n\t" + LIST, "fi"),
    mistake("in_qemu: refused reports stay", "fi\n\t" + LIST, "fi\n\t" + LIST.replace('rm -rf "$REPORTS"; ', "")),
    mistake("in_qemu: result ignored", '[ $rc -eq 0 ] || die "the image does not work', ': || die "the image does not work'),
    mistake("in_qemu: missing report passes", 'for f in $QEMU_NAMES; do [ -s "$REPORTS/$f" ] || die "no report $f"; done', ":"),
    mistake("another container", '"$CONTAINER" bash', "ubuntu:24.04 bash"),
])

# The test of the image in QEMU, scripts/a55-qemu.py.
def true(name, condition, after=","):
    """The check of a verdict always passes."""
    return mistake(name, condition + after, "True" + after)


in_file("scripts/a55-qemu.py", "qemu", mistakes=[
    # package()
    mistake("sum of the file in the folder not compared", "== wanted:\n            return data", "or True:\n            return data"),
    mistake("sum of the download not compared", "== wanted:\n            os.makedirs", "or True:\n            os.makedirs"),
    mistake("bad file not removed", "        os.remove(file)\n", ""),
    mistake("network error ends at once", '            why = f"cannot download {path}: {error}"\n            continue',
            '            raise CannotRun(f"cannot download {path}: {error}")'),
    mistake("HTTPException not caught", "except (OSError, http.client.HTTPException) as error:\n            why",
            "except OSError as error:\n            why"),
    mistake("one try", "TRIES, PAUSE = 4, 10", "TRIES, PAUSE = 1, 10"),
    mistake("download not kept", """            with open(file + ".new", "wb") as out:
                out.write(data)
            os.replace(file + ".new", file)
""", ""),
    mistake("pause not doubled", "PAUSE * 2 ** (n - 1)", "PAUSE"),
    # copy_card()
    mistake("copy not of the size of the card", "        b.truncate(CARD)\n", ""),
    mistake("copy at the wrong place", "b.seek(a.tell() - len(data))", "b.seek(a.tell())"),
    mistake("a block with a zero is not copied", "if data.count(0) != len(data):", "if not data.count(0):"),
    mistake("copy ends at the first empty block", "                b.write(data)\n",
            "                b.write(data)\n            else:\n                break\n"),
    # main()
    mistake("old gets the card after start", "copy_card(fresh, computer.card)", "pass"),
    mistake("card copied after start", change(
        ('if scenario == "start":\n                    copy_card(computer.card, fresh)\n                elif', "if"),
        ("said = computer.start(scenario)\n",
         'said = computer.start(scenario)\n                if scenario == "start":\n                    copy_card(computer.card, fresh)\n'))),
    mistake("goes on without a card", 'tell("the rest needs this one")\n                    break',
            'tell("the rest needs this one")'),
    mistake("a changed image passes", "hashlib.sha256(read(a.image)).hexdigest() == before)", "True)"),
    mistake("errors end with 0", "return 1 if v.bad else 0", "return 0"),
    mistake("could not run ends with 0", "        return 2\n    return 1", "        return 0\n    return 1"),
    # Computer.start()
    mistake("exit code of QEMU ignored", 'note = [] if code == 0 else [f"qemu code={code}"]', "note = []"),
    mistake("too slow ignored", 'note = [f"too slow={SECONDS[scenario]} s"]', "note = []"),
    mistake("image can be written to", "format=raw,readonly=on,file={self.image}", "format=raw,file={self.image}"),
    # value(), ended(), has()
    mistake("the first of two values", 'found[0] if len(found) == 1 else ""', 'found[0] if found else ""'),
    mistake("end: name of the scenario not looked at", 'value(said, "scenario") == scenario and ', ""),
    mistake("end: end= not looked at", ' and value(said, "end") == "0"', ""),
    mistake("end: failures not looked at", "and not failed, ", "and True, "),
    mistake("end: failed= forgotten", 'startswith(("failed=", ', "startswith(("),
    mistake("end: too slow= forgotten", '"too slow=", "qemu code="))', '"qemu code="))'),
    mistake("end: qemu code= forgotten", '"too slow=", "qemu code="))', '"too slow="))'),
    mistake("any line will do", "return any(line.endswith(end) for line in lines)", "return bool(lines)"),
    # judge()
    true("slot not compared", 'value(said, f"sum {slot}") == f"{image_sum}  -"', ")"),
    true("partition numbers not compared", '"p19=179:19 p27=179:27 p29=179:29" in said', ")"),
    true("refused: start code not looked at", 'value(said, "start code") == "1"'),
    true("refused: reason not looked at", "has(log, REFUSED.format(slot))", ")"),
    true("refused: hand over not looked at", '"image.missing=1" in said and "init.missing=1" in said', ")"),
    mistake("refused: image may be handed over", '"image.missing=1" in said and ', ""),
    mistake("refused: init may be handed over", ' and "init.missing=1" in said', ""),
    true("refused: boot.default not looked at", '"boot.default.missing=1" in said', ")"),
    true("refused: mounts not looked at", 'value(said, "newroot mounts") == "0"'),
    true("refused: loops not looked at", '"loops=" in said'),
    true("allow: diff not looked at", '[line.lstrip("+-<> ") for line in diff] == ["install=no", "install=yes"]'),
    mistake("allow: slot b not looked at", '"slot b is still the image as built", value(said, "sum b") == f"{image_sum}  -"',
            '"slot b is still the image as built", True'),
    true("allow: slot a not looked at", 'value(said, "sum a") not in ("", f"{image_sum}  -")', ")"),
    mistake("allow: no sum of slot a passes", 'not in ("", f"{image_sum}  -")', 'not in (f"{image_sum}  -",)'),
    mistake("allow: unchanged slot a passes", 'not in ("", f"{image_sum}  -")', 'not in ("",)'),
    # judge_start()
    true("start code not looked at", 'value(said, "start code") == "0"'),
    true("refusal of slot b not looked at", 'has(log, REFUSED.format("b"))', ")"),
    true("image of start not looked at", 'text(said, "image") == ["/opt3/musicOS/rootfs-a.ext4"]'),
    mistake("remembered slot not looked at", '"slot a is remembered", text(said, "boot.default") == ["a"]', '"slot a is remembered", True'),
    true("musicosd not asked", 'value(said, "musicosd code").startswith("0 ")'),
    mistake("musicosd not asked later", '20 s later", value(said, "musicosd later") == "0"', '20 s later", True'),
    true("pid not compared", 'pid.isdigit() and pid == value(said, "musicosd pid later")', ")"),
    mistake("no pid is a pid", "pid.isdigit() and pid == value", "pid == value"),
    mistake("another pid passes", ' and pid == value(said, "musicosd pid later")', ""),
    true("rcS not looked at", 'value(said, "rcS ended") == "yes"', ")"),
    true("trial not looked at", 'value(said, "trial left").isdigit() and 0 < int(value(said, "trial left")) < 300', ")"),
    mistake("trial: no number passes", 'value(said, "trial left").isdigit() and ', 'not value(said, "trial left").isdigit() or '),
    mistake("trial: over passes", '0 < int(value(said, "trial left"))', 'int(value(said, "trial left"))'),
    mistake("trial: standing still passes", 'int(value(said, "trial left")) < 300', 'int(value(said, "trial left"))'),
    true("mounts not looked at", '[m[0], m[2], m[3].split(",")[0]] == [device, kind, mode]'),
    mistake("mounts: device not compared", '[m[0], m[2], m[3].split(",")[0]] == [device, kind, mode]',
            '[m[2], m[3].split(",")[0]] == [kind, mode]'),
    mistake("mounts: kind not compared", '[m[0], m[2], m[3].split(",")[0]] == [device, kind, mode]',
            '[m[0], m[3].split(",")[0]] == [device, mode]'),
    mistake("mounts: ro and rw not compared", '[m[0], m[2], m[3].split(",")[0]] == [device, kind, mode]',
            "[m[0], m[2]] == [device, kind]"),
    true("sound tables not looked at", 'sum("the player stays silent" in line for line in text(said, "dac")) == 2'),
    mistake("one silent table is enough", 'for line in text(said, "dac")) == 2', 'for line in text(said, "dac")) >= 1'),
] + [mistake("crash: %s forgotten" % word, 'CRASH = re.compile("fatal signal|Oops|segfault|unhandled|BUG:|Kernel panic|Out of memory")',
             'CRASH = re.compile("%s")' % "|".join(w for w in "fatal signal|Oops|segfault|unhandled|BUG:|Kernel panic|Out of memory".split("|")
                                                   if w != word))
     for word in "fatal signal|Oops|segfault|unhandled|BUG:|Kernel panic|Out of memory".split("|")] + [
    true("no messages of the kernel pass", 'bool(text(said, "dmesg"))', ")"),
    true("crashes not looked at", "not dead"),
    # judge_services()
    true("webd not asked", """value(said, "webd").startswith("{") and '"' in value(said, "webd")"""),
    mistake("webd: any start of the answer", 'value(said, "webd").startswith("{") and ', ""),
    mistake("webd: a brace is enough", """ and '"' in value(said, "webd")""", ""),
    true("dropbear not asked", 'value(said, "dropbear").startswith("SSH-2.0-")'),
    true("avahi not asked", 'value(said, "avahi code") == "0"'),
    true("dbus not asked", 'value(said, "dbus code") == "0"'),
    true("services at the end not looked at", 'value(said, f"pid {name}").isdigit()', ")"),
    # judge_pages()
    true("first page not looked at", """'<div id="root">' in page"""),
    true("script name not looked at", r"""bool(re.fullmatch(r"/assets/[\w.-]+\.js", script)) and f'src="{script}"' in page"""),
    mistake("any name of the script", r"""bool(re.fullmatch(r"/assets/[\w.-]+\.js", script)) and """, ""),
    mistake("script the page does not name", """ and f'src="{script}"' in page""", ""),
    true("files of webd not compared",
         'bool(re.fullmatch("[0-9a-f]{64}  -", file)) and file != NOTHING and answer == file'),
    mistake("files: no sum passes", 'bool(re.fullmatch("[0-9a-f]{64}  -", file)) and ', ""),
    mistake("files: empty file passes", "file != NOTHING and ", ""),
    mistake("files: another answer passes", " and answer == file", ""),
    # judge_data()
    mistake("data: unreadable passes", 'v.check(what, False, f"cannot be read: {digits}")',
            'v.check(what, True, f"cannot be read: {digits}")'),
    mistake("data: length not looked at", "len(words) != ext4_features.SIZE or ", ""),
    mistake("data: extents not needed", ' or "extent" not in ext4_features.names(words)', ""),
    mistake("data: forbidden features pass", "v.check(what, not wrong", "v.check(what, True"),
    mistake("data: taken as not mounted", "forbidden(words, mounted=True)", "forbidden(words)"),
    # judge_old()
    true("old: call before the filter not looked at", 'value(said, f"before {call}") == "there"', ")"),
    true("old: call behind the filter not looked at", 'value(said, f"after {call}") == "ENOSYS"', ")"),
    true("old: call inside not looked at", 'value(said, f"inside {call}") == "ENOSYS"', ")"),
    true("old: filter not looked at", 'value(said, "filter") == "on"', ")"),
    true("old: seccomp not looked at", 'value(said, f"seccomp {name}") == "2"', ")"),
    mistake("old: init may be without the filter", 'for name in ("init",) + SERVICES:', "for name in SERVICES:"),
    # module_order(), deb_files()
    mistake("modules: what one needs is left out", "                add(other)\n", "                pass\n"),
    mistake("package: members not aligned", "at += 60 + size + size % 2", "at += 60 + size"),
])

# What Linux 3.10 knows of ext4, and the options of the three mkfs.ext4.
FORBIDDEN = 'return [n for n in names(words) if n not in ALLOWED and not (mounted and n == "needs_recovery")]'

in_file("scripts/ext4_features.py", "ext4", mistakes=[
    mistake("features: nothing is forbidden", FORBIDDEN, "return []"),
    mistake("features: needs_recovery also when not mounted", 'not (mounted and n == "needs_recovery")', 'n != "needs_recovery"'),
    mistake("features: mounted changes nothing", ' and not (mounted and n == "needs_recovery")', ""),
    mistake("features: metadata_csum allowed", '"extra_isize"}', '"extra_isize", "metadata_csum"}'),
    mistake("features: flex_bg not allowed", '"extent", "flex_bg",', '"extent",'),
    mistake("features: unknown bits skipped", 'found.append(known.get(1 << bit, f"{kind}-{1 << bit:#x}"))',
            "found += [known[1 << bit]] if 1 << bit in known else []"),
])

in_file("scripts/ext4_features.py", "complete", mistakes=[
    mistake("features: magic not looked at", r' or head[MAGIC_AT:MAGIC_AT + 2] != b"\x53\xef"', ""),
    mistake("features: length not looked at", "len(head) < 2048 or ", ""),
])

OPTIONS = "-O '^64bit,^metadata_csum,^orphan_file' "

in_file("br2-external/board/musicos/rootfs-overlay/etc/init.d/S00musicos", "ext4", mistakes=[
    mistake("mkfs: metadata_csum stays", ",^metadata_csum", ""),
    mistake("mkfs: 64bit stays", "^64bit,", ""),
    mistake("mkfs: orphan_file stays", ",^orphan_file", ""),
    mistake("mkfs: no -O at all", OPTIONS, ""),
])
in_file("br2-external/configs/musicos_defconfig", "ext4", mistakes=[
    mistake("mkfs: metadata_csum stays", ",^metadata_csum", ""),
])
in_file("scripts/qemu-a55/init", "ext4", mistakes=[
    mistake("mkfs: metadata_csum stays", ",^metadata_csum", ""),
])

# Step 7: the trial start and switching off in QEMU.
def step7(entries):
    return [mistake("step 7: " + name, old, new) for name, old, new in entries]


def without(words, *remove):
    return "|".join(w for w in words.split("|") if w not in remove)


def step7_words(constant, line, words, quote=lambda w: w):
    return [("%s: %s forgotten" % (constant, w.strip()), line % words, line % without(words, w)) for w in words.split("|")]


def step7_fresh(name, rest):
    return ("FRESH: without %s" % name, 'FRESH = ("old", "trial", "confirm")', "FRESH = (%s)" % rest)


in_file("scripts/a55-qemu.py", "qemu", mistakes=step7([
    # constants
    step7_fresh("old", '"trial", "confirm"'),
    step7_fresh("trial", '"old", "confirm"'),
    step7_fresh("confirm", '"old", "trial"'),
    ("RESTARTS: without trial", 'RESTARTS = ("trial", "confirm")', 'RESTARTS = ("confirm",)'),
    ("RESTARTS: without confirm", 'RESTARTS = ("trial", "confirm")', 'RESTARTS = ("trial",)'),
    ("RESTARTS: also old", 'RESTARTS = ("trial", "confirm")', 'RESTARTS = ("old", "trial", "confirm")'),
    ("TRIAL: longer", "TRIAL = 300  ", "TRIAL = 360  "),
    ("TRIAL: shorter", "TRIAL = 300  ", "TRIAL = 240  "),
    ("MESSAGE: CRASH forgotten", 'CRASH.pattern + "|a55test: ', '"a55test: '),
    ("MESSAGE: a55test forgotten", '"|a55test: |musicos-trial: ', '"|musicos-trial: '),
    ("MESSAGE: musicos-trial forgotten", '|musicos-trial: |musicos-shutdown: ")', '|musicos-shutdown: ")'),
    ("MESSAGE: musicos-shutdown forgotten", '|musicos-shutdown: ")', '")'),
    # Computer.start()
    ("-no-reboot always", '([] if scenario in RESTARTS else ["-no-reboot"])', '["-no-reboot"]'),
    ("-no-reboot never", '([] if scenario in RESTARTS else ["-no-reboot"])', "[]"),
    ("console: began not taken", "began = self.console.tell()", "began = 0"),
    ("console: read from the start", "f.seek(began)", "f.seek(0)"),
    ("console: lines not added", 'return said + [f"console:{line.rstrip()}" for line in lines if MESSAGE.search(line)]',
     "return said"),
    # judge()
    ("trial not judged", "        judge_trial(v, said)\n", "        pass\n"),
    ("confirm not judged", "        judge_confirm(v, said)\n", "        pass\n"),
    ("off not judged", "        judge_off(v, said)\n", "        pass\n"),
    ("off judged as a start", 'elif scenario == "off":', 'elif scenario == "no such":'),
] + [("filter not looked at in %s" % name, 'if scenario in FRESH:\n        v.check("the filter is on"',
      'if scenario in FRESH and scenario != "%s":\n        v.check("the filter is on"' % name)
     for name in ("old", "trial", "confirm")] + [
    # judge_up()
    ("up: the console read for start", 'judge_up(v, said, "dmesg")', 'judge_up(v, said, "console")'),
    ("up: dmesg read for trial and confirm", 'judge_up(v, said, "console")', 'judge_up(v, said, "dmesg")'),
    ("up: messages not used", "text(said, messages) if CRASH", 'text(said, "dmesg") if CRASH'),
    # at(), disk()
    ("at: the first of two", "if len(found) == 1 else -1.0", "if found else -1.0"),
    ("at: missing is second 0", "if len(found) == 1 else -1.0", "if len(found) == 1 else 0.0"),
    ("disk p29: in use is clean", '"01": "in use"}', '"01": "clean"}'),
    ("disk p29: clean not known", '{"00": "clean", ', "{"),
    ("disk p29: anything is clean", '.get(state, f"cannot be read: {state}")', '.get(state, "clean")'),
    ("disk: length not looked at", 'len(block) != 48 or block[:2] != b"\\x53\\xef":\n        return f"cannot be read: {state}"\n    if "needs_recovery" in ext4_features.names(block[36:48]):',
     'block[:2] != b"\\x53\\xef":\n        return f"cannot be read: {state}"\n    if "needs_recovery" in ext4_features.names(block[36:48].ljust(12, b"\\0")):'),
    ("disk: magic not looked at", ' or block[:2] != b"\\x53\\xef":\n        return f"cannot be read', ':\n        return f"cannot be read'),
    ("disk: needs_recovery not looked at", 'if "needs_recovery" in ext4_features.names(block[36:48]):', "if False:"),
    ("disk: state not looked at", 'return "clean" if block[2:4] == b"\\1\\0" else', 'return "clean" if True else'),
    ("disk: only the first byte of the state", 'block[2:4] == b"\\1\\0"', 'block[2:3] == b"\\1"'),
    # judge_running()
    ("running: not up", '    judge_up(v, said, "console")\n', ""),
    ("running: time not looked at", 'at(said, f"musicos-trial: restart in {TRIAL} s unless confirmed") > 0)', "True)"),
    # judge_trial()
    ("trial: not split", "before, after = lines[:split], lines[split:]", "before, after = lines, lines"),
    ("trial: no restart line, all is after", 'if "restarted=yes" in lines else len(lines)', 'if "restarted=yes" in lines else 0'),
    ("trial: running without the console", "lines[split:]\n    judge_running(v, said)", "lines[split:]\n    judge_running(v, lines)"),
    ("trial: clean before not looked at", 'disk(before, name) == "clean", disk(before, name))', "True, disk(before, name))"),
    ("trial: refusal to confirm not looked at",
     'has(text(before, "confirm without the screen"), "the trial screen is not visible"),', "True,"),
    ("trial: restart not looked at in time", "end > 0 and TRIAL <= end - begin < TRIAL * 1.2,", "True,"),
    ("trial: no word of the restart passes", "end > 0 and TRIAL", "end < 0 or TRIAL"),
    ("trial: restart may be early", "TRIAL <= end - begin < TRIAL * 1.2", "end - begin < TRIAL * 1.2"),
    ("trial: restart may be late", "TRIAL <= end - begin < TRIAL * 1.2", "TRIAL <= end - begin"),
    ("trial: musicosd not looked at", "bool(last) and int(last.group(1)) <= 40,", "True,"),
    ("trial: any answer of musicosd", r"musicosd=0 left=(\d+) ok=$", r"musicosd=\d+ left=(\d+) ok=$"),
    ("trial: confirmation in the answer passes", r"left=(\d+) ok=$", r"left=(\d+) ok="),
    ("trial: the first answer, not the last", "[-1:]\n", "[:1]\n"),
    ("trial: any time left", "int(last.group(1)) <= 40", "int(last.group(1)) <= 4000"),
    ("trial: restart not looked at", '"the computer has restarted", split < len(lines))', '"the computer has restarted", True)'),
    ("trial: marker not needed", '"boot.menu" in files and "boot.ok" not in files,', '"boot.ok" not in files,'),
    ("trial: boot.ok allowed", '"boot.menu" in files and "boot.ok" not in files,', '"boot.menu" in files,'),
    ("trial: marker not looked at", '"boot.menu" in files and "boot.ok" not in files,', "True,"),
    ("trial: in use not looked at", 'disk(after, name) == "in use",', "True,"),
    # judge_confirm()
    ("confirm: running not judged", "def judge_confirm(v: Verdict, said: list[str]) -> None:\n    judge_running(v, said)\n",
     "def judge_confirm(v: Verdict, said: list[str]) -> None:\n"),
    ("confirm: clean before not looked at", 'disk(said, name) == "clean", disk(said, name))\n    left',
     "True, disk(said, name))\n    left"),
    ("confirm: time not looked at", "left.isdigit() and 0 < int(left) < TRIAL, left)", "True, left)"),
    ("confirm: no number passes", "left.isdigit() and 0 < int(left)", "not left.isdigit() or 0 < int(left)"),
    ("confirm: when it was over passes", "0 < int(left) < TRIAL", "int(left) < TRIAL"),
    ("confirm: before it began passes", "0 < int(left) < TRIAL, left)", "0 < int(left), left)"),
    ("confirm: counter's word not looked at", 'at(said, "musicos-trial: confirmed") > 0)', "True)"),
    ("confirm: marker before not looked at", '"boot.menu" in text(said, "file"), str(', "True, str("),
    ("confirm: new marker not needed", '"boot.ok" in now and "boot.menu" not in now,', '"boot.menu" not in now,'),
    ("confirm: old marker allowed", '"boot.ok" in now and "boot.menu" not in now,', '"boot.ok" in now,'),
    ("confirm: markers not looked at", '"boot.ok" in now and "boot.menu" not in now,', "True,"),
    ("confirm: counting not looked at", 'value(said, "left later") == left and value(said, "counter") == "0",', "True,"),
    ("confirm: the time may go on", 'value(said, "left later") == left and ', ""),
    ("confirm: the counter may stay", ' and value(said, "counter") == "0",', ","),
    ("confirm: restart not looked at",
     '"restarted=yes" not in said and at(said, "musicos-trial: not confirmed, restart") < 0)', "True)"),
    ("confirm: a restart passes", '"restarted=yes" not in said and ', ""),
    ("confirm: the wish to restart passes", ' and at(said, "musicos-trial: not confirmed, restart") < 0)', ")"),
    ("confirm: musicosd later not looked at",
     '"musicosd still answers a minute after the time", value(said, "musicosd later") == "0")',
     '"musicosd still answers a minute after the time", True)'),
    ("confirm: shutdown not looked at", 'v.check("musicos-shutdown gets to its end", ', 'v.check("musicos-shutdown gets to its end", True or '),
    ("confirm: begin of shutdown not needed", 'at(said, "musicos-shutdown: begin poweroff") > 0\n            and ', ""),
    ("confirm: end of shutdown not needed",
     '\n            and at(said, "musicos-shutdown: shutting down") > at(said, "musicos-shutdown: begin poweroff")', ""),
    ("confirm: end of shutdown may be before its begin",
     'at(said, "musicos-shutdown: shutting down") > at(said, "musicos-shutdown: begin poweroff")',
     'at(said, "musicos-shutdown: shutting down") > 0'),
    ("confirm: complaints not looked at", "not wrong, \"; \".join(wrong))\n\n\nWRONG", "True, \"; \".join(wrong))\n\n\nWRONG"),
    ("confirm: the time limit is a complaint", ' and "musicos-shutdown: timeout after " not in line]', "]"),
] + step7_words("WRONG", 'WRONG = re.compile("%s")', "fail|abort|busy|still|has not arrived") + [
    # shutdown_times()
    ("times: since the start, not since begin", "{now - steps[0][0]:6.1f}", "{now:6.1f}"),
    ("times: not until the next message", "f'{later - now:.1f}'", "f'{later - steps[0][0]:.1f}'"),
    ("times: nothing without messages", 'return ["musicos-shutdown: no messages"]', "return []"),
    ("times: limit over not said", 'if late else "its time limit', 'if False else "its time limit'),
    ("times: limit over not found", 'words.startswith("timeout after ")]', 'words.startswith("no such")]'),
    ("times: no word that the limit held", 'else "its time limit was not reached")', 'else "")'),
    ("times: limit over without NOTE", 'f"NOTE its time limit was over: ', 'f"its time limit was over: '),
    # judge_off()
    ("off: marker not looked at", '"boot.ok" in files and "boot.menu" not in files,', "True,"),
    ("off: new marker not needed", '"boot.ok" in files and "boot.menu" not in files,', '"boot.menu" not in files,'),
    ("off: old marker allowed", '"boot.ok" in files and "boot.menu" not in files,', '"boot.ok" in files,'),
    ("off: slot not looked at", '"slot a is still remembered", text(said, "boot.default") == ["a"],',
     '"slot a is still remembered", True,'),
    ("off: disks not looked at", 'disk(said, name) == "clean", disk(said, name))\n\n\ndef main',
     "True, disk(said, name))\n\n\ndef main"),
    # main()
    ("trial and confirm get the card as it is", "elif scenario in FRESH:", 'elif scenario == "old":'),
    ("times after no scenario", 'if scenario == "confirm":\n                    for line', 'if False:\n                    for line'),
    ("times after every scenario", 'if scenario == "confirm":\n                    for line', 'if True:\n                    for line'),
    ("times after off instead", 'if scenario == "confirm":\n                    for line', 'if scenario == "off":\n                    for line'),
]))

in_file(".github/workflows/a55-image.yml", "qemu", mistakes=step7([
    ("job: 90 minutes", "timeout-minutes: 180", "timeout-minutes: 90"),
    ("job: more than GitHub allows", "timeout-minutes: 180", "timeout-minutes: 361"),
]))
in_file("scripts/a55-qemu.py", "qemu", mistakes=step7([
    ("SECONDS longer than the job", '"off": 300}', '"off": 1500}'),
]))


def step7_down(name, old, new=None):
    return mistake("step 7: " + name, old, new)


A55_P27 = """	if grep -qx device=a55 /etc/musicos-release; then
		sync
		mount -o remount,ro /opt3 2>/dev/null || \\
			kmsg "/opt3 remount ro failed, p27 stays in use"
	fi
"""


def a55_p27_after_umount(text):
    end = '\t\t\tkmsg "/opt3 remount ro failed"\n\tfi\n'
    assert text.count(A55_P27) == 1 and text.count(end) == 1
    return text.replace(A55_P27, "").replace(end, end + A55_P27)


A55_IF = "if grep -qx device=a55 /etc/musicos-release; then\n\t\tsync\n"
A55_RO = 'mount -o remount,ro /opt3 2>/dev/null || \\\n\t\t\tkmsg "/opt3 remount ro failed, p27'

in_file("br2-external/board/musicos/rootfs-overlay/usr/bin/musicos-shutdown", "sh", cases="^c_down", mistakes=[
    step7_down("p27 read-only on every player", A55_IF, "if true; then\n\t\tsync\n"),
    step7_down("p27 read-only never", A55_IF, "if false; then\n\t\tsync\n"),
    step7_down("p27: no sync before read-only", A55_IF, "if grep -qx device=a55 /etc/musicos-release; then\n"),
    step7_down("p27: not made read-only", A55_RO, 'true || \\\n\t\t\tkmsg "/opt3 remount ro failed, p27'),
    step7_down("p27: remount rw", A55_RO, A55_RO.replace("remount,ro", "remount,rw")),
    step7_down("p27: /data instead of /opt3", A55_RO, A55_RO.replace("ro /opt3 2", "ro /data 2")),
    step7_down("p27: does not say that it failed", 'kmsg "/opt3 remount ro failed, p27 stays in use"', "true"),
    step7_down("p27: read-only after umount", a55_p27_after_umount),
])

# Deliberate mistakes in copies of the real image, scripts/a55-mistakes.py.
def copies(name, old, new=None, **options):
    return mistake("copies: " + name, old, new, **options)


SHOULD = 'right = code == 1 and bool(found) and all(re.fullmatch(why, reason) for reason in found)'
PROVEN = 'good = (lines.count(f"image sha256={original}") == 1 and lines.count(qemu_test.WORKS) == 1\n'

in_file("scripts/a55-mistakes.py", "mistakes", mistakes=[
    copies("program for Linux 3.10 as the newer one", "program_for((3, 11, 0))", "program_for((3, 10, 0))"),
    copies("exit code of debugfs ignored", "if r.returncode or said:", "if said:"),
    copies("what debugfs says ignored", "if r.returncode or said:", "if r.returncode:"),
    copies("the version of debugfs is a complaint", r' and not re.match(r"debugfs \d", line)', ""),
    copies("file not taken out", '([f"rm {name}"] if there else [])', "[]"),
    copies("made-up file not written", """f'write "{scratch}" {name}', """, ""),
    copies("mode not set", ', f"sif {name} mode 0100755"', ""),
    copies("number of reasons not compared", "return found if len(found) == int(m.group(1)) else []", "return found"),
    copies("reasons of any check", "{re.escape(name)}", r"\S+"),
    copies("any line is a reason", ' if other.startswith("  ")]', "]"),
    copies("errors not counted", "self.bad += not good", "self.bad += 0"),
    copies("report not written", 'self.file.write(line + "\\n")', "pass"),
    copies("manifest keeps the old sum", "manifest.replace(original.encode(), self.sum.encode())", "manifest"),
    copies("second slot is the old one", "shutil.copyfile(self.image, os.path.join(self.images, SECOND))",
           "shutil.copyfile(os.path.join(self.a.images, SECOND), os.path.join(self.images, SECOND))"),
    copies("only the first column compared", r'"\t".join(line) for line in lines', "line[0] for line in lines"),
    copies("every copy is not for a player", 'return all(complete.values(read(path), "install") == ["no"] for path in there)',
           "return True"),
    copies("install= only in the manifest", "for path in there)", "for path in there[:1])"),
    copies("install= only in musicos-release", "for path in there)", "for path in there[1:])"),
    copies("no image-guard.py", "for name in CONTROLS:", "for name in CONTROLS[1:]:"),
    copies("no kernel check", "for name in CONTROLS:", "for name in (GUARD, COMPLETE):"),
    copies("no check of completeness", "for name in CONTROLS:", "for name in CONTROLS[:2]:"),
    copies("another check may refuse", "code == 0, f", "True, f"),
    copies("who has to refuse is asked of all", "            continue\n", ""),
    copies("refusal with any exit code", SHOULD, SHOULD.replace("code == 1 and ", "")),
    copies("refusal without a reason", SHOULD, SHOULD.replace("bool(found) and ", "")),
    copies("any reason", SHOULD, "right = code == 1 and bool(found)"),
    copies("one right reason is enough", SHOULD, SHOULD.replace("all(", "any(")),
    copies("install=no not looked at", '    report.check("the copy says install=no", copy.not_for_a_player())\n', ""),
    copies("proof: any image", PROVEN, PROVEN.replace('lines.count(f"image sha256={original}") == 1', "True")),
    copies("proof: need not have worked", PROVEN, PROVEN.replace("lines.count(qemu_test.WORKS) == 1", "True")),
    copies("proof: any scenarios", ' and all(lines.count(f"--- {s}") == 1 for s in qemu_test.SHORT)', ""),
    copies("proof: bad lines allowed", ' and not any(line.startswith("BAD ") for line in lines)', ""),
    copies("QEMU: the whole test", '"--short", "--image"', '"--image"'),
    copies("QEMU: any image", 'lines.count(f"image sha256={copy.sum}") == 1', "True"),
    copies("QEMU: any scenarios", '\n                 and [line[4:] for line in lines if line.startswith("--- ")] == list(qemu_test.SHORT)', ""),
    copies("QEMU: any exit code", "code == 1 and found == IN_QEMU", "found == IN_QEMU"),
    copies("QEMU: any errors", "code == 1 and found == IN_QEMU", "code == 1"),
    copies("good copy not compared with the image", '    report.check("the copy is the image", copy.sum == original, copy.sum)\n', "",
           same="copyfile() has just made that copy; the line is for the report"),
    copies("goes on without the proof", '    if report.bad:\n        report.tell("without this the rest would prove nothing")\n        return\n', ""),
    copies("no proof for QEMU", "    before(report, a, original)\n", ""),
    copies("good copy not checked", "    look(report, copy, None, None)\n", ""),
    copies("a changed image is no reason to stop", 'raise CannotRun(f"the image has changed, choose another file: {path or LIBRARY}")',
           "pass"),
    copies("other changes not looked for", '        report.check("nothing else was changed", differs == [path], str(differs[:5]))\n', ""),
    copies("made-up file not looked for",
           '            report.check("the made-up file is in the copy", now.get(path, "").startswith(hashlib.sha256(data).hexdigest() + "\\t"))\n',
           "            pass\n"),
    copies("no QEMU", "            in_qemu(report, a, copy)\n", "            pass\n"),
    copies("QEMU for every mistake", "        if who is None:\n", "        if True:\n"),
    copies("good copy stays", "resolve\n    copy.remove()\n", "resolve\n"),
    copies("bad copies stay", "            in_qemu(report, a, copy)\n        copy.remove()\n", "            in_qemu(report, a, copy)\n"),
    copies("errors end with 0", "return 1 if report.bad else 0", "return 0"),
    copies("cannot run ends with 0", "        return 2\n", "        return 0\n"),
    copies("always says that all were noticed", "f'{report.bad} errors' if report.bad else f'all", "f'all"),
    copies("old work folder used", "os.makedirs(a.work)  ", "os.makedirs(a.work, exist_ok=True)  "),
])

BEFORE = 'before=$(cd "$out/images" && sums rootfs-a.ext4 rootfs-b.ext4 musicos-rootfs.manifest)'
AFTER = BEFORE.replace("before=", "after=")


def compared(name, files):
    """Before and afterwards only these files get a checksum."""
    old = "rootfs-a.ext4 rootfs-b.ext4 musicos-rootfs.manifest"
    return copies(name, change((BEFORE, BEFORE.replace(old, files)), (AFTER, AFTER.replace(old, files))))


TEE = 'fi | tee -a "$REPORTS/$MISTAKES_NAME"\n\t'

in_file("scripts/a55-ci-image.sh", "ciimage", mistakes=[
    copies("image not checked first", '\tchecked_image "$out/images/rootfs-a.ext4"\n', ""),
    copies("old copies stay", 'rm -rf "$MISTAKES" "${REPORTS:?}/$MISTAKES_NAME"', 'rm -rf "${REPORTS:?}/$MISTAKES_NAME"'),
    copies("old report stays", 'rm -rf "$MISTAKES" "${REPORTS:?}/$MISTAKES_NAME"', 'rm -rf "$MISTAKES"'),
    copies("copies stay at the end", """\ttrap 'rm -rf "$MISTAKES"' EXIT\n""", ""),
    copies("exit code of a55-mistakes.py ignored", '--report "$REPORTS/$MISTAKES_NAME" || rc=$?', '--report "$REPORTS/$MISTAKES_NAME" || true'),
    copies("report says not changed", 'if [ "$after" = "$before" ]; then', "if true; then"),
    copies("changed image is no error", '[ "$after" = "$before" ] || die', ": || die"),
    compared("second slot not compared", "rootfs-a.ext4 musicos-rootfs.manifest"),
    compared("manifest not compared", "rootfs-a.ext4 rootfs-b.ext4"),
    compared("first slot not compared", "rootfs-b.ext4 musicos-rootfs.manifest"),
    copies("list of reports not enforced", TEE + LIST, TEE.rstrip("\t")),
    copies("refused reports stay", TEE + LIST, TEE + LIST.replace('rm -rf "$REPORTS"; ', "")),
    copies("no report passes", '\t[ $rc -ne 0 ] || grep -qxE', '\ttrue || grep -qxE'),
    copies("result ignored", '[ $rc -eq 0 ] || die "a mistake', ': || die "a mistake'),
    copies("mistakes.txt not on the list", '" $REPORT_NAMES $QEMU_NAMES $MISTAKES_NAME "', '" $REPORT_NAMES $QEMU_NAMES "'),
    copies("mistakes.txt not named", '<<<"$REPORT_NAMES $QEMU_NAMES $MISTAKES_NAME"', '<<<"$REPORT_NAMES $QEMU_NAMES"'),
    copies("no checksums goes on", BEFORE + ' || die "no checksums"', BEFORE + " || true"),
    copies("another proof for QEMU", '--qemu-report "$REPORTS/qemu.txt"', '--qemu-report "$REPORTS/summary.txt"'),
    copies("another folder for the copies", '--work "$MISTAKES"', '--work "$ROOT/build/a55-qemu"'),
])

in_file("scripts/a55-qemu.py", "qemu", mistakes=[
    copies("--short ignored", "for scenario in SHORT if a.short else SECONDS:", "for scenario in SECONDS:"),
    copies("--short always", "for scenario in SHORT if a.short else SECONDS:", "for scenario in SHORT:"),
    copies("short test without allow", 'SHORT = ("prepare", "allow", "start")', 'SHORT = ("prepare", "start")'),
    copies("short test with old", 'SHORT = ("prepare", "allow", "start")', 'SHORT = ("prepare", "allow", "start", "old")'),
    copies("short test says that it works", '"qemu: no errors in the short test" if a.short else WORKS', "WORKS"),
    copies("short test: errors not in the last line", 'f"qemu: {v.bad} errors" if v.bad else "qemu: no errors in the short test" if a.short else WORKS',
           '"qemu: no errors in the short test" if a.short else f"qemu: {v.bad} errors" if v.bad else WORKS'),
])

# --- accents in the music library

in_file("player/shared/pl_text.c", "accents", mistakes=[
    mistake("accents: overlong two-byte lead accepted", "p[0] >= 0xC2 && p[0] < 0xE0 ? 2", "p[0] >= 0xC0 && p[0] < 0xE0 ? 2"),
    mistake("accents: four-byte leads unknown", "p[0] >= 0xF0 && p[0] < 0xF5 ? 4 : 1", "1"),
    mistake("accents: lead bytes above F4 accepted", "p[0] < 0xF5 ? 4 : 1", "p[0] <= 0xFF ? 4 : 1"),
    mistake("accents: cut character read as not UTF-8", "if (!p[i]) return 0;", "if (!p[i]) { *cp = 0; return 1; }"),
    mistake("accents: continuation byte not checked", "        if ((p[i] & 0xC0) != 0x80) { *cp = 0; return 1; }\n", ""),
    mistake("accents: one byte encoded up to 0x80", "if (cp < 0x80) { out[0]", "if (cp <= 0x80) { out[0]", same="U+0080 has no accents to join"),
    mistake("accents: 0x800 encoded in two bytes", "if (cp < 0x800) {", "if (cp <= 0x800) {", same="U+0800 has no accents to join"),
    mistake("accents: no combining marks", "return (cp >= 0x300 && cp < 0x370) || cp == 0x3099 || cp == 0x309A;", "return cp == 0x3099 || cp == 0x309A;"),
    mistake("accents: no kana marks", " || cp == 0x3099 || cp == 0x309A;", ";"),
    mistake("accents: all marks of one class", "return cp < 0x370 ? k_class[cp - 0x300] : 8;", "return 8;"),
    mistake("accents: kana marks of class 0", "k_class[cp - 0x300] : 8;", "k_class[cp - 0x300] : 0;"),
    mistake("accents: same class does not block", "last < class ? join", "last <= class ? join"),
    mistake("accents: nothing blocks", "unsigned one = last < class ? join(cp, mark) : 0;", "unsigned one = join(cp, mark);"),
    mistake("accents: class 0 does not block", "last = class ? class : 255;", "last = class;"),
    mistake("accents: binary search ignores the mark", " || (p[0] == base && p[1] < mark)) lo", ") lo"),
    mistake("accents: pair with another mark taken", " && k_pairs[lo][1] == mark\n", "\n"),
    mistake("accents: pair of another letter taken", "k_pairs[lo][0] == base && k_pairs", "k_pairs"),
    mistake("accents: no room for the ending zero", "if (*n + (size_t)len >= cap) return 0;", "if (*n + (size_t)len > cap) return 0;"),
    mistake("accents: only one mark per letter", "#define MARKS 16", "#define MARKS 1"),
    mistake("accents: compose goes on after a letter that does not fit", "if (!put(out, cap, &n, letter, len)) break;", "if (!put(out, cap, &n, letter, len)) continue;"),
    mistake("accents: compose goes on after a mark that does not fit", "        if (k < count) break;\n", ""),
    mistake("accents: marks that did not join are lost", "while (k < count && put(", "while (0 && put("),
    mistake("accents: name keeps the folders", "base = base ? base + 1 : path;", "base = path;"),
    mistake("accents: name with a dot in a folder", "const char *dot = strrchr(base, '.');", "const char *dot = strchr(base, '.');"),
    mistake("accents: any ending is cut", "(ext && strcasecmp(dot, ext))", "0"),
    mistake("accents: ending compared with case", "strcasecmp(dot, ext)", "strcmp(dot, ext)"),
    mistake("accents: name cut before the ending goes", "    pl_compose(out, cap, whole);\n}", "    pl_compose(out, cap, base);\n}"),
    mistake("accents: small letters not known in keys", "unsigned low = cp | 0x20;", "unsigned low = cp;"),
    mistake("accents: signs after z among letters", "(cp > 'z' ? cp + 9 : cp)", "cp"),
    mistake("accents: bytes not UTF-8 at the start", "out[0] = 0xC1; return 1;", "out[0] = 1; return 1;"),
    mistake("accents: marks count in keys", "        if (is_mark(cp)) continue;\n", ""),
    mistake("accents: letters with two places not known", "if (c >= 0xF0) { memcpy(out, k_two[c - 0xF0], 2); return 2; }", "if (c >= 0xF0) c = 0;"),
    mistake("accents: only the first place of two", "memcpy(out, k_two[c - 0xF0], 2); return 2;", "memcpy(out, k_two[c - 0xF0], 1); return 1;"),
    mistake("accents: no letters from 1E00", "cp >= 0x1E00 && cp < 0x1F00 ? k_latin_more[cp - 0x1E00] : 0;", "0;"),
    mistake("accents: equal keys stay equal", "return na ? 1 : nb ? -1 : strcmp(a, b);", "return na ? 1 : nb ? -1 : 0;"),
    mistake("accents: the longer text first", "return na ? 1 : nb ? -1 : strcmp(a, b);", "return na ? -1 : nb ? 1 : strcmp(a, b);"),
])

in_file("player/shared/pl_order.c", "accents", mistakes=[
    mistake("accents: artist token is a name", '"@i18n:UNKNOWN_ARTIST", ', ""),
    mistake("accents: album token is a name", '"@i18n:UNKNOWN_ALBUM", ', ""),
    mistake("accents: scanner's unknown artist is a name", '"Unknown Artist", ', ""),
    mistake("accents: scanner's unknown album is a name", ', "Unknown Album",', ","),
    mistake("accents: empty tag is a name", "if (!s || !s[0]) return NULL;", "if (!s) return NULL;"),
    mistake("accents: artist before album artist", "t->album_artist && t->album_artist[0] ? t->album_artist : t->artist", "t->artist && t->artist[0] ? t->artist : t->album_artist"),
    mistake("accents: always the path, no title", "return t->title && t->title[0] ? t->title : t->path;", "return t->path;"),
    mistake("accents: empty title is a title", "t->title && t->title[0] ? t->title", "t->title ? t->title"),
    mistake("accents: disc 0 before disc 1", "int da = disc_a > 0 ? disc_a : 1, db = disc_b > 0 ? disc_b : 1;", "int da = disc_a, db = disc_b;"),
    mistake("accents: track 0 first", "int ta = track_a > 0 ? track_a : INT_MAX, tb = track_b > 0 ? track_b : INT_MAX;", "int ta = track_a, tb = track_b;"),
    mistake("accents: unknown first", "return a ? -1 : b ? 1 : 0;\n    return pl_compare", "return a ? 1 : b ? -1 : 0;\n    return pl_compare"),
    mistake("accents: compare without artist", "int r = known_cmp(who(a), who(b));", "int r = 0;"),
    mistake("accents: compare without album", "if (!r) r = known_cmp(known(a->album), known(b->album));", ""),
    mistake("accents: compare without numbers", "if (!r) r = numbers_cmp(a->disc, a->track, b->disc, b->track);\n    if (!r) r = pl_compare", "if (!r) r = pl_compare"),
    mistake("accents: compare without title", "if (!r) r = pl_compare(what(a), what(b));", ""),
    mistake("accents: compare without path", "return r ? r : strcmp(a->path, b->path);", "return r;"),
    mistake("accents: equal keys of names are equal", "return r ? r : strcmp(a->text, b->text);", "return r;"),
    mistake("accents: unknown first in sorts", "return a->text ? -1 : b->text ? 1 : 0;", "return a->text ? 1 : b->text ? -1 : 0;"),
    mistake("accents: ranks without artist", "int r = keyed_cmp(&a->who, &b->who);", "int r = 0;"),
    mistake("accents: ranks without album", "if (!r) r = keyed_cmp(&a->album, &b->album);", ""),
    mistake("accents: ranks without numbers", "if (!r) r = numbers_cmp(a->disc, a->track, b->disc, b->track);\n    if (!r) r = keyed_cmp", "if (!r) r = keyed_cmp"),
    mistake("accents: ranks without title", "if (!r) r = keyed_cmp(&a->what, &b->what);", ""),
    mistake("accents: ranks without path", "if (!r) r = strcmp(a->path, b->path);\n", ""),
    mistake("accents: unknown words of paths dropped", "paths ? text : known(text)", "known(text)"),
    mistake("accents: names not checked for unknown", "paths ? text : known(text)", "text"),
    mistake("accents: slash of a path is a sign", "if (*p == '/') *p = 1;", "if (*p == '/') *p = '/';"),
    mistake("accents: slash of a name is a folder", "char *p = key; paths && p < at", "char *p = key; p < at"),
    mistake("accents: names sorted as paths", "return sorted(n, get, ctx, 0);", "return sorted(n, get, ctx, 1);"),
    mistake("accents: paths sorted as names", "return sorted(n, get, ctx, 1);", "return sorted(n, get, ctx, 0);"),
    mistake("accents: dot-dot kept", "if (len == 2 && p[0] == '.' && p[1] == '.') {", "if (0) {"),
    mistake("accents: dot kept", "len && !(len == 1 && p[0] == '.')", "len"),
    mistake("accents: double slash kept", "} else if (len && !(", "} else if (!("),
    mistake("accents: root eaten by dot-dot", "int root = path[0] == '/';", "int root = 0;", same="of both paths alike"),
    mistake("accents: file name is the whole path", "r->name = hash(slash ? slash + 1 : text);", "r->name = hash(text);"),
    mistake("accents: paths compared as written", "    pl_compose(text, size, text);\n    r->composed", "    r->composed"),
    mistake("accents: paths added after a question", "if (!p || !path || p->sorted) return -1;", "if (!p || !path) return -1;"),
    mistake("accents: equal paths in any order", "return a->order - b->order;", "return b->order - a->order;"),
    mistake("accents: same bytes not preferred", "r->bytes == want.bytes ? 2 :", "r->bytes == want.bytes ? 0 :"),
    mistake("accents: same file name not preferred", "r->name == want.name ? 1 : 0;", "0;"),
    mistake("accents: the last of equal candidates", "if (now > points)", "if (now >= points)"),
    mistake("accents: every find is exact", "*exact = points == 2;", "*exact = best != NULL;"),
    mistake("accents: search starts at the first path", "if (p->rows[mid].composed < want.composed) lo = mid + 1;\n        else hi = mid;", "hi = mid;"),
    mistake("accents: a missing file is not stood for", "if (stat(line_path, &line) != 0) return 1;", "if (stat(line_path, &line) != 0) return 0;"),
    mistake("accents: any file stands for another", "return stat(track_path, &track) == 0 && line.st_dev == track.st_dev &&\n           line.st_ino == track.st_ino;", "return stat(track_path, &track) == 0;"),
])

in_file("player/daemon/library/spelling.c", "accents", mistakes=[
    mistake("accents: playlists in byte order", "return pl_compare(x, y);", "return strcmp(x, y);"),
    mistake("accents: negative id looked up", "    if (id < 0) return -1;\n", "", same="no track has it"),
    mistake("accents: another file taken for the line", "ok = sqlite3_step(st) == SQLITE_ROW &&\n             pl_stands_for((const char *)sqlite3_column_text(st, 0), line_path);", "ok = sqlite3_step(st) == SQLITE_ROW;"),
    mistake("accents: other spelling never found", "return ok ? id : -1;", "return -1;"),
])

in_file("player/frontends/lvgl/browser/m3u.c", "accents", mistakes=[
    mistake("accents: playlist name as on the card", "pl_name(e->name, sizeof(e->name), path, NULL);", 'snprintf(e->name, sizeof(e->name), "%s", ui_base_name(path));'),
    mistake("accents: playlist files in byte order", "#define NAME_CMP pl_compare", "#define NAME_CMP strcmp"),
    mistake("accents: unresolved path not asked", "    if (!exact) idx = pl_paths_find(paths, candidate, &exact);\n", ""),
    mistake("accents: line matched without exact", "idx >= 0 && (exact || pl_stands_for", "idx >= 0 && (pl_stands_for", same="the same file stands for itself"),
    mistake("accents: line takes another file", "(exact || pl_stands_for(ui_lib_borrow(idx)->path, candidate))", "1"),
    mistake("accents: line without a track accepted", "return idx >= 0 && (exact", "return (exact", same="-1 is the answer of both branches"),
])

in_file("player/frontends/lvgl/browser/files.c", "accents", mistakes=[
    mistake("accents: files in byte order of English", "int r = pl_compare(x->shown ? x->shown : x->name, y->shown ? y->shown : y->name);", "int r = strcasecmp(x->name, y->name);"),
    mistake("accents: files compared by name on the card", "x->shown ? x->shown : x->name, y->shown ? y->shown : y->name", "x->name, y->name"),
    mistake("accents: no tie break of files", "    return strcmp(x->name, y->name);\n", "    return 0;\n"),
    mistake("accents: shown name not composed", "if (s) pl_compose(s, size, text);", "if (s) memcpy(s, text, size);"),
    mistake("accents: folder queue in the order found", "idx[i] = was[order[i]];", "idx[i] = was[i];"),
    mistake("accents: folder queue sorted as names", "pl_sorted_paths(n, shown_at, paths)", "pl_sorted_names(n, shown_at, paths)"),
    mistake("accents: no shown names", "ents[n].shown = shown_copy(de->d_name);", "ents[n].shown = NULL;"),
    mistake("accents: row shows the name on the card", "UI_SHOWN(ents[i].name),", "ents[i].name,"),
])

in_file("player/frontends/lvgl/ui/ui_library.c", "accents", mistakes=[
    mistake("accents: order kept for another copy", "g_order.first == first && ", ""),
    mistake("accents: order kept for another generation", "g_order.generation == generation &&", ""),
    mistake("accents: order kept for another count", "g_order.count == n && ", ""),
    mistake("accents: order kept for other artists", " && g_order.artist_count == artists) return;", ") return;"),
    mistake("accents: ranks reversed", "g_order.ranks[ia] < g_order.ranks[ib] ? -1 : 1;", "g_order.ranks[ia] < g_order.ranks[ib] ? 1 : -1;"),
    mistake("accents: artists in the daemon's order", "idx = g_order.artists[idx];", "idx = idx;"),
    mistake("accents: artists sorted as paths", "pl_sorted_names(n, artist_at, names)", "pl_sorted_paths(n, artist_at, names)"),
    mistake("accents: screen ignores the album artist", "t->album_artist, t->artist, t->album", "NULL, t->artist, t->album"),
    mistake("accents: screen ignores the artist", "t->album_artist, t->artist, t->album", "t->album_artist, NULL, t->album"),
    mistake("accents: screen ignores the disc", "(int)t->disc_no, (int)t->track_no", "0, (int)t->track_no"),
    mistake("accents: screen ignores the track number", "(int)t->disc_no, (int)t->track_no", "(int)t->disc_no, 0"),
    mistake("accents: without memory no order", "return pl_track_cmp(&a, &b);", "return ia < ib ? -1 : 1;"),
])

in_file("player/sdk/src/mf_types.c", "accents", mistakes=[
    mistake("accents: cut text without an end", "    memset(out + cap - end, 0, end);", "    (void)end;"),
    mistake("accents: at most two bytes of a cut character", "tail < 3 && tail < n", "tail < 2 && tail < n", same="three are only a whole one"),
    mistake("accents: four-byte character of three", "lead >= 0xF0 ? 3 :", "lead >= 0xF0 ? 2 :"),
    mistake("accents: three-byte character of two", "lead >= 0xE0 ? 2 :", "lead >= 0xE0 ? 1 :"),
    mistake("accents: two-byte character of one", "lead >= 0xC0 ? 1 : 0;", "0;"),
    mistake("accents: whole character cut off", "if (tail < want)", "if (tail <= want)"),
])

in_file("player/sdk/src/mf_view.c", "accents", mistakes=[
    mistake("accents: cut text stays broken", "return mf__str_to(v, out, cap) == 1;", "return json_str_to(v, out, cap) == 1;"),
])

in_file("player/daemon/library/library.c", "accents", mistakes=[
    mistake("accents: title from the file name as on the card", "pl_name(out, outsz, path, NULL);", 'snprintf(out, outsz, "%s", strrchr(path, \'/\') ? strrchr(path, \'/\') + 1 : path);'),
    mistake("accents: daemon artists in English order", "int c = pl_compare(x->name, y->name);", "int c = strcasecmp(x->name, y->name);"),
])

in_file("player/daemon/library/store.c", "accents", mistakes=[
    mistake("accents: playlist line only as written", "IF_POLISH(if (track_id < 0) track_id = playlist_other_spelling(db, &other, candidate);)", "IF_POLISH((void)other;)"),
    mistake("accents: playlists ordered without Polish letters", 'COLLATE " PLAYLIST_ORDER "', "COLLATE NOCASE"),
    mistake("accents: daemon playlist name as on the card", "IF_POLISH(pl_compose(name, sizeof(name), name);)", ""),
])

in_file("player/daemon/media/media.c", "accents", mistakes=[
    mistake("accents: ffmpeg tags as written", "pl_compose(dst, cap, e->value);", 'snprintf(dst, cap, "%s", e->value);'),
])

in_file("player/daemon/media/taglib_probe.cpp", "accents", mistakes=[
    mistake("accents: taglib tags as written", "#define COPY_TAG(dst, cap, s) pl_compose(dst, cap, s)", '#define COPY_TAG(dst, cap, s) std::snprintf(dst, cap, "%s", s)'),
])

# --short, for CI: something of every kind of test, together a few minutes.
SHORT = """
initramfs/root-a55/init: any boot_mode is a normal start
initramfs/root-a55/init: step 4 restarts
initramfs/root-a55/init: marker not read back
initramfs/root-a55/init: no watchdog
initramfs/root-a55/init: watchdog not stopped for musicOS
initramfs/root-a55/init: kernel.panic not set
initramfs/root-a55/init: shutdown leaves the marker
br2-external/board/musicos/a55/S00a55-trial: does not count
br2-external/board/musicos/a55/S00b-a55log: writes during USB
br2-external/board/musicos/a55/S00b-a55log: the loop waits for a job
br2-external/board/musicos/post-build.sh: no counter in the image
br2-external/board/musicos/post-build.sh: no log in the image
br2-external/board/musicos/post-build.sh: S17dac of ZX300A in the image
br2-external/board/musicos/a55/S17dac: copy not checked
br2-external/board/musicos/a55/S17dac: a sum only here
initramfs/mkboot.py: kernel not compared
bootui/bootui.c: no 10 s limit
bootui/bootui.c: the end of the time takes the selected entry
bootui/bootui.c: UMS does not wait for init
bootui/ums.c: eMMC: not refused
bootui/ums.c: p29: kernel not asked
bootui/ums.c: USB: Stop mounts anyway
page/trial_state.c: confirms while covered
page/trial_state.c: finger does not confirm
page/trial.c: a dark screen counts
page/trial.c: screen shown not in the log
app/shell_trial.c: release of a key lost
settings/page_storage.c: USB mode not refused
shared/hold.h: a newer time is 49 days
daemon/core/trial.c: an old report is enough
daemon/core/trial.c: confirms without the screen
daemon/core/trial.c: counter always fine
daemon/audio/dac_guard.c: sum not compared
daemon/audio/dac_guard.c: neither stuck nor back: the mistake of ead6f45
daemon/audio/dac_guard.c: no look after hw_params
daemon/audio/out_alsa.c: plays without unmute
daemon/audio/out_alsa.c: write error: stays on
daemon/rpc/rpc_media_async.c: USB: refused only after the music stopped
daemon/storage/storage.c: p29: no second look
daemon/storage/ums_policy.c: system on p29 not refused
daemon/storage/ums_policy.c: unreadable means free
daemon/storage/ums_policy.c: p29 not asked for
sdk/src/mf_trial.c: missing field active means confirmed
""".strip().splitlines()
for m in ALL:
    m.short = str(m) in SHORT
assert sum(m.short for m in ALL) == len(SHORT), set(SHORT) - set(map(str, ALL))
