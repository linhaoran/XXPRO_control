import hashlib
import subprocess
import sys
from datetime import datetime
from pathlib import Path
from serial.tools.list_ports import comports

root = Path(__file__).resolve().parent
build = root / "build-esp32c3-bridge"
images = ["0x0", build/"bootloader/bootloader.bin", "0x8000",
          build/"partition_table/partition-table.bin", "0x10000", build/"xxpro_native.bin"]

def run(*args):
    subprocess.run([sys.executable, "-m", "esptool", "--chip", "esp32c3", *args], check=True)

def main():
    if any(a not in ("--check","--prebuilt") for a in sys.argv[1:]):
        sys.exit("Usage: Flash-C3.cmd [--check] [--prebuilt]")
    if "--prebuilt" in sys.argv:
        hashes = {name: digest.lower() for digest,name in
                  (line.split(None,1) for line in (root/"SHA256SUMS.txt").read_text(encoding="utf-8-sig").splitlines() if line.strip())}
        for i in (1,3,5):
            path = root/"firmware/esp32c3/bridge"/images[i].name
            if hashlib.sha256(path.read_bytes()).hexdigest() != hashes[str(path.relative_to(root))]:
                sys.exit("Firmware checksum mismatch")
            images[i] = path
    for path in images[1::2]:
        print(path.name, hashlib.sha256(path.read_bytes()).hexdigest(), flush=True)
    for path in (images[1], images[-1]):
        run("image-info", path)
    ports = [p.device for p in comports() if (p.vid,p.pid,p.serial_number)==
             (0x303a,0x1001,"00:FB:4A:50:6E:44")]
    if len(ports)!=1:
        sys.exit("Expected C3 USB serial not found")
    device = ["-p", ports[0], "-b", "460800"]
    run(*device, "flash-id")
    if "--check" in sys.argv:
        return
    backup = root/"backups"/datetime.now().strftime("C3-00FB4A506E44-%Y%m%d-%H%M%S.bin")
    backup.parent.mkdir(exist_ok=True)
    run(*device, "read-flash", "0", "ALL", backup)
    if backup.stat().st_size < 4194304:
        sys.exit("Requires at least 4 MB")
    print("Backup:", backup, hashlib.sha256(backup.read_bytes()).hexdigest())
    if input("Replace firmware with C3 bridge? [y/N] ").lower()=="y":
        run(*device, "write-flash", *images)
        subprocess.run([sys.executable,"-m","serial.tools.miniterm",ports[0],"115200","--dtr","0","--rts","0"],check=True)

if __name__=="__main__":
    try:
        main()
    except subprocess.CalledProcessError as error:
        sys.exit(error.returncode)

