# CPU cost of each optimization

Each isolated candidate replaces one C file in `reference-v1`. Both sides
use CrabEmu, Apple Clang 21.0.0 and the same M2 optimization flags. The
tables show the **median reduction in process CPU time per emulated frame**.
The numbers in parentheses are the 25th and 75th percentiles of paired
reductions, in percent. A negative number means higher CPU use in that
comparison. Each row links to the measured samples.

## Next 18,000 frames, 12 pairs

| Change | Phantasy Star BR | Phantasy Star BR mod | Balloon Master |
| --- | ---: | ---: | ---: |
| [Video](video.json) | 38.1% (36.1 to 39.0) | 40.7% (40.4 to 42.9) | 35.1% (32.2 to 35.7) |
| [Z80](z80.json) | 24.9% (22.3 to 27.3) | 25.1% (22.5 to 28.0) | 1.9% (-3.3 to 3.6) |
| [Mixer](mixer.json) | 3.0% (-2.4 to 8.3) | 4.1% (-4.3 to 7.1) | 0.8% (-5.7 to 3.0) |
| [FM](fm.json) | 1.9% (-2.9 to 5.8) | -8.4% (-11.3 to -3.5) | -0.5% (-3.9 to 3.1) |
| [All four](../m2.json) | 67.3% (66.4 to 69.4) | 68.3% (67.9 to 69.9) | 40.5% (39.0 to 40.7) |

The renderer showed a substantial reduction across all three replays.
The Z80 loop mattered in both Phantasy Star variants. In Balloon Master
the middle half of its results straddled zero. The same was true of
the mixer in all three games. Each row was measured independently and
the machine's load varied. Use the combined row for the overall change.
Adding the individual percentages would give a misleading estimate.

In a separate untimed check of the extended window, the Z80 shortcut
handled 25,985,962 polling iterations in the original BR replay, 26,950,419
in the mod and none in Balloon Master. The mixer processed 4,716,000
scanlines per replay. It needed 84,663 nonempty audio batches in the
original BR replay, 83,809 in the mod and 72,397 in Balloon Master.
Fewer calls do not imply a proportional CPU saving.

## First 3,117 frames, 20 pairs

| Change | Phantasy Star BR | Phantasy Star BR mod | Balloon Master |
| --- | ---: | ---: | ---: |
| [Video](video.json) | 38.5% (36.5 to 39.5) | 39.1% (37.6 to 39.6) | 34.3% (33.5 to 37.3) |
| [Z80](z80.json) | 24.0% (23.5 to 24.7) | 23.2% (22.9 to 23.7) | -0.5% (-1.5 to 1.1) |
| [Mixer](mixer.json) | 0.2% (-4.1 to 7.3) | 0.6% (-5.2 to 6.8) | 1.2% (-8.2 to 6.3) |
| [FM](fm.json) | 1.9% (-7.0 to 5.9) | -0.6% (-4.7 to 3.3) | -4.9% (-10.7 to 4.6) |
| [All four](../m2.json) | 66.1% (66.0 to 66.2) | 65.0% (64.6 to 65.3) | 35.8% (35.5 to 36.0) |

## FM after loading a state

The [FM interface](../../../source/sound/fmintf.c) can bypass synthesis until
the first register write. Loading a state can write back a silent register
bank. This activates the synthesis path even if there is no note to play.
The optimized YM2413 checks the actual operator state before skipping silent
work. It continues to advance shared clocks and the noise generator.

The initial continuous mod run showed a slowdown with the FM change alone.
We retained that run and [repeated it](fm-repeat.json) on the same machine.
The repeat measured 0.3% (-4.6 to 6.2) over the extended window.
In an untimed check, counters in `ym2413_update` recorded zero samples
in all three continuous replays. The original slowdown did not reproduce.
These runs provide no evidence of a benefit from idle FM synthesis during
uninterrupted play.

In the separate run below, each core saved and restored its own state in
memory at frame 3,117. The 18,000-frame window starts after that operation.
In the untimed check the idle path processed all 13,230,000 FM samples
in that window for each replay (735 per frame). The timed binaries contain
no counters.
The comparison is between the two restored cores. It does not establish
that restoring a state produces the same result as uninterrupted play.

| Change | Phantasy Star BR | Phantasy Star BR mod | Balloon Master |
| --- | ---: | ---: | ---: |
| [FM after reload](fm-reload.json) | 13.5% (11.6 to 28.7) | 22.3% (13.5 to 27.1) | 19.1% (13.1 to 22.5) |

## Reproduction

Follow the [benchmark instructions](../../README.md) to supply your own
inputs. Use a full clone of this project. In a shell with `work` and `games`
set as described there, run

```sh
for part in video z80 mixer fm; do
  python3 -B bench/run.py --only "$part" \
    --br "$games/Phantasy Star (Brazil).sms" \
    --mod "$games/Phantasy Star (Brazil) - Mod.sms" \
    --balloon "$work/balloon-master.sms" \
    --output "$work/isolated-$part.json" || exit 1
  python3 -B bench/check.py "$work/isolated-$part.json" || exit 1
done
```

Add `--reload` to the FM command for the state-loading run. The repeat
used only `--mod` with `--only fm` and the default continuous replay.
Choose a fresh output file each time. A run using only the homebrew game
needs just the `--balloon` input.

To check path usage independently, instrument a disposable build of the
full candidate. Reset 64-bit counters after frame 3,117 and read them
after frame 21,117, before the cross-load checks. Count completed loops
in the Z80 shortcut as `1 + repeats + (Z80.icount > 17)` just after
deducting the grouped cycles. Count calls to `SMSPLUS_sound_update`
and positive-length calls inside `flush_audio`. In `ym2413_update`, add
the input sample count to either the active or idle counter before rendering.
Keep these counters out of timing runs.
