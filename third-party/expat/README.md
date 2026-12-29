# libexpat

Reads XML, version 2.11.0 (2026-11-23), from
https://github.com/libexpat/libexpat/releases/download/R_2_11_0/expat-2.11.0.tar.gz, SHA-256
`b3e3fcbb629e4d357a9cc0af5b146b85959bcf1cefe87e529d2c0a9234be737f` as published on the page of the release. Licence:
MIT, `COPYING`.

Used for the interface files: those of the client and those of the addons (`engine/ui/xml/XMLTree.cpp`).

## What is here

The files of the upstream library, `lib`, that the build opens, unchanged. `expat_config.h` is ours, in place of the file
the upstream build scripts write.

## What to know

- A file whose entities grow to more than a hundred times its size, past 8 MB, is refused: such a file fills the memory
  on purpose.
- Bytes that are not UTF-8 are refused in the names of the elements and attributes too, not only in the text.
- The random numbers of its tables come from `rand_s`, in `random_rand_s.c`.
- Its authors ask for `-fno-strict-aliasing`, given in `third-party/CMakeLists.txt`.

## What was left out

The other sources of random numbers, the program `xmlwf`, the examples, the tests, the documents and the upstream build
files.

## To update

Copy the same files from the new release, after a check of its SHA-256, look at the list of sources of the upstream
`CMakeLists.txt` for files that came or went, and compare `expat_config.h` with the upstream `expat_config.h.cmake`.
