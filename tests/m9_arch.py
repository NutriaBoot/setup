"""M9 acceptance: CPU architecture dependence (AArch64 virt + ArmVirtQemu).

Same flow as M3 on AArch64: F2 opens Setup (TUI over the serial console),
a checkbox, a oneof and a numeric are edited, saved, and persist across a
reboot; BootTrigger / FormBrowser / SetupApp run on AArch64.

Usage: python tests/m9_arch.py <fw dir of the armvirt-aarch64 TUI --test build>
"""
import sys
from pathlib import Path

from setup_common import Machine, boot_values, expect

fw = Path(sys.argv[1])
out = Path(__file__).resolve().parent.parent / "out" / "m9-aarch64"
m = Machine(fw, out, arch="AARCH64", splash_ms=5000).start()
try:
    first = boot_values(m.wait_log("SETUPTEST boot ", 1, timeout=180)[0])
    expect(first["num"] == "100", "AArch64: test driver loaded with defaults")
    m.enter_setup()
    print("  ok: AArch64: F2 opens Setup")
    m.keys("left")
    expect(m.screen_has("Test Checkbox"), "AArch64: Setup Test page")
    m.keys("spc", "down", "equal", "down", "equal", "equal")
    m.clear()
    m.keys("f10")
    expect(m.screen_has("Save configuration changes and exit?"), "AArch64: save prompt")
    m.keys("ret")
    m.reset()
    v = boot_values(m.wait_log("SETUPTEST boot ", 2, timeout=180)[1])
    print("  boot 2:", m.wait_log("SETUPTEST boot ", 2)[1])
    expect(v["check"] == "0" and v["choice"] == "2" and v["num"] == "120", "AArch64: values saved and persisted")
finally:
    m.stop()
print("PASS m9_arch")
