#!/usr/bin/env python3
"""M10: compare RELEASE build reports and module sizes (run after measure.sh).

Prints Markdown tables:
  - FV occupancy (DXEFV uncompressed, FVMAIN_COMPACT compressed) and FD size
  - PE/COFF size of the Setup-related modules
  - which UI libraries are linked into each build (TUI/GUI exclusivity)
"""
import os
import re
import sys

def _workspace():
    """Same rule as scripts/workspace.sh."""
    if os.environ.get("EDK2_UI_WORKSPACE"):
        return os.environ["EDK2_UI_WORKSPACE"]
    setup = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    if setup.startswith("/mnt/"):
        return os.path.expanduser("~/.cache/edk2-ui-ws")
    return os.path.join(os.path.dirname(setup), "workspace")


WS = _workspace()
R = os.path.join(WS, "reports")

BUILDS = [
    # name, report, build dir, arch
    ("upstream X64", "std-x64", "OvmfX64/RELEASE_GCC", "X64"),
    ("TUI X64", "tui-x64", "SetupOvmfX64TUI/RELEASE_GCC", "X64"),
    ("GUI X64", "gui-x64", "SetupOvmfX64GUI/RELEASE_GCC", "X64"),
    ("upstream AArch64", "std-aa64", "ArmVirtQemu-AArch64/RELEASE_GCC", "AARCH64"),
    ("TUI AArch64", "tui-aa64", "SetupArmvirtAarch64TUI/RELEASE_GCC", "AARCH64"),
    ("GUI AArch64", "gui-aa64", "SetupArmvirtAarch64GUI/RELEASE_GCC", "AARCH64"),
]

UPSTREAM_MODS = ["SetupBrowser", "DisplayEngine", "UiApp", "BootManagerMenuApp"]
OUR_MODS = ["FormBrowserDxe", "SetupApp", "BootMenuApp", "BootTriggerDxe", "VirtualKeyboardDxe"]


def fvs(report):
    out = {}
    txt = open(report, encoding="utf-8", errors="replace").read()
    for m in re.finditer(r"^Size:\s+0x([0-9A-F]+).*\n^Fv Name:\s+(\S+) \(([\d.]+)% Full\)\n^Occupied Size:\s+0x([0-9A-F]+).*\n^Free Size:\s+0x([0-9A-F]+)",
                         txt, flags=re.M):
        size, name, pct, occ, free = m.groups()
        out.setdefault(name, (int(size, 16), int(occ, 16), int(free, 16)))
    fd = re.search(r"^FD Name:.*\n^Base Address:.*\n^Size:\s+0x([0-9A-F]+)", txt, flags=re.M)
    libs = set(re.findall(r"\b(TuiLib|GuiLib|GuiFontLib\w*|SetupUiTuiLib|SetupUiGuiLib|SetupLangLib\w*)\b", txt))
    return out, (int(fd.group(1), 16) if fd else 0), libs


def kib(n):
    return "%.1f" % (n / 1024.0)


def main():
    rows = []
    for name, rep, bdir, arch in BUILDS:
        path = os.path.join(R, rep + ".txt")
        if not os.path.exists(path):
            continue
        fv, fd, libs = fvs(path)
        mods = {}
        for m in UPSTREAM_MODS + OUR_MODS:
            p = os.path.join(WS, "Build", bdir, arch, m + ".efi")
            if os.path.exists(p):
                mods[m] = os.path.getsize(p)
        rows.append((name, fv, fd, mods, libs))

    print("### FV usage (KiB)\n")
    print("| build | FD size | DXEFV occupied (uncompressed) | compressed main FV occupied | compressed main FV free |")
    print("| --- | --- | --- | --- | --- |")
    for name, fv, fd, mods, libs in rows:
        dxe = fv.get("DXEFV") or fv.get("FVMAIN")
        cmp_ = fv.get("FVMAIN_COMPACT") or fv.get("FVMAIN_COMPACT")
        print("| %s | %s | %s | %s | %s |" % (name, kib(fd),
              kib(dxe[1]) if dxe else "-", kib(cmp_[1]) if cmp_ else "-", kib(cmp_[2]) if cmp_ else "-"))

    print("\n### Setup-related modules (PE/COFF, KiB, uncompressed)\n")
    allm = UPSTREAM_MODS + OUR_MODS
    print("| build | " + " | ".join(allm) + " | total |")
    print("| --- | " + " | ".join("---" for _ in allm) + " | --- |")
    for name, fv, fd, mods, libs in rows:
        cells = [kib(mods[m]) if m in mods else "-" for m in allm]
        print("| %s | %s | %s |" % (name, " | ".join(cells), kib(sum(mods.values()))))

    print("\n### UI libraries linked (from the build report)\n")
    for name, fv, fd, mods, libs in rows:
        print("- %s: %s" % (name, ", ".join(sorted(libs)) if libs else "(none of TuiLib/GuiLib)"))


if __name__ == "__main__":
    sys.exit(main())
