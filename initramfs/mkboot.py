#!/usr/bin/env python3
"""Put a ramdisk into a copy of the player's own p8 boot image.

  mkboot.py [--a55] STOCK_BOOT RAMDISK OUT OUT16

--a55 stops, without an image, if the original does not have its ramdisk where
the boot loader looks for it, and reads both finished files again to check them.
Without it an unusual original is taken as it is.
"""
import os
import struct
import sys

LIMIT = 16 * 1024 * 1024
MTK_MAGIC = b"\x88\x16\x88\x58"
MTK_SIZE = 512

def ramdisk_at(data, what):
    """Offset of the MediaTek header in front of the ramdisk. Exits if it is not right."""
    if len(data) < 64 or data[:8] != b"ANDROID!":
        sys.exit(f"mkboot.py: {what}: not an Android boot image")
    kernel_size, page = struct.unpack_from("<I", data, 8)[0], struct.unpack_from("<I", data, 36)[0]
    if page not in (2048, 4096, 8192) or not kernel_size:
        sys.exit(f"mkboot.py: {what}: page size {page}, kernel size {kernel_size}")
    start = page + (kernel_size + page - 1) // page * page
    head = data[start:start + MTK_SIZE]
    if data[start + MTK_SIZE:start + MTK_SIZE + 3] != b"\x1f\x8b\x08":
        sys.exit(f"mkboot.py: {what}: no gzip ramdisk {MTK_SIZE} bytes after the end of the kernel at {start}")
    if head[:4] != MTK_MAGIC:
        sys.exit(f"mkboot.py: {what}: no MediaTek header at {start}, but {head[:4].hex()}")
    if head[8:40].split(b"\0")[0] != b"ROOTFS":
        sys.exit(f"mkboot.py: {what}: the MediaTek header at {start} is not ROOTFS, but {head[8:40]!r}")
    return start

def check_finished(stock, rd, out, out16):
    """Read the finished files as the boot loader does and compare them with their sources."""
    what = "finished image"
    data = open(out, "rb").read()
    start = ramdisk_at(data, what)
    page, kernel_size = struct.unpack_from("<I", stock, 36)[0], struct.unpack_from("<I", stock, 8)[0]
    # The part before the ramdisk, padding included, is the original's.
    if data[8:12] != stock[8:12] or start != ramdisk_at(stock, "original p8") or data[page:start] != stock[page:page + kernel_size].ljust(start - page, b"\0"):
        sys.exit(f"mkboot.py: {what}: the kernel is not the original one")
    in_header, in_mtk = struct.unpack_from("<I", data, 16)[0], struct.unpack_from("<I", data, start + 4)[0]
    if in_header != MTK_SIZE + len(rd) or in_mtk != len(rd):
        sys.exit(f"mkboot.py: {what}: ramdisk size {in_header} and {in_mtk} in the headers, {len(rd)} in fact")
    if data[:16] + data[20:page] != stock[:16] + stock[20:page]:
        sys.exit(f"mkboot.py: {what}: the header differs from the original in more than the ramdisk size")
    body = start + MTK_SIZE
    if data[start + 8:body] != stock[start + 8:body]:
        sys.exit(f"mkboot.py: {what}: the MediaTek header differs from the original in more than the size")
    if data[body:body + len(rd)] != rd or data[body + len(rd):].strip(b"\0"):
        sys.exit(f"mkboot.py: {what}: the ramdisk is not the one that was built")
    if len(data) > LIMIT or open(out16, "rb").read() != data.ljust(LIMIT, b"\0"):
        sys.exit(f"mkboot.py: {what}: the 16 MiB file is not the image filled up with zeros")

def main():
    args = sys.argv[1:]
    a55 = args[:1] == ["--a55"]
    if a55:
        del args[0]
    if len(args) != 4:
        sys.exit("usage: mkboot.py [--a55] STOCK_BOOT RAMDISK OUT OUT16")
    stock, ramdisk, out, out16 = args
    data = open(stock, "rb").read()
    if a55:
        ramdisk_at(data, "original p8")
    if len(data) < 64 or data[:8] != b"ANDROID!":
        sys.exit("stock image is not an Android boot image")
    page = struct.unpack_from("<I", data, 36)[0]
    kernel_size = struct.unpack_from("<I", data, 8)[0]
    if page not in (2048, 4096, 8192):
        sys.exit(f"unexpected page size {page}")
    if page + kernel_size > len(data):
        sys.exit(f"kernel_size {kernel_size} exceeds stock image ({len(data)} bytes)")
    header = bytearray(data[:page])
    kernel = data[page:page + kernel_size]
    rd = open(ramdisk, "rb").read()

    aligned = page + ((kernel_size + page - 1) // page) * page
    # MTK/stock boot images keep a small (512-byte) gap between the
    # page-aligned kernel end and the gzip ramdisk.  Preserve that gap;
    # putting the ramdisk directly at `aligned` makes LK boot the stock
    # kernel without loading the ramdisk (stuck at boot logo).
    stock_rd_off = None
    for i in range(aligned, min(len(data), aligned + 16 * page)):
        if data[i:i+3] == b"\x1f\x8b\x08":
            stock_rd_off = i
            break
    gap = bytearray(data[aligned:stock_rd_off]) if stock_rd_off is not None else bytearray()
    # MTK ROOTFS descriptor: magic(4), ramdisk_size(4), "ROOTFS", zeros.
    if len(gap) >= 8:
        struct.pack_into("<I", gap, 4, len(rd))

    blob = bytearray(header)
    blob += kernel
    blob += b"\0" * (aligned - (page + len(kernel)))
    blob += gap
    blob += rd
    blob += b"\0" * ((page - len(rd) % page) % page)
    struct.pack_into("<I", blob, 8, len(kernel))
    struct.pack_into("<I", blob, 16, len(gap) + len(rd))
    struct.pack_into("<I", blob, 24, 0)

    limit = LIMIT
    if len(blob) > limit:
        sys.exit(f"boot image {len(blob)} bytes exceeds p8 16 MiB limit")
    if len(gap) + len(rd) >= 0xffffffff:
        sys.exit("ramdisk size does not fit the boot header")

    os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)
    open(out, "wb").write(blob)
    with open(out16, "wb") as f:
        f.write(blob)
        f.write(b"\0" * (limit - len(blob)))
    if a55:
        try:
            check_finished(data, rd, out, out16)
        except BaseException:
            os.remove(out)
            os.remove(out16)
            raise
    print(f"image={len(blob)} ramdisk={len(rd)} page={page}")

if __name__ == "__main__":
    main()
