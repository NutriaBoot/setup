"""M7 acceptance: tablet integration.

- a platform button held at power-on (fw_cfg opt/org.edk2-ui/buttons)
  opens the Boot Menu (BIT0) or Setup (BIT1) without F12/F2
- in Setup, string and password are entered with the on-screen keyboard
  only (no physical key at all), numbers with the touch keypad; saved values
  persist across a reboot

Usage: python tests/m7_tablet.py <fw dir of the GUI --test platform build>
"""
import re
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent.parent / "edk2-gui" / "tests"))
from setup_common import Machine, boot_values, expect  # noqa: E402
from gui_common import Touch, TABLET  # noqa: E402

fw = Path(sys.argv[1])


def vk_layout(log):
    keys, cur = None, None
    for ln in Path(log).read_text(encoding="utf-8", errors="replace").splitlines():
        if ln.startswith("VKLAYOUT BEGIN"):
            cur = {}
        elif ln.startswith("VKLAYOUT END"):
            keys = cur
        elif ln.startswith("VKLAYOUT ") and cur is not None:
            m = re.match(r"VKLAYOUT (\d+) (\d+) (\d+) (\d+) (.+)$", ln)
            if m:
                x, y, w, h, lbl = m.groups()
                cur.setdefault(lbl, (int(x) + int(w) // 2, int(y) + int(h) // 2))
    return keys


def vk_type(t, log, text):
    for ch in text:
        lay = vk_layout(log)
        t.tap_xy(*lay[ch], 1280, 800)


def machine(name, buttons):
    out = HERE.parent / "out" / name
    if (out / "debug.log").exists():
        (out / "debug.log").unlink()
    extra = TABLET + ["-fw_cfg", "name=opt/org.edk2-ui/buttons,string=%d" % buttons]
    m = Machine(fw, out, extra=extra, splash_ms=3000).start()
    return m, Touch(m.q, m.debug_log)


# ---- Button BIT1 at power-on -> Setup directly
m, t = machine("m7-setup-button", 2)
try:
    t.wait_for("Setup Test", timeout=60)
    print("  ok: button BIT1 opens Setup (no keyboard)")
finally:
    m.stop()

# ---- Button BIT0 -> Boot Menu, then edit with the on-screen keyboard
m, t = machine("m7-tablet", 1)
try:
    t.wait_for("Enter Setup", timeout=60)
    print("  ok: button BIT0 opens the Boot Menu (no keyboard)")
    time.sleep(1.0)
    t.tap("Enter Setup")
    t.wait_for("Setup Test", timeout=30)
    time.sleep(1.0)
    t.tap("Setup Test")
    t.tap("Test String")
    t.wait_for("Cancel")
    t0 = time.time()
    while vk_layout(m.debug_log) is None and time.time() - t0 < 10:
        time.sleep(0.2)
    expect(vk_layout(m.debug_log) is not None, "text entry shows the on-screen keyboard")
    time.sleep(0.5)
    m.q.screenshot(m.out / "01-string-vk.png")
    vk_type(t, m.debug_log, "xy")
    t.tap("OK", exact=True)
    t.wait_for("Callback Tests")
    t.tap("Callback Tests")
    t.wait_for("Test Password")
    t.tap("Test Password")
    t.wait_for("Cancel")
    time.sleep(0.5)
    vk_type(t, m.debug_log, "pw9")
    m.q.screenshot(m.out / "02-password-vk.png")
    t.tap("OK", exact=True)
    time.sleep(0.8)
    vk_type(t, m.debug_log, "pw9")
    t.tap("OK", exact=True)
    m.wait_log("pw-set len=3")
    print("  ok: password set with the on-screen keyboard")
    t.wait_for("Buffer Value")
    t.tap("Buffer Value")
    t.wait_for("⌫")
    t.tap("⌫")
    for d in "42":
        t.tap(d, exact=True)
    t.tap("OK", exact=True)
    t.wait_for("Buffer Value")
    t.tap("Save & Exit", exact=True)              # sidebar tab
    t.tap("Save Changes and Exit", exact=True)
    m.wait_log("route-buf value=42")
    t.wait_for("Enter Setup", timeout=20)
    m.reset()
    line = m.wait_log("SETUPTEST boot ", 2)[1]
    print("  boot 2:", line)
    v = boot_values(line)
    expect(v["str"] == "abcxy" and v["pwlen"] == "3" and v["buf"] == "42", "string/password/number saved")
finally:
    m.stop()
print("PASS m7_tablet")
