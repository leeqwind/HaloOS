"""Rebuild HaloOS with Python 3.12+ and VS 2022 x64 Build Tools."""

import ast
import concurrent.futures
import gzip
import hashlib
import json
import os
import re
import struct
import subprocess
import sys
import tarfile
import tempfile
import unicodedata
import urllib.request
import zipfile
from pathlib import Path

from image import bios_loader, iso
from lwip_dns import keep_dns_answers
from native_apps import seed_assets
from version import read_version

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build"
DEPS = BUILD / "deps"
DOWNLOADS = BUILD / "downloads"
LW = DEPS / "lwip-STABLE-2_2_1_RELEASE"
TLS = DEPS / "mbedtls-3.6.8"
PIN = DEPS / "python-pinyin-0.51.0"
FAT = DEPS / "fatfs-r016"
ASSETS = {
    "ff16.zip": (
        "https://elm-chan.org/fsw/ff/arc/ff16.zip",
        "99f7dc1f7e095356e4a9e3dbe29959090d8b948afe2bbc5441e52fdf4b85449e",
        FAT,
    ),
    "lwip.tar.gz": (
        "https://codeload.github.com/lwip-tcpip/lwip/tar.gz/refs/tags/STABLE-2_2_1_RELEASE",
        "ce0b7461c0ad9602c376f0bf07c5eb7253b48c7bf66f011c6bf3e2a96731c539",
        LW,
    ),
    "mbedtls.tar.bz2": (
        "https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-3.6.8/mbedtls-3.6.8.tar.bz2",
        "bc54b818e87f49c0b3281dd85d24adaede0e63b4e822e3fbd49c005a38b9595b",
        TLS,
    ),
    "font.gz": (
        "https://unifoundry.com/pub/unifont/unifont-16.0.04/font-builds/unifont-16.0.04.hex.gz",
        "f9c8c7802453f47be02677176aeac2342ee96d354fad7a26cedcce48e68e1d9f",
        None,
    ),
    "pinyin.tar.gz": (
        "https://codeload.github.com/mozillazg/python-pinyin/tar.gz/refs/tags/v0.51.0",
        "462d6144a7f423cf5b4cb5e9c3f5d963d8d5130589ae0947c0d6d3ceaa6bf88f",
        PIN,
    ),
    "roots.pem": (
        "https://curl.se/ca/cacert-2025-12-02.pem",
        "f1407d974c5ed87d544bd931a278232e13925177e239fca370619aba63c757b4",
        None,
    ),
}


def dependencies():
    for p in (DOWNLOADS, DEPS, BUILD / "generated", BUILD / "obj"):
        p.mkdir(parents=True, exist_ok=True)
    for name, (url, sha, directory) in ASSETS.items():
        path = DOWNLOADS / name
        if not path.exists():
            with urllib.request.urlopen(url, timeout=90) as r:
                payload = r.read()
            if hashlib.sha256(payload).hexdigest() != sha:
                raise ValueError("invalid download: " + name)
            path.write_bytes(payload)
        if hashlib.sha256(path.read_bytes()).hexdigest() != sha:
            raise ValueError("checksum: " + name)
        if directory and not (directory / ".halo-extracted").exists():
            if directory == FAT:
                directory.mkdir(exist_ok=True)
                with zipfile.ZipFile(path) as archive:
                    for member in ("ff.c", "ff.h", "diskio.h", "ffunicode.c"):
                        (FAT / member).write_bytes(archive.read("source/" + member))
            else:
                with tarfile.open(path) as f:
                    f.extractall(DEPS, filter="data")
            (directory / ".halo-extracted").touch()


def save(path, data):
    if not path.exists() or path.read_bytes() != data:
        path.write_bytes(data)


def assets():
    dest = BUILD / "generated"
    # Fixed 16x16 rows for Latin and the BMP; default glyph is U+FFFD.
    font = bytearray(65536 * 32)
    with gzip.open(DOWNLOADS / "font.gz", "rt", encoding="ascii") as f:
        for line in f:
            cp, raw = line.strip().split(":")
            cp = int(cp, 16)
            bits = bytes.fromhex(raw)
            if cp >= 65536 or len(bits) not in (16, 32):
                continue
            if len(bits) == 16:
                bits = b"".join(bytes([b, 0]) for b in bits)
            font[cp * 32 : cp * 32 + 32] = bits
    # Keep only initialized ranges as plain data in COFF via MASM incbin.
    save(dest / "font.bin", font)
    pydict = (PIN / "pypinyin/pinyin_dict.py").read_text("utf8")
    node = next(
        n
        for n in ast.parse(pydict).body
        if isinstance(n, ast.Assign) and isinstance(n.value, ast.Dict)
    )
    lookup = ast.literal_eval(node.value)
    index = {}
    # GB2312 orders common characters ahead of its second-level set.
    for a in range(176, 248):
        for b in range(161, 255):
            ch = bytes([a, b]).decode("gb2312", "ignore")
            if not ch:
                continue
            for reading in lookup.get(ord(ch), "").split(","):
                word = "".join(
                    c
                    for c in unicodedata.normalize(
                        "NFD", reading.replace("ü", "v")
                    ).replace("u\u0308", "v")
                    if c.isascii() and c.isalpha()
                )
                if word and ch not in index.setdefault(word, []):
                    index[word].append(ch)
    common = "的一是不了在人有我他这中大来上国个到说们为子和你地出道也时年得就那要下以生会自着去之过家学对可她里后小心多天而能好都然没日于起还发成事只作当想看文问答请帮写试测你好界世模系统"

    def ranked(c):
        return common.index(c) if c in common else len(common)

    rows = [
        "{"
        + json.dumps(k)
        + ", "
        + json.dumps("".join(sorted(v, key=ranked)), ensure_ascii=False)
        + "},"
        for k, v in sorted(index.items())
    ]
    save(dest / "pinyin.inc", ("\n".join(rows) + "\n").encode())
    import base64

    pem = (DOWNLOADS / "roots.pem").read_text()
    extra = ROOT / "config/private-ca.pem"
    if extra.exists():
        pem += "\n" + extra.read_text()
    certs = [
        base64.b64decode(s)
        for s in re.findall(
            r"-----BEGIN CERTIFICATE-----(.*?)-----END CERTIFICATE-----", pem, re.S
        )
    ]
    roots = b"".join(len(c).to_bytes(2, "little") + c for c in certs) + b"\0\0"
    save(dest / "roots.bin", roots)
    save(BUILD / "obj/assets.obj", asset_object(font, roots))


def asset_object(font, roots):
    strings = b"font_bits\0trust_roots\0"
    data = font + roots
    coff = struct.pack("<HHIIIHH", 0x8664, 1, 0, 60 + len(data), 2, 0, 0)
    coff += struct.pack(
        "<8sIIIIIIHHI", b".rdata", 0, 0, len(data), 60, 0, 0, 0, 0, 0x40300040
    )
    symbols = b"".join(
        struct.pack("<IIIhHBB", 0, name, offset, 1, 0, 2, 0)
        for name, offset in [(4, 0), (14, len(font))]
    )
    return coff + data + symbols + struct.pack("<I", len(strings) + 4) + strings


def toolchain():
    finder = (
        Path(os.environ["ProgramFiles(x86)"])
        / "Microsoft Visual Studio/Installer/vswhere.exe"
    )
    base = Path(
        subprocess.check_output(
            [
                str(finder),
                "-latest",
                "-products",
                "*",
                "-requires",
                "Microsoft.VisualStudio.Component.VC.Tools.x86.x64",
                "-property",
                "installationPath",
            ],
            encoding="utf8",
        ).strip()
    )
    vc = sorted((base / "VC/Tools/MSVC").glob("*"))[-1]
    sdk = sorted(
        (Path(os.environ["ProgramFiles(x86)"]) / "Windows Kits/10/Include").glob(
            "10.*"
        ),
        key=lambda x: tuple(map(int, x.name.split("."))),
    )[-1]
    return vc / "bin/Hostx64/x64", [
        vc / "include",
        sdk / "ucrt",
        sdk / "shared",
        sdk / "um",
    ]


def run(cmd):
    proc = subprocess.run(list(map(str, cmd)), capture_output=True)
    if proc.returncode:
        msg = (proc.stdout + proc.stderr).decode("utf8", "replace")
        raise RuntimeError(msg or str(cmd))


def main():
    os.chdir(ROOT)
    version = read_version()
    dependencies()
    dns_source = LW / "src/core/dns.c"
    generated_dns = BUILD / "generated/lwip_dns.c"
    save(generated_dns, keep_dns_answers(dns_source.read_text(encoding="utf-8")).encode("utf-8"))
    save(
        BUILD / "generated/halo_version.h",
        f'#pragma once\n#define HALO_VERSION "{version}"\n#define HALO_RELEASE "HaloOS " HALO_VERSION\n'.encode(
            "ascii"
        ),
    )
    assets()
    bin, incs = toolchain()
    seed_assets(bin, incs, ROOT, BUILD, run, save)
    sources = list((ROOT / "kernel").glob("*.c"))
    sources += [ROOT / "sdk" / (name + ".c") for name in ("text", "strings", "errors")]
    sources += [FAT / "ff.c", FAT / "ffunicode.c", BUILD / "generated/seeds.c"]
    sources += (
        list((LW / "src/core").glob("*.c"))
        + list((LW / "src/core/ipv4").glob("*.c"))
        + list((LW / "src/core/ipv6").glob("*.c"))
        + [LW / "src/netif/ethernet.c"]
    )
    sources += list((TLS / "library").glob("*.c"))
    includes = [
        ROOT / "include",
        BUILD / "generated",
        FAT,
        LW / "src/include",
        TLS / "include",
        *incs,
    ]
    args = [
        "/nologo",
        "/c",
        "/std:c11",
        "/utf-8",
        "/O1",
        "/Ob1",
        "/GS-",
        "/Gs9999999",
        "/Gy",
        "/Gw",
        "/Zl",
        "/MT",
        "/D_CRT_SECURE_NO_WARNINGS",
        '/DMBEDTLS_CONFIG_FILE="halo_tls.h"',
        "/DEFI64",
        *["/I" + str(i) for i in includes],
    ]
    args.append("/Oi")
    objects = []
    epoch = max(
        p.stat().st_mtime
        for folder in [ROOT / "include", ROOT / "sdk", BUILD / "generated"]
        for p in folder.rglob("*")
        if p.is_file()
    )
    jobs = []
    for src in sources:
        group = "tls" if TLS in src.parents else "lwip" if LW in src.parents else "halo"
        obj = BUILD / "obj" / (group + "_" + src.stem + ".obj")
        if src == dns_source:
            src = generated_dns
        objects.append(obj)
        if not obj.exists() or obj.stat().st_mtime < max(
            src.stat().st_mtime, epoch, Path(__file__).stat().st_mtime
        ):
            jobs.append(
                [
                    bin / "cl.exe",
                    *args,
                    *(["/Oi-"] if src.name in ("crt.c", "strings.c") else []),
                    "/Fo" + str(obj),
                    src,
                ]
            )
    objects.append(BUILD / "obj/assets.obj")
    for name in ["cpu", "tasks", "fiber"]:
        src = ROOT / "kernel" / (name + ".asm")
        obj = BUILD / "obj" / (name + ".obj")
        objects.append(obj)
        jobs.append([bin / "ml64.exe", "/nologo", "/c", "/Fo" + str(obj), src])
    with concurrent.futures.ThreadPoolExecutor(max_workers=8) as pool:
        failures = [
            str(e)
            for e in (f.exception() for f in [pool.submit(run, j) for j in jobs])
            if e
        ]
    if failures:
        raise RuntimeError("\n".join(failures[:12]))
    efi = BUILD / "BOOTX64.EFI"
    rsp = BUILD / "link.rsp"
    rsp.write_text(
        "\n".join('"' + str(p.relative_to(ROOT)) + '"' for p in objects),
        encoding="ascii",
    )
    run(
        [
            bin / "link.exe",
            "/nologo",
            "/machine:x64",
            "/subsystem:efi_application",
            "/entry:efi_main",
            "/nodefaultlib",
            "/fixed:no",
            "/opt:ref",
            "/opt:icf",
            "/Brepro",
            "/out:" + str(efi),
            "@" + str(rsp),
        ]
    )
    notices = b"HaloOS third-party notices\r\nMozilla CA certificates: MPL 2.0, https://curl.se/docs/caextract.html\r\n"
    for label, license_path in [
        ("lwIP", LW / "COPYING"),
        ("Mbed TLS", TLS / "LICENSE"),
        ("python-pinyin", PIN / "LICENSE.txt"),
        ("GNU Unifont", ROOT / "third_party/Unifont-LICENSE.txt"),
        ("Unifont bitmap font", ROOT / "third_party/Unifont-OFL.txt"),
    ]:
        notices += b"\r\n" + label.encode() + b"\r\n" + license_path.read_bytes()
    notices += (
        b"\r\nFatFs R0.16\r\n"
        + (FAT / "ff.c").read_bytes().split(b"*/", 1)[0]
        + b"*/\r\n"
    )
    bios_obj = BUILD / "obj/bios16.obj"
    entry = BUILD / "obj/bios_entry.obj"
    kernel = BUILD / "bios-kernel.bin"
    run(
        [
            bin.parent / "x86/ml.exe",
            "/nologo",
            "/coff",
            "/c",
            "/Fo" + str(bios_obj),
            ROOT / "kernel/bios.asm",
        ]
    )
    run(
        [
            bin / "ml64.exe",
            "/nologo",
            "/c",
            "/Fo" + str(entry),
            ROOT / "kernel/bios_entry.asm",
        ]
    )
    run(
        [
            bin / "link.exe",
            "/nologo",
            "/machine:x64",
            "/subsystem:native",
            "/entry:bios_entry",
            "/base:0x1000000",
            "/fixed",
            "/dynamicbase:no",
            "/nodefaultlib",
            "/opt:ref",
            "/opt:icf",
            "/Brepro",
            "/map:" + str(BUILD / "bios-kernel.map"),
            "/out:" + str(kernel),
            entry,
            "@" + str(rsp),
        ]
    )
    output = iso(
        efi.read_bytes(),
        notices,
        bios_loader(bios_obj.read_bytes()),
        kernel.read_bytes(),
        version=version,
    )
    if len(output) > 32 * 1024 * 1024:
        raise ValueError("ISO over 32 MiB")
    release = BUILD / f"HaloOS-{version}-x86_64.iso"
    current = BUILD / "HaloOS-x86_64.iso"
    current_updated = True
    with tempfile.TemporaryDirectory(dir=BUILD) as staging:
        for target in (release, current):
            if target.is_file() and target.read_bytes() == output:
                continue
            staged = Path(staging) / target.name
            staged.write_bytes(output)
            try:
                staged.replace(target)
            except PermissionError as error:
                if (
                    target != current
                    or not current.exists()
                    or getattr(error, "winerror", 0) not in (5, 32, 33)
                ):
                    raise
                current_updated = False
                print(
                    f"Could not replace {current} ({error.strerror}). Use the versioned ISO, "
                    "or release the old file and rebuild to refresh this path.",
                    file=sys.stderr,
                )
    print(
        f"{release}  {len(output):,} bytes  SHA256 {hashlib.sha256(output).hexdigest()}"
    )
    if current_updated:
        print(f"VMware ISO: {current}")


if __name__ == "__main__":
    main()
