#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Build and compare two isolated CrabEmu cores on Apple Silicon. No network access."""

import argparse
import array
from datetime import datetime, timezone
from hashlib import sha256
import json
import os
from pathlib import Path
import platform
import shutil
import statistics as stat
import subprocess as sp
import tempfile
from zipfile import ZipFile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
REFERENCE = "a3f1668b4aa277147776dcaedd4840c728cee2f3"
REFERENCE_HASH = "fed9fa40fb12528ccee35d0a27fecaa05603096584fa695c0890d933775909c3"
CHANGES = {
    "z80": "source/cpu_cores/z80/z80.c",
    "video": "source/render.c",
    "mixer": "source/sound/sound.c",
    "fm": "source/sound/ym2413.c",
}
FRAMES = {"short": 3117, "extended": 18000}
GAMES = {
    "br": "e3da6c99a309929100ffffa8a460f2ac6d174e1f2ea26b7e8c334d26e4b72f43",
    "mod": "1db7fbcb69fcd978fa0136d42b53451cade9d8847fa956961612deb1afbac3ce",
    "balloon": "25ff474107fdfb879b11a65c696a4e29c31b1a8f4ca9939ef52ac1e54429ae13",
}
TESTS = {
    "vdp": (
        "VDPTEST.sms",
        "2b64b55ded7406aecf60a85547639dd4a0ab9f9c212a04676b79e15e8711f3a0",
    ),
    "zexdoc": (
        "zexdoc.sms",
        "684cab8d256d474fdd34fc21ef942c4767cb355cbc47588926cd49ef4375ef30",
    ),
    "zexall": (
        "zexall.sms",
        "25e205207745781a556003a800e60d9ec52330fb1cec1639dcf554a06e622e66",
    ),
}
TUNING = {"m2": "-O3 -mcpu=apple-m2 -fno-strict-aliasing", "stock": ""}


def run(args, cwd=None, data=None):
    return sp.run(args, cwd=cwd, input=data, check=True, stdout=sp.PIPE).stdout


def digest(path):
    return sha256(path.read_bytes()).hexdigest()


def sources(root):
    files = [root / x for x in ("Makefile.libretro", "Makefile.common", "link.T")]
    files += [f for f in (root / "source").rglob("*") if f.suffix in (".h", ".c")]
    return sorted(f.relative_to(root) for f in files)


def tree_hash(root, overrides=None):
    overrides = overrides or {}
    manifest = "".join(
        (overrides.get(f.as_posix()) or digest(root / f)) + "  " + f.as_posix() + "\n"
        for f in sources(root)
    )
    return sha256(manifest.encode()).hexdigest()


def copy_sources(src, dst):
    for rel in sources(src):
        (dst / rel).parent.mkdir(exist_ok=True, parents=True)
        shutil.copyfile(src / rel, dst / rel)


def build(wd, profile, only=None):
    base = wd / "reference"
    candidate = wd / "candidate"
    base.mkdir()
    # A full clone has the baseline in history. Also allow an offline snapshot.
    snapshot = HERE / "reference-v1"
    if snapshot.is_dir():
        copy_sources(snapshot, base)
    else:
        try:
            archived = run(
                [
                    "git",
                    "archive",
                    REFERENCE,
                    "Makefile.libretro",
                    "Makefile.common",
                    "link.T",
                    "source",
                ],
                cwd=ROOT,
            )
        except sp.CalledProcessError:
            raise SystemExit(
                "Use a full clone with reference-v1 or extract it to bench/reference-v1."
            ) from None
        run(["tar", "-xf", "-", "-C", base], data=archived)
    if tree_hash(base) != REFERENCE_HASH:
        raise SystemExit("Reference sources do not match reference-v1.")
    isolation = {}
    if only:
        copy_sources(base, candidate)
        rel = CHANGES[only]
        shutil.copyfile(ROOT / rel, candidate / rel)
        # The verifier can reconstruct both hashes even in a source archive.
        isolation = {
            "only": only,
            "baseline_files": {name: digest(base / name) for name in CHANGES.values()},
        }
    else:
        copy_sources(ROOT, candidate)
    flags = TUNING[profile]
    command = [
        "make",
        "-s",
        "-B",
        "-j4",
        "-f",
        "Makefile.libretro",
        "platform=osx",
        "CC=clang",
        "LD=clang",
        "SOUND_ENGINE=crabemu_sn76489",
        'GIT_VERSION=" bench"',
        "MINVERSION=-mmacosx-version-min=11.0",
        "NEW_GCC_FLAGS=" + flags,
        "SHARED=-dynamiclib -Wl,-install_name,@rpath/smsplus_libretro.dylib",
        "TARGET=smsplus_libretro.dylib",
    ]
    libs = []
    for path in [base, candidate]:
        run(command, cwd=path)
        lib = path / "smsplus_libretro.dylib"
        run(["codesign", "--verify", lib])
        if b"_sn76489_execute_samples" not in run(["nm", "-gU", lib]):
            raise SystemExit("CrabEmu symbol missing.")
        libs.append(lib)
    cc = [
        "clang",
        "-std=c11",
        "-O3",
        "-Wall",
        "-Wextra",
        "-Wno-unused-parameter",
        "-Isource/ports/libretro/libretro-common/include",
    ]
    run([*cc, HERE / "measure.c", "-o", wd / "measure"], cwd=candidate)
    run(
        [
            *cc,
            "-Isource",
            "-Isource/ports/libretro",
            "-Isource/cpu_cores/z80",
            "-Isource/sound",
            "-Isource/sound/crabemu_sn76489",
            "-Isource/sound_output",
            "-D__LIBRETRO__",
            "-DLSB_FIRST",
            "-DUSE_Z80",
            "-DNOZIP_SUPPORT",
            HERE / "compare.c",
            "-o",
            wd / "compare",
        ],
        cwd=candidate,
    )
    run(
        [
            *cc,
            "-Isource/sound/crabemu_sn76489",
            HERE / "test_psg.c",
            "-o",
            wd / "test_psg",
        ],
        cwd=candidate,
    )
    return libs, {
        **isolation,
        "reference": REFERENCE,
        "command": command,
        "source_sha256": [tree_hash(base), tree_hash(candidate)],
        "binary_sha256": list(map(digest, libs)),
        "psg_test": json.loads(run([wd / "test_psg"])),
    }


def summarize(rows, phase):
    selected = [row for row in rows if phase in row["ns"][0]]
    pairs = [row["ns"] for row in selected]
    frames = FRAMES[phase]
    a, b = zip(*[tuple(v[phase][0] / frames / 1000 for v in pair) for pair in pairs])
    savings = [100 * (1 - y / x) for x, y in zip(a, b)]
    wall = [
        stat.median(v[i][phase][1] / frames / 1000 for v in pairs) for i in range(2)
    ]
    return {
        "pairs": len(pairs),
        "frames": frames,
        "median_cpu_us": [round(stat.median(s), 3) for s in [a, b]],
        "median_wall_us": [round(f, 3) for f in wall],
        "median_wall_fps": [
            round(stat.median(1e9 * frames / v[i][phase][1] for v in pairs), 1)
            for i in range(2)
        ],
        "paired_reduction_pct_q1_q2_q3": [
            round(x, 3) for x in stat.quantiles(savings, n=4, method="inclusive")
        ],
        "paired_reduction_pct_range": [round(min(savings), 3), round(max(savings), 3)],
        "paired_reduction_medians_by_order": [
            round(
                stat.median(s for r, s in zip(selected, savings) if r["order"][0] == i),
                3,
            )
            for i in range(2)
        ],
    }


def measure(wd, libs, game, rom, mode, reload=False):
    extra = ["--reload"] if reload else []

    def once(i, mode):
        return run([wd / "measure", libs[i], rom, game, mode, *extra])

    def pair(i, control=False, extended=False):
        data = [None, None]
        order = [i % 2, 1 - i % 2]
        for j in order:
            data[j] = json.loads(
                once(0 if control else j, "long" if extended else "short")
            )
        return {"order": order, "ns": data}

    def trace(i):
        values = array.array("Q", once(i, "trace"))
        if len(values) != sum(FRAMES.values()):
            raise ValueError("Incomplete timing trace")
        stats = {}
        for name, chunk in [("short", values[:3117]), ("extended", values[3117:])]:
            q = stat.quantiles(chunk, n=100, method="inclusive")
            stats[name] = {
                "wall_ns_p50_p95_p99": [q[49], q[94], q[98]],
                "max_ns": max(chunk),
                "over_1_60s": sum(t > 1e9 / 60 for t in chunk),
            }
        return stats

    check = json.loads(run([wd / "compare", *libs, rom, game, *extra]))
    frames = check["verified_frames" if reload else "continuous_frames"]
    print(game, "verified", frames, "frames", flush=True)
    if mode == "verify":
        return {"verification": check}
    primary = mode == "full"
    # 20 pairs. In the main build 12 include a further five continuous minutes.
    # Alternate the order within AB and AA separately. The AA pair is a fresh
    # process per observation, both using the exact same unmodified library.
    pair(0, extended=primary)
    records, controls = [], []
    for i in range(20 if primary else 2):
        if primary and i % 2 == 0:
            controls.append(pair(i // 2, control=True))
        records.append(pair(i, extended=primary and (i % 5 in (0, 2, 4))))
    report = {
        "verification": check,
        "AB": records,
        "AA": controls,
        "short": summarize(records, "short"),
    }
    if primary:
        report["extended"] = summarize(records, "extended")
        report["noise"] = summarize(controls, "short")
        report["wall_time_traces"] = {"reference": [], "candidate": []}
        for i in range(2):
            for j in [i, 1 - i]:
                report["wall_time_traces"][["reference", "candidate"][j]].append(
                    trace(j)
                )
    for phase in ("short", "extended", "noise"):
        if phase in report:
            q = report[phase]["paired_reduction_pct_q1_q2_q3"]
            print(
                f"{game} {phase}   {q[1]:.2f}%   IQR {q[0]:.2f} to {q[2]:.2f}",
                flush=True,
            )
    return report


def read_test(archive, key, wd):
    filename, expected = TESTS[key]
    with ZipFile(archive) as z:
        if z.getinfo(filename).file_size > 65536:
            raise SystemExit("Unexpected size for " + filename)
        data = z.read(filename)
    if sha256(data).hexdigest() != expected:
        raise SystemExit("Wrong checksum for " + filename)
    rom = wd / filename
    rom.write_bytes(data)
    return rom


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in GAMES:
        parser.add_argument(
            "--" + name, type=Path, metavar="GAME.sms", help=f"run the {name} replay"
        )
    parser.add_argument("--vdp", type=Path, metavar="SMSVDPTest-SMS-1.31.zip")
    parser.add_argument("--zex", type=Path, metavar="ZEXALL-SMS-0.20.zip")
    parser.add_argument("--mode", choices=["full", "quick", "verify"], default="full")
    parser.add_argument("--profile", choices=TUNING, default="m2")
    parser.add_argument(
        "--reload",
        action="store_true",
        help="save and restore each core's own state before the extended replay",
    )
    parser.add_argument(
        "--only", choices=CHANGES, help="apply one optimization to the reference core"
    )
    parser.add_argument(
        "--output",
        type=Path,
        help="new JSON file for aggregate results and raw timings",
    )
    args = parser.parse_args()
    if platform.system() != "Darwin" or platform.machine() != "arm64":
        parser.error("The measurement tools require macOS arm64.")
    if Path("/Library/Developer/CommandLineTools/usr/bin/clang").is_file():
        os.environ.setdefault("DEVELOPER_DIR", "/Library/Developer/CommandLineTools")
    if args.output and (
        args.output.suffix != ".json"
        or args.output.exists()
        or args.output.is_symlink()
    ):
        parser.error("Choose a new .json file.")
    # Only compare known inputs. The files stay on the local machine.
    games = {}
    for key, expected in GAMES.items():
        rom = getattr(args, key)
        if rom:
            if (
                not rom.is_file()
                or rom.stat().st_size > 524288
                or digest(rom) != expected
            ):
                parser.error("Missing or incorrect ROM for --" + key)
            games[key] = rom.resolve()
    if not (games or args.vdp or args.zex):
        parser.error("Specify at least one replay or test cartridge.")
    if args.reload and (not games or args.mode == "quick"):
        parser.error("--reload needs a game with --mode full or verify.")
    with tempfile.TemporaryDirectory(prefix="smsplus-bench-") as tmp:
        wd = Path(tmp)
        tests = {}
        for key in TESTS:
            archive = args.vdp if key == "vdp" else args.zex
            if archive:
                tests[key] = read_test(archive, key, wd)
        libs, build_info = build(wd, args.profile, args.only)
        report = {
            "started": datetime.now(timezone.utc).isoformat(timespec="seconds"),
            "hardware": run(["sysctl", "-n", "machdep.cpu.brand_string"])
            .decode()
            .strip(),
            "macos": platform.mac_ver()[0],
            "arch": platform.machine(),
            "python": platform.python_version(),
            "clang": run(["clang", "--version"]).decode().splitlines()[0],
            "profile": args.profile,
            "mode": args.mode,
            "build": build_info,
            "inputs_sha256": {
                key: digest(rom) for key, rom in {**games, **tests}.items()
            },
            "units": "For each phase, ns contains [reference,candidate] measured as [process CPU ns,monotonic wall ns]. AA runs the reference twice.",
            "games": {},
            "tests": {},
        }
        if args.reload:
            report["reload_at"] = FRAMES["short"]
        for key, rom in games.items():
            report["games"][key] = measure(wd, libs, key, rom, args.mode, args.reload)
            if digest(rom) != GAMES[key]:
                raise SystemExit("Input changed during replay.")
        for key, rom in tests.items():
            result = json.loads(run([wd / "compare", *libs, rom, key]))
            report["tests"][key] = result
            print(key, result, flush=True)
        if args.output:
            args.output.parent.mkdir(parents=True, exist_ok=True)
            with args.output.open("x") as fp:
                json.dump(report, fp, indent=2)
                fp.write("\n")


if __name__ == "__main__":
    main()
