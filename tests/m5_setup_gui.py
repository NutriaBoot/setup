"""M5 acceptance (Setup part): the same HII forms in the tablet GUI,
operated with touch only (virtio-tablet), including entry through a touch
on the boot screen (boot trigger) -> Boot Menu -> Enter Setup.

Usage: python tests/m5_setup_gui.py <fw dir of the GUI --test platform build>
"""
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent.parent / "edk2-gui" / "tests"))
from setup_common import Machine, boot_values, expect  # noqa: E402
from gui_common import Touch, TABLET  # noqa: E402

fw = Path(sys.argv[1])
out = HERE.parent / "out" / "m5-setup"
if (out / "debug.log").exists():
    (out / "debug.log").unlink()
m = Machine(fw, out, extra=TABLET, splash_ms=4000).start()
t = Touch(m.q, m.debug_log)


def touch_boot_screen_until(text, timeout=30):
    """Keep touching the screen center during boot until `text` shows."""
    t0 = time.time()
    while time.time() - t0 < timeout:
        t.tap_xy(640, 400, 1280, 800, hold=0.3)
        try:
            return t.wait_for(text, timeout=0.8)
        except TimeoutError:
            pass
    raise TimeoutError("%r did not appear" % text)


try:
    # Touch from power-on: the trigger window opens when the touch device
    # appears, which can be before the test driver's boot log line.
    touch_boot_screen_until("Enter Setup", timeout=60)
    time.sleep(1.5)                           # let the menu settle after the trigger taps
    m.q.screenshot(out / "shots" / "01-boot-menu.png")
    print("  ok: touch on the boot screen opened the Boot Menu")
    t.tap("Enter Setup")
    t.wait_for("Setup Test", timeout=30)
    time.sleep(1.0)
    print("  ok: Enter Setup from the Boot Menu")
    t.tap("Setup Test")
    t.wait_for("Test Checkbox")
    m.q.screenshot(out / "shots" / "02-test-page.png")
    t.tap("Test Checkbox")                    # on -> off (Dependent Value disappears)
    t.tap("Test Choice")
    t.wait_for("Gamma")
    t.tap("Beta", exact=True)
    t.wait_for("Test Number")
    t.tap("Test Number")
    t.wait_for("⌫")
    for _ in range(3):
        t.tap("⌫")
    for d in "250":
        t.tap(d, exact=True)
    t.tap("OK", exact=True)
    t.wait_for("Test Order")
    t.tap("Test Order")
    t.wait_for("Three")
    t.tap("Two", exact=True)
    t.tap("▲", exact=True)
    t.tap("OK", exact=True)
    t.wait_for("Test Date")
    t.tap("Test Date")
    t.wait_for("▲")
    t.tap("▲")                           # year + 1
    t.tap("OK", exact=True)
    t.wait_for("Test Date")
    m.q.screenshot(out / "shots" / "03-edited.png")
    # Nested form: in, then back with the header's back button.
    t.tap("Callback Tests")
    t.wait_for("Test Password")
    t.tap("←", exact=True)
    t.wait_for("Test Checkbox")
    time.sleep(0.8)
    expect(t.layout(newer=False).find("Test Password") is None, "back button returns from the nested form")
    t.tap("Exit", exact=True)
    t.wait_for("Yes")
    m.q.screenshot(out / "shots" / "04-save-prompt.png")
    t.tap("Yes", exact=True)                  # save changes before exit
    # leaving Setup returns to the Boot Menu (launched from there): continue boot
    t.wait_for("Enter Setup", timeout=20)
    t.tap("Exit", exact=True)
    expect(m.screen_has("Shell>", timeout=40), "boot continues")
    m.reset()
    v = boot_values(m.wait_log("SETUPTEST boot ", 2)[1])
    print("  boot 2:", m.wait_log("SETUPTEST boot ", 2)[1])
    expect(v["check"] == "0" and v["choice"] == "2" and v["num"] == "250", "toggle/choice/numeric saved by touch")
    expect(v["order"] == "2134" and v["date"] == "20210102", "ordered list/date saved by touch")
finally:
    m.stop()
print("PASS m5_setup_gui")
