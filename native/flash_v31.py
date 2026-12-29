import argparse
import hashlib
import subprocess
import sys
from datetime import datetime
from pathlib import Path
from serial.tools.list_ports import comports

ROOT = Path(__file__).resolve().parent

KNOWN_BOARDS = {
    "esp32s3": {"vid": 0x1A86, "pid": 0x55D3, "sn": "5D01004109", "label": "ESP32-S3 N16R8 (GPIO48 RGB)"},
    "esp32c3": {"vid": 0x303A, "pid": 0x1001, "sn": "00:FB:4A:50:6E:44", "label": "ESP32-C3 SuperMini (GPIO8 蓝灯)"},
}


def load_checksums() -> dict[str, str]:
    sums = {}
    sums_path = ROOT / "SHA256SUMS.txt"
    if not sums_path.exists():
        return sums
    for line in sums_path.read_text(encoding="utf-8-sig").splitlines():
        line = line.strip()
        if not line:
            continue
        digest, rel = line.split(None, 1)
        sums[rel.replace("/", "\\").lower()] = digest.lower()
    return sums


def read_app_version(bin_path: Path) -> str:
    data = bin_path.read_bytes()
    off = data.find(b"\x32\x54\xcd\xab")
    if off < 0 or off + 48 > len(data):
        return "unknown"
    return data[off + 16 : off + 48].split(b"\x00", 1)[0].decode("utf-8", errors="replace")


def verify_images(chip: str, led38: bool = False) -> tuple[list[tuple[str, Path]], str]:
    fw_dir = ROOT / "firmware" / chip / "bridge"
    app_name = "led38.bin" if (chip == "esp32s3" and led38) else "xxpro_native.bin"
    items = [
        ("0x0", fw_dir / "bootloader.bin"),
        ("0x8000", fw_dir / "partition-table.bin"),
        ("0x10000", fw_dir / app_name),
    ]
    sums = load_checksums()
    app_ver = read_app_version(items[2][1]) if items[2][1].exists() else "unknown"
    label = "ESP32-S3 (GPIO38 RGB)" if (chip == "esp32s3" and led38) else KNOWN_BOARDS[chip]["label"]
    print(f"=== XX PRO v{app_ver} 固件校验 ({label}) ===")
    for addr, path in items:
        if not path.exists():
            sys.exit(f"[错误] 缺少固件文件: {path}")
        digest = hashlib.sha256(path.read_bytes()).hexdigest()
        rel_key = str(path.relative_to(ROOT)).replace("/", "\\").lower()
        expected = sums.get(rel_key)
        if expected and digest != expected:
            sys.exit(f"[错误] SHA-256 校验失败: {path.name}\n  实际: {digest}\n  预期: {expected}")
        extra = f" | ver={app_ver}" if addr == "0x10000" else ""
        print(f"  {addr:<7} {path.name:<20} {path.stat().st_size:>7} B | sha256={digest[:16]}...{extra} [OK]")
    return items, app_ver


def esptool_is_v5() -> bool:
    out = subprocess.run(
        [sys.executable, "-m", "esptool", "version"],
        capture_output=True, text=True, check=False
    )
    txt = (out.stdout + out.stderr).strip()
    for token in txt.split():
        if token.startswith("v5.") or token.startswith("5."):
            return True
    return False


def pick_port(chip: str, explicit_port: str | None) -> str:
    ports = list(comports())
    if explicit_port:
        return explicit_port
    if not ports:
        sys.exit("[错误] 未检测到任何串口设备，请检查 USB 数据线与驱动。")

    kb = KNOWN_BOARDS[chip]
    exact = [
        p for p in ports
        if p.vid == kb["vid"] and p.pid == kb["pid"] and (p.serial_number or "") == kb["sn"]
    ]
    if len(exact) == 1:
        p = exact[0]
        print(f"[自动识别] 匹配到原板 {p.device} ({p.description}, SN={p.serial_number})")
        return p.device

    same_usb = [p for p in ports if p.vid == kb["vid"] and p.pid == kb["pid"]]
    if len(same_usb) == 1:
        p = same_usb[0]
        print(f"[自动识别] 匹配到同类型 USB 设备 {p.device} ({p.description}, SN={p.serial_number})")
        return p.device

    print("\n检测到的串口列表：")
    for idx, p in enumerate(ports, 1):
        vid = f"0x{p.vid:04X}" if p.vid is not None else "----"
        pid = f"0x{p.pid:04X}" if p.pid is not None else "----"
        print(f"  [{idx}] {p.device:<6} {p.description} (VID={vid} PID={pid} SN={p.serial_number})")
    while True:
        raw = input(f"请选择要刷写 {chip.upper()} 的串口编号 (或直接输入 COMx，q 退出): ").strip()
        if raw.lower() == "q":
            sys.exit(0)
        if raw.upper().startswith("COM"):
            return raw.upper()
        if raw.isdigit() and 1 <= int(raw) <= len(ports):
            return ports[int(raw) - 1].device
        print("输入无效，请重试。")


def run_esptool(chip: str, port: str, baud: int, args: list[str]) -> None:
    cmd = [sys.executable, "-m", "esptool", "--chip", chip, "--port", port, "--baud", str(baud), *args]
    subprocess.run(cmd, check=True)


def main() -> None:
    parser = argparse.ArgumentParser(description="XX PRO v3.1 ESP32-S3 / ESP32-C3 统一刷机工具")
    parser.add_argument("chip", choices=["esp32s3", "esp32c3"], help="目标芯片型号")
    parser.add_argument("--port", "-p", help="手动指定串口，例如 COM11")
    parser.add_argument("--baud", "-b", type=int, default=460800, help="烧录波特率（默认 460800）")
    parser.add_argument("--backup", action="store_true", help="烧录前先整片备份原 Flash 到 native/backups/")
    parser.add_argument("--no-monitor", action="store_true", help="烧录完成后不自动打开串口监视器")
    parser.add_argument("--led38", action="store_true", help="ESP32-S3 DevKitC-1 v1.1 使用 GPIO38 RGB LED 固件")
    parser.add_argument("--check", action="store_true", help="仅校验镜像与 SHA-256，不连接硬件")
    args = parser.parse_args()

    items, app_ver = verify_images(args.chip, led38=args.led38)
    if args.check:
        print("\n[完成] 镜像与校验和检查全部通过。")
        return

    print("\n请先停止骑行训练，并关闭占用串口的其他工具。")
    port = pick_port(args.chip, args.port)
    v5 = esptool_is_v5()
    read_cmd = "read-flash" if v5 else "read_flash"
    write_cmd = "write-flash" if v5 else "write_flash"
    flash_id_cmd = "flash-id" if v5 else "flash_id"

    print(f"\n正在校验芯片身份 ({args.chip} @ {port})...")
    run_esptool(args.chip, port, args.baud, [flash_id_cmd])

    if args.backup:
        backup_dir = ROOT / "backups"
        backup_dir.mkdir(exist_ok=True)
        ts = datetime.now().strftime("%Y%m%d-%H%M%S")
        backup_file = backup_dir / f"{args.chip.upper()}-{port}-{ts}.bin"
        print(f"\n正在备份整片 Flash 到: {backup_file}")
        run_esptool(args.chip, port, args.baud, [read_cmd, "0", "ALL", str(backup_file)])
        bh = hashlib.sha256(backup_file.read_bytes()).hexdigest()
        print(f"备份完成 ({backup_file.stat().st_size} B, sha256={bh[:16]}...)")

    ans = input(f"\n确认将 XX PRO v{app_ver} ({args.chip.upper()}) 刷入 {port} ? [y/N]: ").strip().lower()
    if ans != "y":
        print("已取消烧录。")
        return

    flash_args = [write_cmd, "--flash-mode" if v5 else "--flash_mode", "dio",
                  "--flash-freq" if v5 else "--flash_freq", "80m",
                  "--flash-size" if v5 else "--flash_size", "4MB"]
    for addr, path in items:
        flash_args.extend([addr, str(path)])

    print("\n开始烧录...")
    run_esptool(args.chip, port, args.baud, flash_args)
    print("\n[成功] 烧录完成！如未自动启动可按一次板载 RESET 键。")
    print("开机后板卡会立即广播 XXPRO-CFG，可用 Chrome 打开 Web Bluetooth 控制台连接。")

    if not args.no_monitor:
        print(f"\n打开串口监视器 ({port} @ 115200)，按 Ctrl+] 退出...\n")
        subprocess.run(
            [sys.executable, "-m", "serial.tools.miniterm", port, "115200", "--dtr", "0", "--rts", "0"],
            check=False
        )


if __name__ == "__main__":
    try:
        main()
    except subprocess.CalledProcessError as e:
        sys.exit(e.returncode)
    except KeyboardInterrupt:
        sys.exit(130)
