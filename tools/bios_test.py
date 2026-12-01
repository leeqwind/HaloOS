"""Execute the ISO bootstrap against synthetic BIOS interrupts; stop at the kernel entry."""

import struct
import sys
import re

import build

sys.path.insert(0, str(build.BUILD / "devtools/bios-test"))
from unicorn import Uc, UC_ARCH_X86, UC_MODE_16, UC_HOOK_INTR, UC_HOOK_CODE
from unicorn import x86_const as x


def exercise(disc, symbols, fault=None):
    cpu = Uc(UC_ARCH_X86, UC_MODE_16)
    cpu.mem_map(0, 128 << 20)
    read, write = cpu.mem_read, cpu.mem_write
    reg, setreg = cpu.reg_read, cpu.reg_write
    boot = struct.unpack_from("<I", disc, 17 * 2048 + 71)[0]
    _, _, segment, _, _, sectors, block = struct.unpack_from(
        "<BBHBBHI", disc, boot * 2048 + 32
    )
    addr = segment << 4
    write(addr, disc[block * 2048 : block * 2048 + sectors * 512])
    kernel_lba, _, end = struct.unpack("<III", read(addr + 13, 12))
    kernel = disc[kernel_lba * 2048 :]
    pe = struct.unpack_from("<I", kernel, 60)[0]
    base = struct.unpack_from("<Q", kernel, pe + 48)[0]
    entry = base + struct.unpack_from("<I", kernel, pe + 40)[0]
    write(end - 16, b"Z" * 16)
    setreg(x.UC_X86_REG_DL, 0xE0)
    reads = []
    reached = False
    entered = False
    reported = False

    def interrupt(uc, number, _):
        nonlocal reported
        ax = reg(x.UC_X86_REG_AX)
        di = (reg(x.UC_X86_REG_ES) << 4) + reg(x.UC_X86_REG_DI)
        si = (reg(x.UC_X86_REG_DS) << 4) + reg(x.UC_X86_REG_SI)
        if number == 0x12:
            setreg(x.UC_X86_REG_AX, 640)
        elif number == 0x15 and ax == 0xE820:
            assert reg(x.UC_X86_REG_EDX) == 0x534D4150
            size = 8 << 20 if fault == "ram" else 127 << 20
            write(di, struct.pack("<QQI", 0x100000, size, 1))
            setreg(x.UC_X86_REG_ECX, 20)
            setreg(x.UC_X86_REG_EBX, 0)
            setreg(x.UC_X86_REG_EAX, 0x534D4150)
        elif number == 0x10 and ax == 0x4F00:
            write(di + 4, struct.pack("<H", 0x300))
            write(di + 14, struct.pack("<HH", 0, 0x380))
            write(0x3800, struct.pack("<3H", 0x118, 0x144, 0xFFFF))
            setreg(x.UC_X86_REG_AX, 0x4F)
        elif number == 0x10 and ax == 0x4F01:
            good = reg(x.UC_X86_REG_CX) == 0x144 and fault != "video"
            write(di, struct.pack("<H", 0x91))
            write(di + 18, struct.pack("<HH", 1024 if good else 640, 768))
            write(di + 25, b"\x20\0\x06")
            write(di + 40, struct.pack("<I", 0xE0000000))
            write(di + 50, struct.pack("<H", 4096))
            write(di + 54, bytes((8, 16, 8, 8, 8, 0)))
            setreg(x.UC_X86_REG_AX, 0x4F)
        elif number == 0x10 and ax == 0x4F02:
            assert reg(x.UC_X86_REG_BX) == 0x4144
            setreg(x.UC_X86_REG_AX, 0x4F)
        elif number == 0x13 and ax >> 8 == 0x42:
            assert reg(x.UC_X86_REG_DL) == 0xE0
            length, _, count, offset, seg, lba = struct.unpack("<BBHHHQ", read(si, 16))
            assert length == 16 and 0 < count <= 16
            if fault == "read":
                setreg(x.UC_X86_REG_EFLAGS, reg(x.UC_X86_REG_EFLAGS) | 1)
                return
            reads.append((lba, count))
            write(seg * 16 + offset, disc[lba * 2048 : (lba + count) * 2048])
        elif number == 0x15 and ax == 0x8700:
            gdt = read((reg(x.UC_X86_REG_ES) << 4) + reg(x.UC_X86_REG_SI), 48)

            def descriptor(n):
                desc = gdt[n * 8 : n * 8 + 8]
                assert desc[5] & 0x92 == 0x92
                return int.from_bytes(desc[2:5] + desc[7:8], "little")

            write(descriptor(3), bytes(read(descriptor(2), reg(x.UC_X86_REG_CX) * 2)))
        elif number == 0x10 and ax == 3:
            reported = True
            uc.emu_stop()
        else:
            raise AssertionError((number, hex(ax), hex(reg(x.UC_X86_REG_EIP))))
        setreg(x.UC_X86_REG_EFLAGS, reg(x.UC_X86_REG_EFLAGS) & ~1)

    def linked_entry(uc, address, size, _):
        nonlocal entered
        entered = True
        assert address == entry and reg(x.UC_X86_REG_CS) == 24
        assert (
            reg(x.UC_X86_REG_CR3) == 0x10000
            and reg(x.UC_X86_REG_CR0) & 0x80000001 == 0x80000001
        )
        section = pe + 24 + struct.unpack_from("<H", kernel, pe + 20)[0]
        for i in range(struct.unpack_from("<H", kernel, pe + 6)[0]):
            virtual, rva, raw, offset = struct.unpack_from(
                "<4I", kernel, section + i * 40 + 8
            )
            assert read(base + rva, raw) == kernel[offset : offset + raw]
            if virtual > raw:
                assert not any(read(base + rva + raw, virtual - raw))
        assert read(end - 16, 16) == bytes(16)

    def handoff(uc, address, size, _):
        nonlocal reached
        reached = True
        assert struct.unpack("<Q4I", read(symbols["screen"], 24)) == (
            0xE0000000,
            1024,
            768,
            1024,
            1,
        )
        assert (
            struct.unpack("<Q", read(symbols["conventional_bytes"], 8))[0] == 127 << 20
        )
        assert read(symbols["bios_boot"], 1) == b"\1"
        # All firmware handoff pointers fit in the low 4 GiB.
        assert base < reg(x.UC_X86_REG_ECX) <= end - (16 << 20)
        assert reg(x.UC_X86_REG_EDX) == 16 << 20
        uc.emu_stop()

    cpu.hook_add(UC_HOOK_INTR, interrupt)
    cpu.hook_add(UC_HOOK_CODE, linked_entry, begin=entry, end=entry)
    target = symbols["enter_kernel"]
    cpu.hook_add(UC_HOOK_CODE, handoff, begin=target, end=target)
    cpu.emu_start(addr, 0, timeout=30_000_000)
    if fault:
        assert reported and not reached
        return
    assert entered and reached and reads[0][0] == kernel_lba and not reported


if __name__ == "__main__":
    disc = (build.BUILD / f"HaloOS-{build.read_version()}-x86_64.iso").read_bytes()
    listing = (build.BUILD / "bios-kernel.map").read_text()
    symbols = {
        name: int(address, 16)
        for name, address in re.findall(
            r"^\s*\w+:\w+\s+(\w+)\s+([0-9A-Fa-f]{16})\b", listing, re.M
        )
    }
    for fault in (None, "ram", "video", "read"):
        exercise(disc, symbols, fault)
    print(
        "PASS: BIOS bootstrap instructions, E820/VBE/EDD, PE sections, zeroed BSS, paging, "
        "64-bit entry and failure paths. Synthetic firmware; guest kernel not executed."
    )
