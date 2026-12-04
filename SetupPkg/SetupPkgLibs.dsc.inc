## @file
#  Library mappings for SetupPkg. Include from a platform DSC.
#
#  Build-time selection:
#    -D SETUP_UI=TUI    PC: TuiPkg (default)
#    -D SETUP_UI=GUI    Tablet: GuiPkg (+ VirtualKeyboardPkg modules in the FDF)
#    -D SETUP_LANG=EN   English only (default)
#    -D SETUP_LANG=EN_JA English and Japanese
#
#  Copyright (c) 2026, edk2-setup contributors.
#  SPDX-License-Identifier: BSD-2-Clause-Patent
##

!ifndef SETUP_UI
  DEFINE SETUP_UI = TUI
!endif
!ifndef SETUP_LANG
  DEFINE SETUP_LANG = EN
!endif

[LibraryClasses]
!if $(SETUP_UI) == GUI
  GuiLib|GuiPkg/Library/GuiLib/GuiLib.inf
  SetupUiLib|SetupPkg/Library/SetupUiGuiLib/SetupUiGuiLib.inf
!else
  TuiLib|TuiPkg/Library/TuiLib/TuiLib.inf
  SetupUiLib|SetupPkg/Library/SetupUiTuiLib/SetupUiTuiLib.inf
!endif
!if $(SETUP_LANG) == EN_JA
  SetupLangLib|SetupPkg/Library/SetupLangLib/SetupLangLibEnJa.inf
!else
  SetupLangLib|SetupPkg/Library/SetupLangLib/SetupLangLibEn.inf
!endif
  BootTriggerPlatformLib|SetupPkg/Library/BootTriggerPlatformLibNull/BootTriggerPlatformLibNull.inf
