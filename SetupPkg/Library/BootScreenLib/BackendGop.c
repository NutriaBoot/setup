/** @file
  BootScreenLib backend for text-UI builds: GOP drawing and the HII system
  font (the console font; Japanese glyphs come from SetupLangLib).

  Copyright (c) 2026, NutriaBoot contributors.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>
#include <Protocol/GraphicsOutput.h>
#include <Protocol/HiiFont.h>
#include <Library/UefiLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include "BootScreen.h"

STATIC EFI_GRAPHICS_OUTPUT_PROTOCOL  *mGop;

EFI_STATUS
BsOpen (
  OUT INT32  *Width,
  OUT INT32  *Height
  )
{
  if (EFI_ERROR (gBS->HandleProtocol (gST->ConsoleOutHandle, &gEfiGraphicsOutputProtocolGuid, (VOID **)&mGop)) &&
      EFI_ERROR (gBS->LocateProtocol (&gEfiGraphicsOutputProtocolGuid, NULL, (VOID **)&mGop)))
  {
    mGop = NULL;
    return EFI_UNSUPPORTED;
  }

  *Width  = (INT32)mGop->Mode->Info->HorizontalResolution;
  *Height = (INT32)mGop->Mode->Info->VerticalResolution;
  return EFI_SUCCESS;
}

BOOLEAN
BsRotated (
  VOID
  )
{
  return FALSE;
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
  if (mGop != NULL) {
    mGop->Blt (mGop, (EFI_GRAPHICS_OUTPUT_BLT_PIXEL *)Pixels, EfiBltBufferToVideo, 0, 0, X, Y, Width, Height, Width * sizeof (EFI_GRAPHICS_OUTPUT_BLT_PIXEL));
  }
}

STATIC
EFI_GRAPHICS_OUTPUT_BLT_PIXEL
Pixel (
  IN UINT32  Rgb
  )
{
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL  P;

  P.Blue     = (UINT8)Rgb;
  P.Green    = (UINT8)(Rgb >> 8);
  P.Red      = (UINT8)(Rgb >> 16);
  P.Reserved = 0;
  return P;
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
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL  P;

  if ((mGop != NULL) && (Width > 0) && (Height > 0)) {
    P = Pixel (Rgb);
    mGop->Blt (mGop, &P, EfiBltVideoFill, 0, 0, X, Y, Width, Height, 0);
  }
}

/** System font: narrow glyphs 8 px, wide (CJK) glyphs 16 px. */
INT32
BsTextWidth (
  IN CONST CHAR16  *Text
  )
{
  INT32  W;

  for (W = 0; *Text != 0; Text++) {
    W += (*Text < 0x1100) ? EFI_GLYPH_WIDTH : 2 * EFI_GLYPH_WIDTH;
  }

  return W;
}

INT32
BsTextHeight (
  VOID
  )
{
  return EFI_GLYPH_HEIGHT;
}

VOID
BsText (
  IN INT32         X,
  IN INT32         Y,
  IN CONST CHAR16  *Text,
  IN UINT32        Rgb
  )
{
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL  Fg;
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL  Bg;

  Fg = Pixel (Rgb);
  Bg = Pixel (0);
  PrintXY ((UINTN)X, (UINTN)Y, &Fg, &Bg, L"%s", Text);
}
