/** @file
  Independent HII Form Browser: internal model.

  The engine parses IFR from the HII database into formsets / forms /
  statements, evaluates IFR expressions, keeps an edit copy and a saved copy
  of every storage, and talks to drivers through HII Config Routing and
  Config Access. Rendering is delegated to SetupUiLib.

  Copyright (c) 2026, edk2-setup contributors.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#ifndef FORM_BROWSER_H_
#define FORM_BROWSER_H_

#include <Uefi.h>
#include <Guid/MdeModuleHii.h>
#include <Guid/SetupPkgGuids.h>
#include <Protocol/FormBrowser2.h>
#include <Protocol/FormBrowserEx.h>
#include <Protocol/FormBrowserEx2.h>
#include <Protocol/HiiDatabase.h>
#include <Protocol/HiiString.h>
#include <Protocol/HiiConfigRouting.h>
#include <Protocol/HiiConfigAccess.h>
#include <Protocol/SetupMonitor.h>
#include <Protocol/HiiPopup.h>
#include <Protocol/RegularExpressionProtocol.h>
#include <Protocol/DevicePath.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Library/DebugLib.h>
#include <Library/PrintLib.h>
#include <Library/HiiLib.h>
#include <Library/DevicePathLib.h>
#include <Library/SetupUiLib.h>
#include <Library/SetupLangLib.h>

///
/// Question / expression value. Same layout as the EDK II display engine's
/// EFI_HII_VALUE, defined here so the browser does not depend on
/// EDKII_FORM_DISPLAY_ENGINE_PROTOCOL headers. Buffer is owned unless noted.
///
typedef struct {
  UINT8                 Type;
  UINT8                 *Buffer;
  UINT16                BufferLen;
  EFI_IFR_TYPE_VALUE    Value;
} FB_VALUE;

#define EFI_HII_VALUE  FB_VALUE

#define FB_MAX_COND        16          ///< nesting of suppressif/grayoutif/disableif
#define FB_MAX_FORM_DEPTH  32

typedef enum {
  FbStorageNone = 0,
  FbStorageBuffer,          ///< EFI_IFR_VARSTORE (driver buffer via Config Access)
  FbStorageNameValue,       ///< EFI_IFR_VARSTORE_NAME_VALUE
  FbStorageEfiBuffer,       ///< EFI_IFR_VARSTORE_EFI (buffer kept in an EFI variable)
  FbStorageEfiVariable      ///< legacy EFI_IFR_VARSTORE_EFI: one variable per question
} FB_STORAGE_TYPE;

typedef struct {
  CHAR16    *Name;
  CHAR16    *Value;          ///< edit value (hex string as in <ConfigResp>)
  CHAR16    *Saved;
  UINT8     *Raw;            ///< legacy EFI variable storage: edit bytes
  UINT8     *RawSaved;       ///< bytes as last loaded/saved
  UINTN     RawSize;
  UINTN     RawSavedSize;
} FB_NAME_VALUE;

typedef struct {
  UINT32             Signature;
  LIST_ENTRY         Link;
  FB_STORAGE_TYPE    Type;
  EFI_VARSTORE_ID    VarStoreId;
  EFI_GUID           Guid;
  CHAR16             *Name;          ///< ASCII name from IFR, converted
  UINT16             Size;
  UINT32             Attributes;
  UINT8              *Edit;          ///< Buffer / EfiBuffer: edit copy
  UINT8              *Saved;         ///< Buffer / EfiBuffer: copy as last loaded/saved
  UINT8              *Valid;         ///< per-byte: covered by a question
  FB_NAME_VALUE      *Nv;            ///< NameValue entries / EfiVariable variables
  UINTN              NvCount;
  CHAR16             *ConfigHdr;     ///< GUID=..&NAME=..&PATH=..
  BOOLEAN            Loaded;
  BOOLEAN            LoadFailed;
} FB_STORAGE;

#define FB_STORAGE_SIGNATURE  SIGNATURE_32 ('F', 'B', 'S', 'T')

///
/// Expression: a byte range of IFR opcodes in RPN order (ends at the
/// matching EFI_IFR_END of the expression's parent scope).
///
typedef struct {
  UINT8    *Start;
  UINT8    *End;
} FB_EXPR;

typedef enum {
  FbCondSuppress = 0,
  FbCondGrayOut,
  FbCondDisable
} FB_COND_KIND;

typedef struct {
  FB_COND_KIND    Kind;
  FB_EXPR         Expr;
} FB_COND;

typedef enum {
  FbCheckInconsistent = 0,   ///< inconsistentif: checked on change, blocks it
  FbCheckNoSubmit,           ///< nosubmitif: checked before save, blocks it
  FbCheckWarning             ///< warningif: shown, does not block
} FB_CHECK_KIND;

typedef struct {
  FB_CHECK_KIND    Kind;
  EFI_STRING_ID    Error;
  FB_EXPR          Expr;
} FB_CHECK;

typedef struct {
  EFI_STRING_ID     Text;
  UINT8             Flags;
  EFI_HII_VALUE     Value;
  UINT32            CondCount;
  FB_COND           Cond[4];
} FB_OPTION;

typedef struct {
  UINT16            DefaultId;
  EFI_HII_VALUE     Value;          ///< constant default
  FB_EXPR           Expr;           ///< or an expression (Start != NULL)
} FB_DEFAULT;

typedef struct _FB_FORMSET FB_FORMSET;
typedef struct _FB_FORM    FB_FORM;

typedef struct {
  UINT32               Signature;
  LIST_ENTRY           Link;
  FB_FORM              *Form;
  UINT8                *OpCode;        ///< raw IFR opcode (inside FormSet->Ifr)
  UINT8                Op;
  EFI_STRING_ID        Prompt;
  EFI_STRING_ID        Help;
  EFI_STRING_ID        TextTwo;
  UINT8                Flags;          ///< statement flags (subtitle horizontal etc.)
  // Question part
  BOOLEAN              IsQuestion;
  EFI_QUESTION_ID      QuestionId;
  EFI_VARSTORE_ID      VarStoreId;
  FB_STORAGE           *Storage;
  UINT16               VarOffset;      ///< buffer storages
  EFI_STRING_ID        VarName;        ///< name/value storages
  UINT16               Width;          ///< bytes in storage (bits when BitField)
  BOOLEAN              BitField;       ///< EDK II bit varstore: VarOffset/Width in bits
  UINT8                QuestionFlags;
  EFI_HII_VALUE        Value;          ///< current (edit) value; Buffer for string/ordered/password
  UINT8                ValueType;      ///< EFI_IFR_TYPE_xxx of numeric values
  // Numeric / checkbox / oneof
  UINT64               Min;
  UINT64               Max;
  UINT64               Step;
  UINT8                NumFlags;
  // String / password
  UINT8                MinSize;
  UINT8                MaxSize;
  // Ordered list
  UINT8                MaxContainers;
  // Options
  FB_OPTION            *Options;
  UINTN                OptionCount;
  // Ref
  EFI_FORM_ID          RefFormId;
  EFI_QUESTION_ID      RefQuestionId;
  EFI_GUID             RefFormSetId;
  EFI_STRING_ID        RefDevicePath;
  BOOLEAN              RefFromValue;   ///< REF5: target taken from the question value
  // Defaults, checks, value expressions
  FB_DEFAULT           *Defaults;
  UINTN                DefaultCount;
  FB_CHECK             *Checks;
  UINTN                CheckCount;
  FB_EXPR              ValueExpr;      ///< EFI_IFR_VALUE inside the question
  FB_EXPR              ReadExpr;
  FB_EXPR              WriteExpr;
  // Conditions (outer suppressif/grayoutif/disableif scopes)
  UINT32               CondCount;
  FB_COND              Cond[FB_MAX_COND];
  BOOLEAN              Unsupported;    ///< parse / expression problem: never edited
  BOOLEAN              Monitor;        ///< SETUP_IFR_MONITOR_GUID: live hardware monitor
  CHAR16               *UnsupportedWhy;
  BOOLEAN              ValueValid;     ///< value could be read
  UINT16               RefreshInterval;
} FB_STATEMENT;

#define FB_STATEMENT_SIGNATURE  SIGNATURE_32 ('F', 'B', 'S', 'M')

struct _FB_FORM {
  UINT32           Signature;
  LIST_ENTRY       Link;
  FB_FORMSET       *FormSet;
  EFI_FORM_ID      FormId;
  EFI_STRING_ID    Title;
  BOOLEAN          Modal;
  LIST_ENTRY       Statements;
  UINT32           CondCount;          ///< form-level suppressif
  FB_COND          Cond[4];
  UINT8            RuleId[16];
  FB_EXPR          Rule[16];
  UINTN            RuleCount;
};

#define FB_FORM_SIGNATURE  SIGNATURE_32 ('F', 'B', 'F', 'M')

struct _FB_FORMSET {
  UINT32                            Signature;
  LIST_ENTRY                        Link;
  EFI_HII_HANDLE                    HiiHandle;
  EFI_HANDLE                        DriverHandle;
  EFI_HII_CONFIG_ACCESS_PROTOCOL    *ConfigAccess;
  EFI_DEVICE_PATH_PROTOCOL          *DevicePath;
  EFI_GUID                          Guid;
  EFI_STRING_ID                     Title;
  EFI_STRING_ID                     Help;
  EFI_GUID                          ClassGuid[3];
  UINTN                             ClassGuidCount;
  UINT8                             *Ifr;          ///< private copy of the form package IFR
  UINTN                             IfrSize;
  LIST_ENTRY                        Forms;
  LIST_ENTRY                        Storages;
  UINT16                            DefaultIds[8];
  UINTN                             DefaultIdCount;
  BOOLEAN                           HasUnsupported;
  UINTN                             ParseErrors;
};

#define FB_FORMSET_SIGNATURE  SIGNATURE_32 ('F', 'B', 'F', 'S')

#define FB_STATEMENT_FROM_LINK(L)  ((FB_STATEMENT *)BASE_CR (L, FB_STATEMENT, Link))
#define FB_FORM_FROM_LINK(L)       ((FB_FORM *)BASE_CR (L, FB_FORM, Link))
#define FB_FORMSET_FROM_LINK(L)    ((FB_FORMSET *)BASE_CR (L, FB_FORMSET, Link))
#define FB_STORAGE_FROM_LINK(L)    ((FB_STORAGE *)BASE_CR (L, FB_STORAGE, Link))

//
// Globals
//
extern EFI_HII_DATABASE_PROTOCOL        *gFbHiiDatabase;
extern EFI_HII_STRING_PROTOCOL          *gFbHiiString;
extern EFI_HII_CONFIG_ROUTING_PROTOCOL  *gFbConfigRouting;

///
/// Browsing session: formsets opened by one SendForm call.
///
typedef struct {
  LIST_ENTRY                    FormSets;          ///< FB_FORMSET
  FB_FORMSET                    *CurrentFormSet;
  FB_FORM                       *CurrentForm;
  SUI_CONTEXT                   *Ui;
  EFI_BROWSER_ACTION_REQUEST    ActionRequest;
  BOOLEAN                       Exit;
  BOOLEAN                       ResetRequired;
  BOOLEAN                       ReconnectRequired;
  CHAR16                        *Notice;
} FB_SESSION;

extern FB_SESSION  *gFbSession;

//
// IfrParse.c
//
EFI_STATUS FbParseFormSet (IN EFI_HII_HANDLE Handle, IN EFI_GUID *FormSetGuid OPTIONAL, OUT FB_FORMSET **FormSet);
VOID       FbFreeFormSet (IN FB_FORMSET *FormSet);
FB_FORM   *FbFindForm (IN FB_FORMSET *FormSet, IN EFI_FORM_ID FormId);
FB_STATEMENT *FbFindQuestion (IN FB_FORMSET *FormSet, IN EFI_QUESTION_ID QuestionId);
FB_STORAGE   *FbFindStorage (IN FB_FORMSET *FormSet, IN EFI_VARSTORE_ID Id);
BOOLEAN    FbHandleHasFormSetClass (IN EFI_HII_HANDLE Handle, IN CONST EFI_GUID *ClassGuid, OUT EFI_GUID *FormSetGuid OPTIONAL);

//
// Expression.c
//
EFI_STATUS FbEvaluate (IN FB_FORMSET *FormSet, IN FB_FORM *Form, IN FB_STATEMENT *This OPTIONAL, IN FB_EXPR *Expr, OUT EFI_HII_VALUE *Result);
/** Evaluate as boolean; on error returns FALSE and sets *Error. */
BOOLEAN    FbEvalBool (IN FB_FORMSET *FormSet, IN FB_FORM *Form, IN FB_STATEMENT *This OPTIONAL, IN FB_EXPR *Expr, OUT BOOLEAN *Error);
VOID       FbFreeValue (IN EFI_HII_VALUE *V);
INTN       FbCompareValue (IN EFI_HII_VALUE *A, IN EFI_HII_VALUE *B, OUT BOOLEAN *Ok);

//
// Storage.c
//
EFI_STATUS FbLoadStorage (IN FB_FORMSET *FormSet, IN FB_STORAGE *Storage);
EFI_STATUS FbLoadAllStorages (IN FB_FORMSET *FormSet);
EFI_STATUS FbGetQuestionValue (IN FB_FORMSET *FormSet, IN FB_STATEMENT *St);
EFI_STATUS FbSetQuestionValue (IN FB_FORMSET *FormSet, IN FB_STATEMENT *St, IN EFI_HII_VALUE *Value);
BOOLEAN    FbStorageDirty (IN FB_STORAGE *Storage);
BOOLEAN    FbFormSetDirty (IN FB_FORMSET *FormSet);
EFI_STATUS FbSubmitFormSet (IN FB_FORMSET *FormSet, OUT CHAR16 **FailedNames);
VOID       FbDiscardFormSet (IN FB_FORMSET *FormSet);
EFI_STATUS FbLoadDefaults (IN FB_FORMSET *FormSet, IN UINT16 DefaultId);
EFI_STATUS FbBrowserCallbackData (IN FB_FORMSET *FormSet, IN OUT UINTN *Size, IN OUT EFI_STRING Results, IN BOOLEAN Retrieve, IN CONST EFI_GUID *Guid OPTIONAL, IN CONST CHAR16 *Name OPTIONAL);
UINT64     FbValueToU64 (IN EFI_HII_VALUE *V);
VOID       FbSetU64 (IN OUT EFI_HII_VALUE *V, IN UINT8 Type, IN UINT64 X);

//
// Browser.c
//
EFI_STATUS FbRunSession (IN EFI_HII_HANDLE *Handles, IN UINTN Count, IN EFI_GUID *FormSetGuid OPTIONAL, IN EFI_FORM_ID FormId, OUT EFI_BROWSER_ACTION_REQUEST *ActionRequest OPTIONAL);
CHAR16    *FbGetString (IN FB_FORMSET *FormSet, IN EFI_STRING_ID Id);
EFI_STATUS FbCallback (IN FB_FORMSET *FormSet, IN EFI_BROWSER_ACTION Action, IN FB_STATEMENT *St, IN EFI_HII_VALUE *Value, OUT EFI_BROWSER_ACTION_REQUEST *Request);

//
// Popup.c
//
extern EFI_HII_POPUP_PROTOCOL  gFbHiiPopup;

#endif
