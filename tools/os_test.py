"""Exercise kernel storage and process objects on a private disposable disk image."""

from pathlib import Path
import struct
import subprocess
import sys
import os
import tempfile

import build
from fixture_cpu import unicorn_root, cpu_library


def compile_fixture():
    bin, includes = build.toolchain()
    out = build.BUILD / "test"
    out.mkdir(exist_ok=True)
    sdk = includes[1].parents[2] / "Lib" / includes[1].parent.name
    headers = [build.ROOT / "include", build.FAT, unicorn_root() / "include", *includes]
    libs = [includes[0].parent / "lib/x64", sdk / "um/x64", sdk / "ucrt/x64"]
    objects = []
    for file in ("tests/os.c", "kernel/ahci.c", "kernel/ide.c"):
        src = build.ROOT / file
        obj = out / ("fixture_" + src.stem + ".obj")
        build.run(
            [
                bin / "cl.exe",
                "/c",
                "/nologo",
                "/MT",
                "/std:c11",
                "/utf-8",
                "/D_CRT_SECURE_NO_WARNINGS",
                "/DHALO_AHCI_FIXTURE",
                "/O1",
                *["/I" + str(p) for p in headers],
                "/Fo" + str(obj),
                src,
            ]
        )
        objects.append(obj)
    objdir = build.BUILD / "obj"
    objects += [
        objdir / ("halo_" + name + ".obj")
        for name in (
            "volume",
            "files",
            "jobs",
            "agent_commands",
            "replace",
            "tool_service",
            "command_display",
            "errors",
            "console",
            "session",
            "extensions",
            "settings",
            "context",
            "wire",
            "ip_literal",
            "json",
            "address",
            "process",
            "ff",
            "ffunicode",
            "seeds",
            "text",
            "heap",
        )
    ]
    exe = out / "os-fixture.exe"
    build.run(
        [
            bin / "link.exe",
            "/nologo",
            "/out:" + str(exe),
            *objects,
            objdir / "fiber.obj",
            *["/libpath:" + str(p) for p in libs],
            "kernel32.lib",
            cpu_library(bin),
        ]
    )
    return exe


def check_partition(path):
    with path.open("rb") as f:
        mbr = f.read(512)
        first, sectors = struct.unpack_from("<II", mbr, 454)
        assert mbr[-2:] == b"\x55\xaa" and mbr[450] == 0x0C and first == 2048
        assert (first + sectors) * 512 == path.stat().st_size
        f.seek(first * 512)
        bpb = f.read(512)
        assert bpb[-2:] == b"\x55\xaa" and bpb[82:90] == b"FAT32   "
        assert struct.unpack_from("<H", bpb, 11)[0] == 512 and bpb[16] == 2
        assert struct.unpack_from("<II", bpb, 28) == (first, sectors)
        f.seek((first + struct.unpack_from("<H", bpb, 50)[0]) * 512)
        assert f.read(512) == bpb


def main():
    os.environ["PATH"] = str(unicorn_root() / "lib") + os.pathsep + os.environ["PATH"]
    exe = compile_fixture()
    subprocess.run(
        [
            sys.executable,
            build.ROOT / "tools/build_hpx.py",
            build.ROOT / "examples/hexdump.c",
            "-o",
            exe.parent / "hexdump.hpx",
        ],
        check=True,
    )
    with tempfile.TemporaryDirectory(dir=exe.parent) as temp:
        disk = Path(temp) / "fixture.img"
        with disk.open("wb") as f:
            f.truncate(128 * 1024 * 1024)
        for phase in (
            "iso",
            "interrupt",
            "format",
            "autosync",
            "settings-save",
            "settings-restore-key",
            "settings-clear-key",
            "settings-corrupt",
            "remount",
        ):
            subprocess.run([exe, phase, disk], check=True, timeout=120, cwd=build.ROOT)
            if phase in ("format", "remount"):
                check_partition(disk)
        second = Path(temp) / "ide.img"
        with second.open("wb") as f:
            f.truncate(128 * 1024 * 1024)
        for phase in ("multi-format", "multi-remount"):
            subprocess.run(
                [exe, phase, disk, second], check=True, timeout=120, cwd=build.ROOT
            )
            check_partition(second)
        with tempfile.TemporaryDirectory(dir=temp) as fresh:
            pair = [Path(fresh) / name for name in ("sata.img", "ide.img")]
            for path in pair:
                with path.open("wb") as f:
                    f.truncate(128 * 1024 * 1024)
            for phase in ("ide-first", "ide-add-sata", "ide-remount"):
                subprocess.run(
                    [exe, phase, *pair], check=True, timeout=120, cwd=build.ROOT
                )
    print(
        "PASS: independent MBR and FAT32 BPB checks, fresh-process remount and temporary-image cleanup."
    )


if __name__ == "__main__":
    main()
