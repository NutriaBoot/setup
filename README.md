# NutriaBoot Setup

<img src="docs/images/logo.svg" width="96" alt="NutriaBoot logo">

NutriaBoot is a firmware setup utility for EDK II. This repository holds
SetupPkg: an HII form browser, the setup front end, a one-time boot menu and
boot triggers. The user interface comes from one of two separate packages,
chosen at build time:

- [tui](https://github.com/NutriaBoot/tui) (TuiPkg): text mode, keyboard
  only, also on serial consoles. For PCs.
- [gui](https://github.com/NutriaBoot/gui) (GuiPkg): graphics mode for touch
  screens, also usable with a mouse or a keyboard. For tablets, together with
  the on-screen keyboard in [vkbd](https://github.com/NutriaBoot/vkbd).

Upstream EDK II is not modified. The packages are added through
`PACKAGES_PATH`, and the build scripts derive a platform DSC/FDF from the
upstream one instead of editing it.

## Screenshots

Setup, text mode (TUI build) with the hardware monitor and system information on Main.

![Setup, text mode](docs/images/setup-tui.png)

Setup, touch mode (GUI build).

![Setup, touch mode](docs/images/setup-gui.png)

Setup in Japanese (`--lang EN_JA`).

![Setup in Japanese](docs/images/setup-ja.png)

Boot menu of a TUI build. Entries show the device type.

![Boot menu](docs/images/boot-menu.png)

Boot screen of a GUI build on a tablet with volume buttons.

![Boot screen](docs/images/boot-screen.png)

## Status

Tested on QEMU (OVMF X64, ArmVirtQemu AArch64). IA32 is compile-tested only.
Not yet tested on real hardware.

## Contents

    SetupPkg/FormBrowserDxe    HII form browser
    SetupPkg/SetupApp          setup front end (replaces UiApp)
    SetupPkg/BootMenuApp       one-time boot menu (replaces BootManagerMenuApp)
    SetupPkg/BootTriggerDxe    setup / boot menu hot keys, buttons, touch
    SetupPkg/HwMonitorDxe      optional live hardware monitor
    SetupPkg/Library/BootScreenLib  boot screen (replaces BootLogoLib)
    SetupPkg/Logo              NutriaBoot logo driver (replaces LogoDxe)
    SetupPkg/Library           UI back ends (TUI, GUI) and UI strings
    SetupPkg/Test              test drivers used by tests/
    scripts/                   build, platform generation, QEMU harness
    tests/                     QEMU tests

FormBrowserDxe produces `EFI_FORM_BROWSER2_PROTOCOL`, `EFI_HII_POPUP_PROTOCOL`
and the EDK II form browser extension protocols, and replaces SetupBrowserDxe
and DisplayEngineDxe. The browser and the user interface meet at
`SetupPkg/Include/Library/SetupUiLib.h`; only the selected interface is linked.

The boot menu boots the chosen entry once and does not change `BootOrder`.
Boot triggers map platform buttons and a touch on the boot screen to "open
setup", "open boot menu" or "continue boot" (`PcdBootTriggerMap`,
`BootTriggerPlatformLib`).

## Form browser coverage

All IFR statements and expressions of the UEFI specification, including
`match2` (through `EFI_REGULAR_EXPRESSION_PROTOCOL`), `get` / `set`,
`questionref3` with device path and formset GUID, EDK II bit-field varstores,
name/value storage and the per-question EFI variable storage of UEFI versions
before 2.3.1. Operand order and undefined results follow the EDK II browser.

A question whose condition or value cannot be evaluated is shown read-only
and is never saved. A formset with parse errors is never saved. When saving
fails for some storages, the browser reports which ones; the others are
saved.

## Building

Linux is required (on Windows, use WSL). On Debian or Ubuntu:

    sudo apt install build-essential uuid-dev nasm acpica-tools python3 git \
        gcc-aarch64-linux-gnu

Clone the four repositories side by side; the scripts expect these
directory names:

    git clone --recursive https://github.com/NutriaBoot/setup edk2-setup
    git clone https://github.com/NutriaBoot/tui edk2-tui
    git clone https://github.com/NutriaBoot/gui edk2-gui
    git clone https://github.com/NutriaBoot/vkbd edk2-virtual-keyboard

Build a platform:

    cd edk2-setup
    scripts/build-platform.sh ovmf-x64 TUI DEBUG
    scripts/build-platform.sh ovmf-x64 GUI DEBUG
    scripts/build-platform.sh armvirt-aarch64 TUI DEBUG

Upstream EDK II is the `edk2` submodule (edk2-stable202611). The first build
also builds the EDK II BaseTools. Output goes to `../workspace`, for example
`../workspace/Build/SetupOvmfX64TUI/DEBUG_GCC/FV/OVMF.fd`. Set
`EDK2_UI_WORKSPACE` to use another directory. Under WSL with the sources on
a Windows drive (`/mnt/...`), `~/.cache/edk2-ui-ws` is used by default,
since building on `/mnt` is slow.

Options of `build-platform.sh`:

    --lang EN | EN_JA         user interface languages (default EN)
    --rotation 0|90|180|270   screen rotation, GUI only
    --hwinfo                  show processor, memory, board and BIOS on Main
    --hwmon                   show a live hardware monitor on Main
    --csm                     legacy BIOS boot (x86 OVMF; needs edk2-csm, see below)
    --csm-sdcard              --csm, and legacy boot from SD cards / eMMC
    --test                    add the test drivers used by tests/

`--csm` uses [csm](https://github.com/NutriaBoot/csm) (CsmPkg), checked out
as `edk2-csm` next to the other repositories. The CSM16 binary (SeaBIOS,
LGPLv3) is kept there; `--csm-sdcard` rebuilds it from source.

## Using SetupPkg in a platform

`build-platform.sh` derives its platforms from upstream OVMF and ArmVirtQemu.
A platform kept in its own repository includes SetupPkg directly. Add the
SetupPkg, TuiPkg or GuiPkg directories to `PACKAGES_PATH`, define all of the
following macros in the `[Defines]` section of the platform DSC, and include
the files at the end of the DSC. The include files read these macros but
cannot supply defaults, since a DEFINE inside an included file is local to
its section. `SETUP_DXE_ARCH` is the architecture of the DXE phase.

    [Defines]
      DEFINE SETUP_UI      = TUI
      DEFINE SETUP_LANG    = EN
      DEFINE SETUP_UI_TEST = FALSE
      DEFINE SETUP_HWINFO  = TRUE
      DEFINE SETUP_HWMON   = FALSE
      DEFINE SETUP_ROTATION = 0
      DEFINE SETUP_LEGACY_BOOT = FALSE
      DEFINE SETUP_BOOT_TRIGGER_LIB = SetupPkg/Library/BootTriggerPlatformLibNull/BootTriggerPlatformLibNull.inf
      DEFINE SETUP_DXE_ARCH = X64

    !include SetupPkg/SetupPkgLibs.dsc.inc
    !include SetupPkg/SetupPkgComponents.dsc.inc

In the FDF, include the modules in the DXE firmware volume:

    !include SetupPkg/SetupPkg.fdf.inc

The platform must not build the MdeModulePkg modules SetupPkg replaces:
SetupBrowserDxe, DisplayEngineDxe, UiApp, BootManagerMenuApp and LogoDxe.
SetupApp takes the file GUID of UiApp, so the platform boot manager library
registers it as the firmware setup option. `SETUP_LEGACY_BOOT = TRUE` links
the CsmPkg legacy boot support into the applications and needs edk2-csm.

## Boot screen

The generated platform shows the NutriaBoot logo (`SetupPkg/Logo`, the
EDK II LogoDxe with its image replaced). `NutriaBoot.bmp` is rendered from
`NutriaBoot.svg` by `make_logo.py` (cairosvg and Pillow); replace both for a
product logo.

BootScreenLib replaces the EDK II BootLogoLib in the generated platform. The
platform logo is placed at 38.2% of the screen height, where Windows places
the firmware logo, and is reported for BGRT as before. The boot timeout is a
thin bar under the logo, as wide as the logo. The bottom left says what will
boot: the name of a boot option an OS registered ("Booting Windows Boot
Manager"), or the kind of device for an option the firmware created
("Booting from USB drive"). The bottom right says how to open Setup and the
boot menu: the hot keys, or, on a platform that names its buttons in
`PcdBootTriggerButtonNames`, the buttons and touch. With nothing to boot the
screen says "No bootable device found", shows no bar, and opens the boot
menu when the timeout ends. GUI builds draw the text in the GUI fonts and
follow the screen rotation; TUI builds use the console font.

## Hardware monitor

With `--hwmon`, Main shows the CPU temperature (Intel digital thermal
sensor, AMD family 17h and later), the effective CPU clock, firmware memory
in use and the time since power-on, refreshed every second
(`PcdSetupMonitorIntervalMs`). Systems with several processor packages get
one temperature per package. Items the hardware does not report are left
out.

Fan speeds, voltages and board temperatures are read by the Super I/O or
embedded controller of each board. A platform driver reports them by
installing `SETUP_SENSOR_PROTOCOL`
(`SetupPkg/Include/Protocol/SetupMonitor.h`); every reading is shown. A form
places the monitor with a GUID opcode of `SETUP_IFR_MONITOR_GUID`.

## Testing

The tests run the firmware in QEMU and drive it through the serial console,
the QEMU monitor and the debug port. They need `qemu-system-x86_64`,
`qemu-system-aarch64` and Python 3 with Pillow.

    scripts/build-platform.sh ovmf-x64 TUI DEBUG --test
    scripts/collect-fw.sh ovmf-x64 TUI DEBUG
    python3 tests/m3_form_browser.py out/fw/ovmf-x64-tui-debug

`collect-fw.sh` copies the flash images and the UEFI Shell to
`out/fw/<platform>-<ui>-<target>`, the directory every test takes as its
argument.

    tests/m0_boot.py            upstream OVMF boots (reference build)
    tests/m3_form_browser.py    edit, validate, save, discard, persistence
    tests/m4_boot_menu.py       boot menu, one-time boot, boot order
    tests/m5_setup_gui.py       GUI with touch only
    tests/m5_gui_keyboard.py    GUI with keyboard only
    tests/m7_tablet.py          buttons, touch, on-screen keyboard
    tests/m8_hii.py             callbacks, passwords, varstores, defaults
    tests/m8_expr.py            IFR expressions, legacy variable storage
    tests/m9_arch.py            AArch64
    tests/m10_ram.py            memory use
    tests/m11_hwmon.py          --hwinfo and --hwmon
    tests/m12_boot_screen.py    boot screen texts, nothing to boot
    tests/lang_check.py         language switch (TUI, EN_JA build)
    tests/lang_check_gui.py     language switch (GUI, EN_JA build)

GUI tests need a GUI build; `m0_boot.py` takes upstream OVMF, built with
`scripts/build.sh OvmfPkg/OvmfPkgX64.dsc X64 DEBUG` and copied with
`scripts/collect-fw.sh --upstream OvmfX64 X64 DEBUG ovmf-x64`.

Flash and memory sizes compared with upstream are in
[docs/measurements.md](docs/measurements.md) (`scripts/measure.sh`,
`scripts/size_report.py`).

## License

BSD-2-Clause-Patent. See [License.txt](License.txt).
