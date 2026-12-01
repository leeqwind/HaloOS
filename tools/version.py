"""Read the release number shared by the kernel and the installation media."""

import re
from pathlib import Path


def read_version(path=Path(__file__).resolve().parents[1] / "VERSION"):
    value = path.read_text(encoding="ascii").removesuffix("\n")
    number = r"(?:0|[1-9][0-9]*)"
    if not re.fullmatch(rf"{number}\.{number}\.{number}", value):
        raise ValueError(f"{path}: expected MAJOR.MINOR.PATCH, e.g. 0.1.0")
    return value
