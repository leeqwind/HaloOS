"""Build an EFI El Torito ISO with a standard FAT16 system partition."""

from struct import pack, pack_into

from version import read_version

SECTOR = 2048


def both16(n):
    return pack("<H", n) + pack(">H", n)


def both32(n):
    return pack("<I", n) + pack(">I", n)


def dirent(name, cluster, size, directory=False):
    row = bytearray(32)
    row[:11] = name
    row[11] = 16 if directory else 32
    pack_into("<HHI", row, 24, 0x5821, cluster, size)
    return row


def esp(efi):
    blocks = max(8192, (len(efi) + 511) // 512 + 512)
    if blocks > 64000:
        raise ValueError("EFI partition exceeds FAT16 budget")
    fat_blocks = (blocks * 2 + 511) // 512
    data_sector = 1 + fat_blocks * 2 + 4
    disk = bytearray(blocks * 512)
    disk[:11] = b"\xeb\x3c\x90HALOOS  "
    pack_into(
        "<HBHBHHBHHHII",
        disk,
        11,
        512,
        1,
        1,
        2,
        64,
        blocks,
        0xF8,
        fat_blocks,
        32,
        64,
        0,
        0,
    )
    disk[36:62] = b"\x80\0\x29HALOHALOOS     FAT16   "
    disk[510:512] = b"\x55\xaa"
    fat = bytearray(fat_blocks * 512)
    for i, v in enumerate([0xFFF8, 0xFFFF, 0xFFFF, 0xFFFF]):
        pack_into("<H", fat, i * 2, v)
    count = (len(efi) + 511) // 512
    for i in range(4, 4 + count):
        pack_into("<H", fat, i * 2, 0xFFFF if i == 3 + count else i + 1)
    for i in range(2):
        start = (1 + i * fat_blocks) * 512
        disk[start : start + len(fat)] = fat
    root = (1 + fat_blocks * 2) * 512
    disk[root : root + 32] = dirent(b"EFI        ", 2, 0, True)
    for i, (parent, name, child, size, directory) in enumerate(
        [(0, b"BOOT       ", 3, 0, True), (2, b"BOOTX64 EFI", 4, len(efi), False)]
    ):
        start = (data_sector + i) * 512
        disk[start : start + 96] = (
            dirent(b".          ", 2 + i, 0, True)
            + dirent(b"..         ", parent, 0, True)
            + dirent(name, child, size, directory)
        )
    start = (data_sector + 2) * 512
    disk[start : start + len(efi)] = efi
    return disk


def record(name, lba, length, is_dir=False):
    size = 33 + len(name) + (len(name) % 2 == 0)
    return (
        bytes([size, 0])
        + both32(lba)
        + both32(length)
        + bytes([126, 1, 1, 0, 0, 0, 0, 2 if is_dir else 0, 0, 0])
        + both16(1)
        + bytes([len(name)])
        + name
        + bytes(size - 33 - len(name))
    )


def iso(efi, notices=b"", *, version=None):
    fat = esp(efi)
    version_text = ((read_version() if version is None else version) + "\r\n").encode(
        "ascii"
    )
    notes_at = 24 + (len(fat) + SECTOR - 1) // SECTOR
    version_at = notes_at + (len(notices) + SECTOR - 1) // SECTOR
    count = version_at + (len(version_text) + SECTOR - 1) // SECTOR
    data = bytearray(count * SECTOR)

    def put(block, offset, value):
        pos = block * SECTOR + offset
        data[pos : pos + len(value)] = value

    for block, kind in [(16, 1), (17, 0), (18, 255)]:
        put(block, 0, bytes([kind]) + b"CD001\x01")
    put(16, 8, b"HALOOS".ljust(32))
    put(16, 40, b"HALOOS".ljust(32))
    put(16, 80, both32(count))
    put(16, 120, both16(1) + both16(1) + both16(SECTOR) + both32(10))
    put(16, 140, pack("<I", 19))
    put(16, 148, pack(">I", 20))
    put(16, 156, record(b"\0", 21, SECTOR, True))
    for offset in (813, 830, 847, 864):
        put(16, offset, b"2026010100000000\0")
    put(16, 881, b"\1")
    put(17, 7, b"EL TORITO SPECIFICATION")
    put(17, 71, pack("<I", 22))
    for block, order in ((19, "<"), (20, ">")):
        put(block, 0, b"\1\0" + pack(order + "IH", 21, 1) + b"\0\0")
    directory = (
        record(b"\0", 21, SECTOR, True)
        + record(b"\1", 21, SECTOR, True)
        + record(b"BOOT.CAT;1", 22, SECTOR)
        + record(b"EFI.IMG;1", 24, len(fat))
    )
    if notices:
        directory += record(b"NOTICES.TXT;1", notes_at, len(notices))
    directory += record(b"VERSION.TXT;1", version_at, len(version_text))
    put(21, 0, directory)
    validation = bytearray(32)
    validation[:2] = b"\1\xef"
    validation[30:] = b"\x55\xaa"
    checksum = sum(
        int.from_bytes(validation[i : i + 2], "little") for i in range(0, 32, 2)
    )
    pack_into("<H", validation, 28, -checksum & 65535)
    put(22, 0, validation)
    put(22, 32, pack("<BBHBBHI", 0x88, 0, 0, 0, 0, len(fat) // 512, 24))
    put(24, 0, fat)
    put(notes_at, 0, notices)
    put(version_at, 0, version_text)
    return data
