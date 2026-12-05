"""Boot screen (BootScreenLib).

- With a disk: the bottom line names what will boot and how to open Setup
  and the boot menu (keys in a TUI build, the platform's buttons and touch
  in a GUI --test build).
- With nothing to boot: "No bootable device found", and the boot menu opens
  by itself when the timeout ends.

The texts are checked in the debug log line the library writes when it
draws them (BOOTSCREEN target=... setup=... menu=...).

Usage: python3 tests/m12_boot_screen.py <fw dir of a --test build> TUI|GUI
"""
import re
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent.parent / "edk2-gui" / "tests"))
from setup_common import Machine, expect  # noqa: E402

fw = Path(sys.argv[1])
ui = sys.argv[2].upper() if len(sys.argv) > 2 else "TUI"
extra = []
if ui == "GUI":
    from gui_common import TABLET  # noqa: E402
    extra = TABLET
hints = ('"Vol + Setup"', '"Vol - or tap Boot menu"') if ui == "GUI" else ('"F2 Setup"', '"F12 Boot menu"')


def boot_screen_line(m):
    return m.wait_log("BOOTSCREEN", timeout=60)[-1]


# 1. A disk to boot from (the test ESP, found by the firmware).
out = HERE.parent / "out" / ("m12-" + ui.lower())
if (out / "debug.log").exists():
    (out / "debug.log").unlink()
m = Machine(fw, out, extra=extra, splash_ms=4000).start()
try:
    line = boot_screen_line(m)
    expect('target="Booting from internal drive"' in line, "names what will boot: %s" % line.split("BOOTSCREEN")[1].strip())
    expect(all(h in line for h in hints), "shows how to open Setup and the boot menu")
    time.sleep(1.5)
    m.shot("boot-screen")
finally:
    m.stop()

# 2. Nothing to boot: no disk, no network.
out = HERE.parent / "out" / ("m12-" + ui.lower() + "-nodev")
if (out / "debug.log").exists():
    (out / "debug.log").unlink()
m = Machine(fw, out, extra=extra, splash_ms=4000)
m.esp = None
m.start()
try:
    line = boot_screen_line(m)
    expect('target="No bootable device found"' in line, "says that nothing can boot")
    m.shot("no-device")
    opened = [ln for ln in m.wait_log("Booting BootMenuApp", timeout=30)]
    expect(bool(opened), "the boot menu opens by itself when the timeout ends")
    if ui == "TUI":
        expect(m.screen_has("Please select boot device", timeout=10), "the boot menu is on screen")
finally:
    m.stop()
print("PASS m12_boot_screen")
