# Mangetsu 満月

A collection of tools for reading/writing the data formats packaged in the
Nintendo Switch version of the Tsukihime Remake and other similar games.

## Building on Debian / Ubuntu / APT-based Linux

### Dependencies

To build all tools, you will need at least the following

```bash
sudo apt install -y build-essential cmake zlib1g-dev libpng-dev libimagequant-dev
```
If you also wish to build the graphical tools, you will need some additional dependencies
```bash
sudo apt install -y libopengl-dev libglfw3-dev
```
**Note:** At least GCC 8<sup>[1]</sup> and cmake 3.13<sup>[2]</sup> are required. If you're on an older system,
newer GCCs are available [via the Ubuntu test toolchain PPA][3], and newer cmakes are available [via the official kitware PPA][4], though neither of these have been tested. Ubuntu 20.04 LTS and Debian 11 Buster both come with compatible build tools out of the box, as do newer releases. 

[1]: https://stackoverflow.com/a/39231488/299981 "Stack Overflow note on changes in libstdc namespace"
[2]: https://cmake.org/cmake/help/latest/command/add_link_options.html "CMake Reference for add_link_options() noting when it was introduced"
[3]: https://launchpad.net/~ubuntu-toolchain-r/+archive/ubuntu/test
[4]: https://apt.kitware.com/

### Build commands

```bash
git clone https://github.com/Dimoks/mangetsu.git
cd mangetsu
mkdir build && cd build
cmake ..                # No UI programs
cmake -DBUILD_GUI=On .. # With UI programs
make
```

### Installation (root)

For convenience, the CMake file also generated installation logic which can install the Mangetsu apps to `/usr/local/bin`. Just run:
```bash
sudo make install
```
As implied by the use of sudo, the destination folder requires administrator permissions in order to be written to.

## Building on Windows

### Dependencies

Mangetsu can also be built natively for Windows using [MSYS2](https://www.msys2.org/).
Prefer the **UCRT64** environment (`mingw-w64-ucrt-x86_64-*` packages): it links
against Microsoft’s Universal C Runtime, which ships with Windows 10 and later
and is the path MSYS2 actively maintains. On earlier Windows versions you can
still use UCRT by installing the runtime from
[Microsoft](https://www.microsoft.com/en-us/download/details.aspx?id=48234).

The older **MINGW64** environment (`mingw-w64-x86_64-*`, MSVCRT) is deprecated by
MSYS2 and is being phased out. Commands for it are still listed below while the
packages remain available, but new setups should use UCRT64.

Download and run the MSYS2 installer from [their site](https://www.msys2.org/).
Then install the dependencies for your chosen environment:

###### ucrt64
```bash
pacman -S mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-gcc-libs mingw-w64-ucrt-x86_64-headers mingw-w64-ucrt-x86_64-winpthreads mingw-w64-ucrt-x86_64-cmake mingw-w64-ucrt-x86_64-mman-win32 mingw-w64-ucrt-x86_64-pkgconf mingw-w64-ucrt-x86_64-zlib mingw-w64-ucrt-x86_64-libpng mingw-w64-ucrt-x86_64-libimagequant
```
###### mingw64
```bash
pacman -S mingw-w64-x86_64-gcc mingw-w64-x86_64-gcc-libs mingw-w64-x86_64-headers mingw-w64-x86_64-winpthreads mingw-w64-x86_64-cmake mingw-w64-x86_64-mman-win32 mingw-w64-x86_64-pkgconf mingw-w64-x86_64-zlib mingw-w64-x86_64-libpng mingw-w64-x86_64-libimagequant
```
If you wish to build the graphical tools, install GLFW in the UCRT64 environment:
```bash
pacman -S mingw-w64-ucrt-x86_64-glfw
```
The MSYS2 GLFW package is not available for MINGW64, so the graphical tools cannot be built there using the packages listed above.
You can still build the non-GUI tools in MINGW64 by leaving BUILD_GUI disabled.

The packages and their dependencies take about 1–2 GiB on a clean install.
The `mman-win32` package provides POSIX `mmap`/`munmap` for MinGW (used by `MappedFile` in `fs.cpp`).

### Build commands

CMake on the MSYS platform specifies the Ninja build system be installed and adds it during the installation process above. You can manually install GNU make later and use that instead, but it's much slower, especially when rebuilding. The build commands are more or less the same as on \*nix, with only the final line differing to account for the use of ninja:
```bash
git clone https://github.com/Dimoks/mangetsu.git
cd mangetsu
mkdir build && cd build
cmake ..                # No UI programs
cmake -DBUILD_GUI=On .. # With UI programs
ninja
```
After building, copy `libimagequant.dll` from the selected environment's bin directory (`ucrt64\bin` or `mingw64\bin`) to the build directory, as it is linked dynamically.

### Installation (all users)

For convenience, the CMake file also generated installation logic which can install Mangetsu to `%LOCALAPPDATA%/mangetsu` and then adds that folder to your path. Administrator permissions are not required! Just run:
```bash
ninja install
```
If you get a warning about the Powershell script that adds your install directory to your path being unsigned when you try this, you'll have to open a Powershell window (again, as a regular user, not as an administrator) and allow for unsigned local scripts:
```powershell
Set-ExecutionPolicy RemoteSigned -Scope CurrentUser
```
and then run `ninja install` once more.
Afterwards, you can make the script execution policy more restrictive again if you like:
```powershell
Set-ExecutionPolicy AllSigned -Scope CurrentUser
``` 
That's it! You're done! The Mangetsu apps should now be accessible from any directory on your PC using the command line. 

## Tool Overview

### MRG files

The MRG files operate on the mrg/hed/nam file triplets.
MRG files are archive formats, and can be unzipped / zipped using
the tools with the `mrg_` prefix. Nam files are optional - when found, they
will be used.

- `mrg_info`: Print the file list contained in a mrg. May optionally output in
  machine readable format
- `mrg_extract`: Unpack all files in a mrg. If a nam file is present, filenames
  will include the nam entry.
- `mrg_pack`: Construct a new mrg/hed/nam from individual files. Files will be
  packed in the order they are specified.
- `mrg_replace`: Given a base mrg/hed, create a new mrg/hed with archive
  entries at certain offsets in the original file replaced by new files.
- `nam_read`: Print the names in a nam file.

### MZP files

Like MRG files, MZPs are archive formats that contain multiple sections. Unlike
MRG, these files are self-describing and do not have a separate HED file.

- `mzp_info`: List information about existing mzp file
- `mzp_compress`: Combine multiple files into an mzp archive
- `mzp_extract`: Extract all sections from an mzp archive

- `mzp_localize`: Creates an MZP localization archive (script_text.mrg) from text files containing localization strings. The line endings in these text files must be in Windows format (CRLF).

- `mzpimg_extract`: Converts an MZP Image archive into a PNG image.
- `mzpimg_compress`: Converts a PNG image into an MZP Image archive based on an existing MZP Image archive. The resolution of the input PNG image must match the resolution of the PNG image obtained from converting the existing MZP Image archive.

### MZX

MZX is a basic LZ-adjacent compression format. It is purely a compression
format, with no archive capabilities.

- `mzx_decompress`: Decompress a MZX-compressed file
- `mzx_compress`: Compress a raw file using MZX compression. This program currently does three levels of compression.
These are no compression, fast compression and standard compression.

### NXX

NXGX / NXCX files are GZIP / LZ compressed data formats with a small header.

- `nxx_decompress`: Given a file in either NXGZ or NXCX format, uncompress the
  data to a new file.
- `nxgx_compress`: Given a raw file, compress in NXGZ format.
- `nxcx_compress`: Given a raw file, compress in NXZ (NXCX) format.

### GUI Programs

If GUI support is enabled, the `data_explorer` file will be built. This UI
allows reinterpreting a file as any of the formats above on the fly, as well as
recursively extracting and displaying sub-archives of those files. It also
features a hex view and other tools designed to make analysis of raw formats
easier.

### CBG

CompressedBG image files. They use for compression differential coding and a Huffman table.

- `cbg_convert`: Converts between CompressedBG (.cbg) images and PNG images. The resolution of the input PNG image must match the resolution of the PNG image obtained from converting the existing .cbg image.

### Lenzu

Lenzu is a data compression algorithm that uses Huffman coding and backward references.

- `lenzu_decompress`: Decompress a Lenzu-compressed file

### ccit

Files .ccit — a binary file that stores a glyph table with coordinates in raster fonts.

- `ccit_convert`: Converts ccit files to a text file with double tab delimiters and back. Before converting to text, decompress the file using the Lenzu decompressor.

### BNTX

Binary Resources Texture (BNTX) files are self-describing texture containers used by Nintendo NX/Switch and Gen targets.

Headers, string table, texture descriptors, pixel data and relocation table all live in a single file.

Textures may be uncompressed (RGBA/L/A), BC1–BC7 or ASTC.

Python original by AboodXD (https://github.com/aboood40091/BNTX-Editor);
string-encoding (UTF-8 / Shift-JIS) and texture-flag fixes by rschlaikjer
(https://github.com/rschlaikjer).

- `bntx_extract`: Extract textures from a BNTX container.
- `bntx_replace`: Replace textures in a BNTX container.

### Mangetsu tools

- `mangetsu_tools`: A tool that combines functionality for all the aforementioned formats, with added support for HFA archives.

### HFA archives with Shift-JIS filenames

If opening an HFA archive reports `Invalid UTF-8 in the name of file ...`, its
filenames may be encoded in Shift-JIS. For such archives, uncomment the
`utf8_to_sjis` conversion in both locations below:

1. [`src/data/hfa.cpp:279`](src/data/hfa.cpp#L279), in `HfaArchive::add_entry`,
   before the filename length check. The converted string is used only for the
   size check; the filename remains UTF-8 internally.
2. [`src/data/hfa.cpp:361`](src/data/hfa.cpp#L361), in `HfaArchive::hfa_write`,
   before the filename length check and writing the name to the archive.

Enable both conversions for archives that require Shift-JIS filenames. The line
numbers may change as the code is updated.
