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
    pos = 0
    while pos < len(directory):
        size = directory[pos]
        if not size:
            pos = (pos // 2048 + 1) * 2048
            continue
        record = directory[pos : pos + size]
        assert len(record) == size and size >= 34
        if record[33 : 33 + record[32]] == b"VERSION.TXT;1":
            start = u32(record, 2) * 2048
            assert data[start : start + u32(record, 10)] == (version + "\r\n").encode(
                "ascii"
            ), "ISO VERSION.TXT differs from the project VERSION"
            break
        pos += size
    else:
        raise AssertionError("ISO has no VERSION.TXT")
    assert boot[:7] == b"\x00CD001\x01" and boot[7:30] == b"EL TORITO SPECIFICATION"
    cat = data[u32(boot, 71) * 2048 :][:64]
    assert cat[:2] == b"\x01\xef" and cat[30:32] == b"\x55\xaa"
    assert sum(struct.unpack("<16H", cat[:32])) % 65536 == 0 and cat[32:34] == b"\x88\0"
    fat = data[u32(cat, 40) * 2048 :][: u16(cat, 38) * 512]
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
        f"ISO/FAT/PE PASS: HaloOS {version}; {len(data):,} bytes; x64 EFI, relocations, executable entry, no OS imports; SHA256 {hashlib.sha256(data).hexdigest()}"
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
