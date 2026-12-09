#!/usr/bin/env python3
"""Convert a single PNG/GIF asset to SF32LB57-compatible .ezip binary.

Pure Python standard library (zero third-party dependencies), invoked
automatically by project/SConstruct during ./build.sh, and also usable
standalone:
    python3 tools/ezip_convert.py <input.png> <output.ezip> [--fmt auto|rgb565|rgb888|argb8888]
"""
import argparse
import binascii
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib

PNG_SIG = b"\x89PNG\r\n\x1a\n"


def _paeth(a, b, c):
    p = a + b - c
    pa = abs(p - a)
    pb = abs(p - b)
    pc = abs(p - c)
    if pa <= pb and pa <= pc:
        return a
    if pb <= pc:
        return b
    return c


def _png_chunk(tag, payload):
    crc = binascii.crc32(tag + payload) & 0xFFFFFFFF
    return struct.pack(">I", len(payload)) + tag + payload + struct.pack(">I", crc)


def _write_rgb_png(out_path, width, height, rgb_rows):
    ihdr = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    raw = b"".join(b"\x00" + bytes(row) for row in rgb_rows)
    idat = zlib.compress(raw, level=6)
    with open(out_path, "wb") as fp:
        fp.write(PNG_SIG)
        fp.write(_png_chunk(b"IHDR", ihdr))
        fp.write(_png_chunk(b"IDAT", idat))
        fp.write(_png_chunk(b"IEND", b""))


def inspect_png(src_path):
    """Inspect a PNG using stdlib only.

    Returns dict:
        color_type, has_alpha_band, has_transparent_pixel,
        opaque_rgb_data: (width, height, rgb_rows) if 8-bit RGBA with all alpha==255 else None
    """
    with open(src_path, "rb") as fp:
        data = fp.read()

    if len(data) < 33 or data[:8] != PNG_SIG:
        return {
            "color_type": -1,
            "has_alpha_band": False,
            "has_transparent_pixel": False,
            "opaque_rgb_data": None,
        }

    pos = 8
    ihdr = None
    trns = None
    idat_parts = []
    while pos + 12 <= len(data):
        length = struct.unpack(">I", data[pos : pos + 4])[0]
        ctype = data[pos + 4 : pos + 8]
        chunk = data[pos + 8 : pos + 8 + length]
        pos += 12 + length
        if ctype == b"IHDR":
            ihdr = chunk
        elif ctype == b"tRNS":
            trns = chunk
        elif ctype == b"IDAT":
            idat_parts.append(chunk)
        elif ctype == b"IEND":
            break

    if not ihdr or len(ihdr) < 13:
        return {
            "color_type": -1,
            "has_alpha_band": False,
            "has_transparent_pixel": False,
            "opaque_rgb_data": None,
        }

    width, height, bit_depth, color_type, comp, filt, interlace = struct.unpack(
        ">IIBBBBB", ihdr[:13]
    )

    if color_type in (0, 2):
        has_trans = trns is not None
        return {
            "color_type": color_type,
            "has_alpha_band": has_trans,
            "has_transparent_pixel": has_trans,
            "opaque_rgb_data": None,
        }

    if color_type == 3:
        has_trans = trns is not None and any(b < 255 for b in trns)
        return {
            "color_type": color_type,
            "has_alpha_band": has_trans,
            "has_transparent_pixel": has_trans,
            "opaque_rgb_data": None,
        }

    if color_type == 6 and bit_depth == 8 and interlace == 0 and comp == 0 and filt == 0:
        raw = zlib.decompress(b"".join(idat_parts))
        bpp = 4
        stride = width * bpp
        prev = bytearray(stride)
        rgb_rows = []
        has_trans = False
        idx = 0
        for _ in range(height):
            ftype = raw[idx]
            idx += 1
            cur = bytearray(raw[idx : idx + stride])
            idx += stride
            if ftype == 1:  # Sub
                for i in range(bpp, stride):
                    cur[i] = (cur[i] + cur[i - bpp]) & 0xFF
            elif ftype == 2:  # Up
                for i in range(stride):
                    cur[i] = (cur[i] + prev[i]) & 0xFF
            elif ftype == 3:  # Average
                for i in range(stride):
                    a = cur[i - bpp] if i >= bpp else 0
                    cur[i] = (cur[i] + ((a + prev[i]) >> 1)) & 0xFF
            elif ftype == 4:  # Paeth
                for i in range(stride):
                    a = cur[i - bpp] if i >= bpp else 0
                    b = prev[i]
                    c = prev[i - bpp] if i >= bpp else 0
                    cur[i] = (cur[i] + _paeth(a, b, c)) & 0xFF

            if not has_trans:
                # Check alpha channel (every 4th byte starting at offset 3)
                if min(cur[3::4]) < 255:
                    has_trans = True
                else:
                    rgb = bytearray(width * 3)
                    rgb[0::3] = cur[0::4]
                    rgb[1::3] = cur[1::4]
                    rgb[2::3] = cur[2::4]
                    rgb_rows.append(rgb)
            prev = cur

        return {
            "color_type": color_type,
            "has_alpha_band": True,
            "has_transparent_pixel": has_trans,
            "opaque_rgb_data": None if has_trans else (width, height, rgb_rows),
        }

    # Fallback for LA / 16-bit / interlaced PNGs
    has_alpha = color_type in (4, 6) or trns is not None
    return {
        "color_type": color_type,
        "has_alpha_band": has_alpha,
        "has_transparent_pixel": has_alpha,
        "opaque_rgb_data": None,
    }


def main():
    parser = argparse.ArgumentParser(description="Convert PNG/GIF to SF32LB57 .ezip")
    parser.add_argument("src", help="Input .png or .gif path")
    parser.add_argument("dst", help="Output .ezip path")
    parser.add_argument(
        "--fmt",
        choices=("auto", "rgb565", "rgb888", "argb8888"),
        default="auto",
        help="Target color format (default: auto)",
    )
    parser.add_argument("--winsize", default="2048", help="EZIP window size (SF32LB57=2048)")
    parser.add_argument("--ezip-bin", default=None, help="Path to ezip_linux binary")
    args = parser.parse_args()

    ezip_bin = args.ezip_bin
    if not ezip_bin:
        sdk = os.environ.get("SIFLI_SDK") or os.path.expanduser("~/sf32/SiFli-SDK/v2.5.1")
        ezip_bin = os.path.join(sdk, "tools", "png2ezip", "ezip_linux")
    if not os.path.isfile(ezip_bin):
        sys.stderr.write(f"[ezip_convert] ezip tool not found: {ezip_bin}\n")
        return 1

    ext = os.path.splitext(args.src)[1].lower()
    strip_to_rgb = False
    opaque_rgb_data = None
    if ext == ".gif":
        color_flag = "-rgb565" if args.fmt in ("auto", "rgb565") else "-rgb888"
    else:
        info = inspect_png(args.src)
        opaque_rgb_data = info["opaque_rgb_data"]
        if args.fmt == "auto":
            if info["has_transparent_pixel"]:
                color_flag = "-rgb888"  # -> ARGB8888
            else:
                color_flag = "-rgb565"  # -> RGB565
                strip_to_rgb = opaque_rgb_data is not None
        elif args.fmt == "rgb565":
            color_flag = "-rgb565"
            strip_to_rgb = opaque_rgb_data is not None
        elif args.fmt == "rgb888":
            color_flag = "-rgb888"
            strip_to_rgb = opaque_rgb_data is not None
        else:  # argb8888
            color_flag = "-rgb888"

    os.makedirs(os.path.dirname(os.path.abspath(args.dst)), exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="ezip_conv_") as tmp_dir:
        in_file = args.src
        if strip_to_rgb and opaque_rgb_data is not None:
            w, h, rgb_rows = opaque_rgb_data
            stem = os.path.splitext(os.path.basename(args.src))[0]
            in_file = os.path.join(tmp_dir, stem + ".png")
            _write_rgb_png(in_file, w, h, rgb_rows)

        out_dir = os.path.join(tmp_dir, "out")
        os.makedirs(out_dir, exist_ok=True)

        cmd = [
            ezip_bin,
            "-convert",
            in_file,
            color_flag,
            "-binfile",
            "2",
            "-binext",
            ".ezip",
            "-lvgl_version",
            "8",
            "-winsize",
            str(args.winsize),
            "-outdir",
            out_dir,
        ]
        res = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        if res.returncode != 0:
            sys.stderr.write(res.stdout)
            return res.returncode

        produced = os.path.join(out_dir, os.path.splitext(os.path.basename(in_file))[0] + ".ezip")
        if not os.path.isfile(produced):
            sys.stderr.write(f"[ezip_convert] expected output missing: {produced}\n{res.stdout}\n")
            return 1

        shutil.copyfile(produced, args.dst)

    return 0


if __name__ == "__main__":
    sys.exit(main())
