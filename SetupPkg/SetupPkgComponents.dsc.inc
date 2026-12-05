## @file
#  SetupPkg modules, PCDs and library overrides for a platform DSC.
#
#  Include after SetupPkgLibs.dsc.inc, at the end of the platform DSC:
#
#    !include SetupPkg/SetupPkgLibs.dsc.inc
#    !include SetupPkg/SetupPkgComponents.dsc.inc
#
#  and add SetupPkg/SetupPkg.fdf.inc to the DXE firmware volume of the FDF.
#  The platform must not also build MdeModulePkg SetupBrowserDxe,
#  DisplayEngineDxe, UiApp, BootManagerMenuApp or LogoDxe.
#
#  Build-time selection (in addition to those of SetupPkgLibs.dsc.inc):
#    -D SETUP_HWINFO=TRUE        Main shows processor, memory, board and BIOS
#    -D SETUP_HWMON=TRUE         Main shows a live hardware monitor
#    -D SETUP_ROTATION=90        GUI rotation in degrees (0, 90, 180, 270)
#    -D SETUP_LEGACY_BOOT=TRUE   link CsmPkg LegacyBootManagerLib into the
#                                applications that boot an option (CSM builds)
#    -D SETUP_BOOT_TRIGGER_LIB=<inf>  BootTriggerPlatformLib instance
#    -D SETUP_DXE_ARCH=X64       build the modules for this architecture only
#                                (default: all architectures of the
#                                platform; set it when PEI is IA32 and DXE
#                                is X64, or GenFds cannot pick the output)
#
#  Copyright (c) 2026, edk2-setup contributors.
#  SPDX-License-Identifier: BSD-2-Clause-Patent
##

!ifndef SETUP_HWINFO
  DEFINE SETUP_HWINFO = FALSE
!endif
!ifndef SETUP_HWMON
  DEFINE SETUP_HWMON = FALSE
!endif
!ifndef SETUP_ROTATION
  DEFINE SETUP_ROTATION = 0
!endif
!ifndef SETUP_LEGACY_BOOT
  DEFINE SETUP_LEGACY_BOOT = FALSE
!endif
!ifndef SETUP_BOOT_TRIGGER_LIB
  DEFINE SETUP_BOOT_TRIGGER_LIB = SetupPkg/Library/BootTriggerPlatformLibNull/BootTriggerPlatformLibNull.inf
!endif
!ifndef SETUP_DXE_ARCH
  DEFINE SETUP_DXE_ARCH = common
!endif

[LibraryClasses.common.DXE_DRIVER]
  # Boot screen of SetupPkg in place of the EDK II BootLogoLib.
!if $(SETUP_UI) == GUI
  BootLogoLib|SetupPkg/Library/BootScreenLib/BootScreenLibGui.inf
!else
  BootLogoLib|SetupPkg/Library/BootScreenLib/BootScreenLibTui.inf
!endif

[PcdsFixedAtBuild]
  gSetupPkgTokenSpaceGuid.PcdSetupAppBootDescription|L"EFI Firmware Setup"
  # BootMenuApp (FILE_GUID 9f2a61c4-d83b-4e05-a7c6-1b48e0f3d27a) is the boot manager menu.
  gEfiMdeModulePkgTokenSpaceGuid.PcdBootManagerMenuFile|{ 0xc4, 0x61, 0x2a, 0x9f, 0x3b, 0xd8, 0x05, 0x4e, 0xa7, 0xc6, 0x1b, 0x48, 0xe0, 0xf3, 0xd2, 0x7a }
!if $(SETUP_LANG) == EN_JA
  gEfiMdePkgTokenSpaceGuid.PcdUefiVariableDefaultPlatformLangCodes|"en-US;ja-JP"
  gEfiMdePkgTokenSpaceGuid.PcdUefiVariableDefaultLangCodes|"engjpn"
!endif
!if $(SETUP_UI) == GUI
!if $(SETUP_ROTATION) != 0
  gGuiPkgTokenSpaceGuid.PcdGuiRotation|$(SETUP_ROTATION)
!endif
!endif

!if $(SETUP_HWINFO) == TRUE
[PcdsFeatureFlag]
  gSetupPkgTokenSpaceGuid.PcdSetupHwInfo|TRUE
!endif

[Components.$(SETUP_DXE_ARCH)]
  # DEFINEs inside a section are local to it.
!if $(SETUP_LANG) == EN_JA
  DEFINE SETUP_APP_INF = SetupPkg/SetupApp/SetupAppEnJa.inf
!else
  DEFINE SETUP_APP_INF = SetupPkg/SetupApp/SetupApp.inf
!endif
  SetupPkg/FormBrowserDxe/FormBrowserDxe.inf
  SetupPkg/Logo/LogoDxe.inf
  # SetupApp takes the FILE_GUID of MdeModulePkg UiApp, so the platform boot
  # manager registers it as the firmware setup boot option.
  $(SETUP_APP_INF) {
    <Defines>
      FILE_GUID = 462CAA21-7614-4503-836E-8AB6F4662331
!if $(SETUP_LEGACY_BOOT) == TRUE
    <LibraryClasses>
      NULL|CsmPkg/Library/LegacyBootManagerLib/LegacyBootManagerLib.inf
!endif
  }
  SetupPkg/BootMenuApp/BootMenuApp.inf {
!if $(SETUP_LEGACY_BOOT) == TRUE
    <LibraryClasses>
      NULL|CsmPkg/Library/LegacyBootManagerLib/LegacyBootManagerLib.inf
!endif
  }
  SetupPkg/BootTriggerDxe/BootTriggerDxe.inf {
    <LibraryClasses>
      BootTriggerPlatformLib|$(SETUP_BOOT_TRIGGER_LIB)
  }
!if $(SETUP_HWMON) == TRUE
  SetupPkg/HwMonitorDxe/HwMonitorDxe.inf
!endif
