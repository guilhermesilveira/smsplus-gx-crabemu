# Reproducing the benchmark

These tests use a native arm64 process on macOS with Apple Command Line Tools,
Git and Python 3.9 or newer. They were run on an M2. The Python scripts use the
standard library. Run the commands from the root of the project.

## Check existing results

On any platform, verify the core source fingerprint and recalculate the paired
reductions, quartiles and order splits from the published samples.

```sh
python3 -B bench/check.py bench/results/m2.json
python3 -B bench/check.py bench/results/stock.json
for file in bench/results/isolated/*.json; do
  python3 -B bench/check.py "$file" || exit 1
done
```

This checks arithmetic and consistency. Repeating a performance measurement
requires running the emulator on the chosen machine.

## Run without a commercial game

Use a full clone with the `reference-v1` commit. GitHub's automatic ZIP of
the latest branch omits history. For offline use, you can extract the
reference sources to `bench/reference-v1` instead. The runner verifies their
fingerprint. Builds are temporary. The tests use no RetroArch installation,
system BIOS or existing save.

[Balloon Master](https://github.com/joergsf4/balloon-master) is a separate
homebrew game. The following command retrieves the author's build outside
the project. The benchmark checks the expected SHA-256 before loading it.

```sh
work="$(mktemp -d)"
curl -fsSL --proto '=https' --max-filesize 1048576 \
  https://joergsf4.github.io/balloon-master/balloon-master.sms \
  -o "$work/balloon-master.sms"
python3 -B bench/run.py --balloon "$work/balloon-master.sms" \
  --output "$work/balloon.json"
python3 -B bench/check.py "$work/balloon.json"
```

If the author's build changes, use a local copy matching the hash in
[run.py](run.py). The runner has no network access of its own. A quick smoke
test is available with `--mode quick`. It runs two timing pairs, which are
insufficient for a performance claim. Use `--mode verify` to skip timings.
The default compiler profile is `m2`. Pass `--profile stock` to retain
the core makefile's normal optimization settings on the same Mac.

## Test one optimization

Add `--only z80`, `--only video`, `--only mixer` or `--only fm` to any
run. The candidate starts with the reference and replaces exactly one
source file. The runner checks the resulting core against the same reference
before timing it. For example, after obtaining Balloon Master above, run

```sh
python3 -B bench/run.py --only video --balloon "$work/balloon-master.sms" \
  --output "$work/video.json"
python3 -B bench/check.py "$work/video.json"
```

Every isolated change is compared to the original baseline. The percentages
are not additive. In particular, the mixer's batch sizes affect the cost of
checking whether the FM chip is idle.

### Restore a state between phases

In the [FM interface](../source/sound/fmintf.c), restoring a state can
enable synthesis by writing back even a silent register bank. To exercise
that condition, add `--reload`. Each library saves its own state to memory
after 3,117 frames and immediately reloads it. The extended timer starts
after the restore. No state is written to disk.

```sh
python3 -B bench/run.py --only fm --reload --balloon "$work/balloon-master.sms" \
  --output "$work/fm-reload.json"
python3 -B bench/check.py "$work/fm-reload.json"
```

The two cores are compared under the same restore conditions. This test
does not compare a reloaded game with uninterrupted play. The standard
replays keep running continuously. See [results by optimization](results/isolated/README.md).

## Additional inputs

The [SMS VDP Test 1.31](https://www.smspower.org/Homebrew/SMSVDPTest-SMS)
and [ZEXALL for SMS 0.20](https://www.smspower.org/Homebrew/ZEXALL-SMS)
are separate test programs. To reproduce the checks, obtain the original
ZIP files from the linked project pages and provide their paths. The runner
reads only the expected cartridge entries and checks their hashes. The output
contains counts, timings and identifiers. Cartridge data and copies of test
screens stay out of the report.

```sh
python3 -B bench/run.py --vdp "$work/SMSVDPTest-SMS-1.31.zip" \
  --zex "$work/ZEXALL-SMS-0.20.zip" --output "$work/tests.json"
```

To repeat the complete published run, supply your own two Brazilian game
files. The arguments are independent. Each file is read-only and must match
the pinned hash. Point `games` at your directory before running.

```sh
games="/path/to/your/games"
python3 -B bench/run.py \
  --br "$games/Phantasy Star (Brazil).sms" \
  --mod "$games/Phantasy Star (Brazil) - Mod.sms" \
  --balloon "$work/balloon-master.sms" \
  --vdp "$work/SMSVDPTest-SMS-1.31.zip" \
  --zex "$work/ZEXALL-SMS-0.20.zip" \
  --output "$work/full.json"
python3 -B bench/check.py "$work/full.json"
```

Choose a new output path on each run. The runner refuses to replace a file.

To repeat the isolated runs, use the same three game paths and add one
`--only` flag per run. The isolated runs omit the external VDP and Z80
test cartridges. The full run above includes those tests.

## Method

1. Build the [reference core](../NOTICE.md) and the current tree with identical
   flags, the same compiler and the same CrabEmu audio backend. The four
   performance changes affect Z80 polling, rendering, audio scheduling and FM
   synthesis. `reference-v1` already includes the shared audio import changes,
   so this comparison isolates the performance patch.
2. Replay the [single-player inputs](inputs.h) and [initial route](replay.h)
   with the same empty initial save memory and controller 1. Compare RGB565
   video, stereo PCM, RAM, SRAM, Z80 cycle balance and serialized state at
   every frame. Verify the native IRQ
   pointer against the library that supplied it before excluding its address
   from the byte comparison. Exercise cross-loading for 120 more frames, then
   run separate synthetic Z80, video and audio fixtures. Cross-loading checks
   agreement between builds. It cannot establish that restoring a snapshot is
   identical to continuous play.
3. Use a [separate timing executable](measure.c) with one library per process.
   Inputs are prepared before the first timed section. Measure total process
   CPU time and monotonic wall time over continuous calls to `retro_run`
   without waiting for the display. The emulator generates a 256 × 192 image
   and 735 stereo samples per frame. Output callbacks consume those buffers
   without drawing windows or playing audio.
4. Discard a warm-up pair. Run 20 ordered pairs, alternating which core runs
   first. The first section contains 3,117 frames from boot. Twelve pairs
   continue into a second section of 18,000 frames, or five emulated minutes
   at 60 Hz, with six pairs in each order. Measure ten additional control
   pairs with the reference library on both sides. Frame timing percentiles
   come from two separate instrumented passes per library.
5. For a pair with CPU times A and B, the reduction is
   `100 × (1 − B/A)`. Report the median of paired reductions and inclusive
   quartiles. In the JSON, each record's `order` gives execution order.
   `ns` always stores the reference first and the candidate second. Each
   phase contains CPU nanoseconds followed by elapsed nanoseconds. Control
   pairs use the same reference twice.

The first replay is specific to the two known Phantasy Star variants.
Balloon Master receives a separate repeating input schedule. These are fixed
workloads on one machine. Timing depends on system load, core scheduling and
power state. The results do not measure frontend CPU use, battery life, GPU
cost, multiplayer performance or an entire game library.
