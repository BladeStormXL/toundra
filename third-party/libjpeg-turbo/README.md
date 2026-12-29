# libjpeg-turbo

Writes JPEG pictures, version 3.2.2, from
https://github.com/libjpeg-turbo/libjpeg-turbo/releases/download/3.2.2/libjpeg-turbo-3.2.2.tar.gz, SHA-256
`6d47c2b56790451c118a7a5d6a905c7a0f0ca51ba7adeaf5321f576d95ed385a` as published on the page of the release. Licence: that
of the Independent JPEG Group, `README.ijg`; `LICENSE.md` tells which parts have another, of the same kind.

Used for the screenshots (`engine/graphics/images/ImageWriter.cpp`).

## What is here

The files of the upstream library, `src`, that the build of the half that writes opens, unchanged. Those of `src/wrapper`
compile the same file for samples of 8, 12 and 16 bits: the library asks for all three, the client uses the first.
`client` is ours, in place of the files the upstream build scripts write: `jconfig.h`, `jconfigint.h` and `jversion.h`.

## What was left out

- The half that reads: the client reads no JPEG picture through it.
- `simd`, the assembly: a screenshot does not need it.
- The interface `turbojpeg.h`, arithmetic coding, the programs, the tests, the documents and the upstream build files.

## To update

Copy the same files from the new release, after a check of its SHA-256, look at the lists of sources of the upstream
`CMakeLists.txt` for files that came or went, and compare `client` with the upstream `jconfig.h.in`, `jconfigint.h.in` and
`jversion.h.in`.
