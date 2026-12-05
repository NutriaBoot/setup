/** @file
  BootScreenLib backend for GUI builds: text in the GuiPkg fonts (also
  Japanese), and drawing on the rotated screen (PcdGuiRotation).

  Copyright (c) 2026, NutriaBoot contributors.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>
#include <Library/GuiLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/PcdLib.h>
#include "BootScreen.h"

#define BS_FONT  GuiFontSmall

STATIC UINT32  mRotation;

EFI_STATUS
BsOpen (
  OUT INT32  *Width,
  OUT INT32  *Height
  )
{
  EFI_GRAPHICS_OUTPUT_PROTOCOL  *Gop;

  if (EFI_ERROR (gBS->HandleProtocol (gST->ConsoleOutHandle, &gEfiGraphicsOutputProtocolGuid, (VOID **)&Gop)) &&
      EFI_ERROR (gBS->LocateProtocol (&gEfiGraphicsOutputProtocolGuid, NULL, (VOID **)&Gop)))
  {
    return EFI_UNSUPPORTED;
  }

  mRotation = PcdGet32 (PcdGuiRotation);
  if ((mRotation == 90) || (mRotation == 270)) {
    *Width  = (INT32)Gop->Mode->Info->VerticalResolution;
    *Height = (INT32)Gop->Mode->Info->HorizontalResolution;
  } else {
    *Width  = (INT32)Gop->Mode->Info->HorizontalResolution;
    *Height = (INT32)Gop->Mode->Info->VerticalResolution;
  }

  return EFI_SUCCESS;
}

BOOLEAN
BsRotated (
  VOID
  )
{
  return (BOOLEAN)(mRotation != 0);
}

/** Off-screen surface of W x H (black), drawn upright on the rotated screen. */
STATIC
BOOLEAN
Surface (
  OUT GUI_SCREEN  *S,
  IN  INT32       W,
  IN  INT32       H
  )
{
  ZeroMem (S, sizeof (*S));
  if ((W <= 0) || (H <= 0) || EFI_ERROR (GuiSurfaceInit (S, W, H))) {
    return FALSE;
  }

  S->Rotation = mRotation;
  return TRUE;
}

VOID
BsDrawImage (
  IN CONST EFI_GRAPHICS_OUTPUT_BLT_PIXEL  *Pixels,
  IN UINT32                               Width,
  IN UINT32                               Height,
  IN INT32                                X,
  IN INT32                                Y
  )
{
  GUI_SCREEN  S;

  if (Surface (&S, (INT32)Width, (INT32)Height)) {
    CopyMem (S.Back, Pixels, (UINTN)Width * Height * sizeof (EFI_GRAPHICS_OUTPUT_BLT_PIXEL));
    GuiSurfaceBlt (&S, X, Y);
    GuiSurfaceFini (&S);
  }
}

VOID
BsFill (
  IN INT32   X,
  IN INT32   Y,
  IN INT32   Width,
  IN INT32   Height,
  IN UINT32  Rgb
  )
{
  GUI_SCREEN  S;
  GUI_RECT    R;

  if (Surface (&S, Width, Height)) {
    R.X = 0;
    R.Y = 0;
    R.W = Width;
    R.H = Height;
    GuiFillRect (&S, R, 0xFF000000u | Rgb);
    GuiSurfaceBlt (&S, X, Y);
    GuiSurfaceFini (&S);
  }
}

INT32
BsTextWidth (
  IN CONST CHAR16  *Text
  )
{
  return GuiTextWidth (BS_FONT, Text);
}

INT32
BsTextHeight (
  VOID
  )
{
  return GuiTextHeight (BS_FONT);
}

VOID
BsText (
  IN INT32         X,
  IN INT32         Y,
  IN CONST CHAR16  *Text,
  IN UINT32        Rgb
  )
{
  GUI_SCREEN  S;
  INT32       W;

  W = GuiTextWidth (BS_FONT, Text);
  if (Surface (&S, W + 2, GuiTextHeight (BS_FONT))) {
    GuiDrawText (&S, 0, 0, W + 2, BS_FONT, Text, 0xFF000000u | Rgb);
    GuiSurfaceBlt (&S, X, Y);
    GuiSurfaceFini (&S);
  }
}
