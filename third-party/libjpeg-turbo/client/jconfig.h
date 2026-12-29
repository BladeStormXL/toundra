// What the build of libjpeg-turbo is told, in place of the file its own build scripts write: the interface of version 6b, on Windows.
#pragma once

#define JPEG_LIB_VERSION 62
#define LIBJPEG_TURBO_VERSION 3.2.2
#define LIBJPEG_TURBO_VERSION_NUMBER 3002002

#ifndef BITS_IN_JSAMPLE
#define BITS_IN_JSAMPLE 8
#endif

#ifndef __RPCNDR_H__
typedef unsigned char boolean;
#endif
#define HAVE_BOOLEAN

#if !(defined(_BASETSD_H_) || defined(_BASETSD_H))
typedef short INT16;
typedef signed int INT32;
#endif
#define XMD_H
