#pragma once

#include <cstdint>
#include <span>

struct CHARACTER_INFO;

/**
 * An order given to the characters of the selection screen, in place of the one of the server.
 *
 * It is applied only as a list arrives, so that a position means the same everywhere until the next list. The client keeps
 * the character last played as a position (lastCharacterIndex): once an order was given, that number is always the position
 * in the order given last, whichever order the list in place has, and the character itself is known by its GUID.
 *
 * A list may not hold that character: another realm or account, or it was deleted. The one selected in its place is then
 * followed the same way, and the one last played is still known when its list comes back.
 *
 * Main thread only.
 */
namespace CharacterOrder {

/// The most characters an order names, and the most a list can hold: their number is one byte.
constexpr uint32_t MOST = 255;

/// Whether an order was ever given. While it is false nothing here is called and the client works as without it.
extern bool g_used;

/// These characters first, in this order; the others after them, as the server sent them. Empty: the order of the server.
void Set(std::span<const uint64_t> guids);

/// A whole list has come, in the order of the server: puts it in the order given.
void Arrived(std::span<CHARACTER_INFO> characters);

/// The list in place is no longer that of the realm the client is on.
void Emptied();

/// The place to select in the list shown: that of the character followed; `saved`, the number the client kept, without one.
int32_t Selected(int32_t saved);

/// This character, shown at `shown`, enters the world: the position to keep for it.
int32_t Played(uint64_t guid, int32_t shown);

/// No order was ever given.
void Forget();

}
