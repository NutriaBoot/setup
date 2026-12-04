"""M10: runtime memory comparison. Boots each RELEASE firmware to the UEFI
Shell, runs `memmap` and reports boot-services / runtime memory in use.

Usage: python tests/m10_ram.py name=<fw dir> [name=<fw dir> ...]
Prints a table; the RAM of the Setup session itself comes from the
"FBMEM session pages=" log of DEBUG test runs (tests/m3, m5).
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "scripts"))
from qemu_harness import Qemu, QemuConfig, find_qemu, make_esp  # noqa: E402

rows = []
for arg in sys.argv[1:]:
    name, fw = arg.split("=", 1)
    fw = Path(fw)
    out = ROOT / "out" / "m10" / name
    esp = make_esp(out / "esp", fw / "Shell.efi", "X64", startup="memmap\n")
    cfg = QemuConfig(qemu=find_qemu("X64"), code_fd=fw / "OVMF_CODE.fd", vars_fd=fw / "OVMF_VARS.fd", workdir=out,
                     esp_dir=esp, memory="512M", extra=["-device", "virtio-tablet-pci"])
    with Qemu(cfg) as q:
        q.wait_for(r"Total Memory:", timeout=120, regex=True)
        q.wait_for("Shell>", timeout=20)
        text = q.plain()
    vals = {}
    for key in ("BS_Code", "BS_Data", "RT_Code", "RT_Data", "Available"):
        m = re.search(key + r"\s*:\s*([\d,]+) Pages", text)
        vals[key] = int(m.group(1).replace(",", "")) if m else -1
    rows.append((name, vals))

print("%-10s %9s %9s %9s %9s %11s" % ("build", "BS_Code", "BS_Data", "RT_Code", "RT_Data", "Available"))
for name, v in rows:
    print("%-10s %9d %9d %9d %9d %11d" % (name, v["BS_Code"], v["BS_Data"], v["RT_Code"], v["RT_Data"], v["Available"]))
print("(pages of 4 KiB)")
