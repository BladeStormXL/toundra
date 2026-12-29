// What the build of PCRE2 is told, in place of the file its own build scripts write. The numbers are those of its config.h.generic.
#pragma once

#define HAVE_ASSERT_H 1
#define HAVE_BUILTIN_ASSUME 1
#define HAVE_BUILTIN_MUL_OVERFLOW 1
#define HAVE_BUILTIN_UNREACHABLE 1
#define HAVE_INTTYPES_H 1
#define HAVE_LIMITS_H 1
#define HAVE_STDINT_H 1
#define HAVE_STDIO_H 1
#define HAVE_STDLIB_H 1
#define HAVE_STRING_H 1

// Text in UTF-8, with the letters of every language. No machine code is made while the client runs.
#define SUPPORT_PCRE2_8 1
#define SUPPORT_UNICODE 1

#define HEAP_LIMIT 20000000
#define LINK_SIZE 2
#define MATCH_LIMIT 10000000
#define MATCH_LIMIT_DEPTH MATCH_LIMIT
#define MAX_NAME_COUNT 10000
#define MAX_NAME_SIZE 128
#define MAX_VARLOOKBEHIND 255
#define NEWLINE_DEFAULT 2
#define PARENS_NEST_LIMIT 250
