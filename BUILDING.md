# Building MiniSkytrip

MiniSkytrip builds one output, `MiniSkytrip.3dsx`, in the project root. The
build is a standard devkitARM / libctru / Citro3D build for the original
Nintendo 3DS and 2DS, driven by the `Makefile` (or `build3dsx.sh`, which calls
the same `make`). No New 3DS-specific tools are required.

The build needs **no runtime assets**: the models, textures, audio and
converted animations live in `MiniSkytrip-SD.zip` and are only needed when
running the game or the optional host-side tests.

## What gets installed

All of the 3DS build software comes from [devkitPro](https://devkitpro.org/).
The packages used by this project are:

| Component | devkitPro package / group | Why the project needs it |
| --- | --- | --- |
| ARM cross compiler, linker and `make` rules | `devkitARM` | Compiles `source/*.cpp`, links the ELF and assembles the shader object |
| 3DS library | `libctru` | App runtime, console, filesystem, audio decoding, system services |
| 3DS GPU library | `citro3d` | Rendering and PICA200 command submission |
| PICA shader assembler | `picasso` (devkitPro tools) | Assembles `data/vshader.pica` into `build/vshader.shbin` |
| Binary-to-assembler tool | `bin2s` (devkitPro tools) | Turns the shader binary into `build/vshader_shbin.o` / `.h` |
| Homebrew launcher executable tool | `3dsxtool` (`3dstools`) | Packages `build/MiniSkytrip.elf` into `MiniSkytrip.3dsx` |
| PNG library for 3DS | `3ds-libpng` | Decodes the PNG textures with libpng |
| Compression libraries for 3DS | `3ds-zlib`, `3ds-bzip2` | libpng dependencies (installed automatically with `3ds-libpng`) |
| Host shell/build utilities | `make`, `bash` | Run the Makefile and helper script |

The easiest way to get the 3DS pieces is the devkitPro group `3ds-dev`, plus
the portlib `3ds-libpng`:

```text
(dkp-)pacman -S --needed 3ds-dev 3ds-libpng
```

`3ds-dev` pulls in devkitARM, libctru, Citro3D and the 3DS tools; pacman
resolves `3ds-zlib` and `3ds-bzip2` as dependencies of `3ds-libpng`. Use
`dkp-pacman` instead of `pacman` on systems where devkitPro's self-contained
pacman is installed (Debian/Ubuntu and macOS); on Arch and MSYS2 use the
system `pacman`.

Official setup pages:

- [devkitPro Getting Started](https://devkitpro.org/wiki/Getting_Started)
- [devkitPro pacman instructions](https://devkitpro.org/wiki/devkitPro_pacman)
- [devkitPro pacman releases](https://github.com/devkitPro/pacman/releases/latest)

Direct downloads and installers:

| Software | Direct link |
| --- | --- |
| devkitPro pacman installer for macOS (`v6.0.2`) | [devkitpro-pacman-installer.pkg](https://github.com/devkitPro/pacman/releases/download/v6.0.2/devkitpro-pacman-installer.pkg) |
| devkitPro apt repository setup script (Debian/Ubuntu) | [install-devkitpro-pacman](https://apt.devkitpro.org/install-devkitpro-pacman) |
| devkitPro keyring package (Arch and existing pacman systems) | [devkitpro-keyring.pkg.tar.zst](https://pkg.devkitpro.org/devkitpro-keyring.pkg.tar.zst) |
| devkitPro graphical installer for Windows (64-bit) | [devkitProUpdater-3.0.3.exe](https://github.com/devkitPro/installer/releases/download/v3.0.3/devkitProUpdater-3.0.3.exe) |
| MSYS2 (Windows; used by the devkitPro installer and as a manual alternative) | [msys2.org](https://www.msys2.org/) / [msys2-x86_64-latest.exe](https://github.com/msys2/msys2-installer/releases/download/nightly-x86_64/msys2-x86_64-latest.exe) |
| Xcode Command Line Tools (macOS; provides `make` and the host compiler) | [Apple developer downloads](https://developer.apple.com/download/all/?q=command%20line%20tools) or `xcode-select --install` |
| GNU Make (host build tool, already present in the devkitPro/MSYS2 shells) | [gnu.org/software/make](https://www.gnu.org/software/make/) |

Upstream project pages if you want to read about the libraries themselves:
[libpng](https://www.libpng.org/pub/png/libpng.html),
[zlib](https://zlib.net/) and
[bzip2](https://sourceware.org/bzip2/). For the 3DS build, use the devkitPro
`3ds-*` packages rather than compiling these libraries by hand.

## Build once the toolchain is installed

Open the devkitPro shell for your platform (on Windows: Start menu ->
**devkitPro -> MSYS**; on Linux/macOS: your normal terminal). Change to the
project root, the folder containing `Makefile`, then run either:

```sh
make
```

or:

```sh
bash build3dsx.sh
```

Both produce `MiniSkytrip.3dsx` in the project root (and leave intermediate
files in `build/`). Copy `MiniSkytrip.3dsx`, or the `MiniSkytrip/` folder from
`MiniSkytrip-SD.zip`, to the 3DS SD card.

Useful variants:

```sh
make clean                         # remove build/, MiniSkytrip.3dsx, MiniSkytrip.elf
DEVKITPRO=/path/to/devkitpro make  # toolchain installed somewhere else
```

The Makefile defaults to `DEVKITPRO=/opt/devkitpro`; on Windows the devkitPro
MSYS shell exports the matching variables itself. If `3dsxtool`, `picasso` or
`bin2s` is reported as missing, install the tool packages:

```text
# Arch / MSYS2 (no sudo in MSYS2)
sudo pacman -S --needed 3dstools tools

# Debian/Ubuntu and macOS
sudo dkp-pacman -S --needed 3dstools tools
```

## Arch-based systems (Arch, Manjaro, EndeavourOS, ...)

Arch already has pacman, so use devkitPro's repositories directly as described
in the [devkitPro pacman wiki](https://devkitpro.org/wiki/devkitPro_pacman).

1. Install the host build tools:

   ```sh
   sudo pacman -S --needed base-devel
   ```

2. Import the devkitPro signing key and install its keyring:

   ```sh
   sudo pacman-key --recv BC26F752D25B92CE272E0F44F7FD5492264BB9D0 --keyserver keyserver.ubuntu.com
   sudo pacman-key --lsign BC26F752D25B92CE272E0F44F7FD5492264BB9D0
   sudo pacman -U https://pkg.devkitpro.org/devkitpro-keyring.pkg.tar.zst
   sudo pacman-key --populate devkitpro
   ```

3. Add the devkitPro repositories to the end of `/etc/pacman.conf`:

   ```ini
   [dkp-libs]
   Server = https://pkg.devkitpro.org/packages

   [dkp-linux]
   Server = https://pkg.devkitpro.org/packages/linux/$arch/
   ```

4. Refresh the databases and install the 3DS toolchain and libpng:

   ```sh
   sudo pacman -Syu
   sudo pacman -S --needed 3ds-dev 3ds-libpng
   ```

5. Build from the project root:

   ```sh
   make
   ```

## Debian-based systems (Debian, Ubuntu, Linux Mint, Pop!_OS, ...)

devkitPro publishes an apt repository setup script and its own `dkp-pacman`
command.

1. Install the host tools and downloader:

   ```sh
   sudo apt update
   sudo apt install -y wget ca-certificates make g++
   ```

2. Download and run the official devkitPro pacman setup script (read it first
   if you prefer):

   ```sh
   wget -U "dkp-apt" https://apt.devkitpro.org/install-devkitpro-pacman
   chmod +x ./install-devkitpro-pacman
   sudo ./install-devkitpro-pacman
   ```

3. Install the 3DS toolchain and libpng with `dkp-pacman`:

   ```sh
   sudo dkp-pacman -Syu
   sudo dkp-pacman -S --needed 3ds-dev 3ds-libpng
   ```

4. Build from the project root:

   ```sh
   make
   ```

If you are using WSL, devkitPro notes that you may first need:

```sh
sudo ln -s /proc/self/mounts /etc/mtab
```

## Windows 10 and Windows 11

### Recommended: devkitPro graphical installer

1. Download and run the 64-bit devkitPro installer:
   [devkitProUpdater-3.0.3.exe](https://github.com/devkitPro/installer/releases/download/v3.0.3/devkitProUpdater-3.0.3.exe).
   It sets up a customised MSYS2 installation with the devkitPro repositories
   and tools. Keep the default installation path unless you have a reason to
   change it.
2. When the installer offers package groups, install the 3DS packages; you can
   also add them later from the MSYS shell:

   ```sh
   pacman -S --needed 3ds-dev 3ds-libpng
   ```

   There is no `sudo` inside this MSYS shell.
3. Open the devkitPro shell from the Start menu: **devkitPro -> MSYS** (on
   Windows 11, search for **MSYS** in Start, or use **All apps -> devkitPro**).
4. Change to the project folder. MSYS uses `/c/...` for `C:\...`:

   ```sh
   cd /c/Users/yourname/MiniSkytrip
   make
   ```

   The result is `MiniSkytrip.3dsx` in that folder.

### Alternative: add devkitPro to an existing MSYS2

If you already have [MSYS2](https://www.msys2.org/) installed, follow the
"customising existing pacman" steps from the devkitPro wiki. In an MSYS2
shell (no `sudo`):

```sh
pacman-key --recv BC26F752D25B92CE272E0F44F7FD5492264BB9D0 --keyserver keyserver.ubuntu.com
pacman-key --lsign BC26F752D25B92CE272E0F44F7FD5492264BB9D0
pacman -U https://pkg.devkitpro.org/devkitpro-keyring.pkg.tar.zst
```

Add these sections to `C:\msys64\etc\pacman.conf`:

```ini
[dkp-libs]
Server = https://pkg.devkitpro.org/packages

[dkp-windows]
Server = https://pkg.devkitpro.org/packages/windows/$arch/
```

Then install the toolchain and build tools:

```sh
pacman -Syu
pacman -S --needed make 3ds-dev 3ds-libpng
cd /c/Users/yourname/MiniSkytrip
make
```

## Windows 7

Windows 7 is legacy and no longer receives security updates. devkitPro's
[Getting Started](https://devkitpro.org/wiki/Getting_Started) page still
documents Windows 7 with the graphical installer, but current devkitPro
packages and MSYS2 updates are not tested for Windows 7; a failure to install
or update on Windows 7 is a platform limitation, not a MiniSkytrip problem.

Use the same devkitPro graphical installer as for Windows 10/11:

1. Download and run
   [devkitProUpdater-3.0.3.exe](https://github.com/devkitPro/installer/releases/download/v3.0.3/devkitProUpdater-3.0.3.exe).
2. Launch the shell from **Start -> All Programs -> devkitPro -> MSYS**.
3. Inside that shell, install/check the 3DS packages:

   ```sh
   pacman -S --needed 3ds-dev 3ds-libpng
   ```

4. From the project folder:

   ```sh
   cd /c/path/to/MiniSkytrip
   make
   ```

The official wiki also mentions a legacy 32-bit MSYS2 setup for 32-bit
Windows; it uses the same `dkp-libs` and `dkp-windows` repository sections
shown above. Current MSYS2 no longer supports 32-bit Windows, and devkitPro
advises moving to 64-bit Windows if at all possible. Some old 32-bit MSYS2
download links on the wiki may no longer be available.

If the toolchain will not run on Windows 7, the practical options are to build
on a Windows 10/11 machine, Linux, macOS, or a Linux container/VM, or to use
the ready-built `MiniSkytrip.3dsx` in `MiniSkytrip-SD.zip`.

## macOS

1. Install the Xcode Command Line Tools (`make` and the host compiler):

   ```sh
   xcode-select --install
   ```

   You can also download them from
   [Apple's developer downloads page](https://developer.apple.com/download/all/?q=command%20line%20tools).

2. Download the devkitPro pacman package for macOS and install it from
   Terminal:

   ```sh
   sudo installer -pkg ~/Downloads/devkitpro-pacman-installer.pkg -target /
   ```

   Direct download:
   [devkitpro-pacman-installer.pkg](https://github.com/devkitPro/pacman/releases/download/v6.0.2/devkitpro-pacman-installer.pkg).
   If macOS blocks the package, right-click it and choose **Open**, or allow it
   under **System Settings -> Privacy & Security**.

3. Reboot (or sign out and back in) so the devkitPro environment variables are
   picked up, then install the 3DS toolchain and libpng:

   ```sh
   sudo dkp-pacman -Syu
   sudo dkp-pacman -S --needed 3ds-dev 3ds-libpng
   ```

4. Build from the project root:

   ```sh
   make
   ```

If macOS prompts for Rosetta on an Apple Silicon Mac while running the
devkitPro tools, allow the installation; use the official devkitPro installer
for your macOS version.

## Optional: host-side tests and asset tools

These are **not** needed to compile `MiniSkytrip.3dsx`.

`bash tests/run_host_tests.sh` checks the menu/flight logic, animation math and
asset loaders on the host. It needs `bash`, `make` (or just `g++`), a C++11
host compiler, and for the asset-loading step, libpng headers plus the
`build/vshader_shbin.h` generated by a devkitARM build. The tests also expect
the runtime files unpacked beside the source: copy the *contents* of the
`MiniSkytrip/` folder from `MiniSkytrip-SD.zip` into the project root so that
`models/`, `gfx/`, `audio/` and `skytrip/anim/` sit next to `Makefile`.

- **Arch:** `sudo pacman -S --needed base-devel libpng pkgconf`
- **Debian/Ubuntu:** `sudo apt install -y build-essential libpng-dev pkg-config`
- **macOS:** install libpng and pkg-config with Homebrew,
  [formulae.brew.sh/formula/libpng](https://formulae.brew.sh/formula/libpng)
  and [formulae.brew.sh/formula/pkg-config](https://formulae.brew.sh/formula/pkg-config)
  (`brew install libpng pkg-config`), or pass `PNG_CFLAGS` / `PNG_LIBS`
  manually.
- **Windows/MSYS2:** the host tests are written as a bash script and are
  easiest to run from an MSYS2 shell with a host g++ and libpng installed; the
  3DS build itself does not need them.

Run the tests after a devkitARM build:

```sh
bash tests/run_host_tests.sh
```

Regenerating `skytrip/anim/*.json` from the original Skytrip packages with
`tools/skytrip_convert_anim.py` is optional and needs Python 3
([python.org/downloads](https://www.python.org/downloads/)); the script uses
only the Python standard library.
