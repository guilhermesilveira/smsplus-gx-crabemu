# SMS Plus GX · CrabEmu

This independent build of the [SMS Plus GX libretro core](https://github.com/libretro/smsplus-gx/tree/ebb3fe198834b655162aed6a58cba270ff3de508)
uses less CPU time to emulate the same Master System frames. It preserves
the console's timing and generates the full video and audio output. All
performance changes run inside the emulator. They use no game-specific
addresses, ROM patches or extra threads.

[Reproduce the benchmarks](bench/README.md) ·
[Results by optimization](bench/results/isolated/README.md) ·
[Credits and licenses](NOTICE.md)

## Build the core

Use a C compiler and GNU Make. On macOS, install the Apple Command Line Tools.
From a clean checkout, run

```sh
make -f Makefile.libretro -j4
```

Load the resulting `smsplus_libretro.dylib` on macOS or `smsplus_libretro.so`
on Linux in a compatible frontend and open an uncompressed cartridge file.
Back up existing saves before changing cores. To keep your regular setup
separate, select the library from this build directory.

Supply your own content. This source repository includes no games, system
firmware, screenshots, music, player saves, frontend or compiled libraries.

## What's optimized

1. **[Z80 polling](source/cpu_cores/z80/z80.c).** The interpreter recognizes
   `LD A,(nn) / OR A / JR NZ,-6`. If the value stays nonzero and no interrupt
   can intervene, it accounts for whole iterations in the current execution
   slice, including the refresh register. It finishes at the same instruction
   boundary as the ordinary interpreter.
2. **[Video](source/render.c).** The renderer handles a row of eight tile
   pixels at once and selects the vertical scroll region outside the inner
   loop. On supported ARM64 builds, NEON checks 16 sprite coordinates or
   converts 16 palette indices to RGB565 at a time. Portable C paths remain
   available.
3. **[Audio scheduling](source/sound/sound.c).** The mixer tracks how many
   samples are due. It generates the pending samples just before a register
   write or at the end of a frame. This cuts down on tiny calls per scanline
   while preserving the timing of sound changes.
4. **[Idle FM synthesis](source/sound/ym2413.c).** When all operators are
   idle, the YM2413 fills the output with silence and still advances its
   clocks and noise generator. Active notes, rhythm and feedback use the
   regular synthesis path.

Both sides of each comparison use the same CrabEmu PSG. The performance
commit only changes the four files above. To inspect it in a full clone, run
`git diff reference-v1 2949785 -- source`.

## Measured CPU savings

Median reduction in **core CPU time per emulated frame** on an Apple M2,
macOS 26.6.2, Apple Clang 21.0.0, with identical M2 flags in each pair.
The first window starts at boot. The second continues without a restart.
These tests run without a graphical frontend.

| Single-player replay | First 3,117 frames, 20 pairs | Next 18,000 frames, 12 pairs |
| --- | ---: | ---: |
| Phantasy Star BR | 66.1% | 67.3% |
| Phantasy Star BR, mod | 65.0% | 68.3% |
| Balloon Master | 35.8% | 40.5% |

[Raw CPU and elapsed times, checksums, build settings and quartiles](bench/results/m2.json)
are included. A [second run with the makefile's standard optimization
settings](bench/results/stock.json) measured reductions of 62.8% to 66.2%
across the four Phantasy Star windows on the same M2. The two variants share
a game engine. Results vary by workload and machine. These percentages do not
predict total RetroArch CPU use, power consumption or gains across the entire
catalog.

In the [separate tests](bench/results/isolated/README.md), the renderer
alone saved 35–41% in the longer replays. The Z80 change saved about 25%
in both Phantasy Star variants. Its effect was much smaller in Balloon
Master. These are independent comparisons against the reference. The
combined result above was measured directly.

The reference is the first commit of this repository, tagged `reference-v1`.
It includes the shared CrabEmu integration and calculated volume curve.
The standalone import has its own history. A contribution to the original
project should start from its current branch and preserve its build options.

## Verification

The differential checker compared 21,117 continuous frames for each replay,
including RGB565 video, PCM audio, the serialized hardware state and Z80 cycle
balance. It also checked 120 frames after cross-loading, plus synthetic CPU,
video and sound cases. The portable C renderer was checked separately with
x86-64 builds running through Rosetta on the same Mac. No performance claim
is made for native Intel machines.

The calculated volume curve changes some samples relative to an earlier
CrabEmu build that used a fixed table. In a separate check of the same
21,117 frames per replay, the largest absolute difference was 8 units of
signed 16-bit PCM in either Phantasy Star replay and 4 in Balloon Master.
Video and serialized state matched. The two builds in the performance
comparison both use the calculated curve and matched sample for sample.

The external [SMS VDP Test 1.31](https://www.smspower.org/Homebrew/SMSVDPTest-SMS)
reported 55 passing checks. [ZEXDOC and ZEXALL 0.20](https://www.smspower.org/Homebrew/ZEXALL-SMS)
each reported 79 successful instruction groups. These results cover the tested
modes and inputs. See [the method and scope](bench/README.md) for details.

## Save states

Save-state layout depends on the audio backend and the build. Use in-game
battery saves for transfers. Loading a snapshot can diverge from uninterrupted
play because the core discards the residual Z80 cycle count during a reset.
This behavior was also observed in the upstream reference. Agreement after
cross-loading between builds does not establish perfect snapshot determinism.

## License

The combined project is distributed under [GNU GPL version 2](COPYING).
[NOTICE.md](NOTICE.md) lists the upstream revision, the scope of the import,
modification notices and individual component licenses.
