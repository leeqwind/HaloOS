"""Read the ISO back through El Torito, FAT16 and PE structures independently."""

import hashlib
import struct
from pathlib import Path

from version import read_version


def verify(path, efi_path):
    data = path.read_bytes()

    def u16(b, p):
        return struct.unpack_from("<H", b, p)[0]

    def u32(b, p):
        return struct.unpack_from("<I", b, p)[0]

    pvd = data[16 * 2048 : 17 * 2048]
    boot = data[17 * 2048 : 18 * 2048]
    assert len(data) <= 32 * 1024 * 1024 and pvd[:7] == b"\x01CD001\x01"
    assert u32(pvd, 80) * 2048 == len(data) and int.from_bytes(
        pvd[84:88], "big"
    ) * 2048 == len(data)
    version = read_version()
    root_start = u32(pvd, 158) * 2048
    directory = data[root_start : root_start + u32(pvd, 166)]
    files = {}
    pos = 0
    while pos < len(directory):
        size = directory[pos]
        if not size:
            pos = (pos // 2048 + 1) * 2048
            continue
        record = directory[pos : pos + size]
        assert len(record) == size and size >= 34
        files[record[33 : 33 + record[32]]] = (u32(record, 2), u32(record, 10))
        pos += size

    def contents(name):
        block, size = files[name]
        assert (block * 2048 + size) <= len(data)
        return data[block * 2048 : block * 2048 + size]

    assert contents(b"VERSION.TXT;1") == (version + "\r\n").encode("ascii")
    assert boot[:7] == b"\x00CD001\x01" and boot[7:30] == b"EL TORITO SPECIFICATION"
    cat = data[u32(boot, 71) * 2048 :][:128]
    assert cat[:2] == b"\x01\0" and cat[30:32] == b"\x55\xaa"
    assert sum(struct.unpack("<16H", cat[:32])) % 65536 == 0 and cat[32:34] == b"\x88\0"
    assert cat[64:68] == b"\x91\xef\1\0" and cat[96:98] == b"\x88\0"
    assert (u32(cat, 104), u16(cat, 102) * 512) == files[b"EFI.IMG;1"]
    fat = contents(b"EFI.IMG;1")
    assert (
        u16(cat, 34) == 0x7C0
        and (u32(cat, 40), u16(cat, 38) * 512) == files[b"BIOS.IMG;1"]
    )
    loader = contents(b"BIOS.IMG;1")
    assert loader[0] == 0xEA and loader[5:13] == b"HALOBIOS" and len(loader) == 4096
    lba, blocks, end = struct.unpack_from("<III", loader, 13)
    legacy = contents(b"KERNEL.BIN;1")
    assert legacy == (efi_path.parent / "bios-kernel.bin").read_bytes()
    assert lba == files[b"KERNEL.BIN;1"][0] and blocks == (len(legacy) + 2047) // 2048
    legacy_pe = u32(legacy, 60)
    h = legacy_pe + 24
    assert legacy[:2] == b"MZ" and legacy[legacy_pe : legacy_pe + 4] == b"PE\0\0"
    assert u16(legacy, legacy_pe + 4) == 0x8664 and u16(legacy, h) == 0x20B
    base = struct.unpack_from("<Q", legacy, h + 24)[0]
    assert base == 0x1000000 and 0x100000 + blocks * 2048 <= base
    assert end == base + u32(legacy, h + 56) and end <= 128 * 1024 * 1024
    assert u16(legacy, h + 68) == 1 and u32(legacy, h + 120) == 0
    entry = u32(legacy, h + 16)
    s = h + u16(legacy, legacy_pe + 20)
    executable = False
    for i in range(u16(legacy, legacy_pe + 6)):
        size, rva, raw, offset = struct.unpack_from("<IIII", legacy, s + 40 * i + 8)
        assert offset + raw <= len(legacy) and base + rva + max(raw, size) <= end
        executable |= rva <= entry < rva + raw and bool(
            u32(legacy, s + 40 * i + 36) & 0x20000000
        )
    assert executable
    assert fat[510:512] == b"\x55\xaa" and u16(fat, 11) == 512
    reserved = u16(fat, 14)
    fatlen = u16(fat, 22)
    nfat = fat[16]
    roots = u16(fat, 17)
    spc = fat[13]
    table = fat[reserved * 512 : (reserved + fatlen) * 512]
    assert table == fat[(reserved + fatlen) * 512 : (reserved + 2 * fatlen) * 512]
    root = (reserved + nfat * fatlen) * 512
    first = root + ((roots * 32 + 511) // 512) * 512
    assert 4085 <= (len(fat) - first) // (512 * spc) < 65525

    def chain(cluster):
        seen = set()
        out = bytearray()
        while cluster < 0xFFF8:
            assert 2 <= cluster and cluster not in seen
            seen.add(cluster)
            start = first + (cluster - 2) * spc * 512
            assert start + spc * 512 <= len(fat)
            out += fat[start : start + spc * 512]
            cluster = u16(table, cluster * 2)
        return bytes(out)

    folder = fat[root:first]
    for name in (b"EFI        ", b"BOOT       ", b"BOOTX64 EFI"):
        entry = next(
            folder[i : i + 32]
            for i in range(0, len(folder), 32)
            if folder[i : i + 11] == name
        )
        folder = chain(u16(entry, 26))
    image = folder[: u32(entry, 28)]
    assert image == efi_path.read_bytes() and image[:2] == b"MZ"
    assert f"HaloOS {version} (x86_64, UEFI)\0".encode("ascii") in image, (
        "Embedded kernel version differs from the project VERSION"
    )
    pe = u32(image, 60)
    opt = pe + 24
    assert (
        image[pe : pe + 4] == b"PE\0\0"
        and u16(image, pe + 4) == 0x8664
        and u16(image, opt) == 0x20B
    )
    assert (
        u16(image, opt + 68) == 10
        and u32(image, opt + 120) == 0
        and u32(image, opt + 124) == 0
    )
    assert u32(image, opt + 152) > 0 and u32(image, opt + 156) > 0
    entrypoint = u32(image, opt + 16)
    sections = opt + u16(image, pe + 20)
    assert any(
        u32(image, p + 12) <= entrypoint < u32(image, p + 12) + u32(image, p + 8)
        and u32(image, p + 36) & 0x20000000
        for p in range(sections, sections + 40 * u16(image, pe + 6), 40)
    )
    print(
        f"BIOS/UEFI ISO PASS: HaloOS {version}; {len(data):,} bytes; both boot entries, BIOS load extents and kernel, EFI FAT16/PE; SHA256 {hashlib.sha256(data).hexdigest()}"
    )


if __name__ == "__main__":
    root = Path(__file__).resolve().parents[1] / "build"
    current = root / "HaloOS-x86_64.iso"
    release = root / f"HaloOS-{read_version()}-x86_64.iso"
    verify(release, root / "BOOTX64.EFI")
    if current.is_file() and current.read_bytes() == release.read_bytes():
        print("Fixed VMware ISO matches the versioned ISO.")
    else:
        print(f"Fixed VMware ISO is missing or differs; mount {release.name}.")
