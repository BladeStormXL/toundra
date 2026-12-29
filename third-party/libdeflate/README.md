# libdeflate

The decompression of zlib streams from libdeflate, version 1.27 (2026-12-01), from
https://github.com/ebiggers/libdeflate/releases/download/v1.27/libdeflate-1.27.tar.gz, SHA-256
`fd87458fadf2cbac51d66762c81f41ed7c7a2bb42047f3c4e6cb74675bae9c72` as published with the release. Licence: MIT, `COPYING`.

Used for the blocks of a storage (`engine/casc`): each is a whole stream whose unpacked size is known before, which is what
this library is made for. It looks at the processor when it runs and has a way for each one. zlib stays for the rest, the
streams that come in pieces and all that is compressed.

## What is here

The files the target `libdeflate` builds and the headers they include on a 64-bit x86 processor, at their upstream places,
unchanged.

## What was left out

The compression, the gzip format and its CRC-32, the code for other processors, the programs, the scripts, the documents and
the upstream build files. `libdeflate.h` still declares the functions left out: a call to one compiles and does not link.

## To update

Copy the same files from the new release, after a check of its SHA-256, and look at the list of sources of the upstream
`CMakeLists.txt` for files that came or went. The target is in `third-party/CMakeLists.txt`.
