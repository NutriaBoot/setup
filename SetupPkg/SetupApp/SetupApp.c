/** @file
  SetupApp - Setup front end (replaces MdeModulePkg UiApp).

  Publishes a root formset whose first form lists the top-level categories
  (Main, Advanced, Boot, Save & Exit). Advanced links every platform-setup
  formset found in the HII database; Boot edits BootOrder/Timeout (and
  DriverOrder when there are Driver#### options) and offers one-time boot. Formsets listed in PcdSetupFormSetOrder become additional
  top-level tabs. Everything is shown by the Form Browser via SendForm.

  Copyright (c) 2026, edk2-setup contributors.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>
#include <Guid/GlobalVariable.h>
#include <Guid/MdeModuleHii.h>
#include <Guid/HiiPlatformSetupFormset.h>
#include <Protocol/HiiConfigAccess.h>
#include <Protocol/HiiConfigRouting.h>
#include <Protocol/HiiDatabase.h>
#include <Protocol/FormBrowser2.h>
#include <Protocol/FormBrowserEx2.h>
#include <Protocol/DevicePath.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Library/PrintLib.h>
#include <Library/HiiLib.h>
#include <Library/DevicePathLib.h>
#include <Library/UefiBootManagerLib.h>
#include <Library/PcdLib.h>
#include <Library/DebugLib.h>
#include <Library/ReportStatusCodeLib.h>
#include <Protocol/SetupMonitor.h>
#include "SetupAppData.h"
#include "HwInfo.h"

extern UINT8  SetupAppVfrBin[];

#pragma pack(1)
typedef struct {
  VENDOR_DEVICE_PATH          Vendor;
  EFI_DEVICE_PATH_PROTOCOL    End;
} SETUP_APP_DEVICE_PATH;
#pragma pack()

STATIC SETUP_APP_DEVICE_PATH  mDevicePath = {
  {
    { HARDWARE_DEVICE_PATH, HW_VENDOR_DP, { (UINT8)sizeof (VENDOR_DEVICE_PATH), 0 } },
    SETUP_APP_FORMSET_GUID
  },
  { END_DEVICE_PATH_TYPE, END_ENTIRE_DEVICE_PATH_SUBTYPE, { END_DEVICE_PATH_LENGTH, 0 } }
};

STATIC CHAR16                        mVarName[] = L"SetupAppConfig";
STATIC EFI_HANDLE                    mDriverHandle;
STATIC EFI_HII_HANDLE                mHii;
STATIC EFI_HII_CONFIG_ROUTING_PROTOCOL *mRouting;
STATIC EFI_BOOT_MANAGER_LOAD_OPTION  *mBoot;
STATIC UINTN                         mBootCount;
STATIC BOOLEAN                       *mBootShown;      ///< option editable / shown in the list
STATIC INTN                          mBootOnce = -1;
STATIC EFI_BOOT_MANAGER_LOAD_OPTION  *mDriver;
STATIC UINTN                         mDriverCount;
STATIC BOOLEAN                       *mDriverShown;    ///< driver option editable / shown in the list
STATIC CHAR8                         mLang[8][16];          ///< PlatformLangCodes entries
STATIC UINTN                         mLangCount;

/**
  TRUE if Code is one entry of the ';'-separated List.
**/
STATIC
BOOLEAN
LangInList (
  IN CONST CHAR8  *Code,
  IN CONST CHAR8  *List
  )
{
  UINTN  Len;

  Len = AsciiStrLen (Code);
  while (List != NULL && *List != 0) {
    if ((AsciiStrnCmp (List, Code, Len) == 0) && ((List[Len] == 0) || (List[Len] == ';'))) {
      return TRUE;
    }

    while (*List != 0 && *List != ';') {
      List++;
    }

    if (*List == ';') {
      List++;
    }
  }

  return FALSE;
}

/**
  The platform languages (PlatformLangCodes) that the Setup UI was built
  with (the languages of its string package): the choices of Main > Language.
**/
STATIC
VOID
LoadLanguages (
  VOID
  )
{
  CHAR8  *Codes;
  CHAR8  *Supported;
  CHAR8  *P;
  UINTN  N;

  mLangCount = 0;
  GetEfiGlobalVariable2 (EFI_PLATFORM_LANG_CODES_VARIABLE_NAME, (VOID **)&Codes, NULL);
  if (Codes == NULL) {
    return;
  }

  Supported = HiiGetSupportedLanguages (mHii);
  for (P = Codes; *P != 0 && mLangCount < ARRAY_SIZE (mLang); ) {
    for (N = 0; P[N] != 0 && P[N] != ';' && N + 1 < sizeof (mLang[0]); N++) {
      mLang[mLangCount][N] = P[N];
    }

    mLang[mLangCount][N] = 0;
    if ((N > 0) && ((Supported == NULL) || LangInList (mLang[mLangCount], Supported))) {
      mLangCount++;
    }

    P += N;
    while (*P != 0 && *P != ';') {
      P++;
    }

    if (*P == ';') {
      P++;
    }
  }

  FreePool (Codes);
  if (Supported != NULL) {
    FreePool (Supported);
  }
}

STATIC
CONST CHAR16 *
LanguageName (
  IN CONST CHAR8  *Code
  )
{
  if (AsciiStrCmp (Code, "en-US") == 0) {
    return L"English";
  }

  if (AsciiStrCmp (Code, "ja-JP") == 0) {
    return L"\x65E5\x672C\x8A9E";        // 日本語
  }

  if (AsciiStrCmp (Code, "fr-FR") == 0) {
    return L"Fran\x00E7" L"ais";
  }

  return NULL;
}

//
// ------------------------------------------------------------ boot options
//
STATIC
BOOLEAN
IsSelfOption (
  IN EFI_BOOT_MANAGER_LOAD_OPTION  *O
  )
{
  EFI_DEVICE_PATH_PROTOCOL           *Dp;
  CONST EFI_GUID                     *File;
  EFI_BOOT_MANAGER_LOAD_OPTION       Menu;
  BOOLEAN                            IsMenu;

  for (Dp = O->FilePath; !IsDevicePathEnd (Dp); Dp = NextDevicePathNode (Dp)) {
    File = EfiGetNameGuidFromFwVolDevicePathNode ((MEDIA_FW_VOL_FILEPATH_DEVICE_PATH *)Dp);
    if ((File != NULL) && CompareGuid (File, &gSetupAppFileGuid)) {
      return TRUE;
    }
  }

  IsMenu = FALSE;
  if (!EFI_ERROR (EfiBootManagerGetBootManagerMenu (&Menu))) {
    IsMenu = (BOOLEAN)(Menu.OptionNumber == O->OptionNumber);
    EfiBootManagerFreeLoadOption (&Menu);
  }

  return IsMenu;
}

STATIC
VOID
LoadBootOptions (
  VOID
  )
{
  UINTN  I;

  mBoot      = EfiBootManagerGetLoadOptions (&mBootCount, LoadOptionTypeBoot);
  mBootShown = AllocateZeroPool ((mBootCount + 1) * sizeof (BOOLEAN));
  if (mBootShown == NULL) {
    mBootCount = 0;
    return;
  }

  for (I = 0; I < mBootCount; I++) {
    mBootShown[I] = (BOOLEAN)(((mBoot[I].Attributes & LOAD_OPTION_HIDDEN) == 0) && !IsSelfOption (&mBoot[I]));
  }

  mDriver      = EfiBootManagerGetLoadOptions (&mDriverCount, LoadOptionTypeDriver);
  mDriverShown = AllocateZeroPool ((mDriverCount + 1) * sizeof (BOOLEAN));
  if (mDriverShown == NULL) {
    mDriverCount = 0;
    return;
  }

  for (I = 0; I < mDriverCount; I++) {
    mDriverShown[I] = (BOOLEAN)((mDriver[I].Attributes & LOAD_OPTION_HIDDEN) == 0);
  }
}

STATIC
INTN
DriverIndex (
  IN UINTN  Number
  )
{
  UINTN  I;

  for (I = 0; I < mDriverCount; I++) {
    if (mDriver[I].OptionNumber == Number) {
      return (INTN)I;
    }
  }

  return -1;
}

STATIC
INTN
BootIndex (
  IN UINTN  Number
  )
{
  UINTN  I;

  for (I = 0; I < mBootCount; I++) {
    if (mBoot[I].OptionNumber == Number) {
      return (INTN)I;
    }
  }

  return -1;
}

//
// ------------------------------------------------------------ configuration
//
STATIC
VOID
ReadConfig (
  OUT SETUP_APP_CONFIG  *Cfg
  )
{
  UINT16  *Order;
  UINTN   Size;
  UINTN   I;
  UINTN   N;
  INTN    Idx;

  ZeroMem (Cfg, sizeof (*Cfg));
  // Without a Timeout variable BDS uses PcdPlatformBootTimeOut; start from
  // it, so that saving Setup does not turn the timeout into 0 (no boot
  // screen, no time to press the Setup key).
  Cfg->Timeout = PcdGet16 (PcdPlatformBootTimeOut);
  Size         = sizeof (Cfg->Timeout);
  gRT->GetVariable (EFI_TIME_OUT_VARIABLE_NAME, &gEfiGlobalVariableGuid, NULL, &Size, &Cfg->Timeout);
  {
    CHAR8  *Lang;
    GetEfiGlobalVariable2 (EFI_PLATFORM_LANG_VARIABLE_NAME, (VOID **)&Lang, NULL);
    for (I = 0; Lang != NULL && I < mLangCount; I++) {
      if (AsciiStrCmp (Lang, mLang[I]) == 0) {
        Cfg->Language = (UINT8)(I + 1);
      }
    }

    if (Lang != NULL) {
      FreePool (Lang);
    }
  }
  GetEfiGlobalVariable2 (EFI_BOOT_ORDER_VARIABLE_NAME, (VOID **)&Order, &Size);
  if (Order == NULL) {
    return;
  }

  N = 0;
  for (I = 0; I < Size / sizeof (UINT16) && N < SETUP_APP_MAX_BOOT; I++) {
    Idx = BootIndex (Order[I]);
    if ((Idx >= 0) && mBootShown[Idx]) {
      Cfg->BootOrder[N++] = (UINT32)Order[I] + 1;
    }
  }

  FreePool (Order);

  GetEfiGlobalVariable2 (EFI_DRIVER_ORDER_VARIABLE_NAME, (VOID **)&Order, &Size);
  if (Order == NULL) {
    return;
  }

  N = 0;
  for (I = 0; I < Size / sizeof (UINT16) && N < SETUP_APP_MAX_BOOT; I++) {
    Idx = DriverIndex (Order[I]);
    if ((Idx >= 0) && mDriverShown[Idx]) {
      Cfg->DriverOrder[N++] = (UINT32)Order[I] + 1;
    }
  }

  FreePool (Order);
}

STATIC
EFI_STATUS
WriteConfig (
  IN SETUP_APP_CONFIG  *Cfg
  )
{
  EFI_STATUS  Status;
  UINT16      *Old;
  UINT16      *New;
  UINTN       Size;
  UINTN       I;
  UINTN       N;
  INTN        Idx;

  Status = gRT->SetVariable (
                  EFI_TIME_OUT_VARIABLE_NAME,
                  &gEfiGlobalVariableGuid,
                  EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS | EFI_VARIABLE_NON_VOLATILE,
                  sizeof (Cfg->Timeout),
                  &Cfg->Timeout
                  );
  if (EFI_ERROR (Status)) {
    return Status;
  }

  if ((Cfg->Language >= 1) && (Cfg->Language <= mLangCount)) {
    Status = gRT->SetVariable (
                    EFI_PLATFORM_LANG_VARIABLE_NAME,
                    &gEfiGlobalVariableGuid,
                    EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS | EFI_VARIABLE_NON_VOLATILE,
                    AsciiStrSize (mLang[Cfg->Language - 1]),
                    mLang[Cfg->Language - 1]
                    );
    if (EFI_ERROR (Status)) {
      return Status;
    }
  }

  GetEfiGlobalVariable2 (EFI_BOOT_ORDER_VARIABLE_NAME, (VOID **)&Old, &Size);
  New = AllocateZeroPool (Size + SETUP_APP_MAX_BOOT * sizeof (UINT16));
  if (New == NULL) {
    if (Old != NULL) {
      FreePool (Old);
    }

    return EFI_OUT_OF_RESOURCES;
  }

  // Edited (shown) entries first in the new order, then the hidden ones
  // in their previous order.
  N = 0;
  for (I = 0; I < SETUP_APP_MAX_BOOT && Cfg->BootOrder[I] != 0; I++) {
    New[N++] = (UINT16)(Cfg->BootOrder[I] - 1);
  }

  for (I = 0; (Old != NULL) && (I < Size / sizeof (UINT16)); I++) {
    Idx = BootIndex (Old[I]);
    if ((Idx < 0) || !mBootShown[Idx]) {
      New[N++] = Old[I];
    }
  }

  Status = gRT->SetVariable (
                  EFI_BOOT_ORDER_VARIABLE_NAME,
                  &gEfiGlobalVariableGuid,
                  EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS | EFI_VARIABLE_NON_VOLATILE,
                  N * sizeof (UINT16),
                  New
                  );
  if (Old != NULL) {
    FreePool (Old);
  }

  FreePool (New);
  if (EFI_ERROR (Status) || (Cfg->DriverOrder[0] == 0)) {
    return Status;
  }

  //
  // DriverOrder, the same way (only when the list was shown).
  //
  GetEfiGlobalVariable2 (EFI_DRIVER_ORDER_VARIABLE_NAME, (VOID **)&Old, &Size);
  if (Old == NULL) {
    Size = 0;
  }

  New = AllocateZeroPool (Size + SETUP_APP_MAX_BOOT * sizeof (UINT16));
  if (New == NULL) {
    if (Old != NULL) {
      FreePool (Old);
    }

    return EFI_OUT_OF_RESOURCES;
  }

  N = 0;
  for (I = 0; I < SETUP_APP_MAX_BOOT && Cfg->DriverOrder[I] != 0; I++) {
    New[N++] = (UINT16)(Cfg->DriverOrder[I] - 1);
  }

  for (I = 0; (Old != NULL) && (I < Size / sizeof (UINT16)); I++) {
    Idx = DriverIndex (Old[I]);
    if ((Idx < 0) || !mDriverShown[Idx]) {
      New[N++] = Old[I];
    }
  }

  Status = gRT->SetVariable (
                  EFI_DRIVER_ORDER_VARIABLE_NAME,
                  &gEfiGlobalVariableGuid,
                  EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS | EFI_VARIABLE_NON_VOLATILE,
                  N * sizeof (UINT16),
                  New
                  );
  if (Old != NULL) {
    FreePool (Old);
  }

  FreePool (New);
  return Status;
}

STATIC
EFI_STATUS
EFIAPI
ExtractConfig (
  IN  CONST EFI_HII_CONFIG_ACCESS_PROTOCOL  *This,
  IN  CONST EFI_STRING                      Request,
  OUT EFI_STRING                            *Progress,
  OUT EFI_STRING                            *Results
  )
{
  EFI_STATUS        Status;
  SETUP_APP_CONFIG  Cfg;
  EFI_STRING        Req;
  EFI_STRING        Hdr;
  UINTN             Len;
  BOOLEAN           Allocated;

  if ((Progress == NULL) || (Results == NULL)) {
    return EFI_INVALID_PARAMETER;
  }

  *Progress = Request;
  if ((Request != NULL) && !HiiIsConfigHdrMatch (Request, &gSetupAppFormSetGuid, mVarName)) {
    return EFI_NOT_FOUND;
  }

  ReadConfig (&Cfg);
  Allocated = FALSE;
  Req       = Request;
  if ((Request == NULL) || (StrStr (Request, L"OFFSET") == NULL)) {
    Hdr = HiiConstructConfigHdr (&gSetupAppFormSetGuid, mVarName, mDriverHandle);
    if (Hdr == NULL) {
      return EFI_OUT_OF_RESOURCES;
    }

    Len = StrLen (Hdr) + 32 + 1;
    Req = AllocateZeroPool (Len * sizeof (CHAR16));
    if (Req == NULL) {
      FreePool (Hdr);
      return EFI_OUT_OF_RESOURCES;
    }

    UnicodeSPrint (Req, Len * sizeof (CHAR16), L"%s&OFFSET=0&WIDTH=%016LX", Hdr, (UINT64)sizeof (Cfg));
    FreePool (Hdr);
    Allocated = TRUE;
  }

  Status = mRouting->BlockToConfig (mRouting, Req, (UINT8 *)&Cfg, sizeof (Cfg), Results, Progress);
  if (Allocated) {
    FreePool (Req);
    *Progress = (Request == NULL) ? NULL : Request + StrLen (Request);
  }

  return Status;
}

STATIC
EFI_STATUS
EFIAPI
RouteConfig (
  IN  CONST EFI_HII_CONFIG_ACCESS_PROTOCOL  *This,
  IN  CONST EFI_STRING                      Configuration,
  OUT EFI_STRING                            *Progress
  )
{
  EFI_STATUS        Status;
  SETUP_APP_CONFIG  Cfg;
  UINTN             Size;

  if ((Configuration == NULL) || (Progress == NULL)) {
    return EFI_INVALID_PARAMETER;
  }

  *Progress = Configuration;
  if (!HiiIsConfigHdrMatch (Configuration, &gSetupAppFormSetGuid, mVarName)) {
    return EFI_NOT_FOUND;
  }

  ReadConfig (&Cfg);
  Size   = sizeof (Cfg);
  Status = mRouting->ConfigToBlock (mRouting, Configuration, (UINT8 *)&Cfg, &Size, Progress);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  return WriteConfig (&Cfg);
}

STATIC
EFI_STATUS
EFIAPI
Callback (
  IN  CONST EFI_HII_CONFIG_ACCESS_PROTOCOL  *This,
  IN  EFI_BROWSER_ACTION                    Action,
  IN  EFI_QUESTION_ID                       QuestionId,
  IN  UINT8                                 Type,
  IN  EFI_IFR_TYPE_VALUE                    *Value,
  OUT EFI_BROWSER_ACTION_REQUEST            *ActionRequest
  )
{
  EDKII_FORM_BROWSER_EXTENSION2_PROTOCOL  *Ex2;

  if ((Action != EFI_BROWSER_ACTION_CHANGED) || (ActionRequest == NULL)) {
    return EFI_UNSUPPORTED;
  }

  switch (QuestionId) {
    case KEY_SAVE_EXIT:
      *ActionRequest = EFI_BROWSER_ACTION_REQUEST_FORM_SUBMIT_EXIT;
      break;
    case KEY_DISCARD_EXIT:
      *ActionRequest = EFI_BROWSER_ACTION_REQUEST_FORM_DISCARD_EXIT;
      break;
    case KEY_SAVE:
      *ActionRequest = EFI_BROWSER_ACTION_REQUEST_SUBMIT;
      break;
    case KEY_DISCARD:
      *ActionRequest = EFI_BROWSER_ACTION_REQUEST_FORM_DISCARD;
      break;
    case KEY_DEFAULTS:
      if (!EFI_ERROR (gBS->LocateProtocol (&gEdkiiFormBrowserEx2ProtocolGuid, NULL, (VOID **)&Ex2))) {
        Ex2->ExecuteAction (BROWSER_ACTION_DEFAULT, EFI_HII_DEFAULT_CLASS_STANDARD);
      }

      break;
    default:
      if ((QuestionId >= KEY_BOOT_ONCE) && (QuestionId < KEY_BOOT_ONCE + mBootCount)) {
        mBootOnce      = (INTN)(QuestionId - KEY_BOOT_ONCE);
        *ActionRequest = EFI_BROWSER_ACTION_REQUEST_EXIT;
        break;
      }

      return EFI_UNSUPPORTED;
  }

  return EFI_SUCCESS;
}

STATIC EFI_HII_CONFIG_ACCESS_PROTOCOL  mConfigAccess = { ExtractConfig, RouteConfig, Callback };

//
// ------------------------------------------------------------ dynamic forms
//
/**
  Read formset GUID/title/help and whether it has ClassGuid.
**/
STATIC
BOOLEAN
FormSetInfo (
  IN  EFI_HII_HANDLE  Handle,
  IN  CONST EFI_GUID  *ClassGuid OPTIONAL,
  OUT EFI_GUID        *Guid,
  OUT EFI_STRING_ID   *Title,
  OUT EFI_STRING_ID   *Help
  )
{
  EFI_HII_DATABASE_PROTOCOL    *Db;
  EFI_HII_PACKAGE_LIST_HEADER  *List;
  EFI_HII_PACKAGE_HEADER       Hdr;
  UINTN                        Size;
  UINT8                        *P;
  UINT8                        *End;
  UINT8                        *Op;
  UINT8                        *OpEnd;
  EFI_IFR_FORM_SET             *Fs;
  UINTN                        I;
  BOOLEAN                      Found;

  if (EFI_ERROR (gBS->LocateProtocol (&gEfiHiiDatabaseProtocolGuid, NULL, (VOID **)&Db))) {
    return FALSE;
  }

  Size = 0;
  List = NULL;
  if (Db->ExportPackageLists (Db, Handle, &Size, List) != EFI_BUFFER_TOO_SMALL) {
    return FALSE;
  }

  List = AllocatePool (Size);
  if ((List == NULL) || EFI_ERROR (Db->ExportPackageLists (Db, Handle, &Size, List))) {
    if (List != NULL) {
      FreePool (List);
    }

    return FALSE;
  }

  Found = FALSE;
  P     = (UINT8 *)(List + 1);
  End   = (UINT8 *)List + MIN (Size, List->PackageLength);
  while (!Found && (P + sizeof (Hdr) <= End)) {
    CopyMem (&Hdr, P, sizeof (Hdr));
    if ((Hdr.Length < sizeof (Hdr)) || (P + Hdr.Length > End) || (Hdr.Type == EFI_HII_PACKAGE_END)) {
      break;
    }

    if (Hdr.Type == EFI_HII_PACKAGE_FORMS) {
      Op    = P + sizeof (Hdr);
      OpEnd = P + Hdr.Length;
      if ((Op + sizeof (EFI_IFR_FORM_SET) <= OpEnd) && (((EFI_IFR_OP_HEADER *)Op)->OpCode == EFI_IFR_FORM_SET_OP)) {
        Fs = (EFI_IFR_FORM_SET *)Op;
        CopyGuid (Guid, &Fs->Guid);
        *Title = Fs->FormSetTitle;
        *Help  = Fs->Help;
        if (ClassGuid == NULL) {
          Found = TRUE;
        }

        for (I = 0; ClassGuid != NULL && I < (UINTN)(Fs->Flags & 3); I++) {
          if ((Fs->Header.Length >= sizeof (EFI_IFR_FORM_SET) + (I + 1) * sizeof (EFI_GUID)) &&
              CompareGuid ((EFI_GUID *)(Fs + 1) + I, ClassGuid))
          {
            Found = TRUE;
          }
        }
      }
    }

    P += Hdr.Length;
  }

  FreePool (List);
  return Found;
}

STATIC
BOOLEAN
PromotedFormSet (
  IN CONST EFI_GUID  *Guid
  )
{
  EFI_GUID  *List;
  UINTN     Count;
  UINTN     I;

  List  = (EFI_GUID *)PcdGetPtr (PcdSetupFormSetOrder);
  Count = PcdGetSize (PcdSetupFormSetOrder) / sizeof (EFI_GUID);
  for (I = 0; I < Count; I++) {
    if (CompareGuid (&List[I], Guid)) {
      return TRUE;
    }
  }

  return FALSE;
}

STATIC
VOID
UpdateForm (
  IN EFI_FORM_ID  FormId,
  IN UINT16       StartLabel,
  IN UINT16       EndLabel,
  IN VOID         *Start,
  IN VOID         *Finish
  )
{
  EFI_IFR_GUID_LABEL  *L;

  L = (EFI_IFR_GUID_LABEL *)HiiCreateGuidOpCode (Start, &gEfiIfrTianoGuid, NULL, sizeof (EFI_IFR_GUID_LABEL));
  L->ExtendOpCode = EFI_IFR_EXTEND_OP_LABEL;
  L->Number       = StartLabel;
  L = (EFI_IFR_GUID_LABEL *)HiiCreateGuidOpCode (Finish, &gEfiIfrTianoGuid, NULL, sizeof (EFI_IFR_GUID_LABEL));
  L->ExtendOpCode = EFI_IFR_EXTEND_OP_LABEL;
  L->Number       = EndLabel;
}

STATIC
VOID
BuildAdvanced (
  VOID
  )
{
  EFI_HII_HANDLE            *Handles;
  VOID                      *Start;
  VOID                      *Finish;
  UINTN                     I;
  UINTN                     N;
  EFI_GUID                  Guid;
  EFI_STRING_ID             Title;
  EFI_STRING_ID             Help;
  CHAR16                    *S;
  EFI_STRING_ID             Prompt;
  EFI_STRING_ID             HelpId;
  EFI_STRING_ID             DpId;
  EFI_HANDLE                Driver;
  EFI_DEVICE_PATH_PROTOCOL  *Dp;
  CHAR16                    *DpText;
  EFI_HII_DATABASE_PROTOCOL *Db;

  Start  = HiiAllocateOpCodeHandle ();
  Finish = HiiAllocateOpCodeHandle ();
  if ((Start == NULL) || (Finish == NULL)) {
    return;
  }

  UpdateForm (FORM_ADVANCED, LABEL_ADV_START, LABEL_ADV_END, Start, Finish);
  gBS->LocateProtocol (&gEfiHiiDatabaseProtocolGuid, NULL, (VOID **)&Db);
  Handles = HiiGetHiiHandles (NULL);
  for (I = 0, N = 0; Handles != NULL && Handles[I] != NULL; I++) {
    if ((Handles[I] == mHii) || !FormSetInfo (Handles[I], &gEfiHiiPlatformSetupFormsetGuid, &Guid, &Title, &Help)) {
      continue;
    }

    if (PromotedFormSet (&Guid)) {
      continue;
    }

    S      = HiiGetString (Handles[I], Title, NULL);
    Prompt = HiiSetString (mHii, 0, (S != NULL) ? S : L"?", NULL);
    if (S != NULL) {
      FreePool (S);
    }

    S      = HiiGetString (Handles[I], Help, NULL);
    HelpId = HiiSetString (mHii, 0, (S != NULL && *S != 0) ? S : L" ", NULL);
    if (S != NULL) {
      FreePool (S);
    }

    // Identify the exact instance by the driver's device path.
    DpId   = 0;
    Driver = NULL;
    if ((Db != NULL) && !EFI_ERROR (Db->GetPackageListHandle (Db, Handles[I], &Driver)) &&
        !EFI_ERROR (gBS->HandleProtocol (Driver, &gEfiDevicePathProtocolGuid, (VOID **)&Dp)))
    {
      DpText = ConvertDevicePathToText (Dp, FALSE, FALSE);
      if (DpText != NULL) {
        DpId = HiiSetString (mHii, 0, DpText, NULL);
        FreePool (DpText);
      }
    }

    HiiCreateGotoExOpCode (Start, 0, Prompt, HelpId, 0, (EFI_QUESTION_ID)(KEY_ADV_GOTO + N), 0, &Guid, DpId);
    N++;
  }

  if (Handles != NULL) {
    FreePool (Handles);
  }

  HiiUpdateForm (mHii, &gSetupAppFormSetGuid, FORM_ADVANCED, Start, Finish);
  HiiFreeOpCodeHandle (Start);
  HiiFreeOpCodeHandle (Finish);
}

STATIC
VOID
BuildBoot (
  VOID
  )
{
  VOID           *Start;
  VOID           *Finish;
  VOID           *Opts;
  UINTN          I;
  UINTN          N;
  EFI_STRING_ID  Id;

  Start  = HiiAllocateOpCodeHandle ();
  Finish = HiiAllocateOpCodeHandle ();
  Opts   = HiiAllocateOpCodeHandle ();
  if ((Start == NULL) || (Finish == NULL) || (Opts == NULL)) {
    return;
  }

  UpdateForm (FORM_BOOT, LABEL_BOOT_START, LABEL_BOOT_END, Start, Finish);
  N = 0;
  for (I = 0; I < mBootCount; I++) {
    if (!mBootShown[I]) {
      continue;
    }

    Id = HiiSetString (mHii, 0, mBoot[I].Description, NULL);
    HiiCreateOneOfOptionOpCode (Opts, Id, 0, EFI_IFR_TYPE_NUM_SIZE_32, (UINT64)mBoot[I].OptionNumber + 1);
    N++;
  }

  if (N > 0) {
    HiiCreateOrderedListOpCode (
      Start,
      KEY_BOOT_ORDER,
      VARSTORE_ID_CONFIG,
      (UINT16)OFFSET_OF (SETUP_APP_CONFIG, BootOrder),
      STRING_TOKEN (STR_BOOT_ORDER),
      STRING_TOKEN (STR_BOOT_ORDER_HELP),
      0,
      0,
      EFI_IFR_TYPE_NUM_SIZE_32,
      SETUP_APP_MAX_BOOT,
      Opts,
      NULL
      );
    HiiCreateSubTitleOpCode (Start, STRING_TOKEN (STR_EMPTY), 0, 0, 0);
    HiiCreateSubTitleOpCode (Start, STRING_TOKEN (STR_BOOT_OVERRIDE), 0, 0, 0);
    for (I = 0; I < mBootCount; I++) {
      if (!mBootShown[I]) {
        continue;
      }

      Id = HiiSetString (mHii, 0, mBoot[I].Description, NULL);
      HiiCreateActionOpCode (Start, (EFI_QUESTION_ID)(KEY_BOOT_ONCE + I), Id, STRING_TOKEN (STR_BOOT_ONCE_HELP), EFI_IFR_FLAG_CALLBACK, 0);
    }
  }

  //
  // Driver#### options (DriverOrder): the list is shown only when there are some.
  //
  HiiFreeOpCodeHandle (Opts);
  Opts = HiiAllocateOpCodeHandle ();
  N    = 0;
  for (I = 0; (Opts != NULL) && (I < mDriverCount); I++) {
    if (!mDriverShown[I]) {
      continue;
    }

    Id = HiiSetString (mHii, 0, mDriver[I].Description, NULL);
    HiiCreateOneOfOptionOpCode (Opts, Id, 0, EFI_IFR_TYPE_NUM_SIZE_32, (UINT64)mDriver[I].OptionNumber + 1);
    N++;
  }

  if (N > 0) {
    HiiCreateSubTitleOpCode (Start, STRING_TOKEN (STR_EMPTY), 0, 0, 0);
    HiiCreateOrderedListOpCode (
      Start,
      KEY_DRIVER_ORDER,
      VARSTORE_ID_CONFIG,
      (UINT16)OFFSET_OF (SETUP_APP_CONFIG, DriverOrder),
      STRING_TOKEN (STR_DRIVER_ORDER),
      STRING_TOKEN (STR_DRIVER_ORDER_HELP),
      0,
      0,
      EFI_IFR_TYPE_NUM_SIZE_32,
      SETUP_APP_MAX_BOOT,
      Opts,
      NULL
      );
  }

  HiiUpdateForm (mHii, &gSetupAppFormSetGuid, FORM_BOOT, Start, Finish);
  HiiFreeOpCodeHandle (Start);
  HiiFreeOpCodeHandle (Finish);
  if (Opts != NULL) {
    HiiFreeOpCodeHandle (Opts);
  }
}

STATIC
VOID
BuildMain (
  VOID
  )
{
  CHAR16  Buf[64];

  HiiSetString (mHii, STRING_TOKEN (STR_FW_VENDOR_VAL), (gST->FirmwareVendor != NULL) ? gST->FirmwareVendor : L"", NULL);
  UnicodeSPrint (Buf, sizeof (Buf), L"0x%08x", gST->FirmwareRevision);
  HiiSetString (mHii, STRING_TOKEN (STR_FW_VERSION_VAL), Buf, NULL);
  UnicodeSPrint (Buf, sizeof (Buf), L"%d.%d", gST->Hdr.Revision >> 16, (gST->Hdr.Revision & 0xFFFF) / 10);
  if (((gST->Hdr.Revision & 0xFFFF) % 10) != 0) {
    UnicodeSPrint (Buf, sizeof (Buf), L"%d.%d.%d", gST->Hdr.Revision >> 16, (gST->Hdr.Revision & 0xFFFF) / 10, (gST->Hdr.Revision & 0xFFFF) % 10);
  }

  HiiSetString (mHii, STRING_TOKEN (STR_UEFI_VER_VAL), Buf, NULL);

  // Live hardware monitor: a Form Browser with a SETUP_MONITOR_PROTOCOL
  // shows it here; other browsers ignore the GUID opcode.
  {
    VOID  *Start;
    VOID  *Finish;

    Start  = HiiAllocateOpCodeHandle ();
    Finish = HiiAllocateOpCodeHandle ();
    if ((Start != NULL) && (Finish != NULL)) {
      UpdateForm (FORM_MAIN, LABEL_MON_START, LABEL_MON_END, Start, Finish);
      HiiCreateGuidOpCode (Start, &gSetupIfrMonitorGuid, NULL, sizeof (EFI_IFR_GUID));
      HiiUpdateForm (mHii, &gSetupAppFormSetGuid, FORM_MAIN, Start, Finish);
    }

    if (Start != NULL) {
      HiiFreeOpCodeHandle (Start);
    }

    if (Finish != NULL) {
      HiiFreeOpCodeHandle (Finish);
    }
  }

  // Hardware summary (build option).
  if (FeaturePcdGet (PcdSetupHwInfo)) {
    VOID  *Start;
    VOID  *Finish;

    Start  = HiiAllocateOpCodeHandle ();
    Finish = HiiAllocateOpCodeHandle ();
    if ((Start != NULL) && (Finish != NULL)) {
      UpdateForm (FORM_MAIN, LABEL_HW_START, LABEL_HW_END, Start, Finish);
      SetupAppAddHwInfo (mHii, Start);
      HiiUpdateForm (mHii, &gSetupAppFormSetGuid, FORM_MAIN, Start, Finish);
    }

    if (Start != NULL) {
      HiiFreeOpCodeHandle (Start);
    }

    if (Finish != NULL) {
      HiiFreeOpCodeHandle (Finish);
    }
  }

  // Language selection (only when there is a choice).
  if (mLangCount > 1) {
    VOID           *Start;
    VOID           *Finish;
    VOID           *Opts;
    UINTN          I;
    CONST CHAR16   *Name;
    CHAR16         Code[16];

    Start  = HiiAllocateOpCodeHandle ();
    Finish = HiiAllocateOpCodeHandle ();
    Opts   = HiiAllocateOpCodeHandle ();
    if ((Start == NULL) || (Finish == NULL) || (Opts == NULL)) {
      return;
    }

    UpdateForm (FORM_MAIN, LABEL_MAIN_START, LABEL_MAIN_END, Start, Finish);
    for (I = 0; I < mLangCount; I++) {
      Name = LanguageName (mLang[I]);
      if (Name == NULL) {
        AsciiStrToUnicodeStrS (mLang[I], Code, ARRAY_SIZE (Code));
        Name = Code;
      }

      HiiCreateOneOfOptionOpCode (Opts, HiiSetString (mHii, 0, (CHAR16 *)Name, NULL), 0, EFI_IFR_TYPE_NUM_SIZE_8, I + 1);
    }

    HiiCreateOneOfOpCode (
      Start,
      KEY_LANGUAGE,
      VARSTORE_ID_CONFIG,
      (UINT16)OFFSET_OF (SETUP_APP_CONFIG, Language),
      STRING_TOKEN (STR_LANGUAGE),
      STRING_TOKEN (STR_LANGUAGE_HELP),
      0,
      EFI_IFR_NUMERIC_SIZE_1,
      Opts,
      NULL
      );
    HiiUpdateForm (mHii, &gSetupAppFormSetGuid, FORM_MAIN, Start, Finish);
    HiiFreeOpCodeHandle (Start);
    HiiFreeOpCodeHandle (Finish);
    HiiFreeOpCodeHandle (Opts);
  }
}

EFI_STATUS
EFIAPI
SetupAppMain (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS                  Status;
  EFI_FORM_BROWSER2_PROTOCOL  *Browser;
  EFI_HII_HANDLE              *All;
  EFI_HII_HANDLE              *Handles;
  EFI_BROWSER_ACTION_REQUEST  Request;
  EFI_GUID                    *Order;
  UINTN                       OrderCount;
  UINTN                       Count;
  UINTN                       I;
  UINTN                       K;
  EFI_GUID                    Guid;
  EFI_STRING_ID               T;
  EFI_STRING_ID               H;

  // Entering Setup: the progress code of the MdeModulePkg front page, for
  // drivers that guard Setup (a Setup password asks for it here).
  REPORT_STATUS_CODE (EFI_PROGRESS_CODE, (EFI_SOFTWARE_DXE_BS_DRIVER | EFI_SW_PC_USER_SETUP));

  Status = gBS->LocateProtocol (&gEfiFormBrowser2ProtocolGuid, NULL, (VOID **)&Browser);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = gBS->LocateProtocol (&gEfiHiiConfigRoutingProtocolGuid, NULL, (VOID **)&mRouting);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  // The configuration varstore is routed through this handle.
  mDriverHandle = NULL;
  Status        = gBS->InstallMultipleProtocolInterfaces (
                         &mDriverHandle,
                         &gEfiDevicePathProtocolGuid,
                         &mDevicePath,
                         &gEfiHiiConfigAccessProtocolGuid,
                         &mConfigAccess,
                         NULL
                         );
  if (EFI_ERROR (Status)) {
    return Status;
  }

  mHii = HiiAddPackages (&gSetupAppFormSetGuid, mDriverHandle, SetupAppVfrBin, SetupAppStrings, NULL);
  if (mHii == NULL) {
    Status = EFI_OUT_OF_RESOURCES;
    goto Uninstall;
  }

  LoadBootOptions ();
  LoadLanguages ();
  BuildMain ();
  BuildAdvanced ();
  BuildBoot ();

  // Root formset first, then promoted formsets in PCD order.
  All        = HiiGetHiiHandles (NULL);
  Order      = (EFI_GUID *)PcdGetPtr (PcdSetupFormSetOrder);
  OrderCount = PcdGetSize (PcdSetupFormSetOrder) / sizeof (EFI_GUID);
  Handles    = AllocateZeroPool ((OrderCount + 2) * sizeof (EFI_HII_HANDLE));
  Count      = 0;
  if (Handles != NULL) {
    Handles[Count++] = mHii;
    for (K = 0; K < OrderCount; K++) {
      for (I = 0; All != NULL && All[I] != NULL; I++) {
        if ((All[I] != mHii) && FormSetInfo (All[I], NULL, &Guid, &T, &H) && CompareGuid (&Guid, &Order[K])) {
          Handles[Count++] = All[I];
          break;
        }
      }
    }

    Request = EFI_BROWSER_ACTION_REQUEST_NONE;
    Status  = Browser->SendForm (Browser, Handles, Count, NULL, 0, NULL, &Request);
    FreePool (Handles);
    if (Request == EFI_BROWSER_ACTION_REQUEST_RESET) {
      gRT->ResetSystem (EfiResetCold, EFI_SUCCESS, 0, NULL);
    }
  }

  if (All != NULL) {
    FreePool (All);
  }

  HiiRemovePackages (mHii);
  if ((mBootOnce >= 0) && ((UINTN)mBootOnce < mBootCount)) {
    gST->ConOut->ClearScreen (gST->ConOut);
    EfiBootManagerBoot (&mBoot[mBootOnce]);
    if (EFI_ERROR (mBoot[mBootOnce].Status)) {
      DEBUG ((DEBUG_ERROR, "SetupApp: boot %s failed: %r\n", mBoot[mBootOnce].Description, mBoot[mBootOnce].Status));
    }
  }

  if (mBoot != NULL) {
    EfiBootManagerFreeLoadOptions (mBoot, mBootCount);
  }

  if (mDriver != NULL) {
    EfiBootManagerFreeLoadOptions (mDriver, mDriverCount);
  }

  if (mDriverShown != NULL) {
    FreePool (mDriverShown);
  }

  if (mBootShown != NULL) {
    FreePool (mBootShown);
  }

Uninstall:
  gBS->UninstallMultipleProtocolInterfaces (
         mDriverHandle,
         &gEfiDevicePathProtocolGuid,
         &mDevicePath,
         &gEfiHiiConfigAccessProtocolGuid,
         &mConfigAccess,
         NULL
         );
  return Status;
}
