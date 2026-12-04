"""M0 acceptance: unmodified upstream OVMF boots to the UEFI Shell under QEMU.

Usage: python tests/m0_boot.py <firmware dir with OVMF_CODE.fd, OVMF_VARS.fd, Shell.efi>
"""
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "scripts"))
from qemu_harness import Qemu, QemuConfig, find_qemu, make_esp  # noqa: E402

fw = Path(sys.argv[1])
out = Path(__file__).resolve().parent.parent / "out" / "m0"
esp = make_esp(out / "esp", fw / "Shell.efi", "X64")
cfg = QemuConfig(qemu=find_qemu("X64"), code_fd=fw / "OVMF_CODE.fd", vars_fd=fw / "OVMF_VARS.fd",
                 workdir=out, esp_dir=esp)
t0 = time.time()
with Qemu(cfg) as q:
    q.wait_for("Shell>", timeout=60)
    t_shell = time.time() - t0
    q.send("ver\r")
    q.wait_for("UEFI Interactive Shell", timeout=10)
    q.screenshot(out / "shell.png")
print(f"PASS m0_boot: reached Shell> in {t_shell:.1f}s")
