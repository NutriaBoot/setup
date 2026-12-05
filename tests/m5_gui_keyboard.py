"""M5 acceptance (keyboard only): the tablet GUI on a desktop machine without
any pointer device. Boot Menu (F12) -> Enter Setup -> edit every kind of
question with keys only -> Exit -> answer the save prompt -> Boot Menu Continue boot
-> boot continues; after a reset the values are kept.

Keys used: F12, arrows, Tab / Shift+Tab, Enter, Space, Esc, digits,
Backspace, '+' (move up in an ordered list).

Usage: python tests/m5_gui_keyboard.py <fw dir of the GUI --test platform build>
"""
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent.parent / "edk2-gui" / "tests"))
from setup_common import Machine, boot_values, expect  # noqa: E402
from gui_common import Touch, parse_layouts  # noqa: E402

fw = Path(sys.argv[1])
out = HERE.parent / "out" / "m5-keyboard"
if (out / "debug.log").exists():
    (out / "debug.log").unlink()
m = Machine(fw, out, extra=[]).start()      # no tablet, no mouse
t = Touch(m.q, m.debug_log)                 # only used to read GUILAYOUT


def latest():
    ls = parse_layouts(m.debug_log)
    return ls[-1] if ls else None


def focused_text():
    lay = latest()
    f = lay.focused() if lay else None
    return f["text"] if f else None


def focus_to(text, key="down", limit=40, exact=False):
    """Press `key` until the widget with `text` has the keyboard focus."""
    for _ in range(limit):
        ft = focused_text()
        if ft is not None and ((ft == text) if exact else (text in ft)):
            return
        m.q.key(key)
        time.sleep(0.3)
    raise AssertionError("focus never reached %r (last focus %r, key %s)" % (text, focused_text(), key))


def press(*keys, wait=0.35):
    for k in keys:
        m.q.key(k)
        time.sleep(wait)


try:
    # Boot Menu by its hot key.
    t0 = time.time()
    while True:
        m.q.key("f12")
        try:
            t.wait_for("Enter Setup", timeout=0.8)
            break
        except TimeoutError:
            if time.time() - t0 > 60:
                raise
    time.sleep(1.0)
    m.q.screenshot(out / "shots" / "01-boot-menu.png")
    print("  ok: F12 opened the Boot Menu")
    focus_to("Enter Setup")
    press("ret")
    t.wait_for("Setup Test", timeout=30)
    time.sleep(1.0)
    print("  ok: Enter Setup chosen with arrows + Enter")

    # Tabs: Right until the Setup Test page shows.
    for _ in range(8):
        lay = latest()
        if lay and lay.find("Test Checkbox"):
            break
        press("right", wait=0.6)
    t.wait_for("Test Checkbox")
    print("  ok: Right arrow switches tabs")

    focus_to("Test Checkbox")
    m.q.screenshot(out / "shots" / "02-focus.png")
    press("spc")                                # on -> off
    focus_to("Test Choice")
    press("ret")
    t.wait_for("Gamma")
    focus_to("Beta", exact=True)
    press("ret")
    t.wait_for("Test Number")
    focus_to("Test Number")
    press("ret")
    t.wait_for("⌫")                        # number dialog
    press("backspace", "backspace", "backspace", "2", "5", "0", "ret")
    t.wait_for("Test Order")
    focus_to("Test Order")
    press("ret")
    t.wait_for("Three")
    focus_to("Two", exact=True)
    press("shift-equal")                        # '+': move up
    focus_to("OK", key="tab", exact=True)
    press("ret")
    t.wait_for("Test Date")
    focus_to("Test Date")
    press("ret")
    t.wait_for("▲")                        # date dialog, focus on year ▲
    press("ret")                                # year + 1
    focus_to("OK", key="tab", exact=True)
    press("ret")
    t.wait_for("Test Date")
    m.q.screenshot(out / "shots" / "03-edited.png")
    print("  ok: toggle, choice, number, ordered list and date edited with keys")

    # Nested form: Enter goes in, Esc comes back to the parent with the
    # focus on the item that was opened.
    focus_to("Callback Tests")
    press("ret")
    t.wait_for("Test Password", timeout=15)
    focus_to("Undefined Condition")             # marked item: help says why
    time.sleep(0.5)
    m.q.screenshot(out / "shots" / "03b-subform.png")
    press("esc")
    t.wait_for("Test Checkbox", timeout=15)
    time.sleep(0.8)
    expect(t.layout(newer=False).find("Test Password") is None, "Esc returns from the nested form")
    expect(focused_text() == "Callback Tests", "focus is back on the item that opened it")

    # Exit in the sidebar (Tab), then the save prompt: arrows pick the button.
    press("esc")                                # top-level page: Esc leaves Setup
    t.wait_for("Save and exit")
    focus_to("Exit without saving", key="left", exact=True)
    focus_to("Save and exit", key="right", exact=True)
    m.q.screenshot(out / "shots" / "04-save-prompt.png")
    press("ret")
    print("  ok: Esc asks about unsaved changes; arrows move between the choices")

    t.wait_for("Enter Setup", timeout=20)
    time.sleep(0.8)
    focus_to("Continue boot", key="tab", exact=True)
    press("ret")
    expect(m.screen_has("Shell>", timeout=40), "boot continues from the Boot Menu Continue boot button")
    m.reset()
    line = m.wait_log("SETUPTEST boot ", 2)[1]
    print("  boot 2:", line)
    v = boot_values(line)
    expect(v["check"] == "0" and v["choice"] == "2" and v["num"] == "250", "toggle/choice/numeric saved by keyboard")
    expect(v["order"] == "2134" and v["date"] == "20210102", "ordered list/date saved by keyboard")
finally:
    m.stop()
print("PASS m5_gui_keyboard")
