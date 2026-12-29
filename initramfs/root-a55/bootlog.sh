#!/sbin/busybox sh
# Keeps what happened during a start in /contents/musicOS/logs/NNNN on NW-A55,
# where a computer can read it through Sony's USB mode.
#
#   bootlog.sh new     a folder for this start, before the menu
#   bootlog.sh write   what is new since the last call
#   bootlog.sh sony    no folder: a start that goes straight to Sony is noted in
#                      the last one, so that such starts push no log out
#
# Child of /init, which gives it a time limit, never runs two at a time, keeps
# USB away meanwhile and stops calling after the first exit code other than 0.
# Nothing depends on this file: without it, or without one of its commands, the
# player starts in the same way and only the log is missing.
#
# In /tmp, written by /init, menu.sh, start-musicos.sh and /bootui:
#   stage.log     "UPTIME STAGE", one line for each     stage.now   the last one
#   log.boot      their messages                        boot.mode   how it started
#   keydiag.txt, bootui.log, ums.log
# In /tmp/log, only for this file:
#   folder        number of the folder                  dd          "fsync" if dd can do that
#   lines.NAME    lines of /tmp/NAME already written    last        last line of dmesg, as it is
#   state         stage of the last state.txt           full.NAME   NAME takes no more
# musicOS finds folder and last in /dev/musicos-log.
#
# Everything is collected and cleaned in /tmp first.  /contents is only touched
# after that, and only while it is mounted.
BB=/sbin/busybox
export PATH=/sbin:/system/bin:/bin
export LD_LIBRARY_PATH=/lib:/system/lib

L=/tmp/log
LOGS=/contents/musicOS/logs
KEEP=10         # folders
ROOM=51200      # KiB that have to stay free
DIR= SYNC= UP= REST= STAGE= MODE=

give_up() { echo "log: $*" >> /tmp/log.boot; exit 1; }
mounted() { # mounted DIR
    local src dir rest
    while read -r src dir rest; do [ "$dir" != "$1" ] || return 0; done < /proc/mounts
    return 1
}
# The last number before a "NN%": a long device name breaks the line of df.
room() {
    local w before= free=
    for w in $($BB df -k /contents 2>/dev/null); do
        case $w in [0-9]*%) free=$before ;; esac
        before=$w
    done
    case $free in ''|*[!0-9]*) return 1 ;; esac
    [ $free -ge $ROOM ]
}

# --- nothing that identifies the player or its network ---------------------------
# The kernel log also holds the command line, and with it the serial number.
clean() {
    local w serial=
    for w in $($BB cat /proc/cmdline 2>/dev/null); do
        case $w in androidboot.serialno=*) serial=${w#*=} ;; esac
    done
    $BB grep -viE 'command line|serial' | $BB grep -vF "${serial:-androidboot.serialno}" | $BB sed \
        -e 's/[0-9A-Fa-f]\{2\}\([:-][0-9A-Fa-f]\{2\}\)\{5\}/[mac]/g' \
        -e 's/[0-9]\{1,3\}\(\.[0-9]\{1,3\}\)\{3\}/[ip]/g' \
        -e 's/[0-9A-Fa-f]\{1,4\}\(:[0-9A-Fa-f]\{1,4\}\)\{7\}/[ip]/g' \
        -e 's/[0-9A-Fa-f]\{1,4\}\(:[0-9A-Fa-f]\{1,4\}\)*::[0-9A-Fa-f:]*/[ip]/g'
}

# --- collecting, in /tmp ---------------------------------------------------------
new_lines() { # new_lines NAME: what /tmp/NAME got since the last call
    local n=0
    [ -s "/tmp/$1" ] || return 1
    [ ! -s "$L/lines.$1" ] || read -r n < "$L/lines.$1"
    $BB tail -n +$((n + 1)) "/tmp/$1" > $L/new
    [ -s $L/new ] || return 1
    echo $((n + $($BB wc -l < $L/new))) > "$L/lines.$1"
}
stage_part() { # our own words, so there is nothing to clean
    new_lines stage.log || return 1
    $BB cat $L/new > $L/stage.txt
}
boot_part() {
    local name
    for name in log.boot keydiag.txt bootui.log ums.log; do
        new_lines $name || continue
        echo "== $name"
        $BB cat $L/new
    done | clean > $L/boot.txt
}
kernel_part() {
    local from=2 last= n gap= # the first line may begin inside the serial number
    $BB dmesg > $L/dmesg 2>/dev/null
    [ -s $L/dmesg ] || return 0
    [ ! -s $L/last ] || IFS= read -r last < $L/last
    if [ -n "$last" ]; then
        n=$($BB grep -nF "$last" $L/dmesg | $BB tail -n 1)
        n=${n%%:*}
        case $n in
        ''|*[!0-9]*) gap="== gap: the kernel has dropped lines" ;;
        *) from=$((n + 1)) ;;
        esac
    fi
    {
        [ -z "$gap" ] || echo "$gap"
        $BB tail -n +$from $L/dmesg | clean
    } > $L/kernel.txt
    $BB tail -n 1 $L/dmesg > $L/last
}
state_part() { # once for each stage
    local f v before=
    [ ! -s $L/state ] || read -r before < $L/state
    [ "$before" != "$STAGE" ] || return 0
    echo "$STAGE" > $L/state
    {
        echo "== $UP $STAGE"
        $BB cat /proc/mounts /proc/modules 2>/dev/null
        $BB head -n 4 /proc/meminfo 2>/dev/null
        for f in /sys/class/power_supply/*/online /sys/class/power_supply/battery/status \
            /sys/class/power_supply/battery/capacity /sys/class/power_supply/battery/voltage_now \
            /sys/class/switch/*/state /sys/class/leds/lcd-backlight/brightness; do
            v=
            [ ! -r "$f" ] || read -r v 2>/dev/null < "$f"
            [ -z "$v" ] || echo "$f=$v"
        done
    } | clean > $L/state.txt
}

# --- writing, to /contents -------------------------------------------------------
find_dd() { # is not everywhere, and conv=fsync even less
    echo x > $L/try
    $BB dd if=$L/try conv=fsync 2>/dev/null >> $L/tried && [ -s $L/tried ] && echo fsync > $L/dd
}
size() { $BB wc -c < "$1"; }
# The beginning and the newest end stay.  Without dd only the beginning.
cut_middle() { # cut_middle FILE KIB
    local bytes
    bytes=$(size "$1")
    [ $bytes -gt $(($2 * 1024)) ] || return 0
    SYNC=1
    {
        $BB dd if="$1" bs=1024 count=$(($2 / 2)) && echo && echo "== cut ==" &&
            $BB dd if="$1" bs=1024 skip=$((bytes / 1024 - $2 / 4))
    } 2>/dev/null > "$1.new" && $BB mv "$1.new" "$1" && return
    $BB rm -f "$1.new"
    echo full > "$L/full.${1##*/}"
}
append() { # append NAME KIB: /tmp/log/NAME to the file of that name
    [ -s "$L/$1" ] && [ ! -e "$L/full.$1" ] || return 0
    [ -e "$DIR/$1" ] || SYNC=1 # fsync does not save the name of a new file
    if [ -s $L/dd ]; then
        $BB dd if="$L/$1" conv=fsync 2>/dev/null >> "$DIR/$1" || return 1
    else
        $BB cat "$L/$1" >> "$DIR/$1" || return 1
    fi
    $BB rm -f "$L/$1"
    cut_middle "$DIR/$1" $2
}
append_all() {
    append stage.txt 64 && append boot.txt 128 && append kernel.txt 1024 && append state.txt 64 ||
        give_up "cannot write"
}
saved() { [ -z "$SYNC" ] || $BB sync; }
last_kmsg() { # its beginning may be cut inside the serial number, too
    [ -r /proc/last_kmsg ] || return 0
    {
        echo "== before the start with $MODE"
        $BB tail -n +2 /proc/last_kmsg | clean
    } > $L/last_kmsg.txt
    append last_kmsg.txt 256
}
# COUNT of the folders, LAST number, BEFORE: the last folder
look_around() {
    local d
    COUNT=0 LAST= BEFORE=
    for d in $LOGS/[0-9][0-9][0-9][0-9]; do
        [ -e "$d" ] || continue
        LAST=${d##*/}
        [ -d "$d" ] || continue
        COUNT=$((COUNT + 1)) BEFORE=$d
    done
}
note_in_last() { # note_in_last WORDS
    [ -n "$BEFORE" ] || return 0
    DIR=$BEFORE
    echo "next start: $*" > $L/stage.txt
    append stage.txt 64
}

# --- what /init asks for ---------------------------------------------------------
new() {
    local d n
    mounted /contents && $BB mkdir -p $LOGS || give_up "no folder for logs"
    look_around
    for d in $LOGS/[0-9][0-9][0-9][0-9]; do
        [ $COUNT -ge $KEEP ] || break
        [ -d "$d" ] || continue
        $BB rm -rf "$d"
        COUNT=$((COUNT - 1))
    done
    room || give_up "less than 50 MiB free, or nobody knows"
    find_dd
    note_in_last "$MODE"
    $BB rm -f $L/full.stage.txt # that was the last folder, not the new one
    # 0008 is an octal number, and a wrong one.
    n=${LAST:-0}
    while :; do case $n in 0?*) n=${n#0} ;; *) break ;; esac; done
    n=$((n + 1))
    case $n in ?) n=000$n ;; ??) n=00$n ;; ???) n=0$n ;; ????) ;; *) give_up "no number left" ;; esac
    DIR=$LOGS/$n
    $BB mkdir "$DIR" || give_up "no folder $n"
    echo $n > $L/folder
    # Where it stands goes first: the next step may stop the whole player.
    stage_part
    append stage.txt 64 || give_up "cannot write"
    $BB sync
    SYNC=
    if [ -f /contents/musicOS/boot.log ] && [ $(size /contents/musicOS/boot.log) -gt 262144 ]; then
        $BB mv /contents/musicOS/boot.log /contents/musicOS/boot.log.old
        SYNC=1
    fi
    boot_part
    kernel_part
    state_part
    append_all
    last_kmsg
    saved
    read -r d REST < /proc/uptime
    echo "log: folder $n, begun at $UP, ready at $d" >> /tmp/log.boot
}
write() {
    local n=
    read -r n 2>/dev/null < $L/folder
    [ -n "$n" ] || give_up "no folder yet"
    DIR=$LOGS/$n
    # So the last line always tells where it stands.
    stage_part || echo "$UP alive, $STAGE" > $L/stage.txt
    boot_part
    kernel_part
    state_part
    mounted /contents && [ -d "$DIR" ] && room || give_up "folder $n cannot be used"
    append_all
    saved
    if mounted /newroot/dev; then # for the log of musicOS
        $BB mkdir -p /newroot/dev/musicos-log
        $BB cp $L/folder $L/last /newroot/dev/musicos-log/
    fi
    return 0
}
sony() {
    mounted /contents || return 0
    look_around
    [ -n "$BEFORE" ] || return 0
    room || return 0
    find_dd
    note_in_last "straight to Sony, $MODE"
    last_kmsg
    saved
}

$BB mkdir -p $L
read -r UP REST 2>/dev/null < /proc/uptime
[ ! -s /tmp/stage.now ] || read -r STAGE < /tmp/stage.now
[ ! -s /tmp/boot.mode ] || read -r MODE < /tmp/boot.mode
case ${1:-} in
new|write|sony) "$1" ;;
*) exit 2 ;;
esac
