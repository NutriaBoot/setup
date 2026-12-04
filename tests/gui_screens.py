"""Capture every GUI screen and dialog for design review (no assertions).

Usage: python tests/gui_screens.py <fw dir of the GUI --test platform build>
Writes out/gui-screens/NN-name.png.
"""
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent.parent / "edk2-gui" / "tests"))
from setup_common import Machine  # noqa: E402
from gui_common import Touch, TABLET  # noqa: E402

fw = Path(sys.argv[1])
out = HERE.parent / "out" / "gui-screens"
if (out / "debug.log").exists():
    (out / "debug.log").unlink()
m = Machine(fw, out, extra=TABLET).start()
t = Touch(m.q, m.debug_log)
n = [0]


def shot(name, wait=0.8):
    time.sleep(wait)
    n[0] += 1
    m.q.screenshot(out / ("%02d-%s.png" % (n[0], name)))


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
    shot("boot-menu", 1.5)
    for _ in range(5):
        t.tap("Enter Setup")
        try:
            t.wait_for("Setup Test", timeout=8)
            break
        except TimeoutError:
            pass
    shot("main")
    for tab in ("Advanced", "Boot", "Save & Exit"):
        t.tap(tab, exact=True)
        shot(tab.lower().replace(" & ", "-"))
    t.tap("Boot", exact=True)
    time.sleep(0.8)
    lay = t.layout(newer=False)
    first = [i for i in lay.items if i["x"] > 300]
    if first:
        t.tap(first[0]["text"], exact=True)
        shot("boot-first-item")
        m.q.key("esc")
        time.sleep(0.6)
    t.tap("Setup Test", exact=True)
    t.wait_for("Test Checkbox")
    shot("setup-test")
    t.tap("Test Choice")
    t.wait_for("Gamma")
    shot("dlg-choice")
    m.q.key("esc")
    t.wait_for("Test Number")
    t.tap("Test Number")
    t.wait_for("⌫")
    shot("dlg-number")
    m.q.key("esc")
    t.wait_for("Test String")
    t.tap("Test String")
    shot("dlg-string-vk", 1.5)
    m.q.key("esc")
    t.wait_for("Test Order")
    t.tap("Test Order")
    t.wait_for("Three")
    shot("dlg-order")
    m.q.key("esc")
    t.wait_for("Test Date")
    t.tap("Test Date")
    t.wait_for("▲")
    shot("dlg-date")
    m.q.key("esc")
    t.wait_for("Test Time")
    t.tap("Test Time")
    t.wait_for("▲")
    shot("dlg-time")
    m.q.key("esc")
    t.wait_for("Callback Tests")
    t.tap("Callback Tests")
    t.wait_for("Test Password")
    shot("subform")
    t.tap("Test Password")
    shot("dlg-password", 1.5)
    m.q.key("esc")
    time.sleep(1.0)
    m.q.key("esc")
    time.sleep(1.0)
    t.tap("Test Checkbox")
    t.tap("Exit", exact=True)
    t.wait_for("Save and exit")
    shot("dlg-save-prompt")
finally:
    m.stop()
print("captured", n[0])
