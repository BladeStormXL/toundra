// The same for its own files: no assembly, no arithmetic coding.
#pragma once

#define BUILD "3.2.2"
#define HIDDEN
#define INLINE __inline__ __attribute__((always_inline))
#define THREAD_LOCAL __thread
#define PACKAGE_NAME "libjpeg-turbo"
#define VERSION "3.2.2"
#define SIZEOF_SIZE_T 8
#define FALLTHROUGH __attribute__((fallthrough));

#ifndef BITS_IN_JSAMPLE
#define BITS_IN_JSAMPLE 8
#endif
