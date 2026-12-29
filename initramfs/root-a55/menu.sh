#!/sbin/busybox sh
# Display, buttons and the boot menu on NW-A55.
#
# Child of /init, which has confirmed the marker boot.menu before.  Anything
# here may hang or fail: /init watches for the first frame, the following ones
# and the exit code, and restarts into Sony.  So there are no limits, no
# repairs and no emergency screen in this file.  The exit code is that of
# /bootui; /tmp/boot.choice counts only together with 0.
BB=/sbin/busybox
export PATH=/sbin:/system/bin:/bin
export LD_LIBRARY_PATH=/lib:/system/lib

logi() { echo "menu: $*" >> /tmp/boot.log; echo "menu: $*" >> /tmp/log.boot; }
stage() { # as in init: what comes next, in case it never ends
    up=
    read -r up rest 2>/dev/null < /proc/uptime
    echo "$up menu: $*" >> /tmp/stage.log
    echo "menu: $*" > /tmp/stage.now
}

# p19 has the display and button drivers and the Mali libraries for /bootui.
mount_system() {
    $BB mkdir -p /system
    $BB grep -q ' /system ' /proc/mounts 2>/dev/null && return 0
    $BB mount -t ext4 -o ro /dev/block/mmcblk0p19 /system 2>/dev/null
}
load_module() {
    name=$1
    shift
    stage "loading $name"
    if $BB insmod "/system/lib/modules/$name" "$@" 2>/dev/null; then
        logi "$name loaded"
    else
        logi "$name not loaded"
    fi
}
# Not to /contents: the kernel log also holds the serial number, which only
# bootlog.sh takes out.
key_report() {
    echo "== lsmod"
    $BB lsmod | $BB grep -E 'wm_key|lcd'
    echo "== params"
    for f in /sys/module/wm_key/parameters/*; do echo "${f##*/}=$($BB cat "$f" 2>/dev/null)"; done
    echo "== dmesg"
    $BB dmesg | $BB grep -iE 'wm_key|icx|key|eint|kpd' | $BB tail -n 100
    echo "== interrupts"
    $BB cat /proc/interrupts
    echo "== input devices"
    $BB cat /proc/bus/input/devices
}

stage "mounting /system"
mount_system || logi "system mount failed"
load_module lcd.ko
/sbin/ueventd < / &
# The menu looks for images on p27; without it there is just nothing to choose.
stage "mounting p27"
$BB mkdir -p /opt3
if $BB mount -t ext4 -o ro /dev/block/mmcblk0p27 /opt3 2>/dev/null; then
    logi "opt3 mounted"
else
    logi "opt3 mount failed"
fi
load_module wm_key.ko eint_num_key_wake=6
$BB sleep 1 # ueventd creates the input nodes
key_report > /tmp/keydiag.txt 2>&1
logi "launching bootui"
stage "bootui started"
/bootui
RC=$?
logi "bootui ended with $RC"
exit $RC
