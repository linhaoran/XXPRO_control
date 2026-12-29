#!/usr/bin/env python3
"""XX PRO Serial Log QA Analyzer.

Parses captured ESP32-S3 / ESP32-C3 serial logs (miniterm / idf.py monitor)
and summarizes boot info, heap stability, frame/drop rates, control RTT,
clamp/reject events, disconnects, and overall QA verdict.
"""
import argparse
import json
import re
import sys
from pathlib import Path

RE_BOOT = re.compile(r"BOOT\s+(v[\d.]+)\s+rst=(\d+)")
RE_STAT = re.compile(
    r"STAT\s+up=(\d+)s\s+live=(\d+)\s+sub=(\d+)/(\d+)\s+rx=(\d+)\s+tx=(\d+)/(\d+)\s+drop=(\d+)"
    r".*?ok/req=(\d+)/(\d+)\s+err=(\d+)\s+merged=(\d+)\s+q=(\d+)\s+lost=(\d+)\s+heap=(\d+)\s+min=(\d+)"
)
RE_RX_OK = re.compile(r"RX\s+[0-9a-fA-F]{6}\s+(ok|rej)\s+(\d+)ms")
RE_TAG = re.compile(r"\b(CLAMP|REJECT|EXPIRED|ERR|WARN|DISC|TRAINER disc|BTN)\b")


def analyze_lines(lines: list[str]) -> dict:
    boots = []
    stats = []
    rtts_ok = []
    rtts_rej = []
    counts = {"CLAMP": 0, "REJECT": 0, "EXPIRED": 0, "ERR": 0, "WARN": 0, "DISC": 0, "TRAINER disc": 0, "BTN": 0}
    issues = []

    for raw in lines:
        line = raw.strip()
        if not line:
            continue
        mb = RE_BOOT.search(line)
        if mb:
            boots.append({"version": mb.group(1), "reset_reason": int(mb.group(2))})
        ms = RE_STAT.search(line)
        if ms:
            stats.append({
                "up_s": int(ms.group(1)),
                "live": int(ms.group(2)),
                "sub0": int(ms.group(3)),
                "sub1": int(ms.group(4)),
                "rx": int(ms.group(5)),
                "tx0": int(ms.group(6)),
                "tx1": int(ms.group(7)),
                "drop": int(ms.group(8)),
                "ok": int(ms.group(9)),
                "req": int(ms.group(10)),
                "err": int(ms.group(11)),
                "merged": int(ms.group(12)),
                "q": int(ms.group(13)),
                "lost": int(ms.group(14)),
                "heap": int(ms.group(15)),
                "min_heap": int(ms.group(16)),
            })
        mr = RE_RX_OK.search(line)
        if mr:
            (rtts_ok if mr.group(1) == "ok" else rtts_rej).append(int(mr.group(2)))
        for m in RE_TAG.finditer(line):
            key = m.group(1)
            counts[key] = counts.get(key, 0) + 1

    last_stat = stats[-1] if stats else None
    min_heap = min((s["min_heap"] for s in stats), default=None)
    max_up = max((s["up_s"] for s in stats), default=0)
    both_sub_ticks = sum(1 for s in stats if s["sub0"] == 1 and s["sub1"] == 1)

    drop_rate_pct = 0.0
    if last_stat:
        total_tx = last_stat["tx0"] + last_stat["tx1"] + last_stat["drop"]
        if total_tx > 0:
            drop_rate_pct = round(last_stat["drop"] * 100.0 / total_tx, 3)
        if last_stat["err"] > 0:
            issues.append(f"Control errors recorded: {last_stat['err']}")
        if last_stat["lost"] > 0:
            issues.append(f"Trainer disconnects: {last_stat['lost']}")
    if min_heap is not None and min_heap < 40000:
        issues.append(f"Low minimum free heap: {min_heap} B")
    if drop_rate_pct > 1.0:
        issues.append(f"High notify drop rate: {drop_rate_pct}%")
    if any(b["reset_reason"] in (4, 5, 6, 7, 9) for b in boots):
        issues.append("Abnormal reset reason detected (panic/WDT/brownout)")

    all_rtts = rtts_ok + rtts_rej
    rtt_summary = {
        "count": len(all_rtts),
        "ok": len(rtts_ok),
        "rej": len(rtts_rej),
        "min_ms": min(all_rtts) if all_rtts else None,
        "avg_ms": round(sum(all_rtts) / len(all_rtts), 1) if all_rtts else None,
        "max_ms": max(all_rtts) if all_rtts else None,
    }

    verdict = "PASS" if (not issues and (stats or boots)) else ("NO_DATA" if not stats and not boots else "WARN")
    return {
        "verdict": verdict,
        "boots": boots,
        "stat_samples": len(stats),
        "both_sub_samples": both_sub_ticks,
        "max_uptime_s": max_up,
        "min_heap_bytes": min_heap,
        "drop_rate_pct": drop_rate_pct,
        "last_stat": last_stat,
        "rtt": rtt_summary,
        "events": counts,
        "issues": issues,
    }


def format_report(res: dict) -> str:
    lines = [
        f"=== XX PRO Serial Log QA Summary [{res['verdict']}] ===",
        f"Boots         : {len(res['boots'])} ({', '.join(b['version'] + ' rst=' + str(b['reset_reason']) for b in res['boots']) or 'none'})",
        f"STAT samples  : {res['stat_samples']} (dual-app sub: {res['both_sub_samples']}, max uptime: {res['max_uptime_s']}s)",
        f"Min free heap : {res['min_heap_bytes']} B" if res["min_heap_bytes"] is not None else "Min free heap : N/A",
        f"Drop rate     : {res['drop_rate_pct']}%",
    ]
    if res["last_stat"]:
        ls = res["last_stat"]
        lines.append(
            f"Final totals  : rx={ls['rx']} tx={ls['tx0']}/{ls['tx1']} drop={ls['drop']} "
            f"ok/req={ls['ok']}/{ls['req']} err={ls['err']} merged={ls['merged']} lost={ls['lost']}"
        )
    r = res["rtt"]
    if r["count"]:
        lines.append(f"Control RTT   : n={r['count']} (ok={r['ok']} rej={r['rej']}) min={r['min_ms']}ms avg={r['avg_ms']}ms max={r['max_ms']}ms")
    ev = res["events"]
    lines.append(
        f"Events        : CLAMP={ev['CLAMP']} REJECT={ev['REJECT']} EXPIRED={ev['EXPIRED']} "
        f"WARN={ev['WARN']} ERR={ev['ERR']} DISC={ev['DISC']} BTN={ev['BTN']}"
    )
    if res["issues"]:
        lines.append("Issues        :")
        for it in res["issues"]:
            lines.append(f"  - {it}")
    return "\n".join(lines)


def main() -> None:
    parser = argparse.ArgumentParser(description="Analyze XX PRO ESP32 serial logs for QA acceptance")
    parser.add_argument("logfile", nargs="?", help="Path to captured serial log (or omit to read stdin)")
    parser.add_argument("--json", action="store_true", help="Output structured JSON")
    args = parser.parse_args()

    if args.logfile:
        text = Path(args.logfile).read_text(encoding="utf-8", errors="replace")
    else:
        text = sys.stdin.read()

    res = analyze_lines(text.splitlines())
    if args.json:
        print(json.dumps(res, ensure_ascii=False, indent=2))
    else:
        print(format_report(res))


if __name__ == "__main__":
    main()
