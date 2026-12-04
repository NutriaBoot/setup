"""M8 acceptance: HII compatibility of the independent Form Browser.

Uses SetupTestDxe (callback form) and DriverSample:
- buffer varstore save failure is reported per storage; others still saved
- name/value varstore save; CHANGING rejection; password protocol
  (new password, wrong old password, change with old password)
- dynamic form update by HiiUpdateForm from a callback
- warningif (accept with warning), nosubmitif (blocks saving)
- unsupported expression keeps the question read-only
- F9 standard defaults (IFR default, option default, checkbox default flag)
- DriverSample formset opens and navigates

Usage: python tests/m8_hii.py <fw dir of the --test platform build>
"""
import sys
from pathlib import Path

from setup_common import Machine, boot_values, expect

fw = Path(sys.argv[1])
out = Path(__file__).resolve().parent.parent / "out" / "m8"
m = Machine(fw, out).start()


def goto_callback_form():
    m.enter_setup()
    m.keys("left", "end", "ret")
    if not m.screen_has("Buffer Value"):
        raise AssertionError("callback form not shown")


try:
    m.wait_log("SETUPTEST boot", 1)

    # ---- callback form edits
    goto_callback_form()
    m.keys("ret", "backspace", "backspace")
    m.type("13")
    m.keys("ret")                                   # Buffer Value = 13
    m.keys("down", "equal")                         # Name/Value A = 10
    m.clear()
    m.keys("down", "spc")                           # Rejected Toggle
    expect(m.screen_has("The value was not accepted."), "CHANGING error rejects the change")
    m.keys("ret")
    expect(len(m.log_lines("reject-changing")) >= 1, "driver saw CHANGING")
    m.clear()
    m.keys("down", "ret")                           # Password: no old password
    expect(m.screen_has("Enter New Password"), "new password prompt")
    m.type("pw1")
    m.keys("ret")
    expect(m.screen_has("Confirm New Password"), "confirm prompt")
    m.type("pw1")
    m.keys("ret")
    m.wait_log("pw-set len=3")
    print("  ok: password set through the driver callback")
    m.keys("down", "equal")                         # unsupported condition: read-only
    m.clear()
    m.keys("down", "ret")                           # Add Dynamic Line
    m.wait_log("dynamic lines=1")
    expect(m.screen_has("Dynamic line 1"), "HiiUpdateForm content shown")
    m.shot("callback-form")

    # ---- save with one failing storage
    m.clear()
    m.keys("f10")
    m.screen_has("Save configuration changes and exit?")
    m.keys("ret")
    expect(m.screen_has("Not saved: SetupTestBuf"), "failed storage is named")
    m.shot("partial-failure")
    m.wait_log("route-nv value=10")
    m.wait_log("route-buf rejected")
    print("  ok: name/value saved although the buffer storage failed")
    m.keys("ret")
    m.keys("home", "ret", "backspace", "backspace")
    m.type("14")
    m.keys("ret")
    m.clear()
    m.keys("f10")
    m.screen_has("Save configuration changes and exit?")
    m.keys("ret")
    expect(m.screen_has("Shell>", timeout=30), "exit after successful save")
    m.wait_log("route-buf value=14")

    m.reset()
    v = boot_values(m.wait_log("SETUPTEST boot ", 2)[1])
    expect(v["buf"] == "14" and v["nva"] == "10" and v["pwlen"] == "3", "buffer, name/value and password persisted")
    expect(v["dep"] == "7", "unsupported-condition question unchanged")

    # ---- password change requires the old password
    goto_callback_form()
    m.clear()
    m.keys("down", "down", "down", "ret")
    expect(m.screen_has("Enter Current Password"), "old password required")
    m.type("bad")
    m.keys("ret")
    expect(m.screen_has("Incorrect password."), "wrong old password rejected")
    m.keys("ret")
    m.clear()
    m.keys("ret")
    m.screen_has("Enter Current Password")
    m.type("pw1")
    m.keys("ret")
    m.screen_has("Enter New Password")
    m.type("pw22")
    m.keys("ret")
    m.screen_has("Confirm New Password")
    m.type("pw22")
    m.keys("ret")
    m.wait_log("pw-set len=4")
    print("  ok: password changed after verifying the old one")

    # ---- warningif / nosubmitif on the basic form
    m.keys("esc")                                   # back to Basic form
    m.keys("home", "down", "down", "ret", "backspace", "backspace", "backspace")
    m.type("900")
    m.clear()
    m.keys("ret")
    expect(m.screen_has("900 is risky."), "warningif shown")
    m.keys("ret")
    m.keys("ret", "backspace", "backspace", "backspace")
    m.type("990")
    m.keys("ret")
    m.clear()
    m.keys("f10")
    m.screen_has("Save configuration changes and exit?")
    m.keys("ret")
    expect(m.screen_has("990 cannot be saved."), "nosubmitif blocks saving")
    m.keys("ret")

    # ---- F9 defaults, then save
    m.clear()
    m.keys("f9")
    expect(m.screen_has("Load default configuration?"), "F9 asks for defaults")
    m.keys("ret")
    m.shot("defaults")
    m.clear()
    m.keys("f10")
    m.screen_has("Save configuration changes and exit?")
    m.keys("ret")
    expect(m.screen_has("Shell>", timeout=30), "saved defaults and exited")
    m.reset()
    v = boot_values(m.wait_log("SETUPTEST boot ", 3)[2])
    print("  boot 3:", m.wait_log("SETUPTEST boot ", 3)[2])
    expect(v["num"] == "100" and v["check"] == "1" and v["choice"] == "1", "standard defaults applied")
    expect(v["order"] == "1234" and v["date"] == "20200102" and v["time"] == "010203", "list/date/time defaults applied")
    expect(v["buf"] == "5" and v["nva"] == "9", "defaults of buffer and name/value storages applied")

    # ---- DriverSample smoke test
    m.enter_setup()
    m.keys("right", "down", "down", "down")
    m.clear()
    m.keys("ret")
    expect(m.screen_has("My subtitle text", timeout=10), "DriverSample formset opens")
    m.keys("pgdn", "pgdn", "pgdn", "end", "home")
    m.shot("driversample")
    m.clear()
    m.keys("esc")
    expect(m.screen_has("Browser Testcase Engine", timeout=10), "back to Advanced")
finally:
    m.stop()
print("PASS m8_hii")
