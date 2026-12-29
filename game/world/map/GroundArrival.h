#pragma once

class C3Vector;
class CM2Model;
class CMapObjDef;

/**
 * The ground, the buildings and the objects of the world while their files are on their way to this computer. All of it is for the main thread,
 * and costs nothing while nothing is on its way.
 */
namespace GroundArrival {

enum class Lack {
    OnItsWay, ///< the server is asked for it
    NotMade, ///< this, and what is on this computer but not read, or not set in the world yet
};

/// Puts what is near the view before what is far from it. As often as wanted.
void Rank(const C3Vector& eye);
/// Whether nothing one could bump into on the first steps from a place is still to come, nor its pictures: without them it is not drawn.
bool IsAllHere(const C3Vector& place);
/// Whether the ground somebody stands on, or the building around, is still to come.
bool IsGroundMissing(const C3Vector& place, Lack lack);
/**
 * Whether nothing is under the feet while a model that may be the floor there, as a bridge, is still to come. One is when its box covers the
 * place: the game has a list of the boxes of its models.
 *
 * @param rise  how much higher or lower than the feet the ground may be, for a place somebody only walks to
 * @param mayGuess  whether something near may be it too when its box is not known
 */
bool IsFloorMissing(const C3Vector& feet, float rise, bool mayGuess, Lack lack);
/// Whether something to stand on is under the feet, a fall that does no harm away.
bool HasFloor(const C3Vector& feet);
/// Whether there is land under a place, however deep.
bool IsLandBelow(const C3Vector& place);
/// Whether some of a building is still to come; its pictures too when nothing else is.
bool IsBuildingMissing(CMapObjDef& building, Lack lack);
bool IsModelMissing(const CM2Model& model, Lack lack);
/// Has the files that describe a map as a whole come, behind the loading screen. The map is loaded without those that cannot be had.
void WaitForMap(const char* mapPath, const char* mapName);
/// Whether the player did not want to wait for them: then the map has no ground, and is not to be shown.
bool IsMapMissing();

} // namespace GroundArrival
