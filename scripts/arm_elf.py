"""ARM programs without tools: what they need, and which system calls they make.

For scripts/kernel-310-check.py.  Elf(data) gives the dynamic symbols, libraries
and the oldest kernel; Elf.calls() the numbers of the system calls made with svc
or through syscall() of glibc.  The number is looked for backwards from the call,
through simple moves and constants, in ARM and in Thumb code.  Whatever is more
complicated counts as None, "not determined": never as "none".
"""
import re
import struct
from array import array

EM_ARM, ET_EXEC, ET_DYN = 40, 2, 3
R_ARM_ABS32, R_ARM_GLOB_DAT, R_ARM_JUMP_SLOT = 2, 21, 22
SHT_PROGBITS, SHT_DYNSYM, SHT_REL, SHT_DYNAMIC, SHF_EXEC = 1, 11, 9, 6, 4
PT_INTERP, PT_NOTE, DT_NEEDED = 3, 4, 1
FAR = 48                             # instructions to look back
CLOBBERED = (0, 1, 2, 3, 12, 14)     # by a function call


class ElfError(Exception):
    pass


def u16(b, at):
    return struct.unpack_from("<H", b, at)[0]


def u32(b, at):
    return struct.unpack_from("<I", b, at)[0]


def text(b, at):
    return b[at:b.index(b"\0", at)].decode("latin-1")


class Section:
    def __init__(self, data, at, names):
        (name, self.type, self.flags, self.addr, self.offset, self.size, self.link, self.info, _,
         self.entry) = struct.unpack_from("<10I", data, at)
        self.name = text(names, name) if names else ""
        self.data = b"" if self.type == 8 else data[self.offset:self.offset + self.size]


class Elf:
    def __init__(self, data):
        if data[:6] != b"\x7fELF\1\1" or len(data) < 52 or u16(data, 18) != EM_ARM:
            raise ElfError("not a program for ARM, 32 bit")
        try:
            self._read(data)
        except (struct.error, ValueError, IndexError) as e:
            raise ElfError("damaged: %s" % e)

    def _read(self, data):
        self.type = u16(data, 16)
        phoff, shoff = u32(data, 28), u32(data, 32)
        phsize, phnum, shsize, shnum, names = struct.unpack_from("<5H", data, 42)
        if not shoff or not shnum:
            raise ElfError("no list of sections")
        table = Section(data, shoff + names * shsize, b"").data
        self.sections = [Section(data, shoff + i * shsize, table) for i in range(shnum)]
        segments = [struct.unpack_from("<8I", data, phoff + i * phsize) for i in range(phnum)]
        kinds = [s[0] for s in segments]
        dynamic = self._one(SHT_DYNAMIC)
        symbols = self._one(SHT_DYNSYM)
        self.dynamic = dynamic is not None
        self.libraries, self.symbols, self.imports = [], [], {}
        if dynamic:
            strings = self.sections[dynamic.link].data
            for tag, value in struct.iter_unpack("<2I", dynamic.data[:len(dynamic.data) // 8 * 8]):
                if tag == DT_NEEDED:
                    self.libraries.append(text(strings, value))
        if symbols:
            strings = self.sections[symbols.link].data
            for name, _value, _size, info, _other, where in struct.iter_unpack("<3I2BH", symbols.data):
                name = text(strings, name)
                self.symbols.append(name)
                if where == 0 and name:
                    self.imports[name] = "weak" if info >> 4 == 2 else "import"
        # libc.so.6 can be started as well, but is a library all the same.
        self.program = self.type == ET_EXEC or (PT_INTERP in kinds and not any(s.name == ".gnu.version_d" for s in self.sections))
        self.kernel = None
        for kind, offset, _v, _p, size, *_ in segments:
            if kind == PT_NOTE:
                self.kernel = self.kernel or self._abi(data[offset:offset + size])
        self.code = [s for s in self.sections if s.flags & SHF_EXEC and s.data]

    def _one(self, kind):
        found = [s for s in self.sections if s.type == kind]
        if len(found) > 1:
            raise ElfError("section type %d %d times" % (kind, len(found)))
        return found[0] if found else None

    @staticmethod
    def _abi(note):
        at = 0
        while at + 12 <= len(note):
            name, desc, kind = struct.unpack_from("<3I", note, at)
            body = at + 12 + (name + 3 & ~3)
            if kind == 1 and note[at + 12:at + 12 + name] == b"GNU\0":
                system, *version = struct.unpack_from("<4I", note, body)
                if system != 0:
                    raise ElfError("for another system than Linux")
                return tuple(version)
            at = body + (desc + 3 & ~3)
        return None

    # --- system calls ---------------------------------------------------------

    def calls(self):
        """[(address, how, set of numbers; None in it: not determined)]
        how: "svc", "syscall()", or "svc?" where it may also be something else."""
        found = []
        for s in self.code:
            for m in re.finditer(rb"\0\0\0[\x0f\x1f\x2f\x3f\x4f\x5f\x6f\x7f\x8f\x9f\xaf\xbf\xcf\xdf\xef]", s.data):
                if (s.addr + m.start()) % 4 == 0:
                    found.append((s.addr + m.start(), "svc", self._arm(s, m.start(), 7)))
            for m in re.finditer(rb"\0\xdf", s.data):
                if (s.addr + m.start()) % 2 == 0:
                    values = self._thumb(s, m.start(), 7)
                    # In ARM code and in constants the same bytes are something else.
                    found.append((s.addr + m.start(), "svc?" if values == {None} else "svc", values))
        if "syscall" in self.imports:
            stubs = self._stubs("syscall")
            for s in self.code:
                found += [(s.addr + at, "syscall()", self._arm(s, at, 0)) for at in self._arm_calls(s, stubs)]
                found += [(s.addr + at, "syscall()", self._thumb(s, at, 0)) for at in self._thumb_calls(s, stubs)]
            for address in self._slots("syscall", (R_ARM_ABS32, R_ARM_GLOB_DAT)):
                found.append((address, "syscall()", {None}))        # called through a pointer
            if not any(how == "syscall()" for _, how, _ in found):
                found.append((0, "syscall()", {None}))
        return sorted(found, key=lambda f: f[:2])

    def _slots(self, name, kinds):
        found = []
        for s in self.sections:
            if s.type == SHT_REL:
                for offset, info in struct.iter_unpack("<2I", s.data):
                    if info & 255 in kinds and info >> 8 < len(self.symbols) and self.symbols[info >> 8] == name:
                        found.append(offset)
        return found

    def _stubs(self, name):
        """Where the program jumps to call this function (.plt)."""
        slots, stubs = set(self._slots(name, (R_ARM_JUMP_SLOT,))), set()
        for s in self.code:
            if not s.name.startswith(".plt"):
                continue
            for at in range(0, len(s.data) - 11, 4):
                w = u32(s.data, at)
                if w & 0xfffff000 != 0xe28fc000:                     # add ip, pc, #
                    continue
                address, next_ = s.addr + at + 8 + immediate(w), at + 4
                while next_ + 4 <= len(s.data) and u32(s.data, next_) & 0xfffff000 == 0xe28cc000:
                    address, next_ = address + immediate(u32(s.data, next_)), next_ + 4
                if next_ + 4 <= len(s.data) and u32(s.data, next_) & 0xfffff000 == 0xe5bcf000:  # ldr pc, [ip, #]!
                    if (address + (u32(s.data, next_) & 0xfff)) & 0xffffffff in slots:
                        stubs |= {s.addr + at, s.addr + at - 4}      # 4 before: from Thumb
        return stubs

    @staticmethod
    def _arm_calls(s, targets):
        found = []
        words = array("I", s.data[:len(s.data) // 4 * 4])
        for i, w in enumerate(words):
            if w & 0x0e000000 == 0x0a000000:                         # b, bl, blx
                step = (w & 0xffffff ^ 0x800000) - 0x800000 << 2
                if (s.addr + i * 4 + 8 + step) & 0xffffffff in targets:
                    found.append(i * 4)
        return found

    @staticmethod
    def _thumb_calls(s, targets):
        found = []
        half = array("H", s.data[:len(s.data) // 2 * 2])
        for i in range(len(half) - 1):
            a, b = half[i], half[i + 1]
            if a & 0xf800 == 0xf000 and b & 0x8000 and (b & 0x5000 or not b & 1):   # b.w, bl, blx
                sign = a >> 10 & 1
                i1, i2 = 1 ^ (b >> 13 & 1) ^ sign, 1 ^ (b >> 11 & 1) ^ sign
                step = (i1 << 23 | i2 << 22 | (a & 0x3ff) << 12 | (b & 0x7ff) << 1) - (sign << 24)
                pc = s.addr + i * 2 + 4
                if not b & 0x1000 and b & 0x4000:
                    pc &= ~3                                         # blx, to ARM code
                if (pc + step) & 0xffffffff in targets:
                    found.append(i * 2)
        return found

    def _load(self, address):
        for s in self.sections:
            if s.addr and s.addr <= address and address + 4 <= s.addr + len(s.data):
                return u32(s.data, address - s.addr)
        return None

    def _arm(self, s, at, reg):
        """What can be in this register before the instruction at `at`?"""
        values = set()
        for _ in range(FAR):
            at -= 4
            if at < 0:
                break
            w = u32(s.data, at)
            always = w >> 28 == 14
            if w >> 25 == 0x7d:                                      # blx
                always, w = True, 0xeb000000
            elif w >> 28 == 15:
                continue
            kind = w >> 25 & 7
            if kind == 5:                                            # branch
                if w >> 24 & 1:
                    if reg in CLOBBERED:
                        break
                elif always:
                    break
                continue
            d, n = w >> 12 & 15, w >> 16 & 15
            value, source, writes = None, None, (d, n)
            if w & 0x0ffffff0 == 0x012fff30:                         # blx register
                if reg in CLOBBERED:
                    break
                continue
            if w & 0x0ffffff0 == 0x012fff10:                         # bx
                if always:
                    break
                continue
            if w & 0x0ff00000 == 0x03000000:                         # movw
                value, writes = (w >> 4 & 0xf000) | w & 0xfff, (d,)
            elif w & 0x0fef0000 == 0x03a00000:                       # mov #
                value, writes = immediate(w), (d,)
            elif w & 0x0fef0000 == 0x03e00000:                       # mvn #
                value, writes = ~immediate(w) & 0xffffffff, (d,)
            elif w & 0x0fef0ff0 == 0x01a00000:                       # mov register
                source, writes = w & 15, (d,)
            elif w & 0x0f7f0000 == 0x051f0000:                       # ldr from the constants
                value = self._load(s.addr + at + 8 + (w & 0xfff) * (1 if w >> 23 & 1 else -1))
                writes = (d,)
            elif kind == 4:                                          # ldm, stm
                if w >> 20 & 1 and w >> reg & 1 or w >> 21 & 1 and n == reg:
                    writes = (reg,)
                elif w >> 20 & 1 and w >> 15 & 1 and always:         # return
                    break
                else:
                    continue
            elif kind in (0, 1) and w >> 23 & 3 == 2 and w >> 20 & 1 and not (kind == 0 and w & 0x90 == 0x90):
                continue                                             # tst, teq, cmp, cmn
            elif kind in (0, 1) and w & 0x90 != 0x90 or kind == 1:
                writes = (d,)
            elif kind in (2, 3) and not (kind == 3 and w & 16):      # ldr, str
                writes = ((d,) if w >> 20 & 1 else ()) + ((n,) if not w >> 24 & 1 or w >> 21 & 1 else ())
            if 15 in writes and always and kind in (0, 1, 2, 3) and w >> 12 & 15 == 15:
                break                                                # jump
            if reg not in writes:
                continue
            if source is not None and always:
                reg = source
                continue
            values.add(value)
            if always:
                return values
        return values | {None}

    def _thumb(self, s, at, reg):
        for start in range(max(at - FAR * 2, s.addr & 1), at, 2):
            steps, here = [], start
            while here < at:
                wide = u16(s.data, here) >> 11 in (0x1d, 0x1e, 0x1f)
                steps.append((here, wide))
                here += 4 if wide else 2
            if here == at:
                break
        else:
            return {None}
        for here, wide in reversed(steps):
            a = u16(s.data, here)
            pc = (s.addr + here + 4) & ~3
            value, source = None, None
            if wide:
                b = u16(s.data, here + 2)
                if a & 0xf800 == 0xf000 and b & 0x8000:              # branches
                    if b & 0x4000:
                        if reg in CLOBBERED:
                            break
                    elif b & 0x1000:
                        break
                    continue
                d = b >> 8 & 15
                low = (a >> 10 & 1) << 11 | (b >> 12 & 7) << 8 | b & 255
                if a & 0xfbf0 == 0xf240:                             # movw
                    value, writes = (a & 15) << 12 | low, (d,)
                elif a & 0xfbef == 0xf04f:                           # mov.w #
                    value, writes = thumb_immediate(low), (d,)
                elif a & 0xff7f == 0xf85f:                           # ldr.w from the constants
                    value = self._load(pc + (b & 0xfff) * (1 if a & 0x80 else -1))
                    writes = (b >> 12,)
                elif a & 0xffd0 == 0xe890 and b >> 15:               # pop.w with pc
                    break
                elif a & 0xfe00 == 0xe800 and a & 0x40 == 0:         # ldm, stm
                    writes = tuple(r for r in range(16) if b >> r & 1) if a & 16 else ()
                    writes += (a & 15,) if a & 32 else ()
                else:
                    writes = (d, b >> 12, a & 15)
            elif a & 0xf800 == 0x2000:                               # movs #
                value, writes = a & 255, (a >> 8 & 7,)
            elif a & 0xff00 == 0x4600:                               # mov register
                source, writes = a >> 3 & 15, (a >> 4 & 8 | a & 7,)
            elif a & 0xffc0 == 0:                                    # movs register
                source, writes = a >> 3 & 7, (a & 7,)
            elif a & 0xf800 == 0x4800:                               # ldr from the constants
                value, writes = self._load(pc + (a & 255) * 4), (a >> 8 & 7,)
            elif a & 0xff80 == 0x4780:                               # blx register
                if reg in CLOBBERED:
                    break
                continue
            elif a & 0xff80 == 0x4700 or a & 0xff00 == 0xbd00 or a & 0xf800 == 0xe000:
                break                                                # bx, pop with pc, b
            elif a < 0x2000 or 0x4000 <= a < 0x4400 or a & 0xff00 in (0xb200, 0xba00):
                writes = () if a & 0xff80 == 0x4280 or a & 0xffc0 in (0x4200, 0x42c0) else (a & 7,)
            elif a & 0xf000 == 0x3000 or a & 0xf000 == 0xa000:
                writes = (a >> 8 & 7,)
            elif a & 0xff00 == 0x4400:
                writes = (a >> 4 & 8 | a & 7,)
            elif 0x5600 <= a < 0x6000 or 0x6000 <= a < 0x9000 and a & 0x800:
                writes = (a & 7,)
            elif a & 0xf800 == 0x9800:
                writes = (a >> 8 & 7,)
            elif a & 0xfe00 == 0xbc00 or a & 0xf000 == 0xc000:       # pop, ldm, stm
                writes = tuple(r for r in range(8) if a >> r & 1) if a & 0xf800 != 0xc000 else ()
                writes += (a >> 8 & 7,) if a & 0xf000 == 0xc000 else ()
            else:
                continue
            if reg not in writes:
                continue
            if source is not None:
                reg = source
                continue
            return {value}
        return {None}


def immediate(w):
    value, turn = w & 255, (w >> 8 & 15) * 2
    return (value >> turn | value << 32 - turn) & 0xffffffff if turn else value


def thumb_immediate(low):
    value = low & 255
    if low >> 10 == 0:
        return (value, value * 0x10001, value * 0x1000100, value * 0x1010101)[low >> 8]
    value, turn = value & 127 | 128, low >> 7
    return (value >> turn | value << 32 - turn) & 0xffffffff
