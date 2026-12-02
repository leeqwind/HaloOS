"""Link native host fixtures against the same Unicorn DLL used by the BIOS instruction test."""

from pathlib import Path
import sys

import build


def unicorn_root():
    sys.path.insert(0, str(build.BUILD / "devtools/bios-test"))
    import unicorn

    return Path(unicorn.__file__).parent


def cpu_library(bin, name="os"):
    directory = build.BUILD / "test"
    definition = directory / f"uc-{name}.def"
    definition.write_text(
        "LIBRARY unicorn.dll\nEXPORTS\n"
        + "\n".join(
            (
                "uc_open",
                "uc_close",
                "uc_mem_map_ptr",
                "uc_hook_add",
                "uc_emu_start",
                "uc_emu_stop",
                "uc_reg_read_batch",
                "uc_reg_write_batch",
            )
        ),
        "ascii",
    )
    lib = directory / f"uc-{name}.lib"
    build.run(
        [
            bin / "lib.exe",
            "/nologo",
            "/machine:x64",
            "/def:" + str(definition),
            "/out:" + str(lib),
        ]
    )
    return lib


def guest_objects(bin, includes, network=False):
    out = build.BUILD / "test"
    obj = out / ("guest-network.obj" if network else "guest-chat.obj")
    build.run(
        [
            bin / "cl.exe",
            "/nologo",
            "/c",
            "/std:c11",
            "/O1",
            "/MT",
            "/utf-8",
            *(["/DFIXTURE_NET"] if network else []),
            *[
                "/I" + str(p)
                for p in [
                    build.ROOT / "include",
                    build.FAT,
                    unicorn_root() / "include",
                    *includes,
                ]
            ],
            "/Fo" + str(obj),
            build.ROOT / "tests/guest_os.c",
        ]
    )
    names = (
        "jobs",
        "agent_commands",
        "process",
        "files",
        "volume",
        "address",
        "ff",
        "ffunicode",
        "replace",
        "tool_service",
        "errors",
        "seeds",
    )
    return [
        obj,
        cpu_library(bin, obj.stem),
        build.BUILD / "obj/fiber.obj",
        *[build.BUILD / "obj" / ("halo_" + n + ".obj") for n in names],
    ]
