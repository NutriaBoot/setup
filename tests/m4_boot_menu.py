"""M4 acceptance: PC Setup and Boot Menu.

- F12 opens the Boot Menu, "Enter Setup" goes to Setup and back
- choosing an entry boots it once; BootOrder is unchanged
- Esc continues the normal boot
- Setup Boot tab: reordering BootOrder is saved; Boot Override boots once

Usage: python tests/m4_boot_menu.py <fw dir of the --test platform build>
"""
import sys
from pathlib import Path

from setup_common import Machine, expect


def order_of(m, n):
    return m.wait_log("boot-bootorder", n)[n - 1].split("order=")[1].strip()


def enter_boot_menu(m):
    import time
    t0 = time.time()
    while time.time() - t0 < 20:
        m.q.key("f12")
        if m.screen_has("Please select boot device", timeout=0.6, shot_on_fail=False):
            time.sleep(0.5)
            return
    raise TimeoutError("Boot Menu did not open")


fw = Path(sys.argv[1])
out = Path(__file__).resolve().parent.parent / "out" / "m4"
m = Machine(fw, out).start()
try:
    expect(m.screen_has("Shell>", timeout=40), "first boot reaches the Shell (normal boot)")
    m.reset()
    a = order_of(m, 2)
    print("  BootOrder:", a)

    # Boot Menu -> Setup -> back
    enter_boot_menu(m)
    m.shot("boot-menu")
    m.clear()
    m.keys("end", "ret")
    expect(m.screen_has("Select Screen", timeout=10), "Enter Setup opens Setup")
    m.clear()
    m.keys("esc")
    expect(m.screen_has("Please select boot device", timeout=10), "leaving Setup returns to the Boot Menu")

    # Boot once: EFI Internal Shell (2nd entry)
    m.clear()
    m.keys("home", "down", "ret")
    expect(m.screen_has("UEFI Interactive Shell", timeout=20), "selected entry boots once")
    m.reset()
    expect(order_of(m, 3) == a, "BootOrder unchanged after one-time boot")

    # Cancel: Esc continues the normal boot. (F12 presses that arrive while
    # the menu is already up are BDS hot keys too and reopen the menu once.)
    enter_boot_menu(m)
    ok = False
    for _ in range(3):
        m.clear()
        m.keys("esc")
        if m.screen_has("Shell>", timeout=15, shot_on_fail=False):
            ok = True
            break
    expect(ok, "Esc continues the normal boot")

    # Setup Boot tab: move the second visible entry up, save
    m.reset()
    expect(order_of(m, 4) == a, "BootOrder still unchanged")
    m.enter_setup()
    m.keys("right", "right")
    expect(m.screen_has("Boot Option Priorities"), "Boot tab shows the priorities")
    m.keys("down", "ret", "down", "shift-equal", "ret")
    m.shot("boot-reordered")
    m.clear()
    m.keys("f10")
    expect(m.screen_has("Save all changes and leave Setup?"), "save prompt")
    m.keys("ret")
    expect(m.screen_has("Shell>", timeout=40), "boot continues")
    m.reset()
    b = order_of(m, 5)
    print("  BootOrder after reorder:", b)
    expect(b != a and sorted(b.split(",")) == sorted(a.split(",")), "BootOrder reordered and complete")

    # Boot Override: last action entry boots it once
    m.enter_setup()
    m.keys("right", "right", "end")
    m.clear()
    m.keys("ret")
    expect(m.screen_has("Shell>", timeout=30), "Boot Override boots the entry")
    m.reset()
    expect(order_of(m, 6) == b, "BootOrder unchanged by Boot Override")
finally:
    m.stop()
print("PASS m4_boot_menu")
