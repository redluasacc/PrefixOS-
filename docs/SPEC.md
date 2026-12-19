# PrefixOS 1.0 "Aurora" — Technical Specification

## 1. Scope

PrefixOS is a monolithic, terminal-only, x86_64 operating system written in C and minimal NASM assembly. It does not use Linux, an external kernel, or an existing OS runtime. It boots from a hybrid BIOS+UEFI ISO image (or an installed MBR disk) and provides:

- a 512-byte stage1 plus 1536-byte stage2 BIOS loader and an x64 UEFI `BOOTX64.EFI` loader,
- a 64-bit kernel with E820/EFI memory detection, paging, heap, PMM,
- round-robin preemptive kernel tasks,
- PS/2 keyboard, PIT timer, VGA text console or UEFI GOP framebuffer console, serial COM1 mirror,
- custom `int 0x80` syscalls,
- a RAM file system with disk snapshot persistence,
- legacy ATA PIO and AHCI/SATA disk access, RTL8139 networking,
- a disk installer (`install --yes`) writing BIOS+UEFI boot files and a PrefixFS snapshot,
- PrefixShell, TUI `top`, `nano`, `less`, split panes, themes, and `.prefixrc`,
- built-in interpreters for a documented C/C++/C#/Python subset.

It is not a POSIX system, does not support user mode (ring 3), and has no graphical desktop.

## 2. Boot chain

### 2.1 ISO and ESP layout

`make` builds `build/boot.img` with `scripts/mkimage.py`, builds `build/efi.img` with `scripts/mkefiimg.py` (FAT16 containing `EFI/BOOT/BOOTX64.EFI` and `PrefixOS/kernel.bin`), and wraps both with `genisoimage` using two El Torito entries: a BIOS entry (`-b boot.img -boot-load-size 4 -boot-info-table`) and a UEFI entry (`-eltorito-alt-boot -e efi.img -no-emul-boot`, platform ID `0xEF`). The ISO root also contains `EFI/BOOT/BOOTX64.EFI` and `PrefixOS/kernel.bin` for loaders such as Ventoy.

BIOS boot image layout (`boot.img`):

```
CD sector 0 (2048 bytes): stage1 (512 bytes) + stage2 (1536 bytes)
CD sector 1..:            flat kernel binary (kernel.bin), padded to 2048 bytes
```

The El Torito boot info table is patched at file offsets 8..63 of stage1:

| Boot info table offset | Guest address | Meaning |
| --- | --- | --- |
| 8 | `0x7C08` | LBA of the primary volume descriptor |
| 12 | `0x7C0C` | LBA of the boot image (stage1 sector) |
| 16 | `0x7C10` | Length of the whole boot image in bytes |
| 24 | `0x7C18` | Media flag: 0 = CD, 1 = disk (installer sets 1) |

### 2.2 Stage1 (`boot/stage1.asm`)

Stage1 is exactly 512 bytes. Offsets 8..63 hold the boot info table; entry code starts at offset 64. On CD it reads the boot sector back to `0x80000` and copies the stage-2 half (offset 512) to `0x7E00`. On disk (media flag 1) it reads LBA 1..3 (1536 bytes) to `0x80000` and copies them to `0x7E00`. Code must fit below offset 446 so bytes 446..509 remain available for the MBR partition table.

### 2.3 Stage2 (`boot/stage2.asm`)

Stage2 is limited to 1536 bytes. It sets video mode 3, prints the CP437 logo and loading line, and reads the kernel into `0x1000:0000` with INT 13h extensions (`AH=42h`), honoring partial BIOS reads and using up to 32 KiB per call:

- **CD path:** 2048-byte sectors; kernel starts at `[0x7C0C] + 1`, length is `[0x7C10] - 2048`.
- **Disk path:** 512-byte sectors; kernel starts at LBA 4, length is `[0x7C10]` bytes (set by the installer).

It draws the progress bar, enables A20 via BIOS INT 15h `AX=2401`, port `0x92`, and the keyboard-controller gate, prints `Boot media OK...`, and jumps to `1000:0000`.

On disk, the layout is: LBA 0 = MBR/stage1, LBA 1..3 = stage2, LBA 4.. = kernel, LBA 2048..67583 = FAT16 ESP, LBA 67584.. = PrefixFS snapshot.

### 2.4 UEFI loader (`uefi/bootx64.c`)

`BOOTX64.EFI` is a small x64 EFI application (built with `x86_64-w64-mingw32-gcc`, subsystem 10). It:

1. Reads `\PrefixOS\kernel.bin` from the FAT ESP containing the loader.
2. Reserves the low handoff pages at `0x4000`/`0x5000`, allocates and loads the kernel at `0x10000`.
3. Queries GOP for a linear framebuffer (32-bit or 24-bit; RGBX/BGRX/BitMask) and writes framebuffer geometry into the boot info block at `0x4000`.
4. Converts the UEFI memory map into up to 128 E820-style entries at `0x5000`/`0x5010`.
5. Calls `ExitBootServices` (without freeing the map buffer, which would invalidate the map key), then jumps to the fixed kernel 64-bit stub at `0x10008`.

### 2.5 Boot log and logo

After `term_init`, the kernel prints the same logo, loading line, and detailed boot logs with `[LOG]`, `[WARN]`, `[ERR]`, and `[OK]` tags. Log lines cover memory regions, VMM self-test, keyboard, PIT, IDT/PIC, scheduler, ATA/AHCI probe, file system seeding/snapshot load, RTL8139, DHCP, and tasks. The log is stored in a 32 KiB buffer and replayed with `dmesg` (`dmesg -c` clears it). The first console log line reports VGA text or UEFI GOP framebuffer geometry. The logo is also on the login screen and in `pfetch`.

### 2.6 Kernel entry (`kernel/entry.asm`)

The kernel is linked at physical `0x10000`. Offset `0x10000` is the BIOS real-mode entry (`entry16`); offset `0x10008` is a fixed 64-bit trampoline to `entry64_uefi` for the UEFI loader.

- BIOS path calls `INT 15h, EAX=E820` and stores up to 128 entries at `0x5010`, count at `0x5000`; UEFI provides the same layout from its memory map.
- Both paths zero BSS, build four-level identity page tables mapping the first 4 GiB with 2 MiB pages, and map a framebuffer above 4 GiB at virtual `0x8000000000` when needed.
- Both enable PAE, long mode, paging, load the kernel GDT, reload CS to selector `0x18`, and call `kmain` on the kernel stack.
- Before `kmain`, a clean copy of the flat kernel image is saved into BSS (`pristine_image`). The installer writes this clean copy to disk; runtime `.data` changes and GDT accessed bits are not copied.

The `.bss` section starts at `0x200000` (`NOLOAD`) to avoid the VGA/BIOS hole at `0xA0000..0xFFFFF`. BSS holds page tables, `pristine_image` (512 KiB), kernel stack, heap, RAM file system, network buffers, and task structures. `kernel.bin` must be at most 512 KiB.

## 3. Memory

- `pmm_init` uses the E820 map to build a bitmap allocator for 4 KiB frames. It reserves low memory, the kernel image/BSS region, and non-usable ranges.
- `vmm_init` prepares the kernel page tables. The VMM self-test (`vmmtest`) maps, writes, reads, unmaps, and frees a test page at virtual address `0x4000000000` (256 GiB).
- The kernel heap is a fixed region in BSS (32 MiB) with a simple allocator used for language string storage and temporary HTTP/language buffers.
- The tested configuration is 256 MiB RAM. There is no swapping and no demand paging.

## 4. Interrupts, timer, keyboard, serial

- An IDT of 256 64-bit interrupt gates is installed at `idt_init`. All gates use the 64-bit kernel code selector `0x18`.
- The 8259 PIC is remapped to vectors `0x20..0x2F`. Hardware IRQ0 (PIT) and IRQ1 (PS/2 keyboard) are enabled; other IRQs are masked.
- The PIT runs at `TIMER_HZ = 100` Hz. IRQ0 increments the tick counter and drives preemption.
- The PS/2 keyboard driver handles normal and shift tables, Caps Lock, Ctrl, arrow/Home/End/Delete/Page keys through the `0xE0` prefix, and key-release codes (including Shift/Ctrl release) so modifiers do not stick.
- The console uses an 80x25 logical grid with a shadow buffer and ANSI SGR colors, cursor movement, screen clearing, and scroll regions. On BIOS it writes VGA text memory at `0xB8000`; on UEFI it draws CP437 8x16 glyphs (embedded `font8x16.h`) to the GOP framebuffer, scaled by an integer factor and centered, with a software cursor underline. Full-width scrolls move framebuffer rows directly. Each `term_putc` mirrors to COM1 at 115200 8N1; direct `term_put_at` drawing used by TUI panes is not mirrored.

## 5. Scheduler and syscalls

- `MAX_TASKS = 8`. Tasks are kernel threads with a shared kernel address space and ring-0 stacks.
- The scheduler is preemptive round-robin with a 5-tick quantum. Each task has `used`, `pid`, `name`, `state`, `runtime_ticks`, and `waiting` fields.
- `kmain` starts tasks for shell (pid 1), kworker, idle, and clock, then runs `shell_run`.
- Syscalls use `int 0x80` with the number in `RAX` and arguments in `RDI`, `RSI`, `RDX` per `kernel/include/syscall.h`:

| Number | Name | Purpose |
| --- | --- | --- |
| 1 | `SYS_WRITE` | write to terminal/serial |
| 2 | `SYS_READ` | read input |
| 3 | `SYS_EXIT` | end task |
| 4 | `SYS_ALLOC` | allocate kernel heap memory |
| 5 | `SYS_FREE` | free memory |
| 6 | `SYS_GETPID` | current PID |
| 7 | `SYS_YIELD` | yield CPU |
| 8 | `SYS_TASK_CREATE` | create kernel task |
| 9 | `SYS_FS_READ` | read file |
| 10 | `SYS_FS_WRITE` | write file |
| 11 | `SYS_TIME` | epoch seconds |
| 12 | `SYS_SLEEP` | sleep milliseconds |
| 13 | `SYS_FS_DELETE` | delete file |
| 14 | `SYS_FS_LIST` | list directory |

The `syscall` shell command runs a self-test for the table.

## 6. File system and disk

### 6.1 RAM file system

- Up to `FS_MAX_NODES = 256` nodes including root; each node stores type, name, parent, uid/gid, mode, timestamps, size, and data.
- Maximum file size is `FS_MAX_SIZE = 49152` bytes (48 KiB).
- The default tree is seeded at boot: `/etc/prefixrc`, `/etc/banner`, `/etc/passwd`, `/home/root` with `.prefixrc`, `README.txt`, `hello.c`, `hello.cpp`, `hello.cs`, `hello.py`, `guess.py`, and `/pkg/hello.pkg`.
- The file system is RAM-only and resets on reboot unless saved to disk.

### 6.2 ATA, AHCI, installer, and persistence

- `ata_init` first probes the primary legacy ATA master with IDENTIFY and supports LBA PIO reads/writes with cache flush. If no legacy disk is found, it scans PCI for an AHCI controller (class 01 subclass 06 prog-if 01), selects a SATA disk port, and issues 48-bit READ/WRITE DMA EXT plus FLUSH CACHE commands through a single polling command slot. The AHCI BAR must be below 4 GiB (identity mapped).
- `fdisk init` writes an MBR with one partition of type `0x7F` starting at LBA 2048.
- The installer (`install --yes`) writes: MBR + stage1 at LBA 0, stage2 at LBA 1..3, the clean kernel image at LBA 4.., a FAT16 EFI System Partition (type `0xEF`, 32 MiB, LBA 2048..67583) with `EFI/BOOT/BOOTX64.EFI` and `PrefixOS/kernel.bin`, and a PrefixFS partition (type `0x7F`) starting at LBA 67584. It then saves the current RAM file system to that partition. The FAT16 writer uses 4 sectors per cluster, 512 root entries, and two FATs.
- `fs_disk_base_lba` finds the type-`0x7F` MBR partition start, or falls back to LBA 2048. `umount /` saves the snapshot there; `mount disk0 /` loads it. At boot the kernel also tries to load a valid snapshot automatically.
- `mount disk0 /` (or `mount -a`, `mount /dev/hda`) loads it manually and replaces the current RAM file system.
- At boot the kernel automatically loads a valid snapshot if one exists; an installed disk therefore restores its files automatically.
- `install --yes` requires a disk large enough for the 32 MiB ESP plus the snapshot area (about 70 MiB minimum; 128 MiB was tested). The installer writes a clean kernel copy stored at `pristine_image`, not the modified running `.data`.
- Disk images for live persistence must be at least 4 MiB; 16 MiB was tested.

## 7. Networking

### 7.1 Layers

- Driver: RTL8139 PCI function found by scanning bus/device/function, using I/O BAR0, bus mastering enabled. TX uses four descriptors and polls the host-ownership bit; RX uses an 8 KiB ring at `RBSTART` and updates `CAPR` after each packet.
- Link: Ethernet II framing with MAC learning only through ARP table.
- ARP: request/reply cache of 16 entries.
- IPv4: checksum, 20-byte header, protocol dispatch for ICMP, UDP, TCP; no fragmentation/reassembly.
- ICMP: echo request/reply (ping).
- UDP: DHCP client (DISCOVER/OFFER/REQUEST/ACK) and DNS A-record query with compression-pointer name skipping.
- TCP: single-connection minimal client state machine (`CLOSED`, `SYN_SENT`, `ESTABLISHED`, `CLOSE_WAIT`), enough for HTTP GET and reading an SSH banner.
- HTTP: `GET` with `HTTP/1.0`, host/port/path parsing, absolute and root-relative redirects (up to the caller's limit), header stripping, max body 64 KiB. No POST, no chunked transfer decoding, no HTTPS/TLS.

### 7.2 Boot and configuration

`net_init` resets the driver, reads the MAC, and runs DHCP synchronously. Under QEMU user networking it typically obtains `10.0.2.15/24`, gateway `10.0.2.2`, DNS `10.0.2.3`. If no DHCP server answers, DHCP retries take about 4.5 seconds before login; `dhcp` or `ip set a.b.c.d/prefix` can configure the interface later.

### 7.3 Explicit limits

- Only RTL8139 is supported.
- No IPv6, no TLS/HTTPS, no TCP server, no SSH key exchange or authentication.
- `ssh host [port]` only establishes TCP and prints the remote banner.
- `pkg` is a simple HTTP installer of `.pkg` PrefixShell scripts from `PKG_REPO` (default `http://10.0.2.2:8000/pkgs`). It has no dependency solver or signature checking.

## 8. Shell and UI

### 8.1 PrefixShell

- Login screen accepts `root` / `prefix`; wrong credentials loop back with a message.
- Prompt format: `[user@prefixos path]$`, using `~` for the home directory.
- Input supports line editing with Left/Right/Home/End/Delete, Up/Down history, Ctrl-L clear, Ctrl-C cancel, Escape cancel, and `!N` history expansion.
- Tokenizer supports single quotes, double quotes, backslash escaping, `$VAR` / `${VAR}`, `$?` exit status, `~` at token start, and `#` comments at token start.
- Aliases are expanded up to 8 times and preserve trailing arguments.
- `.prefixrc` lines are executed through the shell with history disabled. Supported directives: `alias`, `export`/`set`, `theme`, `banner`, `bind ^K command`.
- `bind` maps Ctrl+A..Ctrl+Z to a shell command executed immediately on key press.
- Quoting, variable expansion, aliases, history, `.prefixrc` loading/sourcing and key binds are supported. Pipes, redirection, background jobs, globbing, command substitution, and job control are not implemented.

### 8.2 Visual interface

- BIOS uses VGA text mode 80x25. UEFI uses the GOP linear framebuffer with the embedded CP437 8x16 font, integer-scaled 80x25 cells and a software cursor. `font` reports the active display mode; custom font loading and desktop graphics are not implemented.
- Themes: `dark`, `solarized`, `neon`, `amber`, `matrix`, `light`. `solarized` uses a blue background; the other themes use a black background.
- A status bar shows user, host, time, CPU load, memory, and network status.
- `layout split-h` puts a monitor pane above the shell; `layout split-v` puts a shell pane on the left and monitor on the right; `layout full` / `split-off` restores one shell pane.
- `top` polls every 0.5 seconds; `q` or Ctrl-C quits. `nano` loads/saves files with Ctrl-O and exits with Ctrl-X. `less`/`read` page through files.
- `pfetch` (aliases `fastfetch`, `fetch`, `neofetch`) shows the CP437 PrefixOS logo on the left and system information on the right, with disk, display, package count, theme, and color swatches below.
- `pfx <command> [args]` is the root privilege wrapper and replaces `sudo`; for example `pfx pkg install demo`. `pkg` still works directly for the root login.
- `install --yes` (aliases `installer`, `setup`) installs BIOS+UEFI boot files and a PrefixFS snapshot to `/dev/hda`; it erases the disk. It supports legacy ATA PIO and AHCI/SATA disks.
- `dmesg` prints the saved boot log; `dmesg -c` clears it.
- The PrefixOS CP437 logo is shown on the stage-2 loading screen, at the start of kernel boot, on the login screen, and by `pfetch`.

## 9. Language subsets

All four language commands share one interpreter (`kernel/src/lang.c`). They parse a C-like subset with integers (`long long`), strings, variables, functions, `if/else`, `while`, `for`, `return`, `break`, `continue`, `++/--`, compound assignments, and builtins (`print`, `println`, `puts`, `putchar`, `printf`, `str`/`String`, `int`, `bool`, `len`, `abs`, `min`, `max`, `pow`). Strings are immutable values created in a fixed string pool.

### 9.1 Common syntax

- Types: `int`, `long`, `short`, `char`, `bool`, `float`, `double`, `void`, `string`, `String`, `var`, `auto`, `func`, `unsigned`, `signed`, `size_t`, `byte`, `uint`, `ulong`, `ushort`, `object`, `decimal`, `Int32`, `Int64`, `Boolean`.
- Qualifiers ignored: `public`, `private`, `protected`, `static`, `const`, `inline`, `virtual`, `override`, `final`, `sealed`, `abstract`, `readonly`, `extern`, `register`, `volatile`, `synchronized`, `async`.
- Statements end with `;`. Blocks use `{ }`.
- Builtin constants: `true`/`True`, `false`/`False`.
- Integer output uses decimal; strings concatenate with `+`.

### 9.2 C and C++

- `#...` preprocessor lines are skipped. C comments `//` and `/* */` are supported.
- `cpp` removes `std::` outside string literals, skips `using namespace std;`, and rewrites `cout << expr << ... << endl;` into `print(...)` calls (`endl` becomes newline).
- Toplevel function definitions must use C-style syntax (`int f(int n) { ... }`). Function parameters require type names.
- `int main()` and `int main(void)` are both accepted.

### 9.3 C#

- Skips `using ...;` lines and unwraps `namespace Name { ... }`, `class Name { ... }`, and qualified wrappers such as `public class Program`.
- `System.Console.` is reduced to `Console.`; `Console.WriteLine` -> `println`; `Console.Write` -> `print`.
- `static void Main(string[] args)` is recognized as the entry point.
- Builtins `str`, `int`, `bool`, etc. are available as shown in the seeded example.

### 9.4 Python

- Indentation maps to braces; `def name(args):` becomes a typed C-like function with `int` parameters (an explicit type may be written before a parameter name).
- `if`/`elif`/`else`, `while`, `for x in range(...)` (1 to 3 arguments, negative step direction supported), `break`, `continue`, `pass`, `return`.
- `and`/`or`/`not`, `True`/`False`/`None` are converted; `print(...)` becomes `println(...)` with space-separated arguments.
- Top-level statements run before `main`/`Main` if a function is present. If top-level code already calls `main` (for example under `if __name__ == "__main__":`), the interpreter does not call it a second time.
- Not supported: classes, imports, exceptions, lists/dicts/tuples, slicing, comprehensions, generators, decorators, default/keyword arguments, f-strings, lambda, arbitrary library calls, or annotations beyond simple typed parameters.

### 9.5 Interpreter limits

| Resource | Limit |
| --- | --- |
| Tokens | 8192 |
| AST nodes | 8192 |
| Functions | 64 |
| Call/block frames | 80 |
| Variables per frame | 64 |
| Function arguments | 8 |
| String pool | 131072 bytes |
| Execution steps | 5,000,000 |

`-t` / `--trace` prints statement traces (capped at 400 lines); `debug` always enables tracing and prints the final return value. Source files are limited by the kernel source buffer size (the RAM FS limit is 48 KiB).

## 10. Build and verification notes

- Kernel built with `gcc -ffreestanding -fno-builtin -fno-pic -fno-pie -mcmodel=small -mno-red-zone -mno-mmx -mno-sse -mno-sse2` and `ld -m elf_x86_64 -T kernel/linker.ld -nostdlib`. The UEFI loader is built with `x86_64-w64-mingw32-gcc ... -Wl,--subsystem,10 -e efi_main`.
- `make` builds `build/kernel.bin`, `build/bootx64.efi`, `build/stage1.bin`, `build/stage2.bin`, `build/boot.img`, `build/efi.img`, and the hybrid `previx_V1.0.iso`.
- Verified under QEMU SeaBIOS (i440fx) and OVMF (Q35) with 256 MiB RAM, `-nic none`: BIOS CD boot, UEFI CD boot with GOP framebuffer console, BIOS disk boot, UEFI disk boot, and AHCI disk detection.
- Verified installer on legacy IDE and AHCI disks: writes MBR, stage2, clean kernel image, FAT16 ESP (`fsck.vfat` clean, `mdir` sees `EFI/BOOT/BOOTX64.EFI` and `PrefixOS/KERNEL.BIN`), and PrefixFS snapshot; rebooted from the installed disk on BIOS and UEFI and auto-loaded the snapshot.
- Earlier verification covered logo rendering, boot logs/`dmesg`, `pfetch`, `pfx`, login, shell commands, language examples, TUI apps, DHCP/ping/HTTP/package install, and live snapshot persistence.
- Not verified on physical hardware, VirtualBox, Secure Boot, NVMe, USB HID keyboards, or non-RTL8139 NICs. HTTPS/TLS and external DNS depend on environment and are not implemented or verified.
