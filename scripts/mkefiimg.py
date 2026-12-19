#!/usr/bin/env python3
"""Create the FAT16 EFI System Partition image used for UEFI El Torito boot."""
import pathlib
import subprocess
import sys


def run(*args: str) -> None:
    subprocess.run(args, check=True)


def main() -> int:
    if len(sys.argv) != 4:
        print("usage: mkefiimg.py bootx64.efi kernel.bin out.img", file=sys.stderr)
        return 2
    efi = pathlib.Path(sys.argv[1])
    kernel = pathlib.Path(sys.argv[2])
    out = pathlib.Path(sys.argv[3])
    if not efi.exists() or not kernel.exists():
        print("missing input for EFI image", file=sys.stderr)
        return 1
    out.write_bytes(b"\x00" * (4 * 1024 * 1024))
    run("mkfs.fat", "-F", "16", "-s", "1", "-n", "PREFIXOS", str(out))
    run("mmd", "-i", str(out), "::/EFI")
    run("mmd", "-i", str(out), "::/EFI/BOOT")
    run("mmd", "-i", str(out), "::/PrefixOS")
    run("mcopy", "-i", str(out), str(efi), "::/EFI/BOOT/BOOTX64.EFI")
    run("mcopy", "-i", str(out), str(kernel), "::/PrefixOS/kernel.bin")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
