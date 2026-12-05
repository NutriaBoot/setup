/** @file
  GUIDs and shared definitions of SetupPkg.

  Copyright (c) 2026, edk2-setup contributors.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#ifndef SETUP_PKG_GUIDS_H_
#define SETUP_PKG_GUIDS_H_

///
/// Formset class GUID of a "root" formset: its first form holds one goto per
/// top-level category; the browser shows those gotos as tabs.
///
#define SETUP_ROOT_FORMSET_CLASS_GUID \
  { 0x2a9e6c81, 0x5d04, 0x4f3b, { 0x8e, 0x77, 0xc1, 0x0b, 0x39, 0xd2, 0x6a, 0x5f } }

///
/// Formset of the Setup front end (Main / Advanced / Boot / Exit).
///
#define SETUP_APP_FORMSET_GUID \
  { 0x0d3e5b72, 0x9a18, 0x4c61, { 0xb4, 0x2f, 0x7e, 0x95, 0x13, 0xa8, 0xc0, 0x46 } }

///
/// File GUID under which the Setup front end is placed in the firmware
/// volume. The EDK II UiApp GUID is reused so platform boot managers that
/// register "UiApp" find the replacement without changes.
///
#define SETUP_APP_FILE_GUID \
  { 0x462CAA21, 0x7614, 0x4503, { 0x83, 0x6E, 0x8A, 0xB6, 0xF4, 0x66, 0x23, 0x31 } }

///
/// Event group signalled when a Setup UI (setup, boot menu, form browser)
/// takes the screen and the pointer. Boot-time touch triggers stop reading
/// the pointer then, so the UI gets every touch.
///
#define SETUP_UI_OPENED_EVENT_GUID   { 0x4f6c0b37, 0x91de, 0x4a28, { 0xb5, 0x63, 0x2e, 0x97, 0x0d, 0xc4, 0x18, 0xa6 } }

extern EFI_GUID  gSetupRootFormSetClassGuid;
extern EFI_GUID  gSetupAppFormSetGuid;
extern EFI_GUID  gSetupAppFileGuid;
extern EFI_GUID  gSetupUiOpenedEventGuid;

#endif
