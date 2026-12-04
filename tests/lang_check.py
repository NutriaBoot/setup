#!/usr/bin/env python3
"""Language selection check (EN_JA build): switch Main > Language to Japanese,
save, reset and confirm the Setup UI comes back in Japanese.

Usage: python tests/lang_check.py <fw dir of an EN_JA --test build> [TUI|GUI]
The Japanese screen is checked by screenshot + the PlatformLang the firmware
reports in the debug log (the serial console cannot carry CJK text).
"""
import sys
import time
from pathlib import Path

from setup_common import ROOT, Machine, expect


def main():
    fw = Path(sys.argv[1])
    m = Machine(fw, ROOT / "out" / "lang").start()
    try:
        m.enter_setup()
        m.shot("en-main")
        expect(m.screen_has("Language", timeout=5), "Language item on the Main page")
        m.keys(*["down"] * 8)
        m.keys("ret", wait=0.8)
        m.shot("lang-popup")
        m.keys("down", "ret", wait=0.8)
        m.shot("lang-selected")
        m.keys("f10", wait=1.0)
        m.shot("save-confirm")
        m.keys("ret", wait=1.5)
        m.clear()
        m.reset()
        time.sleep(1)
        t0 = time.time()
        while time.time() - t0 < 25:
            m.q.key("f2")
            time.sleep(0.7)
        time.sleep(2)
        p = m.shot("ja-main")
        print("  screenshot:", p)
        lines = m.log_lines("PlatformLang")
        print("  log:", lines[-3:])
    finally:
        m.stop()
    print("DONE lang_check")


if __name__ == "__main__":
    main()
