/** @file
  FormBrowserDxe: produces EFI_FORM_BROWSER2_PROTOCOL, EFI_HII_POPUP_PROTOCOL
  and the EDK II browser extension protocols, backed by the independent
  Form Browser engine and the UI selected at build time (SetupUiLib).

  Copyright (c) 2026, edk2-setup contributors.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include "FormBrowser.h"

EFI_HII_DATABASE_PROTOCOL        *gFbHiiDatabase;
EFI_HII_STRING_PROTOCOL          *gFbHiiString;
EFI_HII_CONFIG_ROUTING_PROTOCOL  *gFbConfigRouting;

STATIC
EFI_STATUS
EFIAPI
SendForm (
  IN  CONST EFI_FORM_BROWSER2_PROTOCOL  *This,
  IN  EFI_HII_HANDLE                    *Handles,
  IN  UINTN                             HandleCount,
  IN  EFI_GUID                          *FormSetGuid OPTIONAL,
  IN  EFI_FORM_ID                       FormId OPTIONAL,
  IN  CONST EFI_SCREEN_DESCRIPTOR       *ScreenDimensions OPTIONAL,
  OUT EFI_BROWSER_ACTION_REQUEST        *ActionRequest  OPTIONAL
  )
{
  if ((Handles == NULL) || (HandleCount == 0)) {
    return EFI_INVALID_PARAMETER;
  }

  return FbRunSession (Handles, HandleCount, FormSetGuid, FormId, ActionRequest);
}

STATIC
EFI_STATUS
EFIAPI
BrowserCallback (
  IN CONST EFI_FORM_BROWSER2_PROTOCOL  *This,
  IN OUT UINTN                         *ResultsDataSize,
  IN OUT EFI_STRING                    ResultsData,
  IN BOOLEAN                           RetrieveData,
  IN CONST EFI_GUID                    *VariableGuid OPTIONAL,
  IN CONST CHAR16                      *VariableName  OPTIONAL
  )
{
  if (ResultsDataSize == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  if (gFbSession == NULL) {
    return EFI_NOT_FOUND;
  }

  return FbBrowserCallbackData (gFbSession->CurrentFormSet, ResultsDataSize, ResultsData, RetrieveData, VariableGuid, VariableName);
}

STATIC EFI_FORM_BROWSER2_PROTOCOL  mFormBrowser2 = {
  SendForm,
  BrowserCallback
};

//
// EDK II browser extensions: accepted so existing drivers work; hot keys and
// exit handlers are recorded but the built-in key set is fixed.
//
STATIC EXIT_HANDLER  mExitHandler;

STATIC
EFI_STATUS
EFIAPI
SetScope (
  IN BROWSER_SETTING_SCOPE  Scope
  )
{
  return (Scope <= SystemLevel) ? EFI_SUCCESS : EFI_INVALID_PARAMETER;
}

STATIC
EFI_STATUS
EFIAPI
RegisterHotKey (
  IN EFI_INPUT_KEY  *KeyData,
  IN UINT32         Action,
  IN UINT16         DefaultId,
  IN EFI_STRING     HelpString OPTIONAL
  )
{
  return (KeyData == NULL) ? EFI_INVALID_PARAMETER : EFI_SUCCESS;
}

STATIC
VOID
EFIAPI
RegisterExitHandler (
  IN EXIT_HANDLER  Handler
  )
{
  mExitHandler = Handler;
}

STATIC
UINT32
EFIAPI
SaveReminder (
  VOID
  )
{
  return BROWSER_NO_CHANGES;
}

STATIC
BOOLEAN
EFIAPI
IsBrowserDataModified (
  VOID
  )
{
  LIST_ENTRY  *L;

  if (gFbSession == NULL) {
    return FALSE;
  }

  for (L = GetFirstNode (&gFbSession->FormSets); !IsNull (&gFbSession->FormSets, L); L = GetNextNode (&gFbSession->FormSets, L)) {
    if (FbFormSetDirty (FB_FORMSET_FROM_LINK (L))) {
      return TRUE;
    }
  }

  return FALSE;
}

STATIC
EFI_STATUS
EFIAPI
ExecuteAction (
  IN UINT32  Action,
  IN UINT16  DefaultId
  )
{
  LIST_ENTRY  *L;
  EFI_STATUS  Status;

  if (gFbSession == NULL) {
    return EFI_NOT_READY;
  }

  Status = EFI_SUCCESS;
  for (L = GetFirstNode (&gFbSession->FormSets); !IsNull (&gFbSession->FormSets, L); L = GetNextNode (&gFbSession->FormSets, L)) {
    FB_FORMSET  *Fs = FB_FORMSET_FROM_LINK (L);
    if ((Action & BROWSER_ACTION_DISCARD) != 0) {
      FbDiscardFormSet (Fs);
    }

    if ((Action & BROWSER_ACTION_DEFAULT) != 0) {
      FbLoadDefaults (Fs, DefaultId);
    }

    if ((Action & BROWSER_ACTION_SUBMIT) != 0) {
      if (EFI_ERROR (FbSubmitFormSet (Fs, NULL))) {
        Status = EFI_DEVICE_ERROR;
      }
    }
  }

  if ((Action & BROWSER_ACTION_EXIT) != 0) {
    gFbSession->Exit = TRUE;
  }

  return Status;
}

STATIC
BOOLEAN
EFIAPI
IsResetRequired (
  VOID
  )
{
  return (gFbSession != NULL) ? gFbSession->ResetRequired : FALSE;
}

STATIC EDKII_FORM_BROWSER_EXTENSION_PROTOCOL  mFormBrowserEx = {
  SetScope,
  RegisterHotKey,
  RegisterExitHandler,
  SaveReminder
};

STATIC EDKII_FORM_BROWSER_EXTENSION2_PROTOCOL  mFormBrowserEx2;

EFI_STATUS
EFIAPI
FormBrowserDxeEntry (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS  Status;
  EFI_HANDLE  Handle;

  Status = gBS->LocateProtocol (&gEfiHiiDatabaseProtocolGuid, NULL, (VOID **)&gFbHiiDatabase);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  gBS->LocateProtocol (&gEfiHiiStringProtocolGuid, NULL, (VOID **)&gFbHiiString);
  Status = gBS->LocateProtocol (&gEfiHiiConfigRoutingProtocolGuid, NULL, (VOID **)&gFbConfigRouting);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  mFormBrowserEx2.Version               = 0;
  mFormBrowserEx2.SetScope              = SetScope;
  mFormBrowserEx2.RegisterHotKey        = RegisterHotKey;
  mFormBrowserEx2.RegiserExitHandler    = RegisterExitHandler;
  mFormBrowserEx2.IsBrowserDataModified = IsBrowserDataModified;
  mFormBrowserEx2.ExecuteAction         = ExecuteAction;
  mFormBrowserEx2.IsResetRequired       = IsResetRequired;
  InitializeListHead (&mFormBrowserEx2.FormViewHistoryHead);
  InitializeListHead (&mFormBrowserEx2.OverrideQestListHead);

  Handle = NULL;
  return gBS->InstallMultipleProtocolInterfaces (
                &Handle,
                &gEfiFormBrowser2ProtocolGuid,
                &mFormBrowser2,
                &gEfiHiiPopupProtocolGuid,
                &gFbHiiPopup,
                &gEdkiiFormBrowserExProtocolGuid,
                &mFormBrowserEx,
                &gEdkiiFormBrowserEx2ProtocolGuid,
                &mFormBrowserEx2,
                NULL
                );
}
