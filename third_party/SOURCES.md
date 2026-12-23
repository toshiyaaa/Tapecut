# Bundled third-party sources

| Library | Version | License | Source | SHA-256 of the download |
|---|---|---|---|---|
| LAME (libmp3lame only) | 3.100 | LGPL-2.0-or-later (`lame/COPYING`, `lame/LICENSE`) | https://downloads.sourceforge.net/project/lame/lame/3.100/lame-3.100.tar.gz | ddfe36cab873794038ae2c1210557ad34857a4b6bdc515785d1da9e175b1da1e |
| libsamplerate | 0.2.2 | BSD-2-Clause (`libsamplerate/COPYING`) | https://github.com/libsndfile/libsamplerate/releases/download/0.2.2/libsamplerate-0.2.2.tar.xz | 3258da280511d24b49d6b08615bbe824d0cacc9842b0e4caf11c52cf2b043893 |
| minimp3 | commit afb604c06bc8beb145fecd42c0ceb5bda8795144 | CC0-1.0 (`minimp3/LICENSE`) | https://github.com/lieff/minimp3/archive/afb604c06bc8beb145fecd42c0ceb5bda8795144.zip | 94f847efbb83349ed38dd05888e54bdd8dc6d7bbc3616efd4a1ac899a16bb82e |
| Rubber Band Library | 4.0.0 | GPL-2.0-or-later (`rubberband/COPYING`) | https://github.com/breakfastquay/rubberband/archive/refs/tags/v4.0.0.tar.gz | 24300f48a8014b7c863b573a9647e61b1b19b37875e2cdd92005e64c6424d266 |

Only the files needed for the build were kept. Changes:

- `lame/msvc/config.h` is a copy of LAME's `configMS.h` (the MSVC configuration shipped with LAME).
- `libsamplerate/msvc/config.h` is written for this project (it replaces the CMake-generated config).
- No source file of the libraries is modified.
