#!/usr/bin/env python3
"""Embed validated, uncompressed BMP application icons into the kernel."""

import pathlib
import re
import struct
import sys


def validate_bmp(path: pathlib.Path, data: bytes) -> None:
    if len(data) < 54 or data[:2] != b"BM":
        raise ValueError(f"{path}: not a BMP file")
    pixel_offset = struct.unpack_from("<I", data, 10)[0]
    dib_size = struct.unpack_from("<I", data, 14)[0]
    width, height = struct.unpack_from("<ii", data, 18)
    planes, bits_per_pixel = struct.unpack_from("<HH", data, 26)
    compression = struct.unpack_from("<I", data, 30)[0]
    if dib_size < 40 or width < 1 or width > 256 or height == 0 or abs(height) > 256:
        raise ValueError(f"{path}: dimensions or BMP header are unsupported")
    if planes != 1 or bits_per_pixel not in (24, 32) or compression != 0:
        raise ValueError(f"{path}: use uncompressed 24-bit or 32-bit BMP")
    row_stride = ((width * bits_per_pixel + 31) // 32) * 4
    if pixel_offset > len(data) or row_stride * abs(height) > len(data) - pixel_offset:
        raise ValueError(f"{path}: pixel data is incomplete")


def c_bytes(data: bytes) -> str:
    lines = []
    for start in range(0, len(data), 16):
        lines.append("    " + ", ".join(f"0x{value:02X}" for value in data[start:start + 16]))
    return ",\n".join(lines)


def main() -> int:
    if len(sys.argv) < 3:
        print("usage: embed_app_icons.py ICON_DIRECTORY... OUTPUT_C", file=sys.stderr)
        return 2
    output = pathlib.Path(sys.argv[-1])
    files = sorted((path for folder in sys.argv[1:-1]
                    for path in pathlib.Path(folder).glob("*.bmp")),
                   key=lambda item: item.stem.lower())
    names = set()
    assets = []
    for path in files:
        name = path.stem.lower()
        if not re.fullmatch(r"[a-z0-9_-]+", name):
            raise ValueError(f"{path}: use a simple lowercase app key as the filename")
        if name in names:
            raise ValueError(f"{path}: duplicate icon key")
        names.add(name)
        data = path.read_bytes()
        validate_bmp(path, data)
        assets.append((name, data))

    source = ['#include "icon_loader.h"', ""]
    for index, (_, data) in enumerate(assets):
        source.append(f"static const uint8_t icon_data_{index}[] = {{\n{c_bytes(data)}\n}};")
    source.append("")
    source.append("const embedded_icon_asset_t nebula_embedded_icons[] = {")
    if assets:
        for index, (name, data) in enumerate(assets):
            source.append(f'    {{ "{name}", icon_data_{index}, sizeof(icon_data_{index}) }},')
    else:
        source.append("    { 0, 0, 0 },")
    source.append("};")
    source.append(f"const uint32_t nebula_embedded_icon_count = {len(assets)}u;")
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_text("\n".join(source) + "\n", encoding="ascii")
    print(f"Embedded {len(assets)} application icon(s)")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except ValueError as error:
        print(error, file=sys.stderr)
        raise SystemExit(1)
