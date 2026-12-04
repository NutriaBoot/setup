"""M3 acceptance: the independent Form Browser reads a small VFR formset,
edits checkbox / oneof / numeric (+ string, ordered list, date, time),
saves, discards, and values persist across a reboot.

Usage: python tests/m3_form_browser.py <fw dir of the --test platform build>
"""
import sys
import time
from pathlib import Path

from setup_common import Machine, boot_values, expect

fw = Path(sys.argv[1])
out = Path(__file__).resolve().parent.parent / "out" / "m3"
m = Machine(fw, out).start()
try:
    first = boot_values(m.wait_log("SETUPTEST boot ", 1)[0])
    expect(first["num"] == "100" and first["check"] == "1", "initial values present")

    # ---- Boot 1: edit and save
    m.enter_setup()
    m.keys("left")                      # last tab = Setup Test (PcdSetupFormSetOrder)
    expect(m.screen_has("Test Checkbox"), "Setup Test tab shown")
    m.shot("test-tab")
    m.keys("spc")                       # checkbox off -> Dependent Value suppressed
    m.keys("down", "equal")             # Choice: Alpha -> Beta
    m.keys("down", "ret")               # Number: dialog
    m.keys("backspace", "backspace", "backspace")
    m.type("500")
    m.clear()
    m.keys("ret")
    expect(m.screen_has("500 is not allowed."), "inconsistentif rejects 500")
    m.shot("inconsistent")
    m.keys("ret")                       # close message
    m.keys("ret", "backspace", "backspace", "backspace")
    m.type("250")
    m.keys("ret")
    m.keys("down", "ret", "end")        # String: append "de"
    m.type("de")
    m.keys("ret")
    m.keys("down", "ret", "down", "shift-equal", "ret")   # Order: Two moves up
    m.keys("down", "minus")             # Date: year -1
    m.keys("down", "tab", "tab", "equal")   # Time: second +1
    m.shot("edited")
    m.clear()
    m.keys("f10")
    expect(m.screen_has("Save configuration changes and exit?"), "F10 asks to save")
    m.keys("ret")                       # Yes
    expect(m.screen_has("Shell>", timeout=30), "boot continues after Save & Exit")

    # ---- reboot: values persisted
    m.reset()
    lines = m.wait_log("SETUPTEST boot ", 2)
    v = boot_values(lines[1])
    print("  boot 2:", lines[1])
    expect(v["check"] == "0", "checkbox saved")
    expect(v["choice"] == "2", "oneof saved")
    expect(v["num"] == "250", "numeric saved (500 rejected)")
    expect(v["str"] == "abcde", "string saved")
    expect(v["order"] == "2134", "ordered list saved")
    expect(v["date"] == "20190102", "date saved")
    expect(v["time"] == "010204", "time saved")
    expect(v["dep"] == "7", "suppressed question untouched")

    # ---- Boot 2: change, then discard on exit
    m.enter_setup()
    m.keys("left")
    m.keys("spc")                       # checkbox on again
    m.keys("down", "down", "equal")     # Number 250 -> 260
    m.clear()
    m.keys("esc")
    expect(m.screen_has("Save changes before exit?"), "Esc warns about unsaved changes")
    m.keys("n")                         # No -> discard and exit
    expect(m.screen_has("Shell>", timeout=30), "boot continues after discard")
    m.reset()
    lines = m.wait_log("SETUPTEST boot ", 3)
    v = boot_values(lines[2])
    print("  boot 3:", lines[2])
    expect(v["num"] == "250" and v["check"] == "0", "discarded changes not saved")
finally:
    m.stop()
print("PASS m3_form_browser")
