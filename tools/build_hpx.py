"""Build a native HaloOS application with the private x64 C SDK."""

import argparse
from pathlib import Path
import tempfile
import shutil

import build
from native_apps import build_app

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "source", type=Path, help="C file defining int program(unsigned, const char **)"
    )
    parser.add_argument("-o", "--output", type=Path, required=True)
    args = parser.parse_args()
    compiler, includes = build.toolchain()
    output = args.output.resolve()
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        app = Path(tmp) / "program.hpx"
        build_app(compiler, includes, args.source.resolve(), app, build.ROOT, build.run)
        shutil.copyfile(app, output)
    print(args.output.resolve())
