#pragma once

#include <cstdint>

/// Finds the physical damage among the rows of Resistances. After the tables are read.
void InitResistances();

/// The place of the physical damage in Resistances, and the bit of it in a mask of schools.
int32_t GetPhysicalDamageClassID();
uint32_t GetPhysicalDamageClassMask();
