#pragma once

class C3Vector;

/**
 * The ground, the buildings and the objects of the world while their files are on their way to this computer. All of it is for the main thread,
 * and costs nothing while nothing is on its way.
 */
namespace GroundArrival {

/// Puts what is near the view before what is far from it. As often as wanted.
void Rank(const C3Vector& eye);
/// Whether nothing one could bump into on the first steps from a place is still to come, nor its pictures: without them it is not drawn.
bool IsAllHere(const C3Vector& place);
/// Whether one can stand at a place: its ground is here, and the building it is in.
bool IsGroundHere(const C3Vector& place);
/// Has the files that describe a map as a whole come, behind the loading screen. The map is loaded without those that cannot be had.
void WaitForMap(const char* mapPath, const char* mapName);

} // namespace GroundArrival
