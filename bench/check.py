#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Check benchmark evidence against this tree. No ROMs, emulator or compiler needed."""

import argparse
import json
from pathlib import Path
import statistics

from run import (
    CHANGES,
    FRAMES,
    GAMES,
    REFERENCE,
    REFERENCE_HASH,
    ROOT,
    TESTS,
    TUNING,
    tree_hash,
)


def check(condition, message):
    if not condition:
        raise ValueError(message)


def check_phase(data, label, expected):
    phase = "extended" if label == "extended" else "short"
    group = "AA" if label == "noise" else "AB"
    rows = [r for r in data[group] if phase in r["ns"][0]]
    summary = data[label]
    n = FRAMES[phase]
    check(len(rows) == expected == summary["pairs"], label + " pair count")
    check(summary["frames"] == n, label + " frame count")
    orders = [r["order"] for r in rows]
    for side in ([0, 1], [1, 0]):
        check(orders.count(side) == expected // 2, label + " order")
    values = [[r["ns"][i][phase] for r in rows] for i in (0, 1)]
    for side in values:
        check(all(cpu > 0 and wall > 0 for cpu, wall in side), label + " time")
    for field, index in (("median_cpu_us", 0), ("median_wall_us", 1)):
        medians = [
            round(statistics.median(v[index] / n / 1000 for v in side), 3)
            for side in values
        ]
        check(medians == summary[field], f"{label} {field}")
    rates = [
        round(statistics.median(1e9 * n / wall for _, wall in side), 1)
        for side in values
    ]
    check(rates == summary["median_wall_fps"], label + " rate")
    changes = [100 * (a[0] - b[0]) / a[0] for a, b in zip(*values)]
    quartiles = [
        round(v, 3) for v in statistics.quantiles(changes, n=4, method="inclusive")
    ]
    check(quartiles == summary["paired_reduction_pct_q1_q2_q3"], label + " quartiles")
    limits = [round(f(changes), 3) for f in (min, max)]
    check(limits == summary["paired_reduction_pct_range"], label + " range")
    halves = [
        round(statistics.median(v for v, o in zip(changes, orders) if o[0] == i), 3)
        for i in (0, 1)
    ]
    check(
        halves == summary["paired_reduction_medians_by_order"], label + " split order"
    )
    print(f"  {label:<9} {expected:2d} pairs   median {quartiles[1]:.2f}%")


def check_report(path):
    data = json.loads(path.read_text())
    build = data["build"]
    check(build["reference"] == REFERENCE, "unexpected reference")
    check(
        "NEW_GCC_FLAGS=" + TUNING[data["profile"]] in build["command"]
        and "SOUND_ENGINE=crabemu_sn76489" in build["command"],
        "unexpected build profile",
    )
    overrides = {}
    if "only" in build:
        overrides = dict(build["baseline_files"])
        check(set(overrides) == set(CHANGES.values()), "unexpected baseline files")
        check(tree_hash(ROOT, overrides) == REFERENCE_HASH, "baseline source mismatch")
        del overrides[CHANGES[build["only"]]]
        print("Isolated change", build["only"])
    check(
        build["source_sha256"] == [REFERENCE_HASH, tree_hash(ROOT, overrides)],
        "core source mismatch",
    )
    check(
        data["build"]["psg_test"] == {"levels": 16, "feedback_cases": 65536}, "PSG test"
    )
    check(data["mode"] in ("full", "verify", "quick"), "unexpected mode")
    reload = "reload_at" in data
    if reload:
        check(
            data["games"]
            and data["mode"] != "quick"
            and data["reload_at"] == FRAMES["short"],
            "unexpected reload mode",
        )
        print("Same-core reload at frame", data["reload_at"])
    check(data["games"] or data["tests"], "empty report")
    check(
        set(data["inputs_sha256"]) == set(data["games"]) | set(data["tests"]),
        "input list",
    )
    for key, game in data["games"].items():
        check(data["inputs_sha256"][key] == GAMES[key], key + " ROM checksum")
        print(key)
        v = game["verification"]
        check(v.get("reload_at") == data.get("reload_at"), "reload position")
        length = v["verified_frames" if reload else "continuous_frames"]
        check(length == sum(FRAMES.values()), "replay length")
        check(
            v["cross_load_frames"] == 120
            and 0 < v["extended_changes"] <= FRAMES["extended"]
            and 0 < v["extended_non_silent"] <= FRAMES["extended"],
            "replay validation",
        )
        check(
            v["z80_fixtures"] == 32256
            and v["video_fixtures"] == 128
            and v["audio_fixtures"] == 32,
            "fixtures",
        )
        if data["mode"] == "verify":
            continue
        full = data["mode"] == "full"
        for name, count in (("AB", 20 if full else 2), ("AA", 10 if full else 0)):
            check(len(game[name]) == count, name + " pair count")
            for i, pair in enumerate(game[name]):
                check(pair["order"] == [i % 2, 1 - i % 2], name + " pair order")
                phases = {"short"}
                if name == "AB" and full and i % 5 in (0, 2, 4):
                    phases.add("extended")
                check(
                    len(pair["ns"]) == 2
                    and all(set(run) == phases for run in pair["ns"]),
                    name + " phase mismatch",
                )
        check_phase(game, "short", 20 if full else 2)
        if full:
            check_phase(game, "extended", 12)
            check_phase(game, "noise", 10)
            for label in ("reference", "candidate"):
                traces = game["wall_time_traces"][label]
                check(len(traces) == 2, "trace count")
                for trace in traces:
                    for phase in FRAMES:
                        p50, p95, p99 = trace[phase]["wall_ns_p50_p95_p99"]
                        check(
                            0 < p50 <= p95 <= p99 <= trace[phase]["max_ns"],
                            "trace percentiles",
                        )
    for key, result in data["tests"].items():
        check(data["inputs_sha256"][key] == TESTS[key][1], key + " test checksum")
        check(result["passed"] == (55 if key == "vdp" else 79), key + " test totals")
        print(key, "passed", result["passed"])
    print("OK")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("json", type=Path)
    try:
        check_report(parser.parse_args().json)
    except (KeyError, IndexError, ValueError, TypeError, OSError) as exc:
        parser.error(str(exc))
