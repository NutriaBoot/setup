"""M8 acceptance (expressions and legacy storage): the IFR operations that
the first version left unsupported.

SetupTestDxe "Expression Tests" form shows "OK <op>" when an expression
evaluates as the EDK II reference browser does, "NG <op>" otherwise (an
evaluation error shows both). Covered: map, match (both operand orders),
match2 (EFI_REGULAR_EXPRESSION_PROTOCOL, POSIX ERE), token, span, get, set,
questionref3 with formset GUID and with device path. The form also holds a
question on a pre-UEFI 2.3.1 EFI variable storage (one variable per
question), which is edited, saved and checked after a reset, together with
the value written by `set`.

Usage: python tests/m8_expr.py <fw dir of the TUI --test platform build>
"""
import sys
from pathlib import Path

from setup_common import Machine, expect

OPS = ["map", "match", "nomatch", "match2", "token", "span", "get", "set", "qrefg", "qrefd"]

fw = Path(sys.argv[1])
out = Path(__file__).resolve().parent.parent / "out" / "m8-expr"
if (out / "debug.log").exists():
    (out / "debug.log").unlink()
m = Machine(fw, out).start()
try:
    m.wait_log("SETUPTEST boot ", 1)
    expect(any("boot-expr settarget=0 legacy=0" in ln for ln in m.log_lines("boot-expr")), "fresh values before the test")
    m.enter_setup()
    m.keys("left", "end", "ret")                    # Setup Test tab -> Callback Tests
    expect(m.screen_has("Buffer Value"), "callback form")
    m.clear()
    m.keys("end", "ret")                            # -> Expression Tests
    expect(m.screen_has("Expression Tests"), "expression form")
    m.keys("home")                                  # repaint
    for op in OPS:
        expect(m.screen_has("OK " + op, timeout=8), "%s evaluates like the reference browser" % op)
    m.shot("expressions")
    expect(not m.screen_has("NG ", timeout=1, shot_on_fail=False), "no expression failed")

    # Legacy (per-question) EFI variable storage: 0 -> 2, save.
    m.keys("end", "equal", "equal")
    m.clear()
    m.keys("f10")
    m.screen_has("Save configuration changes and exit?")
    m.keys("ret")
    expect(m.screen_has("Shell>", timeout=30), "saved and left Setup")
    m.reset()
    lines = m.wait_log("boot-expr", 2)
    print("  boot 2:", lines[1])
    expect("settarget=42" in lines[1], "set() wrote the edit buffer, saved with the form")
    expect("legacy=2" in lines[1], "legacy EFI variable storage saved to its own variable")
finally:
    m.stop()
print("PASS m8_expr")
