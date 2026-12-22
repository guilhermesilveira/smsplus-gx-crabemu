# Authorship and licenses

This is an independent, source-only distribution of the libretro core based on
[libretro/smsplus-gx at ebb3fe1](https://github.com/libretro/smsplus-gx/tree/ebb3fe198834b655162aed6a58cba270ff3de508).
The Git history here starts with a self-contained import. Original authors retain
their rights. The upstream history and acknowledgments remain available at that
revision.

The combined program is offered under **GNU GPL version 2**. Read [COPYING](COPYING)
and retain the original file headers, notices, modification dates and applicable
license texts when redistributing. The licenses of individual components remain
as stated in their source files.

| Component | Credits and terms |
| --- | --- |
| SMS Plus, SMS Plus GX and libretro port | Charles MacDonald (1998–2007), Eke-Eke, Gameblabla, the libretro team and contributors. GPL-2.0-or-later where indicated. See also [Gameblabla’s MIT notice](LICENSES/Gameblabla-MIT.txt). |
| Z80 | Juergen Buchmueller and MAME contributors, adapted to C by Gameblabla. [BSD-3-Clause](LICENSES/Z80-BSD-3-Clause.txt) for the original code. |
| SN76489 | Lawrence Sebald, [CrabEmu](source/sound/crabemu_sn76489/sn76489.c), GPL-2.0-only. |
| YM2413 | Jarek Burczynski and Ernesto Corvi, adapted by Lawrence Sebald for CrabEmu, GPL-2.0-or-later. |
| SMS NTSC filter | Shay Green, [LGPL-2.1-or-later](source/ntsc/license.txt). |
| libretro API and memory streams | The RetroArch team. MIT notices are retained in the [individual files](source/ports/libretro/libretro-common). |
| New work in this project | GPL-2.0-only unless specified otherwise. |

## Import changes, 22 December 2026

The reference tree includes the libretro build and its required sources. It uses
CrabEmu for PSG output and state serialization. The attenuator is calculated from
the 2 dB steps in Texas Instruments' [SN76489AN manual, table 1](https://www.heinpragt.nl/wp-content/uploads/2025/04/SN76489_Datasheet.pdf#page=2).
The noise feedback bit is computed from the population count of the selected taps.
The sound reset path preserves the PSG registers before reinitializing them.
The build accepts uncompressed content, handles source archives and sets the
deployment target for arm64 macOS. Source line endings and trailing whitespace
have been normalized. Unused frontends, assets and sound implementations were
omitted.

This source distribution contains no games, system firmware, test cartridges or
user saves. Test content must be supplied separately. Names of games and
hardware are used to identify compatibility. The project is independent of
Sega and the upstream maintainers.
