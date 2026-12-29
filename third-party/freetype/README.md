# FreeType

Draws the letters of the fonts, version 2.15.0 (2026-10-12), from
https://download.savannah.gnu.org/releases/freetype/freetype-2.15.0.tar.gz, SHA-256
`9186627467a616d9a9e3e574748ac0c45fa77398e6364edef3041a8ba8d92f64`. Its SHA-1,
`a28dbab6c7dd2d49d2987cbd93f2d485ed888b34`, is the one https://sourceforge.net/projects/freetype publishes for the same
file. Licence: the FreeType licence, `docs/FTL.TXT`, one of the two `LICENSE.TXT` offers.

Used by `engine/graphics/fonts`.

## What is here

The files of the upstream modules `base`, `truetype`, `cff`, `psaux`, `psnames`, `sfnt`, `smooth` and `raster` that the
build opens, at their upstream places. `client` is ours: `ftmodule.h`, the list of the modules, and `ftoption.h`, the
options, both named to the build by `FT_CONFIG_MODULES_H` and `FT_CONFIG_OPTIONS_H`.

## What was changed

`src/sfnt/ttkern.c`, in two places marked "Changed here". The length of a table of kerning is held in 16 bits, and some
well known fonts (Calibri, Cambria, Constantia, Corbel) have one of more than 64 KiB: upstream reads it up to the length
written, and most of the pairs are lost. The number of pairs tells the real length when its low 16 bits are those written.

## What was left out

- The modules for the fonts of Type 1, of Windows (`.fon`), and the bitmap fonts of other systems, and the automatic
  hinting: the client asks for letters without hinting, so the programs of the fonts never run either.
- Compressed fonts, fonts with axes, colours, and the settings read from the environment (`client/ftoption.h`).
- The tests, the tools, the documents and the upstream build files.

## To update

Copy the same files from the new release, after a check of its sum, make the change above again if upstream has not, and
compare `client/ftoption.h` with the upstream `include/freetype/config/ftoption.h`. The width of a letter decides where a
line of text ends: compare the advances and the kerning of the fonts of the game before and after.
