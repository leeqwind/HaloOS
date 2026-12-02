"""Build freestanding HaloOS PE32+ tools and embed the installation payload."""

import json
import struct
import re


def metadata(src, key, default):
    match = re.search(r"^// " + key + r": (.+)$", src.read_text("utf8"), re.M)
    return match[1] if match else default


def help_detail(src):
    return "\n".join(re.findall(r"^// Help: (.+)$", src.read_text("utf8"), re.M))


def build_app(bin, includes, src, out, root, run):
    sdk = root / "sdk"
    out.parent.mkdir(exist_ok=True, parents=True)
    objects = []
    usage = metadata(src, "Usage", None)
    detail = help_detail(src)
    header = out.with_suffix(".help.h")
    if usage:
        if len(usage.encode("utf8")) >= 180 or len(detail.encode("utf8")) >= 768:
            raise ValueError(f"{src}: embedded help is too long")
        header.write_text(
            "#define HALO_USAGE " + json.dumps(usage, ensure_ascii=False) + "\n"
            "#define HALO_HELP " + json.dumps(detail, ensure_ascii=False) + "\n",
            encoding="utf8",
        )
    elif detail:
        raise ValueError(f"{src}: Help requires a Usage line")
    sources = [
        src,
        *sorted(src.with_suffix("").glob("*.c")),
        *(sdk / (n + ".c") for n in ("runtime", "strings", "text", "errors")),
    ]
    for f in sources:
        name = f.stem
        obj = out.with_suffix("." + name + ".obj")
        run(
            [
                bin / "cl.exe",
                "/nologo",
                "/c",
                "/std:c11",
                "/utf-8",
                "/O1",
                "/Oi-" if name == "strings" else "/Oi",
                *(
                    ["/FI" + str(header)]
                    if usage and name == "runtime"
                    else []
                ),
                "/GS-",
                "/Gs9999999",
                "/Zl",
                "/Gy",
                "/MT",
                *["/I" + str(p) for p in [sdk, *includes]],
                "/Fo" + str(obj),
                f,
            ]
        )
        objects.append(obj)
    asm = out.with_suffix(".abi.obj")
    run([bin / "ml64.exe", "/nologo", "/c", "/Fo" + str(asm), sdk / "entry.asm"])
    run(
        [
            bin / "link.exe",
            "/nologo",
            "/machine:x64",
            "/subsystem:native",
            "/nodefaultlib",
            "/entry:hpx_start",
            "/fixed",
            "/dynamicbase:no",
            "/base:0x10000000000",
            "/manifest:no",
            "/incremental:no",
            "/timestamp:1",
            "/opt:ref",
            "/out:" + str(out),
            *objects,
            asm,
        ]
    )
    # Some LINK versions stamp debug directories separately from the COFF header.
    # These records have no effect on the loaded program. Keep seed payloads reproducible.
    image = bytearray(out.read_bytes())
    pe = struct.unpack_from("<I", image, 60)[0]
    optional = pe + 24
    debug, length = struct.unpack_from("<II", image, optional + 112 + 6 * 8)
    sections = optional + struct.unpack_from("<H", image, pe + 20)[0]
    for i in range(struct.unpack_from("<H", image, pe + 6)[0]):
        va, size, offset = struct.unpack_from("<III", image, sections + i * 40 + 12)
        if length and va <= debug and debug + length <= va + size:
            start = offset + debug - va
            for record in range(start, start + length, 28):
                struct.pack_into("<I", image, record + 4, 0)
    struct.pack_into("<I", image, pe + 8, 0)
    struct.pack_into("<I", image, optional + 64, 0)
    if usage:
        if detail:
            image.extend(struct.pack("<8s768s", b"HPXHELP2", detail.encode("utf8")))
        image.extend(struct.pack("<8s180s", b"HPXHELP1", usage.encode("utf8")))
    out.write_bytes(image)


def seed_assets(bin, includes, root, build, run, save):
    rows = ['#include "storage.h"']
    names = []
    for index, src in enumerate(sorted((root / "user").glob("*.c"))):
        if not help_detail(src):
            raise ValueError(f"{src}: bundled commands require detailed help")
        name = src.stem
        out = build / "bin" / (name + ".hpx")
        build_app(bin, includes, src, out, root, run)
        rows.append("static const unsigned char image_" + str(index) + "[]={")
        b = out.read_bytes()
        for start in range(0, len(b), 32):
            rows.append(",".join(str(v) for v in b[start : start + 32]) + ",")
        rows.append("};")
        names.append(
            (name, metadata(src, "Seed", "0"), metadata(src, "Grant", "0"),
             metadata(src, "Usage", name))
        )
    rows.append("const SeedFile seeds[]={")
    for index, (name, seed, grant, usage) in enumerate(names):
        symbol = "image_" + str(index)
        rows.append(
            "{"
            + json.dumps(name + ".hpx", ensure_ascii=False)
            + ","
            + symbol
            + ",sizeof "
            + symbol
            + ","
            + seed
            + ","
            + grant
            + ","
            + json.dumps(usage, ensure_ascii=False)
            + "},"
        )
    rows += ["};", "const size_t seed_count=sizeof seeds/sizeof seeds[0];"]
    save(build / "generated/seeds.c", "\n".join(rows).encode("utf8"))
