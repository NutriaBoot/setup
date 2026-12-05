/** @file
  BootScreenLib - drawing backend shared by the boot screen (BootScreen.c)
  and its two implementations: BackendGui.c (GuiPkg fonts, screen rotation)
  and BackendGop.c (GOP and the HII system font, for text-UI builds).

  Coordinates are on the logical screen, which equals the GOP screen unless
  the GUI backend rotates it.

  Copyright (c) 2026, NutriaBoot contributors.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#ifndef BOOT_SCREEN_H_
#define BOOT_SCREEN_H_

#include <Uefi.h>
#include <Protocol/GraphicsOutput.h>

/** Open the screen; returns the logical size. */
EFI_STATUS
BsOpen (
  OUT INT32  *Width,
  OUT INT32  *Height
  );

/** TRUE when the logical screen is rotated against the GOP screen. */
BOOLEAN
BsRotated (
  VOID
  );

/** Draw an image (top-left at X, Y on the logical screen). */
VOID
BsDrawImage (
  IN CONST EFI_GRAPHICS_OUTPUT_BLT_PIXEL  *Pixels,
  IN UINT32                               Width,
  IN UINT32                               Height,
  IN INT32                                X,
  IN INT32                                Y
  );

/** Fill a rectangle with 0xRRGGBB. */
VOID
BsFill (
  IN INT32   X,
  IN INT32   Y,
  IN INT32   Width,
  IN INT32   Height,
  IN UINT32  Rgb
  );

/** Text metrics of the boot screen font. */
INT32
BsTextWidth (
  IN CONST CHAR16  *Text
  );

INT32
BsTextHeight (
  VOID
  );

/** Draw one line of text on black, top-left at X, Y. */
VOID
BsText (
  IN INT32         X,
  IN INT32         Y,
  IN CONST CHAR16  *Text,
  IN UINT32        Rgb
  );

#endif
