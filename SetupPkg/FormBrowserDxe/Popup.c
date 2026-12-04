/** @file
  EFI_HII_POPUP_PROTOCOL on top of SetupUiLib message boxes.

  Copyright (c) 2026, edk2-setup contributors.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include "FormBrowser.h"

STATIC
EFI_STATUS
EFIAPI
CreatePopup (
  IN  EFI_HII_POPUP_PROTOCOL  *This,
  IN  EFI_HII_POPUP_STYLE     PopupStyle,
  IN  EFI_HII_POPUP_TYPE      PopupType,
  IN  EFI_HII_HANDLE          HiiHandle,
  IN  EFI_STRING_ID           Message,
  OUT EFI_HII_POPUP_SELECTION *UserSelection OPTIONAL
  )
{
  SUI_CONTEXT   *Ui;
  BOOLEAN       Own;
  CHAR16        *Text;
  CONST CHAR16  *Title;
  UINTN         R;
  SUI_MSG_KIND  Kind;

  if ((HiiHandle == NULL) || (Message == 0) || (PopupType > EfiHiiPopupTypeYesNoCancel) ||
      (PopupStyle > EfiHiiPopupStyleError))
  {
    return EFI_INVALID_PARAMETER;
  }

  Text = HiiGetString (HiiHandle, Message, NULL);
  if (Text == NULL) {
    return EFI_NOT_FOUND;
  }

  Own = FALSE;
  Ui  = (gFbSession != NULL) ? gFbSession->Ui : NULL;
  if (Ui == NULL) {
    if (EFI_ERROR (SetupUiOpen (&Ui))) {
      FreePool (Text);
      return EFI_DEVICE_ERROR;
    }

    Own = TRUE;
  }

  Title = SetupStr ((PopupStyle == EfiHiiPopupStyleInfo) ? SetupStrInfoTitle : SetupStrWarningTitle);
  Kind  = (PopupType == EfiHiiPopupTypeOk) ? SuiMsgOk : (PopupType == EfiHiiPopupTypeYesNoCancel) ? SuiMsgYesNoCancel : SuiMsgYesNo;
  R     = SetupUiMessage (Ui, Title, Text, Kind);
  if (UserSelection != NULL) {
    switch (PopupType) {
      case EfiHiiPopupTypeOk:
        *UserSelection = EfiHiiPopupSelectionOk;
        break;
      case EfiHiiPopupTypeOkCancel:
        *UserSelection = (R == 0) ? EfiHiiPopupSelectionOk : EfiHiiPopupSelectionCancel;
        break;
      case EfiHiiPopupTypeYesNo:
        *UserSelection = (R == 0) ? EfiHiiPopupSelectionYes : EfiHiiPopupSelectionNo;
        break;
      default:
        *UserSelection = (R == 0) ? EfiHiiPopupSelectionYes : (R == 1) ? EfiHiiPopupSelectionNo : EfiHiiPopupSelectionCancel;
        break;
    }
  }

  if (Own) {
    SetupUiClose (Ui);
  }

  FreePool (Text);
  return EFI_SUCCESS;
}

EFI_HII_POPUP_PROTOCOL  gFbHiiPopup = {
  EFI_HII_POPUP_PROTOCOL_REVISION,
  CreatePopup
};
