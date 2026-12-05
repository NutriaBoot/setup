"""M11 acceptance: hardware summary and live monitor on Main (build options
--hwinfo --hwmon, with the test sensors of --test).

- Main lists the hardware (processor, memory, system, BIOS)
- the monitor shows memory in use, uptime and the platform sensors
- the monitor updates by itself (no key pressed)
- two processor packages (QEMU -smp sockets=2): both are counted and the
  monitor finds one processor per package

Usage: python tests/m11_hwmon.py <fw dir of a --test --hwinfo --hwmon build> TUI|GUI
"""
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent.parent / "edk2-gui" / "tests"))
from setup_common import Machine, expect  # noqa: E402

fw = Path(sys.argv[1])
ui = sys.argv[2].upper() if len(sys.argv) > 2 else "TUI"
out = HERE.parent / "out" / ("m11-" + ui.lower())
if (out / "debug.log").exists():
    (out / "debug.log").unlink()
SMP = ["-smp", "4,sockets=2,cores=2,threads=1"]


def check_packages(m):
    lines = m.wait_log("HWMON packages=", timeout=20)
    expect("packages=2 processors=4" in lines[-1], "monitor: one processor per package (%s)" % lines[-1].strip())

if ui == "GUI":
    from gui_common import Touch, TABLET  # noqa: E402
    from PIL import Image, ImageChops  # noqa: E402

    m = Machine(fw, out, extra=TABLET + SMP).start()
    t = Touch(m.q, m.debug_log)
    try:
        t0 = time.time()
        while True:
            m.q.key("f12")
            try:
                t.wait_for("Enter Setup", timeout=0.8)
                break
            except TimeoutError:
                if time.time() - t0 > 60:
                    raise
        time.sleep(1.5)
        for _ in range(5):
            t.tap("Enter Setup")
            try:
                t.wait_for("Uptime", timeout=8)
                break
            except TimeoutError:
                pass
        for label in ("Memory in use", "Uptime", "CPU fan", "System fan", "Board temperature", "Vcore", "+12V"):
            t.wait_for(label, timeout=5)
            print("  PASS monitor tile: %s" % label)
        a = m.shot("main")
        time.sleep(3.0)
        b = m.shot("main-later")
        diff = ImageChops.difference(Image.open(a).convert("RGB"), Image.open(b).convert("RGB")).getbbox()
        expect(diff is not None, "the monitor redraws by itself (changed area %r)" % (diff,))
        print("  screenshots: %s, %s" % (a, b))
        check_packages(m)
    finally:
        m.stop()
else:
    m = Machine(fw, out, extra=SMP).start()
    try:
        m.enter_setup()
        for text in ("Processor", "4 / 4", "Memory", "System", "BIOS version",
                     "Memory in use", "Uptime", "CPU fan", "+12V", " RPM"):
            expect(m.screen_has(text, timeout=5), "Main shows %r" % text)
        m.shot("main")
        m.clear()                       # only what is drawn from now on counts
        try:
            m.q.wait_for(r"[0-9]", timeout=5, regex=True)   # changed digits, no key pressed
            redrawn = True
        except TimeoutError:
            redrawn = False
        expect(redrawn, "the monitor redraws by itself")
        m.shot("main-later")
        check_packages(m)
    finally:
        m.stop()
print("M11 PASS")
