#pragma once

#include <cstdint>

class C3Vector;

/**
 * The lights the loaded map has by an outline on its ground (ZoneOutlines): those of the newer tables, else the few the 3.3.5 client has in
 * its code for one map.
 */
namespace ZoneLights {

/** With the map, before its other lights: the outlines of the one before are gone. */
void Load(int32_t mapId);

/** Whether the loaded map has outlines from the newer tables. */
bool AreFromTables();

/**
 * Whether an outline of the newer tables on the loaded map names a light: the light then has no ball around its own place, nor is it that of
 * the whole map where there is another. True too when the outline is left out for its condition, but not when it is damaged: the light then
 * keeps its ball.
 */
bool Names(uint32_t lightId);

/** Gives the day and night information the lights of a place, in the order they are blended. */
void AddAt(const C3Vector& place);

} // namespace ZoneLights
