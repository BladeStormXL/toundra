#pragma once

// HOOK_POINT("name"): on the line above a function, a point we promise to keep for the extensions. They hook it by this name, which stays
// when the function is renamed or moved. third-party/hook-list/points.txt holds the signature of each: the build stops when one changes.
// HOOK_KEPT: a function no extension can hook by name, because it decides what the script of an addon may do, or because it is part of the
// drawing of the world in a file that also reads or builds it. The files that only draw have no places at all (cmake/Hooks.cmake).
// Both are read by third-party/hook-list in the sources, on one of the lines right above the function.
// In a build without hooks (cmake/Hooks.cmake) they are nothing.
#ifdef TOUNDRA_HOOKABLE
#define HOOK_POINT(name) __attribute__((noinline))
#define HOOK_KEPT __attribute__((patchable_function_entry(0, 0)))
#else
#define HOOK_POINT(name)
#define HOOK_KEPT
#endif
