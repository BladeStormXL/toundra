# PCRE2

Regular expressions, version 10.50, from
https://github.com/PCRE2Project/pcre2/releases/download/pcre2-10.50/pcre2-10.50.tar.gz, SHA-256
`6b82c13aec938cc8187e31d067277160ebd2262524c3ecd2dbf392511d623e4d` as published on the page of the release. Licence:
BSD, 3 clauses, with an exemption for programs, `LICENCE.md`.

Used for the names and the chat: the patterns of the tables, and those the server sends. Only `engine/base/Regex.cpp`
calls it.

## What is here

The files of the upstream library, `src`, that the build opens, for text in UTF-8, unchanged. Two come from upstream under
another name: `pcre2.h` is `pcre2.h.generic`, `pcre2_chartables.c` is `pcre2_chartables.c.dist`. `config.h` is ours, in
place of the file the upstream build scripts write: the letters of every language, and the limits of
`config.h.generic`.

## What was left out

- The compiler to machine code (`pcre2_jit_*`, `deps/sljit`): the client makes no code while it runs, and a pattern of the
  tables takes a few microseconds.
- The text in 16 and 32 bits, the interface of POSIX, the other ways to match and to replace.
- The programs `pcre2grep` and `pcre2test`, the tests, the documents and the upstream build files.

## To update

Copy the same files from the new release, after a check of its SHA-256, look at the list of sources of the upstream
`CMakeLists.txt` for files that came or went, and compare `config.h` with the upstream `config.h.generic`. When a letter
gets a meaning after a backslash, add it to those `Regex.cpp` keeps plain.
