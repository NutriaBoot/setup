# M10 measurements (RELEASE, GCC 13, edk2-stable202611)

Measured 2026-12-05 (after full IFR expression coverage) with `scripts/measure.sh` + `scripts/size_report.py`
(size) and `tests/m10_ram.py` (RAM). "upstream" is the unmodified OVMF /
ArmVirtQemu platform with SetupBrowserDxe + DisplayEngineDxe + UiApp +
BootManagerMenuApp. TUI/GUI are the derived platforms from
`scripts/build-platform.sh <plat> <TUI|GUI> RELEASE` (SETUP_LANG=EN).

## Flash (KiB)

| build | FD size | DXEFV occupied (uncompressed) | compressed main FV occupied | compressed main FV free |
| --- | --- | --- | --- | --- |
| upstream X64 | 4096.0 | 4636.8 | 1090.6 | 2269.4 |
| TUI X64 | 4096.0 | 4544.7 | 1060.7 | 2299.3 |
| GUI X64 | 4096.0 | 4680.9 | 1085.5 | 2274.5 |
| upstream AArch64 | 3072.0 | 5714.1 | 940.2 | 2127.8 |
| TUI AArch64 | 3072.0 | 5630.0 | 912.6 | 2155.4 |
| GUI AArch64 | 3072.0 | 5766.1 | 935.7 | 2132.3 |

Compressed main FV vs upstream: TUI -29.9 KiB (X64) / -27.6 KiB (AArch64);
GUI (incl. on-screen keyboard and fonts) -5.1 KiB / -4.5 KiB.

## Setup-related modules (PE/COFF, KiB, uncompressed)

| build | SetupBrowser | DisplayEngine | UiApp | BootManagerMenuApp | FormBrowserDxe | SetupApp | BootMenuApp | BootTriggerDxe | VirtualKeyboardDxe | total |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| upstream X64 | 84.0 | 72.0 | 128.0 | 56.0 | - | - | - | - | - | 340.0 |
| TUI X64 | - | - | - | - | 96.0 | 60.0 | 60.0 | 32.0 | - | 248.0 |
| GUI X64 | - | - | - | - | 140.0 | 60.0 | 112.0 | 32.0 | 40.0 | 384.0 |
| upstream AArch64 | 80.0 | 72.0 | 120.0 | 56.0 | - | - | - | - | - | 328.0 |
| TUI AArch64 | - | - | - | - | 88.0 | 60.0 | 60.0 | 36.0 | - | 244.0 |
| GUI AArch64 | - | - | - | - | 136.0 | 60.0 | 112.0 | 36.0 | 36.0 | 380.0 |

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
| TUI | 648 | 9916 | 256 | 389 | 118889 |
| GUI | 669 | 10354 | 256 | 389 | 118430 |

Runtime memory is identical (the Setup modules are boot-service only).
GUI keeps +408 BS_Data pages (1.6 MiB) for the touch/keyboard drivers.

## RAM of a Setup session (DEBUG, `FBMEM session pages=` log)

| UI | pages | MiB |
| --- | --- | --- |
| TUI (serial + GOP text) | 56 | 0.2 |
| GUI 1280x800 | 3045 | 11.9 (back + front 32-bit surfaces 7.8 MiB, rest widgets/fonts) |

## Notes

- Japanese (SETUP_LANG=EN_JA) adds the generated glyphs: TUI console font
  7.8 KB (181 wide glyphs, BIZ UDGothic), GUI font 162 KiB (295 characters,
  3 sizes, BIZ UDPGothic incl. its Latin, uncompressed). Earlier figure
  ~118 KB was wrong: the generator had stored DejaVu's empty "missing glyph"
  box for every Japanese character (fixed 2026-12-05; Droid Sans Fallback,
  whose kanji have Chinese forms, then replaced by BIZ UD Gothic).
- IA32: all packages compile for IA32; upstream has no pure-IA32 OVMF that
  boots a 32-bit DXE with these drivers, so runtime tests use X64/AArch64.
