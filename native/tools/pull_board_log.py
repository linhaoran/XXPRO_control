#!/usr/bin/env python3
"""Pull and decode XXPRO ESP32-C3 onboard Flash ring logs (B1 format) over USB Serial/JTAG.

Usage:
  python native/tools/pull_board_log.py --info
  python native/tools/pull_board_log.py --mode last --out results/ride
  python native/tools/pull_board_log.py --mode all --out results/all
  python native/tools/pull_board_log.py --mode 60 --out results/last60m
  python native/tools/pull_board_log.py --clear
  python native/tools/pull_board_log.py --decode-bin dump.bin --out results/decoded
"""
from __future__ import annotations

import argparse
import csv
import struct
import sys
import time
import zlib
from datetime import datetime, timezone
from pathlib import Path

LOG_REC_SAMPLE = 0x01
LOG_REC_EVENT = 0x02
LOG_REC_TIME_SYNC = 0x03
LOG_REC_BOOT = 0x04

MODE_NAMES = {0: "-", 1: "ERG", 2: "SIM", 3: "RES"}
CHIP_NAMES = {0: "UNK", 1: "ESP32-S3", 2: "ESP32-C3"}


def pick_port(explicit: str | None) -> str:
    if explicit:
        return explicit
    from serial.tools.list_ports import comports

    ports = list(comports())
    if not ports:
        sys.exit("[错误] 未检测到任何串口设备，请检查 USB 数据线与驱动。")
    exact = [p for p in ports if p.vid == 0x303A and p.pid == 0x1001]
    if len(exact) == 1:
        print(f"[自动识别] {exact[0].device} ({exact[0].description}, SN={exact[0].serial_number})")
        return exact[0].device
    if len(ports) == 1:
        print(f"[自动识别] {ports[0].device} ({ports[0].description})")
        return ports[0].device
    print("检测到多个串口：")
    for idx, p in enumerate(ports, 1):
        print(f"  [{idx}] {p.device}: {p.description} (VID={p.vid} PID={p.pid} SN={p.serial_number})")
    sys.exit("请使用 --port COMx 指定目标串口。")


def send_and_read(ser, cmd: str, stop_prefixes: tuple[str, ...], timeout_s: float = 30.0) -> list[str]:
    ser.reset_input_buffer()
    ser.write((cmd.strip() + "\n").encode("ascii"))
    ser.flush()
    lines: list[str] = []
    deadline = time.monotonic() + timeout_s
    while time.monotonic() < deadline:
        raw = ser.readline()
        if not raw:
            continue
        line = raw.decode("utf-8", errors="replace").strip()
        if not line:
            continue
        lines.append(line)
        if any(line.startswith(p) for p in stop_prefixes):
            return lines
    raise TimeoutError(f"Command '{cmd}' timed out after {timeout_s}s")


def decode_records(data: bytes) -> dict:
    pos = 0
    n = len(data)
    events: list[dict] = []
    samples: list[dict] = []
    time_anchor: tuple[int, int] | None = None  # (uptime_s, unix_ms)
    boot_info: dict | None = None
    bad_records = 0

    def wall_iso(uptime_s: int) -> str:
        if time_anchor is None:
            return ""
        ref_up, ref_ms = time_anchor
        ms = ref_ms + (uptime_s - ref_up) * 1000
        return datetime.fromtimestamp(ms / 1000.0, tz=timezone.utc).isoformat().replace("+00:00", "Z")

    while pos + 2 <= n:
        rtype = data[pos]
        plen = data[pos + 1]
        pos += 2
        if pos + plen > n:
            bad_records += 1
            break
        payload = data[pos : pos + plen]
        pos += plen

        if rtype == LOG_REC_BOOT and plen >= 8:
            up_s, rst, fw_maj, fw_min, chip = struct.unpack_from("<IBBBB", payload, 0)
            boot_info = {
                "uptime_s": up_s,
                "reset_reason": rst,
                "fw": f"v{fw_maj}.{fw_min}",
                "chip": CHIP_NAMES.get(chip, str(chip)),
            }
            events.append({
                "uptime_s": up_s,
                "iso": wall_iso(up_s),
                "kind": "BOOT",
                "text": f"rst={rst} fw=v{fw_maj}.{fw_min} chip={CHIP_NAMES.get(chip, chip)}",
            })
        elif rtype == LOG_REC_TIME_SYNC and plen >= 12:
            up_s, unix_ms = struct.unpack_from("<IQ", payload, 0)
            time_anchor = (up_s, unix_ms)
            events.append({
                "uptime_s": up_s,
                "iso": wall_iso(up_s),
                "kind": "TIME",
                "text": f"sync unix_ms={unix_ms}",
            })
        elif rtype == LOG_REC_EVENT and plen > 4:
            up_s = struct.unpack_from("<I", payload, 0)[0]
            text = payload[4:].decode("utf-8", errors="replace")
            events.append({
                "uptime_s": up_s,
                "iso": wall_iso(up_s),
                "kind": "EVENT",
                "text": text,
            })
        elif rtype == LOG_REC_SAMPLE and plen >= 18:
            up_s, speed100, rpm2, raw_w, out_w, tgt_w, grade100, hr, flags = struct.unpack_from(
                "<IHHhhHhBB", payload, 0
            )
            mode_code = (flags >> 3) & 0x07
            samples.append({
                "uptime_s": up_s,
                "iso": wall_iso(up_s),
                "live": flags & 0x01,
                "ep0_sub": (flags >> 1) & 0x01,
                "ep1_sub": (flags >> 2) & 0x01,
                "mode": MODE_NAMES.get(mode_code, str(mode_code)),
                "stale": (flags >> 6) & 0x01,
                "web_manual": (flags >> 7) & 0x01,
                "raw_w": raw_w,
                "out_w": out_w,
                "rpm": round(rpm2 * 0.5, 1),
                "speed_kmh": round(speed100 * 0.01, 2),
                "hr_bpm": hr,
                "target_w": tgt_w,
                "grade_pct": round(grade100 * 0.01, 2),
            })
        else:
            bad_records += 1

    avg_w = round(sum(s["out_w"] for s in samples) / len(samples), 1) if samples else 0.0
    max_w = max((s["out_w"] for s in samples), default=0)
    return {
        "boot": boot_info,
        "events": events,
        "samples": samples,
        "bad_records": bad_records,
        "avg_w": avg_w,
        "max_w": max_w,
    }


def write_outputs(decoded: dict, prefix: Path) -> None:
    prefix.parent.mkdir(parents=True, exist_ok=True)
    ev_path = prefix.with_name(prefix.name + "_events.log")
    csv_path = prefix.with_name(prefix.name + "_ride.csv")

    with ev_path.open("w", encoding="utf-8") as f:
        for ev in decoded["events"]:
            ts = ev["iso"] if ev["iso"] else f"+{ev['uptime_s']}s"
            f.write(f"[{ts}] [{ev['uptime_s']}s] {ev['kind']}: {ev['text']}\n")

    fields = [
        "uptime_s", "iso", "raw_w", "out_w", "rpm", "speed_kmh", "hr_bpm",
        "mode", "target_w", "grade_pct", "live", "ep0_sub", "ep1_sub", "stale", "web_manual",
    ]
    with csv_path.open("w", encoding="utf-8", newline="") as f:
        w = csv.DictWriter(f, fieldnames=fields)
        w.writeheader()
        for s in decoded["samples"]:
            w.writerow(s)

    print(f"已写入事件日志: {ev_path} ({len(decoded['events'])} 条)")
    print(f"已写入骑行 CSV: {csv_path} ({len(decoded['samples'])} 秒采样)")
    if decoded["samples"]:
        print(f"功率统计: 平均 {decoded['avg_w']} W | 最大 {decoded['max_w']} W")
    if decoded["bad_records"]:
        print(f"[警告] 跳过异常记录数: {decoded['bad_records']}")


def main() -> None:
    ap = argparse.ArgumentParser(description="ESP32-C3 板载 Flash 日志导出与解码工具")
    ap.add_argument("--port", "-p", help="串口号，例如 COM11")
    ap.add_argument("--baud", "-b", type=int, default=115200, help="波特率（USB Serial/JTAG 默认 115200）")
    ap.add_argument("--info", action="store_true", help="仅查看板载日志使用状态")
    ap.add_argument("--clear", action="store_true", help="清空板载 Flash 日志分区")
    ap.add_argument("--mode", default="last", help="导出范围: last | all | <分钟数>")
    ap.add_argument("--out", help="输出文件前缀（默认 results/boardlog-时间戳）")
    ap.add_argument("--no-sync-time", action="store_true", help="导出前不写入当前系统时间戳")
    ap.add_argument("--decode-bin", help="离线解码本地二进制 dump 文件（不连接串口）")
    args = ap.parse_args()

    ts = datetime.now().strftime("%Y%m%d-%H%M%S")
    prefix = Path(args.out) if args.out else Path("results") / f"boardlog-{ts}"

    if args.decode_bin:
        raw = Path(args.decode_bin).read_bytes()
        decoded = decode_records(raw)
        write_outputs(decoded, prefix)
        return

    import serial

    port = pick_port(args.port)
    with serial.Serial(port, args.baud, timeout=0.5, dsrdtr=False, rtscts=False) as ser:
        if args.info:
            lines = send_and_read(ser, "log info", ("LOGINFO",), timeout_s=5.0)
            print(lines[-1])
            return

        if args.clear:
            lines = send_and_read(ser, "log clear", ("LOGCLEAR",), timeout_s=30.0)
            print(lines[-1])
            return

        if not args.no_sync_time:
            now_s = int(time.time())
            try:
                send_and_read(ser, f"log time {now_s}", ("LOGTIME",), timeout_s=3.0)
            except TimeoutError:
                pass

        print(f"正在通过 USB 导出板载日志 (mode={args.mode})...")
        lines = send_and_read(ser, f"log dumpbin {args.mode}", ("LOGBIN END", "LOGBIN ERR", "LOG ERR"), timeout_s=180.0)
        end_line = lines[-1]
        if not end_line.startswith("LOGBIN END"):
            sys.exit(f"[错误] 导出失败: {end_line}")

        buf = bytearray()
        for ln in lines:
            if ln.startswith("LOGBIN DATA "):
                parts = ln.split(" ", 3)
                if len(parts) == 4:
                    buf.extend(bytes.fromhex(parts[3]))

        # Parse expected bytes and CRC32
        kv = dict(item.split("=", 1) for item in end_line.split()[2:] if "=" in item)
        exp_bytes = int(kv.get("bytes", len(buf)))
        exp_crc = int(kv.get("crc32", "0"), 16)
        act_crc = zlib.crc32(buf) & 0xFFFFFFFF
        if len(buf) != exp_bytes or act_crc != exp_crc:
            sys.exit(f"[错误] CRC32/长度校验失败: got {len(buf)}B crc={act_crc:08x}, expect {exp_bytes}B crc={exp_crc:08x}")

        bin_path = prefix.with_name(prefix.name + ".bin")
        bin_path.parent.mkdir(parents=True, exist_ok=True)
        bin_path.write_bytes(buf)
        print(f"校验通过: {len(buf)} B, crc32={act_crc:08x} -> {bin_path}")
        decoded = decode_records(bytes(buf))
        write_outputs(decoded, prefix)


if __name__ == "__main__":
    main()
