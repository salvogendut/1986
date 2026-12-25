# 1986 — Commodore C128DCR emulator

![1986 logo beside the Commodore 128 BASIC screen](1986.png)

1986 is an open-source, work-in-progress Commodore C128DCR emulator written
in C with an SDL3 desktop interface. It treats the C128 as a platform in its
own right: native 40-column VIC-IIe software, 80-column VDC software, and
Z80-based CP/M are all first-class targets.

The emulator currently boots Commodore BASIC 7.0 to `READY.`, boots CP/M Plus
to its `A>` prompt, runs native C128 software, and provides both fast virtual
disk access and experimental ROM-backed 1571CR and 1581 paths.

## Highlights

- MOS 8502 at 1/2 MHz and Z80 at an effective 2 MHz, with MMU-controlled CPU
  arbitration and an optional effective 4 MHz Z80 modification for CP/M.
- VIC-IIe text, bitmap, sprites and raster effects; VDC text and 640x200 bitmap
  output with a blinking hardware cursor and 16/64 KiB video RAM selection.
- Three-voice 8580 SID audio, CIA timers/interrupts, keyboard, joysticks, and
  1351 mouse input.
- Optional 128/256/512 KiB RAM Expansion Unit (REU), enabled under General,
  with BASIC 7.0 `STASH`/`FETCH`/`SWAP` support and snapshot preservation.
- Optional PICOTRON/232/W cartridge: a SwiftLink/Turbo232-compatible 6551
  whose line switches between a DB9 (host pseudo-terminal or TCP port) and a
  Hayes Wi-Fi modem that dials Telnet hosts; see [USAGE](USAGE.md#picotron232w-card).
- D64, D71 and D81 images, standalone PRG loading, two IEC units, and atomic
  image write-back through the fast virtual drive.
- Experimental ROM-backed 1571CR emulation with line-level IEC, D64/D71 GCR
  reads and writes, per-drive activity LEDs, and audio/visual monitors.
- ROM-backed 1581 D81 reads and atomic sector writes, including mixed
  1571/1581 pairs on the same IEC bus. Each drive's LED label identifies its
  running type and IEC address; see [write safety and limitations](docs/DRIVES.md).
  Changing a drive type in Media immediately power-cycles the C128 and activates
  the selected hardware—save your work before switching.
- Native C128 cartridges, raw function ROMs, the U36 internal ROM socket, and
  TAP/T64 cassette support.
- Unified or separate VIC/VDC windows, persistent configuration, screenshots,
  simultaneous per-display or side-by-side VIC/VDC GIF capture, VICE-container
  snapshots, a dual-CPU 8502/Z80 ML monitor, and a compact options overlay.
- An Emscripten/WebAssembly browser frontend with VIC/VDC video, SID audio,
  on-screen keyboard, gamepad input, disk, tape and cartridge media, and the
  shared Retro CRT/Sapporo themes plus a C128 DCR hardware theme.

See [current status and limitations](docs/STATUS.md) for the detailed hardware
matrix and [disk and drive architecture](docs/DRIVES.md) for the distinction
between virtual and ROM-backed drives.

## C128-first scope

1986 is not intended to become a general-purpose C64 emulator. A disabled-by-
default **C64 Test Mode** exposes the C128's real C64 personality only as a
development aid for validating shared hardware and C128-enhanced programs that
start in C64 mode. Native C128 and CP/M operation remain the product focus.

## Quick start

1986 does **not** distribute Commodore machine or drive ROMs. Obtain compatible
images from a source you are authorized to use, then place them in `roms/` or
select their directory with `--rom`. Required filenames are documented in
[ROMS.md](ROMS.md), including the extra DOS ROM needed for each real drive.

On Fedora:

```bash
sudo dnf install gcc make autoconf automake pkgconf-pkg-config sdl3-devel
autoreconf -iv
./configure
make -j"$(nproc)"
./1986
```

Use `./1986 --disk IMAGE.d64` to attach a disk at launch. Run the tests with:

```bash
make -C tests check
```

See [INSTALL.md](INSTALL.md) for other platforms and [USAGE.md](USAGE.md) for
media, configuration, ROM layout, and command-line options.

### Browser build

With Emscripten installed and an authorized C128DCR ROM set in `roms/`:

```bash
make -C web
make -C web serve
```

Open `http://localhost:8080`. The browser starts with the fast virtual drive;
the **Real 1571 drive** switch restarts it with the ROM-backed drive. The build
embeds the local ROM set into the generated WASM package but the source tree,
CI artifacts, and repository continue to exclude ROM dumps. See
[the browser frontend guide](web/README.md) for startup-media URL parameters.

## Documentation

| Document | Contents |
|----------|----------|
| [ROM requirements](ROMS.md) | Required filenames, sizes, optional drive/C64 ROMs, and missing-ROM troubleshooting |
| [Status](docs/STATUS.md) | Implemented hardware, C128/C64 scope, and known limitations |
| [Usage](USAGE.md) | Configuration, media, CP/M, cartridges, tape, mouse, and disk writes |
| [Controls](CONTROLS.md) | Host keys, C128 keyboard mappings, and overlay controls |
| [Drives](docs/DRIVES.md) | Fast virtual drive and experimental 1571CR/1581 architecture |
| [Z80/CP/M](docs/Z80-CPM.md) | Reset BIOS, shared-RAM trampoline, CPU handoff, and timing invariants |
| [ML monitor](docs/ML-MONITOR.md) | 8502/Z80 disassembly, memory, stepping, and CPU-tagged breakpoints |
| [Snapshots](docs/SNAPSHOTS.md) | Save/load state and the limits of VICE `.vsf` interchange |
| [Browser frontend](web/README.md) | Build, serve, media links, and ROM handling for WebAssembly |
| [Development](Development.md) | Source layout, emulation design, diagnostics, and testing |
| [Roadmap](ROADMAP.md) | Completed milestones and remaining work |
| [Installation](INSTALL.md) | Source builds and packaged platforms |

## Screenshots

<table>
  <tr>
    <td><img src="screenshots/vicii-basic.png" alt="VIC-IIe 40-column BASIC desktop"><br>VIC-IIe 40-column BASIC</td>
    <td><img src="screenshots/vdc-basic.png" alt="VDC 80-column BASIC desktop"><br>VDC 80-column BASIC</td>
  </tr>
  <tr>
    <td><img src="screenshots/rocky-horror-staircase.png" alt="The Rocky Horror Show staircase scene"><br>The Rocky Horror Show</td>
    <td><img src="screenshots/rocky-horror-room.png" alt="The Rocky Horror Show room scene"><br>The Rocky Horror Show</td>
  </tr>
  <tr>
    <td colspan="2"><img src="screenshots/ludo.png" alt="LUDO game board on the VDC display"><br>LUDO on the VDC</td>
  </tr>
</table>

## Releases

Version **0.3.0** adds real 1581 read/write support, immediate drive-type
switching, blank floppy creation, unthrottled disk operations, and dual-display
GIF capture. It also improves VIC/VDC demo rendering, restores the VDC blinking
cursor, and fixes input handling, fullscreen selection, and host CPU pacing.

Tagged releases build Fedora RPM, Debian DEB, Windows portable ZIP, macOS app
bundles for Apple Silicon and Intel, and a Linux Flatpak bundle. ROM images are
never included.

## Project family

1986 follows the architecture and interface conventions of its sibling
projects:

| Repo | Machine |
|------|---------|
| 1983 | MSX (Z80) |
| 1984 | Amstrad CPC (Z80) |
| 1985 | Amstrad PCW (Z80) |
| 1986 | **Commodore C128DCR (8502 + Z80)** |

The name also marks 1986 as the year its author received his first computer,
a Commodore C128, at age 13.

## Acknowledgments

1986 owes a great deal to [VICE, the Versatile Commodore Emulator](https://vice-emu.sourceforge.io/)
and its contributors. The 8502/6510 core is adapted from VICE, and VICE's C128
hardware emulation is an important reference throughout the project. Ported
source files retain their original copyright and license notices under
`src/vice/`. Thank you to the VICE team for making this work available.
