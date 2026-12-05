## @file
#  SetupPkg modules for the DXE firmware volume of a platform FDF.
#  Use together with SetupPkg/SetupPkgComponents.dsc.inc (same DEFINEs).
#
#  Copyright (c) 2026, edk2-setup contributors.
#  SPDX-License-Identifier: BSD-2-Clause-Patent
##

INF  SetupPkg/FormBrowserDxe/FormBrowserDxe.inf
INF  SetupPkg/Logo/LogoDxe.inf
!if $(SETUP_LANG) == EN_JA
INF  FILE_GUID = 462CAA21-7614-4503-836E-8AB6F4662331 SetupPkg/SetupApp/SetupAppEnJa.inf
!else
INF  FILE_GUID = 462CAA21-7614-4503-836E-8AB6F4662331 SetupPkg/SetupApp/SetupApp.inf
!endif
INF  SetupPkg/BootMenuApp/BootMenuApp.inf
INF  SetupPkg/BootTriggerDxe/BootTriggerDxe.inf
!if $(SETUP_HWMON) == TRUE
INF  SetupPkg/HwMonitorDxe/HwMonitorDxe.inf
!endif
