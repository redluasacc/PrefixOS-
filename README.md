# PrefixOS 1.0 "Aurora"

PrefixOS is a small terminal-only x86_64 operating system built from scratch. It has its own BIOS and UEFI boot chain, 64-bit C kernel, preemptive scheduler, memory manager, RAM file system, ATA/AHCI disk access, RTL8139 network stack, shell, TUI apps, installer, and built-in language interpreters.

The ready-to-boot hybrid ISO is in the project root:

```
previx_V1.0.iso
```

It boots on BIOS (El Torito or MBR disk) and on x64 UEFI firmware. The ISO contains:

- a BIOS El Torito boot entry (`boot.img`, stage1 + stage2 + kernel),
- a UEFI El Torito boot entry (`efi.img`, FAT16 ESP with `EFI/BOOT/BOOTX64.EFI` and `PrefixOS/kernel.bin`),
- root-level `EFI/BOOT/BOOTX64.EFI` and `PrefixOS/kernel.bin` for loaders such as Ventoy.

## Quick start

### Build

Requirements: `gcc`, `ld`, `objcopy`, `nasm`, `genisoimage`, `python3`, `x86_64-w64-mingw32-gcc`, `mkfs.fat`, `mtools`, and `qemu-system-x86_64` for `make run`.

```
cd /home/redlua/PrefixOS
make
```

This produces `previx_V1.0.iso`, `build/kernel.bin`, `build/bootx64.efi`, and `build/efi.img`.

### Run in QEMU

BIOS boot:

```
make run
```

UEFI boot (OVMF):

```
make run-uefi
```

Or directly:

```
qemu-system-x86_64 -cdrom previx_V1.0.iso -m 256M -boot d -nic user,model=rtl8139

qemu-system-x86_64 -machine q35 -m 256M -nic user,model=rtl8139 \
  -drive if=pflash,format=raw,readonly=on,file=/usr/share/OVMF/OVMF_CODE_4M.fd \
  -drive if=pflash,format=raw,file=build/ovmf_vars.fd \
  -cdrom previx_V1.0.iso -boot d
```

Use BIOS or UEFI x64. QEMU user networking (`-nic user,model=rtl8139`) gives the guest DHCP address `10.0.2.15`, gateway/DNS `10.0.2.2` / `10.0.2.3`, and host access at `10.0.2.2`.

### Real hardware

- **UEFI:** x64 UEFI firmware with a linear GOP framebuffer. **Turn off Secure Boot**; the loader is not signed.
- **BIOS:** legacy BIOS or CSM boot. The ISO and installed disk both have an MBR boot path.
- **Keyboard:** PS/2, or a USB keyboard that the firmware exposes in legacy mode. A native USB HID driver is not implemented.
- **Display:** on BIOS the kernel uses VGA text mode 80x25. On UEFI it draws the same 80x25 console on the GOP framebuffer with scaled 8x16 CP437 glyphs.
- **Disk:** legacy ATA PIO (IDE mode) and AHCI/SATA are supported for install and disk snapshots. NVMe is not supported.
- **Network:** RTL8139 PCI only. Other network chips are ignored; the OS still boots without a network.
- **USB install media:** write the ISO to a CD/DVD, or boot it from Ventoy. Ventoy sees both the BIOS and UEFI El Torito entries and the root `EFI/BOOT/BOOTX64.EFI`.

### Login

```
prefixos login: root
Password: prefix
```

Only the `root` / `prefix` account is accepted.

## First steps in PrefixShell

The prompt is `[root@prefixos ~]$`. Try these commands:

```
help
pfetch
prefixinfo
dmesg
ls
cat README.txt
cc hello.c
cpp hello.cpp
csharp hello.cs
py hello.py
run guess.py
top
nano note.txt
theme neon
layout split-h
split-off
```

The home directory is `/home/root`. It contains example programs in C, C++, C#, and Python, plus a README and `.prefixrc`.

## Boot screen, logo, and logs

Stage2 shows the PrefixOS logo, `PrefixOS Loading... please wait`, and a text progress bar. On UEFI, `BOOTX64.EFI` first loads the kernel from the FAT ESP, gets the GOP framebuffer and memory map, exits boot services, and jumps to the kernel.

The kernel then prints the same logo and detailed boot logs with `[LOG]`, `[WARN]`, `[ERR]`, and `[OK]` tags. Run `dmesg` in the shell to replay the saved boot log, or `dmesg -c` to clear it. The first console line reports whether the display is VGA text or a UEFI GOP framebuffer.

The logo also appears on the login screen and in `pfetch` (aliases: `fastfetch`, `fetch`, `neofetch`).

## Install PrefixOS to a disk

You can install PrefixOS to an attached ATA or AHCI/SATA disk. **This erases the whole disk.**

In QEMU:

```
truncate -s 128M prefix.img
qemu-system-x86_64 -cdrom previx_V1.0.iso \
  -drive file=prefix.img,format=raw,if=ide \
  -m 256M -boot d -nic user,model=rtl8139
```

Inside PrefixOS (login as `root` / `prefix`):

```
install --yes
```

The installer writes:

| Area | Content |
| --- | --- |
| LBA 0 | MBR + BIOS stage 1 boot sector |
| LBA 1..3 | BIOS stage 2 loader (1536 bytes) |
| LBA 4.. | clean flat kernel image |
| LBA 2048..67583 | FAT16 EFI System Partition (type `0xEF`) with `EFI/BOOT/BOOTX64.EFI` and `PrefixOS/kernel.bin` |
| LBA 67584..end | PrefixFS snapshot partition (type `0x7F`) |

Then reboot and boot from the disk with BIOS or UEFI. An installed disk loads its PrefixFS snapshot automatically at boot. `fdisk -l` shows both partitions.

`install` without arguments only prints a warning and usage; `install --yes` performs the erase and install.

### Live disk persistence (without installing)

The live ISO can also save the RAM file system to a data disk:

```
fdisk init          # write MBR + PrefixFS partition at LBA 2048
umount /            # save the current RAM file system to /dev/hda
# reboot
mount disk0 /       # load the saved snapshot manually
```

If the disk has a valid snapshot, the kernel also tries to load it automatically at boot. `umount /` prints the exact snapshot LBA.

## Network examples

With QEMU user networking and RTL8139:

```
ip
dhcp
ping -c 2 10.0.2.2
wget http://10.0.2.2:8000/index.html
curl http://10.0.2.2:8000/index.html
pfx pkg install demo
pkg list
pkg run demo
```

`pfx` is the PrefixOS replacement for `sudo`: `pfx <command> [args]` runs a privileged command as root, for example `pfx pkg install demo`. Direct `pkg` commands also work for the root login.

`PKG_REPO` defaults to `http://10.0.2.2:8000/pkgs` and can be changed with `export PKG_REPO=...` or `~/.prefixrc`. For testing, serve the host directory on port 8000 with `python3 -m http.server 8000`.

Network support is limited to RTL8139, IPv4, ARP, ICMP, UDP, DHCP, DNS A-record lookups, a small TCP client, and plain HTTP GET. HTTPS/TLS, IPv6, TCP server mode, and SSH authentication are not implemented.

## Language commands

`cc`/`gcc`, `cpp`/`g++`, `csharp`/`csc`, `py`/`python`/`python3`, `run`, and `debug` run C, C++, C#, and Python programs. They use built-in interpreters, not native compilers, and do not produce x86 machine code.

- `cc` and `cpp` share a C-like interpreter. `int main()`, `int main(void)`, functions, loops, `printf`, and `cout << ... << endl;` are supported; `cpp` ignores `std::`.
- `csharp` accepts `using System;`, `namespace`, `class Program`, and `public static void Main(...)` wrappers, plus `Console.WriteLine` / `Console.Write`.
- `py` translates indentation-based Python into the same interpreter: `def`, `if/elif/else`, `while`, `for x in range(...)`, `print(...)`, `return`, `break`, `continue`, `pass`, and `if __name__ == "__main__":`.
- `debug` runs the same program with statement tracing; `-t` also traces `cc/cpp/csharp/py/run`.
- `run` chooses the language from the file extension (`.c`, `.cpp`, `.cs`, `.py`).

The exact supported syntax and limits are in [`docs/SPEC.md`](docs/SPEC.md).

## Command groups

- Files: `ls`, `cd`, `pwd`, `mkdir`, `rmdir`, `rm`, `cp`, `mv`, `touch`, `cat`, `echo`, `nano`, `less`, `read`, `find`, `chmod`, `chown`, `df`, `du`, `mount`, `umount`, `fdisk`, `stat`, `tree`, `wc`, `grep`, `head`, `tail`.
- System: `prefixinfo`, `pfetch` (`fastfetch`, `fetch`, `neofetch`), `pfx`, `dmesg`, `install` (`--yes`), `reboot`, `shutdown`, `halt`, `clear`, `reset`, `history`, `env`, `set`, `export`, `unset`, `alias`, `unalias`, `ps`, `kill`, `top`, `source`, `help`, `man`, `whoami`, `hostname`, `date`, `uptime`, `sleep`, `uname`, `which`, `syscall`, `vmmtest`, `logout`.
- UI: `theme`, `font`, `layout`, `split-h`, `split-v`, `split-off`, `banner`.
- Network: `ip`, `dhcp`, `ping`, `dns`, `wget`, `curl`, `netstat`, `arp`, `ssh` (TCP connect + banner only).
- Packages: `pkg list`, `pkg install`, `pkg remove`, `pkg run`, `pkg update`; use `pfx` for privileged commands.
- Development: `cc`/`gcc`, `cpp`/`g++`, `csharp`/`csc`, `py`/`python`/`python3`, `run`, `debug`.

Use `help <command>` for usage details.

## Shell and configuration

PrefixShell supports:

- Single-line commands, single/double quotes, backslash escaping, `$VAR` and `${VAR}` expansion, and `~` home expansion.
- `alias name=command`, `unalias`, `history`, `!N` history recall, Up/Down history, Ctrl-L clear, Ctrl-C cancel.
- `.prefixrc` files: `/etc/prefixrc` and `~/.prefixrc`. Supported lines include `alias`, `export`, `theme`, `banner`, and `bind ^K command`.
- Themes: `dark`, `solarized`, `neon`, `amber`, `matrix`, `light`.
- Split layouts: `layout split-h`, `layout split-v`, `layout full` (also `split-h`, `split-v`, `split-off`).

Not implemented: pipes (`|`), redirection (`>`, `>>`, `<`), background jobs (`&`), command substitution, and user-mode isolation. All kernel tasks run in ring 0.

## Known limits

- Secure Boot must be off; the UEFI loader is unsigned.
- UEFI console requires a linear GOP framebuffer (32-bit or 24-bit). Blt-only GOP is not supported.
- Keyboard support is PS/2/legacy USB only; no native USB HID driver.
- Storage supports legacy ATA PIO and AHCI/SATA; no NVMe.
- Network supports only RTL8139; other NICs are ignored.
- VGA/GOP console is fixed to 80x25 logical cells (scaled glyphs on UEFI).
- No HTTPS/TLS, IPv6, user mode (ring 3), or POSIX layer.
- Language commands use built-in interpreters for a documented subset; they are not full GCC, CPython, or .NET.
- Tested in QEMU SeaBIOS and OVMF/Q35. Real hardware boot requires the firmware and device support listed above.
