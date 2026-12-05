#!/usr/bin/env python3
"""Generate a platform DSC/FDF that integrates SetupPkg into an upstream
EDK II platform without modifying upstream files.

The upstream platform description is read, the reference Setup modules
(SetupBrowserDxe, DisplayEngineDxe, UiApp, BootManagerMenuApp) are removed,
the SetupPkg modules are added and the result is written under
$WORKSPACE/Generated/<Pkg>/ (that directory is on PACKAGES_PATH).

usage: gen_platform.py --edk2 <src> --out <Generated dir> --platform ovmf-x64|ovmf-ia32|armvirt-aarch64
                       --ui TUI|GUI [--lang EN|EN_JA] [--test]
"""
import argparse
import os
import re
import sys

PLATFORMS = {
    # name: (dsc, fdf, arch, components section)
    "ovmf-x64": ("OvmfPkg/OvmfPkgX64.dsc", "OvmfPkg/OvmfPkgX64.fdf", "X64"),
    # Upstream no longer ships a pure IA32 OVMF; IA32 PEI + X64 DXE remains.
    "ovmf-ia32x64": ("OvmfPkg/OvmfPkgIa32X64.dsc", "OvmfPkg/OvmfPkgIa32X64.fdf", "X64"),
    "armvirt-aarch64": ("ArmVirtPkg/ArmVirtQemu.dsc", "ArmVirtPkg/ArmVirtQemu.fdf", "AARCH64"),
}

REMOVE = [
    "MdeModulePkg/Universal/SetupBrowserDxe/SetupBrowserDxe.inf",
    "MdeModulePkg/Universal/DisplayEngineDxe/DisplayEngineDxe.inf",
    "MdeModulePkg/Application/UiApp/UiApp.inf",
    "MdeModulePkg/Application/BootManagerMenuApp/BootManagerMenuApp.inf",
    # The platform logo becomes the NutriaBoot logo (SetupPkg/Logo).
    "MdeModulePkg/Logo/LogoDxe.inf",
]

# --csm (edk2-csm / CsmPkg): legacy BIOS boot through SeaBIOS as CSM16.
# The CSM needs the 8254 PIT / 8259 PIC timer and a VBE-based GOP (BiosVideo)
# instead of the local APIC timer and the QEMU video driver.
CSM_REMOVE = [
    "OvmfPkg/LocalApicTimerDxe/LocalApicTimerDxe.inf",
    "OvmfPkg/QemuVideoDxe/QemuVideoDxe.inf",
]
CSM_DXE = [
    "CsmPkg/8259InterruptControllerDxe/8259.inf",
    "CsmPkg/8254TimerDxe/8254Timer.inf",
    "CsmPkg/LegacyBiosDxe/LegacyBiosDxe.inf",
    "CsmPkg/BiosVideoDxe/VideoDxe.inf",
    "MdeModulePkg/Universal/MemoryTest/NullMemoryTestDxe/NullMemoryTestDxe.inf",
]
CSM_BDS_LIBS = [
    "NULL|CsmPkg/Library/CsmSupportLibQemu/CsmSupportLib.inf",
    "NULL|CsmPkg/Library/LegacyBootManagerLib/LegacyBootManagerLib.inf",
]

SETUP_APP_FILE_GUID ="462CAA21-7614-4503-836E-8AB6F4662331"
BOOT_MENU_APP_GUID = "9f2a61c4-d83b-4e05-a7c6-1b48e0f3d27a"
SETUP_TEST_FORMSET_GUID = "3c1f9e27-8d45-4b06-a972-5e0dc3186fb4"


def guid_bytes(g):
    p = g.split("-")
    d1, d2, d3 = int(p[0], 16), int(p[1], 16), int(p[2], 16)
    rest = bytes.fromhex(p[3] + p[4])
    b = d1.to_bytes(4, "little") + d2.to_bytes(2, "little") + d3.to_bytes(2, "little") + rest
    return "{ " + ", ".join("0x%02x" % x for x in b) + " }"


def strip_component(lines, inf):
    """Remove a component line (and its { ... } block) from DSC lines."""
    out, skip, depth = [], False, 0
    for ln in lines:
        s = ln.strip()
        if not skip and s.startswith(inf):
            if s.endswith("{"):
                skip, depth = True, 1
            continue
        if skip:
            depth += s.count("{") - s.count("}")
            if depth <= 0:
                skip = False
            continue
        out.append(ln)
    return out


def resolve(edk2, extra_roots, rel):
    for root in [edk2] + extra_roots:
        p = os.path.join(root, rel)
        if os.path.exists(p):
            return p
    raise FileNotFoundError(rel)


def process_includes(text, edk2, roots, out_dir, pkg, handler, seen, base_dir=""):
    """Rewrite !include paths so they work from the generated location
    (package-relative), and copy-and-transform included files that mention
    removed modules. base_dir is the package-relative directory of the file
    being processed (includes may be relative to it)."""
    def repl(m):
        rel = m.group(2).strip()
        if "$(" in rel:
            return m.group(0)
        resolved = None
        for cand in ([base_dir + "/" + rel] if base_dir else []) + [rel]:
            try:
                src = resolve(edk2, roots, cand)
                resolved = cand
                break
            except FileNotFoundError:
                continue
        if resolved is None:
            return m.group(0)
        body = open(src, encoding="utf-8", errors="replace").read()
        if not any(r in body for r in REMOVE):
            return m.group(1) + resolved
        if resolved not in seen:
            seen.add(resolved)
            body = process_includes(body, edk2, roots, out_dir, pkg, handler, seen, os.path.dirname(resolved))
            body = handler(body, include=True)
            os.makedirs(os.path.join(out_dir, pkg, "Inc"), exist_ok=True)
            open(os.path.join(out_dir, pkg, "Inc", resolved.replace("/", "_")), "w", encoding="utf-8", newline="\n").write(body)
        return m.group(1) + pkg + "/Inc/" + resolved.replace("/", "_")
    return re.sub(r"^(\s*!include\s+)(\S+)", repl, text, flags=re.M)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--edk2", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--platform", required=True, choices=sorted(PLATFORMS))
    ap.add_argument("--ui", default="TUI", choices=["TUI", "GUI"])
    ap.add_argument("--lang", default="EN", choices=["EN", "EN_JA"])
    ap.add_argument("--rotation", type=int, default=0, choices=[0, 90, 180, 270],
                    help="GUI screen rotation (clockwise) for Setup, Boot Menu and the on-screen keyboard")
    ap.add_argument("--test", action="store_true", help="add DriverSampleDxe and QEMU trigger buttons")
    ap.add_argument("--hwinfo", action="store_true",
                    help="Main shows the hardware (processor, memory, board, BIOS)")
    ap.add_argument("--hwmon", action="store_true",
                    help="Main shows a live hardware monitor (temperature, memory in use, sensors)")
    ap.add_argument("--csm", action="store_true",
                    help="legacy BIOS boot (CsmPkg from edk2-csm; x86 OVMF only)")
    ap.add_argument("--roots", default="", help="extra package roots (colon separated)")
    a = ap.parse_args()
    if a.csm:
        if not a.platform.startswith("ovmf-"):
            sys.exit("gen_platform: --csm is for the x86 OVMF platforms only")
        REMOVE.extend(CSM_REMOVE)

    dsc_rel, fdf_rel, arch = PLATFORMS[a.platform]
    roots = [r for r in a.roots.split(":") if r]
    name = "Setup" + a.platform.replace("-", "_").title().replace("_", "") + a.ui + ("Csm" if a.csm else "")
    pkg = "SetupPlatform"
    out_pkg = os.path.join(a.out, pkg)
    os.makedirs(out_pkg, exist_ok=True)
    seen = set()

    setup_inf = "SetupPkg/SetupApp/SetupAppEnJa.inf" if a.lang == "EN_JA" else "SetupPkg/SetupApp/SetupApp.inf"

    def dsc_handler(text, include=False):
        lines = text.splitlines()
        for inf in REMOVE:
            lines = strip_component(lines, inf)
        text = "\n".join(lines) + "\n"
        text = re.sub(r"(PcdBootManagerMenuFile\s*\|\s*)\{[^}]*\}", r"\g<1>" + guid_bytes(BOOT_MENU_APP_GUID), text)
        return text

    def fdf_handler(text, include=False):
        lines = [ln for ln in text.splitlines() if not any(ln.strip().startswith("INF") and r in ln for r in REMOVE)]
        return "\n".join(lines) + "\n"

    # ---- DSC
    dsc = open(os.path.join(a.edk2, dsc_rel), encoding="utf-8", errors="replace").read()
    dsc = process_includes(dsc, a.edk2, roots, a.out, pkg, dsc_handler, seen, os.path.dirname(dsc_rel))
    dsc = dsc_handler(dsc)
    if a.csm:
        # Legacy option ROMs need their BARs below 4 GiB.
        dsc = re.sub(r"(PcdPciMmio64Size\s*\|\s*)0x[0-9A-Fa-f]+", r"\g<1>0x0", dsc)
        # The CSM platform support and the legacy boot options live in BdsDxe.
        m = re.search(r"^(\s*)MdeModulePkg/Universal/BdsDxe/BdsDxe\.inf\s*\{[^}]*?<LibraryClasses>[ \t]*\n",
                      dsc, flags=re.M | re.S)
        if not m:
            sys.exit("gen_platform: BdsDxe has no <LibraryClasses> block in %s" % dsc_rel)
        dsc = dsc[:m.end()] + "".join(m.group(1) + "    " + lib + "\n" for lib in CSM_BDS_LIBS) + dsc[m.end():]
    dsc = re.sub(r"(PLATFORM_NAME\s*=\s*)\S+", r"\g<1>" + name, dsc, count=1)
    dsc = re.sub(r"(OUTPUT_DIRECTORY\s*=\s*)\S+", r"\g<1>Build/" + name, dsc, count=1)
    dsc = re.sub(r"(FLASH_DEFINITION\s*=\s*)\S+", r"\g<1>" + pkg + "/" + name + ".fdf", dsc, count=1)
    dsc = re.sub(r"(\[Defines\][^\n]*\n)", r"\1  DEFINE SETUP_UI   = %s\n  DEFINE SETUP_LANG = %s\n  DEFINE SETUP_UI_TEST = %s\n"
                 % (a.ui, a.lang, "TRUE" if a.test else "FALSE"), dsc, count=1)
    have_vk = any(os.path.exists(os.path.join(r, "VirtualKeyboardPkg", "VirtualKeyboardDxe", "VirtualKeyboardDxe.inf"))
                  for r in roots)
    use_vk = a.ui == "GUI" and have_vk

    trigger_lib = ("SetupPkg/Library/BootTriggerPlatformLibQemu/BootTriggerPlatformLibQemu.inf" if a.test
                   else "SetupPkg/Library/BootTriggerPlatformLibNull/BootTriggerPlatformLibNull.inf")
    tail = []
    tail.append("\n#\n# ---- SetupPkg integration (generated by edk2-setup/scripts/gen_platform.py)\n#")
    tail.append("!include SetupPkg/SetupPkgLibs.dsc.inc")
    if use_vk:
        tail.append("!include VirtualKeyboardPkg/VirtualKeyboardPkgLibs.dsc.inc")
    # Boot screen: BootLogoLib of SetupPkg in place of the EDK II one (more
    # specific than the platform's generic BootLogoLib line).
    tail.append("\n[LibraryClasses.common.DXE_DRIVER]")
    tail.append("  BootLogoLib|SetupPkg/Library/BootScreenLib/BootScreenLib%s.inf" % ("Gui" if a.ui == "GUI" else "Tui"))
    tail.append("\n[PcdsFixedAtBuild]")
    tail.append('  gSetupPkgTokenSpaceGuid.PcdSetupAppBootDescription|L"EFI Firmware Setup"')
    if a.rotation:
        tail.append("  gGuiPkgTokenSpaceGuid.PcdGuiRotation|%d" % a.rotation)
    if a.hwinfo:
        tail.append("\n[PcdsFeatureFlag]")
        tail.append("  gSetupPkgTokenSpaceGuid.PcdSetupHwInfo|TRUE")
        tail.append("\n[PcdsFixedAtBuild]")
    if a.lang == "EN_JA":
        tail.append('  gEfiMdePkgTokenSpaceGuid.PcdUefiVariableDefaultPlatformLangCodes|"en-US;ja-JP"')
        tail.append('  gEfiMdePkgTokenSpaceGuid.PcdUefiVariableDefaultLangCodes|"engjpn"')
    if a.test:
        # Button BIT0 (e.g. volume down) -> Boot Menu, BIT1 (volume up) -> Setup,
        # touch on the boot screen -> Boot Menu (tablet builds).
        tail.append("  gSetupPkgTokenSpaceGuid.PcdBootTriggerMap|{ 0x01,0,0,0, 0x02,0,0,0, 0x02,0,0,0, 0x01,0,0,0, 0x00,0,0,0x80, 0x02,0,0,0 }")
        # The test formset becomes an extra top-level tab (PcdSetupFormSetOrder).
        tail.append("  gSetupPkgTokenSpaceGuid.PcdSetupFormSetOrder|" + guid_bytes(SETUP_TEST_FORMSET_GUID))
        if a.ui == "GUI":
            tail.append("  gSetupPkgTokenSpaceGuid.PcdBootTriggerTouchWindowMs|3000")
            # The QEMU trigger buttons stand for a tablet's volume keys (BIT0, BIT1).
            tail.append('  gSetupPkgTokenSpaceGuid.PcdBootTriggerButtonNames|L"Vol -;Vol +"')
    tail.append("\n[Components.%s]" % arch)
    tail.append("  SetupPkg/FormBrowserDxe/FormBrowserDxe.inf")
    tail.append("  SetupPkg/Logo/LogoDxe.inf")
    # With --csm, the applications that boot an option also need the legacy
    # boot support (each module has its own UefiBootManagerLib instance).
    app_libs = "    <LibraryClasses>\n      NULL|CsmPkg/Library/LegacyBootManagerLib/LegacyBootManagerLib.inf\n" if a.csm else ""
    tail.append("  %s {\n    <Defines>\n      FILE_GUID = %s\n%s  }" % (setup_inf, SETUP_APP_FILE_GUID, app_libs))
    tail.append("  SetupPkg/BootMenuApp/BootMenuApp.inf" + (" {\n%s  }" % app_libs if a.csm else ""))
    tail.append("  SetupPkg/BootTriggerDxe/BootTriggerDxe.inf {\n    <LibraryClasses>\n      BootTriggerPlatformLib|%s\n  }" % trigger_lib)
    if use_vk:
        tail.append("  VirtualKeyboardPkg/VirtualKeyboardDxe/VirtualKeyboardDxe.inf")
    if a.csm:
        tail.extend("  " + inf for inf in CSM_DXE)
        tail.append("  CsmPkg/Csm16/Csm16.inf")
    if a.hwmon:
        tail.append("  SetupPkg/HwMonitorDxe/HwMonitorDxe.inf")
        if a.test:
            tail.append("  SetupPkg/Test/SensorTestDxe/SensorTestDxe.inf")
    if a.test:
        tail.append("  MdeModulePkg/Universal/DriverSampleDxe/DriverSampleDxe.inf")
        tail.append("  SetupPkg/Test/SetupTestDxe/SetupTestDxe.inf")
        # EFI_REGULAR_EXPRESSION_PROTOCOL for the IFR match2 test
        tail.append("  MdeModulePkg/Universal/RegularExpressionDxe/RegularExpressionDxe.inf")
    dsc = dsc.rstrip() + "\n" + "\n".join(tail) + "\n"
    open(os.path.join(out_pkg, name + ".dsc"), "w", encoding="utf-8", newline="\n").write(dsc)

    # ---- FDF
    fdf = open(os.path.join(a.edk2, fdf_rel), encoding="utf-8", errors="replace").read()
    fdf = process_includes(fdf, a.edk2, roots, a.out, pkg, fdf_handler, seen, os.path.dirname(fdf_rel))
    fdf = fdf_handler(fdf)
    infs = ["INF  SetupPkg/FormBrowserDxe/FormBrowserDxe.inf",
            "INF  SetupPkg/Logo/LogoDxe.inf",
            "INF  FILE_GUID = %s %s" % (SETUP_APP_FILE_GUID, setup_inf),
            "INF  SetupPkg/BootMenuApp/BootMenuApp.inf",
            "INF  SetupPkg/BootTriggerDxe/BootTriggerDxe.inf"]
    if use_vk:
        infs.append("INF  VirtualKeyboardPkg/VirtualKeyboardDxe/VirtualKeyboardDxe.inf")
    if a.csm:
        infs.extend("INF  " + inf for inf in CSM_DXE)
        infs.append("INF  RuleOverride=CSM CsmPkg/Csm16/Csm16.inf")
    if a.hwmon:
        infs.append("INF  SetupPkg/HwMonitorDxe/HwMonitorDxe.inf")
        if a.test:
            infs.append("INF  SetupPkg/Test/SensorTestDxe/SensorTestDxe.inf")
    if a.test:
        infs.append("INF  MdeModulePkg/Universal/DriverSampleDxe/DriverSampleDxe.inf")
        infs.append("INF  SetupPkg/Test/SetupTestDxe/SetupTestDxe.inf")
        infs.append("INF  MdeModulePkg/Universal/RegularExpressionDxe/RegularExpressionDxe.inf")
    block = "\n# SetupPkg integration (generated)\n" + "\n".join(infs) + "\n"

    # Insert into the FV that held HiiDatabase (the DXE FV), right after it.
    def insert_into(text):
        m = re.search(r"^(\s*)INF\s+MdeModulePkg/Universal/HiiDatabaseDxe/HiiDatabaseDxe.inf\s*$", text, flags=re.M)
        if not m:
            return None
        indent = m.group(1)
        blk = "\n".join(indent + ln if ln.startswith("INF") else ln for ln in block.splitlines())
        return text[:m.end()] + "\n" + blk + "\n" + text[m.end():]

    new = insert_into(fdf)
    if new is None:
        # HiiDatabase may live in an included FV description.
        for inc in sorted(os.listdir(os.path.join(out_pkg, "Inc")) if os.path.isdir(os.path.join(out_pkg, "Inc")) else []):
            p = os.path.join(out_pkg, "Inc", inc)
            t = open(p, encoding="utf-8").read()
            n = insert_into(t)
            if n is not None:
                open(p, "w", encoding="utf-8", newline="\n").write(n)
                new = fdf
                break
    if new is None:
        sys.exit("gen_platform: cannot find the DXE FV (HiiDatabaseDxe) in %s" % fdf_rel)
    if a.csm:
        new = new.rstrip() + ("\n\n[Rule.Common.USER_DEFINED.CSM]\n"
                              "  FILE FREEFORM = $(NAMED_GUID) {\n"
                              "    RAW BIN                |.bin\n"
                              "  }\n")
    open(os.path.join(out_pkg, name + ".fdf"), "w", encoding="utf-8", newline="\n").write(new)
    print(pkg + "/" + name + ".dsc")


if __name__ == "__main__":
    main()
