#!/usr/bin/env python3
"""Language selection check for the tablet GUI (EN_JA --test build), touch only:
Boot Menu -> Enter Setup -> Main > Language = 日本語 -> Exit/save -> reset ->
the Boot Menu and Setup come back in Japanese (checked by screenshots and the
PlatformLang reported in the debug log).

Usage: python tests/lang_check_gui.py <fw dir>
"""
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent.parent / "edk2-gui" / "tests"))
from setup_common import Machine, expect  # noqa: E402
from gui_common import Touch, TABLET  # noqa: E402

fw = Path(sys.argv[1])
out = HERE.parent / "out" / "lang-gui"
if (out / "debug.log").exists():
    (out / "debug.log").unlink()
# Button BIT0 held at power-on opens the Boot Menu on every boot (QEMU fw_cfg).
m = Machine(fw, out, extra=TABLET + ["-fw_cfg", "name=opt/org.edk2-ui/buttons,string=1"], splash_ms=3000).start()
t = Touch(m.q, m.debug_log)


def touch_boot_screen(timeout=30, text=None):
    t0 = time.time()
    while time.time() - t0 < timeout:
        t.tap_xy(640, 400, 1280, 800, hold=0.3)
        if text is None:
            continue
        try:
            return t.wait_for(text, timeout=0.8)
        except TimeoutError:
            pass
    if text is not None:
        raise TimeoutError("%r did not appear" % text)


try:
    t.wait_for("Enter Setup", timeout=60)
    time.sleep(1.5)
    t.tap("Enter Setup")
    t.wait_for("Main", timeout=30)
    time.sleep(1.0)
    t.tap("Main", exact=True)
    for _ in range(4):
        try:
            t.wait_for("Language", timeout=3)
            break
        except TimeoutError:
            # Main is longer with --hwinfo / --hwmon: scroll it like a finger.
            t.drag(800, 650, 800, 200, 1280, 800)
    t.wait_for("Language")
    t.tap("Language")
    t.wait_for("日本語")
    m.q.screenshot(out / "shots" / "01-lang-popup.png")
    t.tap("日本語", exact=True)
    time.sleep(0.8)
    t.tap("Save & Exit", exact=True)              # sidebar tab
    t.tap("Save Changes and Exit", exact=True)
    time.sleep(2)
    expect(any("PlatformLang:ja-JP" in ln for ln in m.log_lines("PlatformLang")), "PlatformLang saved as ja-JP")
    m.reset()
    t.wait_for("セットアップ", timeout=60)
    time.sleep(1.5)
    m.q.screenshot(out / "shots" / "02-ja-boot-menu.png")
    print("  ok: Boot Menu in Japanese")
    t.tap("セットアップ")
    time.sleep(4)
    m.q.screenshot(out / "shots" / "03-ja-setup.png")
finally:
    m.stop()
print("PASS lang_check_gui")
