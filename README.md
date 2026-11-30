# KestrelOS

A from-scratch **x86_64** operating system written in C (GCC + GAS). It boots
through GRUB2 (Multiboot2), enters 64-bit long mode, and presents a linear
framebuffer desktop with an interactive shell.

This is not a Linux distribution.

[Download the latest ISO](https://github.com/rawanaljarazi-create/kestrel-os/releases/latest)

![KestrelOS desktop](releases/kestrelos-0.1.0-desktop.png)

## Features

- GRUB2 Multiboot2 boot, 1024×768×32 linear framebuffer
- 64-bit kernel: GDT, IDT, 8259 PIC, 100 Hz PIT, COM1 serial log
- PS/2 keyboard (US QWERTY, Shift, Caps, arrows, Ctrl+L) and PS/2 mouse
- Movable, focusable windows with a clickable top bar
- **Kestrel Shell** — `help`, `uname` / `sysinfo`, `clear`, `echo`, `mem`,
  `uptime`, `ls`, `cat`, `calc`, `gui` / `about`, `reboot`, `poweroff`
- **System Info** panel with real `CPUID`, framebuffer, RAM map, live uptime
- QEMU reboot / poweroff (`outw 0x604` / `0xB004` + keyboard-controller reset)

## Build

Requires `gcc`, GNU assembler, `grub-mkrescue` (`grub-pc-bin`), and `xorriso`.

```bash
make
```

The bootable ISO and a matching `.sha256` checksum are written under
`releases/`.

## Run

### QEMU

```bash
make run
```

Or, after downloading a release ISO:

```bash
qemu-system-x86_64 -m 512M -cdrom kestrelos-x86_64.iso -boot d -serial stdio -vga std
```

### VirtualBox / VMware

Create a generic 64-bit Other / Linux VM with at least 512 MB RAM, attach the
ISO as a CD/DVD, and boot in BIOS mode with standard VGA. No guest additions
or virtual hard disk are required for the live desktop.

Click inside the window to type into **Kestrel Shell**, or drag the windows
around with the mouse.

## Shell

The prompt is `kestrel> `. From the live desktop you can also click
**Terminal**, **SysInfo**, **Reboot**, and **Poweroff** in the top bar.

Ramfs files: `README.txt`, `ABOUT.txt`, `LICENSE.txt`.

## License

MIT — see [LICENSE](LICENSE).
