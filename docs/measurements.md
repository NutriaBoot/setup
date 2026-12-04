# M10 measurements (RELEASE, GCC 13, edk2-stable202611)

Measured 2026-12-05 with `scripts/measure.sh` + `scripts/size_report.py`
(size) and `tests/m10_ram.py` (RAM). "upstream" is the unmodified OVMF /
ArmVirtQemu platform with SetupBrowserDxe + DisplayEngineDxe + UiApp +
BootManagerMenuApp. TUI/GUI are the derived platforms from
`scripts/build-platform.sh <plat> <TUI|GUI> RELEASE` (SETUP_LANG=EN).

## Flash (KiB)

| build | FD size | DXEFV occupied (uncompressed) | compressed main FV occupied | compressed main FV free |
| --- | --- | --- | --- | --- |
| upstream X64 | 4096.0 | 4636.8 | 1090.6 | 2269.4 |
| TUI X64 | 4096.0 | 4536.7 | 1058.1 | 2301.9 |
| GUI X64 | 4096.0 | 4668.9 | 1081.3 | 2278.7 |
| upstream AArch64 | 3072.0 | 5714.1 | 940.2 | 2127.8 |
| TUI AArch64 | 3072.0 | 5622.0 | 910.3 | 2157.7 |
| GUI AArch64 | 3072.0 | 5758.1 | 933.5 | 2134.5 |

Compressed main FV vs upstream: TUI -32.5 KiB (X64) / -29.9 KiB (AArch64);
GUI (incl. on-screen keyboard and fonts) -9.3 KiB / -6.7 KiB.

## Setup-related modules (PE/COFF, KiB, uncompressed)

| build | SetupBrowser | DisplayEngine | UiApp | BootManagerMenuApp | FormBrowserDxe | SetupApp | BootMenuApp | BootTriggerDxe | VirtualKeyboardDxe | total |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| upstream X64 | 84.0 | 72.0 | 128.0 | 56.0 | - | - | - | - | - | 340.0 |
| TUI X64 | - | - | - | - | 88.0 | 60.0 | 60.0 | 32.0 | - | 240.0 |
| GUI X64 | - | - | - | - | 132.0 | 60.0 | 112.0 | 32.0 | 36.0 | 372.0 |
| upstream AArch64 | 80.0 | 72.0 | 120.0 | 56.0 | - | - | - | - | - | 328.0 |
| TUI AArch64 | - | - | - | - | 80.0 | 60.0 | 60.0 | 36.0 | - | 236.0 |
| GUI AArch64 | - | - | - | - | 128.0 | 60.0 | 112.0 | 36.0 | 36.0 | 372.0 |

TuiLib / GuiLib are static libraries linked into both FormBrowserDxe and
BootMenuApp (duplicated code; a shared protocol would save about the size of
one copy).

## UI exclusivity (libraries linked, from the build report)

- upstream: none of TuiLib/GuiLib
- TUI: SetupLangLib(En), SetupUiTuiLib, TuiLib — no GuiLib, no fonts, no keyboard
- GUI: GuiFontLib(Latin), GuiLib, SetupLangLib(En), SetupUiGuiLib — no TuiLib

## RAM at the UEFI Shell (X64, 512 MiB, `memmap`, pages of 4 KiB)

| build | BS_Code | BS_Data | RT_Code | RT_Data | Available |
| --- | --- | --- | --- | --- | --- |
| upstream | 655 | 9946 | 256 | 389 | 118852 |
| TUI | 646 | 9914 | 256 | 389 | 118893 |
| GUI | 666 | 10351 | 256 | 389 | 118436 |

Runtime memory is identical (the Setup modules are boot-service only).
GUI keeps +405 BS_Data pages (1.6 MiB) for the touch/keyboard drivers.

## RAM of a Setup session (DEBUG, `FBMEM session pages=` log)

| UI | pages | MiB |
| --- | --- | --- |
| TUI (serial + GOP text) | 56 | 0.2 |
| GUI 1280x800 | 3045 | 11.9 (back + front 32-bit surfaces 7.8 MiB, rest widgets/fonts) |

## Notes

- Japanese (SETUP_LANG=EN_JA) adds the generated glyphs: TUI console font
  7.8 KB (177 wide glyphs), GUI font ~118 KB (291 characters, 3 sizes).
- IA32: all packages compile for IA32; upstream has no pure-IA32 OVMF that
  boots a 32-bit DXE with these drivers, so runtime tests use X64/AArch64.
