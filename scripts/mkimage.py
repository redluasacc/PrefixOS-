#!/usr/bin/env python3
"""Assemble the PrefixOS El Torito boot image.

Layout (all in 2048-byte CD sectors):
  sector 0: stage1 (512 bytes) + stage2 (up to 1536 bytes)
  sector 1..: flat kernel binary (kernel.bin), padded to a full 2048-byte multiple

genisoimage -boot-info-table later patches stage1 offset 8 with:
  [0x7C08] = LBA of this boot image
  [0x7C0C] = total length of this boot image in bytes
stage2 reads LBA+1 for ceil((length-2048)/2048) sectors.
"""
import pathlib
import sys


def main() -> int:
    if len(sys.argv) != 5:
        print("usage: mkimage.py stage1.bin stage2.bin kernel.bin out_boot.img", file=sys.stderr)
        return 2
    stage1 = pathlib.Path(sys.argv[1]).read_bytes()
    stage2 = pathlib.Path(sys.argv[2]).read_bytes()
    kernel = pathlib.Path(sys.argv[3]).read_bytes()
    out = pathlib.Path(sys.argv[4])
    if len(stage1) != 512:
        print(f"stage1 must be exactly 512 bytes, got {len(stage1)}", file=sys.stderr)
        return 1
    if len(stage2) > 1536:
        print(f"stage2 too large: {len(stage2)} bytes (max 1536)", file=sys.stderr)
        return 1
    if len(kernel) == 0:
        print("kernel.bin is empty", file=sys.stderr)
        return 1
    if len(kernel) > 512 * 1024:
        print(f"kernel.bin too large for the loader: {len(kernel)} bytes", file=sys.stderr)
        return 1
    img = stage1 + stage2.ljust(1536, b"\x00") + kernel
    if len(img) % 2048:
        img += b"\x00" * (2048 - len(img) % 2048)
    out.write_bytes(img)
    print(f"boot image: {len(img)} bytes ({len(img) // 2048} CD sectors), kernel {len(kernel)} bytes")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
