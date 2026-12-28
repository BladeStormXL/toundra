#pragma once

#include <array>
#include <cstdint>
#include <string>
#include "game/extensions/ext_tables.h"

// What the scenes of the texts with the factors of an extension share.

using Factors = std::array<double, EXT_AMOUNT_KINDS>;

/** A factor of its own for each kind, so that a wrong one is seen. */
constexpr Factors PRIMES = { 3, 5, 7, 11, 13, 17, 19, 23, 29, 31, 37, 41, 43, 47 };

void Give(const Factors& factors, uint32_t flags = 0, const char* thousands = nullptr, const char* decimal = nullptr);
Factors AllOf(double factor);

/** The text with its numbers multiplied by PRIMES, "?" when it has not as many as `kinds` says: in their order a letter for
 *  each, '-' for one that stays real. */
std::string Multiplied(const std::string& real, const std::string& kinds);
std::string WithoutNumbers(const std::string& text);
/** Inside a function of "amounts": the tables of the main thread refuse, "rows" answers. */
bool RefusesInside();
void Same(const std::string& what, const std::string& seen, const std::string& expected);
