# NutriaBoot Setup (SetupPkg)

Generic UEFI Setup Utility for upstream EDK II: an independent HII Form
Browser, Setup front end, Boot Menu and boot triggers. Integrated as an
external package through `PACKAGES_PATH`; **upstream EDK II is not modified**
(not even platform files: a derived platform DSC/FDF is generated).

| Build | UI | Extra |
| --- | --- | --- |
| `SETUP_UI=TUI` (PC) | [NutriaBoot/tui](https://github.com/NutriaBoot/tui) `TuiPkg`: Aptio-like text UI, keyboard only, works on serial consoles | — |
| `SETUP_UI=GUI` (Tablet) | [NutriaBoot/gui](https://github.com/NutriaBoot/gui) `GuiPkg`: Surface-like touch UI | [NutriaBoot/vkbd](https://github.com/NutriaBoot/vkbd) |

Only the selected UI (code, libraries, fonts) is linked in.
`SETUP_LANG=EN` or `EN_JA` selects the UI languages (one UNI file per language).

## Components

| Path | What |
| --- | --- |
| `SetupPkg/FormBrowserDxe` | Independent Form Browser. Produces `EFI_FORM_BROWSER2_PROTOCOL` (SendForm, BrowserCallback), `EFI_HII_POPUP_PROTOCOL` and the EDK II browser extension protocols. Replaces SetupBrowserDxe + DisplayEngineDxe; does not need `EDKII_FORM_DISPLAY_ENGINE_PROTOCOL`. |
| `SetupPkg/Include/Library/SetupUiLib.h` | Boundary between engine (HII semantics) and UI (rendering only) |
| `SetupPkg/Library/SetupUiTuiLib`, `SetupUiGuiLib` | The two UI instances |
| `SetupPkg/Library/SetupLangLib` | Localized UI strings (`Lang/<lang>.uni`); EN_JA also registers Japanese console glyphs |
| `SetupPkg/SetupApp` | Setup front end (replaces UiApp): Main (system info, date/time, language), Advanced (every platform-setup formset), Boot (BootOrder, timeout, boot once), Save & Exit |
| `SetupPkg/BootMenuApp` | One-time boot menu (replaces BootManagerMenuApp); BootOrder is never changed |
| `SetupPkg/BootTriggerDxe` | Setup/Boot Menu keys (Key####, default F2/F12) and platform buttons / boot-screen touch as triggers (`BootTriggerPlatformLib`, `PcdBootTriggerMap`) |
| `SetupPkg/HwMonitorDxe` | Optional live hardware monitor on Main (`SETUP_MONITOR_PROTOCOL`): CPU temperature (Intel DTS / AMD Zen), CPU clock (APERF/MPERF), memory in use, uptime, board sensors |
| `SetupPkg/Include/Protocol/SetupMonitor.h` | Monitor protocol, and `SETUP_SENSOR_PROTOCOL`: the plug-in point for board sensors (fans, voltages, temperatures from a Super I/O or EC) |
| `SetupPkg/Test/SetupTestDxe` | HII test driver used by the acceptance tests |
| `SetupPkg/Test/SensorTestDxe` | Test sensors for the monitor (QEMU has none) |
| `scripts/` | build, platform generation, QEMU harness, measurements |
| `tests/` | QEMU acceptance tests |

### Form Browser coverage

IFR: formset/form/form-map, goto (REF1-5, other formsets, device path),
subtitle, text, action, reset button, checkbox, oneof, numeric (incl. EDK II
bit fields), string, password (driver callback protocol), orderedlist, date,
time; suppressif, grayoutif, disableif, default (constant, expression,
option/checkbox flags, callback), value, read/write, rule, inconsistentif,
nosubmitif, warningif, refresh; varstore (buffer), efivarstore, name/value,
and the pre-UEFI 2.3.1 EFI variable storage (one variable per question).
Expressions: every IFR expression opcode - constants, question references
(questionref 1/2/3 incl. device path and formset GUID forms), equality lists,
logic, comparison, arithmetic, bitwise, conditional, map, string ops
(catenate, mid, find, token, span, length, to-lower/upper/string/uint/
boolean), match (wildcards) and match2 (EFI_REGULAR_EXPRESSION_PROTOCOL),
get/set on any varstore or the real time clock, rule-ref, security.
Operand order and Undefined results follow the EDK II reference browser.

An expression that cannot be evaluated (e.g. map without a matching entry,
match2 without a regular expression driver) leaves the question read-only
and marked; it is never saved by guess. A formset with parse errors is never
saved.

Saving reports each storage that failed; the others are still saved.

## Build (Linux)

Requirements (Ubuntu / Debian names): `build-essential uuid-dev nasm acpica-tools
python3 git`, and `gcc-aarch64-linux-gnu` for AArch64. Windows: use WSL.

```sh
# The scripts expect these four folders side by side.
git clone --recursive https://github.com/NutriaBoot/setup edk2-setup
git clone https://github.com/NutriaBoot/tui edk2-tui
git clone https://github.com/NutriaBoot/gui edk2-gui
git clone https://github.com/NutriaBoot/vkbd edk2-virtual-keyboard
cd edk2-setup
scripts/build-platform.sh ovmf-x64 TUI DEBUG                # PC
scripts/build-platform.sh ovmf-x64 GUI DEBUG --lang EN_JA   # tablet
scripts/build-platform.sh ovmf-x64 GUI DEBUG --rotation 90  # portrait panel
scripts/build-platform.sh armvirt-aarch64 TUI DEBUG
```

Upstream EDK II is the `edk2` submodule, pinned to edk2-stable202611; the
first build also builds its BaseTools. Output goes to `../workspace`
(`$EDK2_UI_WORKSPACE` overrides it; under WSL with the sources on a Windows
drive, `~/.cache/edk2-ui-ws` is used because `/mnt/...` is slow), e.g.
`workspace/Build/SetupOvmfX64TUI/DEBUG_GCC/FV/OVMF.fd`.

`--test` adds DriverSample, SetupTestDxe and QEMU trigger buttons.

Optional, both UIs:

| Option | Main shows |
| --- | --- |
| `--hwinfo` (`PcdSetupHwInfo`) | processor ("2 × name" with two sockets), cores / threads, speed, memory size / type / speed, memory slots, system, motherboard, BIOS version (SMBIOS, CPUID, MP services) |
| `--hwmon` (adds `HwMonitorDxe`) | a live monitor, updated every `PcdSetupMonitorIntervalMs` (1 s): GUI tiles with value and graph, TUI lines with a meter. Items appear only when the hardware reports them. With several processor packages, one temperature per package (read on a processor of that package through MP services; AMD: hottest die of the package). |

Fan speeds, voltages and board temperatures depend on the board's Super I/O
or EC. A platform driver reports them by installing a `SETUP_SENSOR_PROTOCOL`
(`Read` returns name, kind, value, gauge range and warning limits); every
instance is shown. Any form can place the monitor with a GUID opcode of
`SETUP_IFR_MONITOR_GUID`; SetupApp puts it at the top of Main.

## Tests (QEMU)

The tests drive QEMU (`qemu-system-x86_64` / `qemu-system-aarch64` in `PATH`)
with Python 3 (`pip install pillow` for the GUI tests). They take a firmware
directory: build with `--test`, then copy the images there with
`scripts/collect-fw.sh`.

```sh
scripts/build-platform.sh ovmf-x64 TUI DEBUG --test
scripts/collect-fw.sh ovmf-x64 TUI DEBUG        # -> out/fw/ovmf-x64-tui-debug
python3 tests/m3_form_browser.py out/fw/ovmf-x64-tui-debug
```

Upstream OVMF for `m0_boot.py`: `scripts/build.sh OvmfPkg/OvmfPkgX64.dsc X64 DEBUG`,
then `scripts/collect-fw.sh --upstream OvmfX64 X64 DEBUG ovmf-x64`.


| Test | Milestone |
| --- | --- |
| `tests/m0_boot.py` | upstream OVMF unmodified boots |
| `edk2-tui/tests/m2_tui_sample.py` | TuiPkg sample, keyboard only |
| `tests/m3_form_browser.py` | edit, validate, save, reboot, discard |
| `tests/m4_boot_menu.py` | F12 menu, boot once (BootOrder unchanged), Setup round trip, BootOrder edit |
| `edk2-gui/tests/m5_gui_sample.py`, `tests/m5_setup_gui.py` | GUI by touch only |
| `tests/m5_gui_keyboard.py` | GUI by keyboard only, no pointer device (desktop): Boot Menu, Setup edits, save prompt |
| `edk2-virtual-keyboard/tests/m6_vk.py` | on-screen keyboard in the UEFI Shell |
| `tests/m7_tablet.py` | buttons / touch open Boot Menu and Setup; strings and passwords with the on-screen keyboard |
| `tests/m8_hii.py` | HII compatibility (callbacks, password, dynamic forms, varstores, save failure, defaults, DriverSample) |
| `tests/m8_expr.py` | map, match, match2, token, span, get, set, questionref3 (GUID / device path), pre-2.3.1 EFI variable storage |
| `tests/m9_arch.py` | AArch64 (ArmVirtQemu) |
| `tests/m11_hwmon.py` | `--hwinfo --hwmon`: hardware rows and the live monitor (test sensors) update without input, TUI and GUI |
| `tests/lang_check.py`, `tests/lang_check_gui.py` | Main > Language switches the UI to Japanese (EN_JA builds) |
| `scripts/measure.sh` + `scripts/size_report.py`, `tests/m10_ram.py` | RELEASE size and RAM; results in [docs/measurements.md](docs/measurements.md) |

## License

BSD-2-Clause-Patent. See `License.txt`.
