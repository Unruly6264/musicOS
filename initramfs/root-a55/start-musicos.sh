#!/sbin/busybox sh
# Mount a musicOS image on /newroot for NW-A55: start-musicos.sh a|b
#
# Child of /init, which gives it 60 s, stops everything and does the
# switch_root itself.  Exit code 0 means ready, with the program to start in
# /tmp/newroot.init and the image in /tmp/newroot.image.  Anything else makes
# /init restart into Sony, so nothing has to be repaired here.
#
# Unlike boot.sh this does not write boot.once=sony: the marker boot.menu is
# already on disk and stays there until musicOS is confirmed to work.
#
# make_root_mounts, cleanup_newroot and try_rootfs are copies from
# ../root/boot.sh; scripts/boot-fallback-test.sh fails if they differ.
BB=/sbin/busybox
export PATH=/sbin:/system/bin:/bin
export LD_LIBRARY_PATH=/lib:/system/lib
LOG=/contents/musicOS/boot.log
log() {
    echo "musicos-boot: $*" >> /tmp/log.boot
    echo "$($BB date) $*" >> "$LOG"
    echo "musicos-boot: $*" > /dev/kmsg 2>/dev/null
}

make_root_mounts() {
    R=$1
    $BB mkdir -p $R/dev $R/proc $R/sys
    $BB umount $R/dev/pts $R/dev $R/proc $R/sys 2>/dev/null
    $BB mount -t tmpfs -o size=16m tmpfs $R/dev || { log "mount dev fail at $R"; return 1; }
    # Keep device nodes populated by devtmpfs, but do not copy sockets or
    # the initramfs property area into Sony's new root.
    for f in /dev/*; do
        [ -c "$f" -o -b "$f" -o -L "$f" ] || continue
        $BB cp -a "$f" "$R/dev/" 2>/dev/null
    done
    for d in block graphics input snd; do
        [ -d "/dev/$d" ] && $BB cp -a "/dev/$d" "$R/dev/" 2>/dev/null
    done
    $BB mkdir -p $R/dev/block $R/dev/graphics $R/dev/input $R/dev/snd $R/dev/socket $R/dev/pts $R/dev/shm
    $BB mknod $R/dev/null c 1 3 2>/dev/null
    $BB mknod $R/dev/zero c 1 5 2>/dev/null
    $BB mknod $R/dev/full c 1 7 2>/dev/null
    $BB mknod $R/dev/random c 1 8 2>/dev/null
    $BB mknod $R/dev/urandom c 1 9 2>/dev/null
    $BB mknod $R/dev/kmsg c 1 11 2>/dev/null
    $BB mknod $R/dev/tty c 5 0 2>/dev/null
    $BB mknod $R/dev/console c 5 1 2>/dev/null
    $BB mknod $R/dev/ptmx c 5 2 2>/dev/null
    $BB mknod $R/dev/mali c 10 63 2>/dev/null
    $BB mknod $R/dev/graphics/fb0 c 29 0 2>/dev/null
    $BB mknod $R/dev/loop0 b 7 0 2>/dev/null
    $BB chmod 666 $R/dev/null $R/dev/zero $R/dev/full $R/dev/random $R/dev/urandom $R/dev/tty $R/dev/ptmx $R/dev/mali $R/dev/graphics/fb0 2>/dev/null
    $BB chmod 600 $R/dev/kmsg $R/dev/console 2>/dev/null
    for n in 19 20 23 24 25 26 27 28 29; do
        $BB mknod $R/dev/block/mmcblk0p$n b 179 $n 2>/dev/null
        $BB chmod 660 $R/dev/block/mmcblk0p$n 2>/dev/null
    done
    $BB chmod 660 $R/dev/loop0 2>/dev/null
    $BB mount -t devpts devpts $R/dev/pts 2>/dev/null
    $BB mount -t proc proc $R/proc || { log "mount proc fail at $R"; return 1; }
    $BB mount -t sysfs sysfs $R/sys || { log "mount sys fail at $R"; return 1; }
    # Give the new root a bind mount of the already-mounted p29 vfat. Do NOT
    # move the original mount: the rootfs image is a file on this filesystem
    # and moving it while /dev/loop0 holds it is unnecessary and fragile.
    if ! $BB mkdir -p $R/contents; then
        log "cannot create $R/contents (read-only image missing mount point?)"
        return 1
    fi
    if $BB mount -o bind /contents $R/contents 2>/dev/null; then
        log "contents bind ok"
    else
        log "contents bind failed, trying direct vfat"
        if $BB mount -t vfat -o rw,iocharset=utf8,umask=0000 /dev/block/mmcblk0p29 $R/contents 2>/dev/null; then
            log "contents vfat mount ok"
        elif $BB mount -t vfat -o rw,umask=0000 /dev/block/mmcblk0p29 $R/contents 2>/dev/null; then
            log "contents vfat plain mount ok"
        else
            log "contents mount failed"
        fi
    fi
    if [ -d $R/contents/musicOS ]; then
        log "newroot contents/musicOS present"
    else
        log "newroot contents/musicOS missing"
    fi
    # p27 slots: only bind when the image already has the mount point (the
    # rootfs is read-only, so it cannot be created here).  Older images without
    # /opt3 simply skip this and keep loading from /contents.
    if [ -d /opt3 ] && [ "$($BB grep -c ' /opt3 ' /proc/mounts 2>/dev/null)" -gt 0 ]; then
        if $BB mkdir -p $R/opt3 2>/dev/null && $BB mount -o bind /opt3 $R/opt3 2>/dev/null; then
            log "opt3 bind ok"
        else
            log "opt3 bind skipped (no mount point in image)"
        fi
    fi
    return 0
}

cleanup_newroot() {
    # Every bind mount made by make_root_mounts() has to go before /newroot:
    # a leftover /newroot/opt3 keeps /newroot busy, so losetup -d fails and the
    # next candidate slot cannot attach /dev/loop0 (2026-12-01 评审 REV-05).
    $BB umount /newroot/contents 2>/dev/null
    $BB umount /newroot/opt3 2>/dev/null
    $BB umount /newroot/dev/pts /newroot/dev /newroot/proc /newroot/sys 2>/dev/null
    $BB umount /newroot 2>/dev/null
    $BB losetup -d /dev/loop0 2>/dev/null
}

try_rootfs() {
    img=$1
    log "try rootfs $img"
    cleanup_newroot
    $BB mkdir -p /newroot
    [ -e /dev/loop0 ] || $BB mknod /dev/loop0 b 7 0
    # -r is mandatory: without it busybox opens the backing file O_RDWR, so
    # /dev/loop0 holds a write reference on /contents (mmcblk0p29) for the whole
    # session and `mount -o remount,ro /contents` can never succeed
    # (2026-11-26 review P0-02).  The rootfs is mounted -o ro anyway.
    if ! $BB losetup -r /dev/loop0 "$img" 2>/tmp/losetup.err; then
        log "losetup fail: $($BB cat /tmp/losetup.err)"
        return 1
    fi
    # ext4 can mount ext3/4; fall back to ext3 for the old test images.
    # Rootfs is read-only: /data, /var, /run and /tmp are separate writable
    # mounts created by the rootfs init. This keeps the A/B slots immutable.
    if ! $BB mount -t ext4 -o ro /dev/loop0 /newroot 2>/tmp/mount.err; then
        log "ext4 mount fail: $($BB cat /tmp/mount.err), trying ext3"
        if ! $BB mount -t ext3 -o ro /dev/loop0 /newroot 2>/tmp/mount.err; then
            log "rootfs mount fail: $($BB cat /tmp/mount.err)"
            cleanup_newroot
            return 1
        fi
    fi
    if ! make_root_mounts /newroot; then
        log "root mounts fail for $img"
        cleanup_newroot
        return 1
    fi
    return 0
}

# Only an image that says it is for this player and may be installed.  Exactly
# one line may name each of the two, wherever in the line: a file that says it
# twice or says two things is not one that post-build.sh wrote.
RELEASE=/newroot/etc/musicos-release
allowed() {
    if [ -L $RELEASE ] || [ ! -f $RELEASE ]; then
        log "refused $1: musicos-release is missing or a link"
        return 1
    fi
    devices=0 a55=0 installs=0 yes=0
    # The last line counts even if it has no end.
    while IFS= read -r line || [ -n "$line" ]; do
        case $line in *device=*) devices=$((devices + 1)) ;; esac
        case $line in *install=*) installs=$((installs + 1)) ;; esac
        [ "$line" != device=a55 ] || a55=$((a55 + 1))
        [ "$line" != install=yes ] || yes=$((yes + 1))
    done < $RELEASE
    [ "$devices $a55 $installs $yes" != "1 1 1 1" ] || return 0
    log "refused $1: device=a55 $a55 of $devices lines, install=yes $yes of $installs"
    return 1
}

SLOT=${1:-}
case $SLOT in
a) CANDIDATES="rootfs-a.ext4 rootfs-b.ext4 rootfs.ext4" ;;
b) CANDIDATES="rootfs-b.ext4 rootfs-a.ext4 rootfs.ext4" ;;
*) log "unknown slot"; exit 2 ;;
esac
log "slot=$SLOT candidates=$CANDIDATES"
$BB rm -f /tmp/newroot.init /tmp/newroot.image
# musicOS keeps its settings and logs on p27, the menu needed it read-only.
$BB mount -o remount,rw /opt3 2>/dev/null || log "opt3 remount rw failed"
# p27 first, /contents for images installed before the move (ADR-0095).
for dir in /opt3/musicOS /contents/musicOS; do
    for name in $CANDIDATES; do
        img=$dir/$name
        [ -f "$img" ] || continue
        try_rootfs "$img" || continue
        # Before boot.default is written: a refused image is never remembered.
        allowed "$img" || { cleanup_newroot; continue; }
        if [ -x /newroot/sbin/init ]; then
            NEWINIT=/sbin/init
        elif [ -x /newroot/init ]; then
            NEWINIT=/init
        else
            log "no executable init in $img; trying next candidate"
            cleanup_newroot
            continue
        fi
        # Remember the slot that works, as boot.sh does.
        case $name in
        rootfs-a.ext4) echo a > /contents/musicOS/boot.default ;;
        rootfs-b.ext4) echo b > /contents/musicOS/boot.default ;;
        esac
        log "ready: $img -> $NEWINIT"
        echo "$img" > /tmp/newroot.image
        echo "$NEWINIT" > /tmp/newroot.init
        exit 0
    done
done
log "no usable rootfs for slot=$SLOT"
exit 1
