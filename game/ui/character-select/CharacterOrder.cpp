#include "game/ui/character-select/CharacterOrder.h"
#include <algorithm>
#include <unordered_map>
#include <vector>
#include "engine/console/ConsoleVar.h"
#include "game/app/Client.h"
#include "game/network/client-services/ClientServices.h"
#include "game/ui/character-select/CharacterSelection.h"

namespace CharacterOrder {

bool g_used;

// The place of each character the order names.
static std::unordered_map<uint64_t, uint32_t> s_places;
// The characters of the last whole list, as the server sent them.
static std::vector<uint64_t> s_sent;
// The character last played, 0 while it is not known.
static uint64_t s_lastPlayed;

static uint32_t PlaceOf(uint64_t guid) {
    const auto found = s_places.find(guid);
    return found != s_places.end() ? found->second : MOST;
}

/// The position the character has in the last list, in the order given; -1 when it is not in it.
static int32_t PositionOf(uint64_t guid) {
    const auto self = std::find(s_sent.begin(), s_sent.end(), guid);

    if (self == s_sent.end()) {
        return -1;
    }

    const uint32_t place = PlaceOf(guid);
    const auto before = std::count_if(s_sent.begin(), s_sent.end(), [place](uint64_t other) { return PlaceOf(other) < place; });
    // Those the order does not name follow one another as they were sent.
    const auto beside = place == MOST ? std::count_if(s_sent.begin(), self, [](uint64_t other) { return PlaceOf(other) == MOST; }) : 0;
    return static_cast<int32_t>(before + beside);
}

/// The number the client kept is a position in `characters`: from here on the character is known.
static void Know(std::span<const CHARACTER_INFO> characters) {
    if (!s_lastPlayed && g_lastCharacterIndexVar && static_cast<uint32_t>(g_lastCharacterIndexVar->m_intValue) < characters.size()) {
        s_lastPlayed = characters[g_lastCharacterIndexVar->m_intValue].guid.m_guid;
    }
}

/// Keeps the position of the character last played true. That of a character of another list is left alone.
static void Keep() {
    const int32_t position = s_lastPlayed ? PositionOf(s_lastPlayed) : -1;

    if (position >= 0 && g_lastCharacterIndexVar && g_lastCharacterIndexVar->m_intValue != position) {
        g_lastCharacterIndexVar->Set(position, true, false, false, true);
    }
}

static void Remember(std::span<const CHARACTER_INFO> characters) {
    s_sent.clear();

    for (const CHARACTER_INFO& info : characters) {
        s_sent.push_back(info.guid.m_guid);
    }
}

void Set(std::span<const uint64_t> guids) {
    if (!g_used) {
        if (guids.empty()) {
            return;
        }

        g_used = true;

        // The list in place has the order of the server.
        if (g_clientConnection) {
            const TSFixedArray<CHARACTER_INFO>& list = g_clientConnection->m_characterList;
            const std::span<const CHARACTER_INFO> characters(list.m_data, list.m_count);
            Remember(characters);
            Know(characters);
        }
    }

    s_places.clear();

    for (const uint64_t guid : guids) {
        s_places.try_emplace(guid, static_cast<uint32_t>(s_places.size()));
    }

    Keep();
}

void Arrived(std::span<CHARACTER_INFO> characters) {
    Remember(characters);
    std::stable_sort(characters.begin(), characters.end(), [](const CHARACTER_INFO& a, const CHARACTER_INFO& b) { return PlaceOf(a.guid.m_guid) < PlaceOf(b.guid.m_guid); });
    Know(characters);
    Keep();
}

void Emptied() {
    s_sent.clear();
}

int32_t LastPlayed(int32_t saved) {
    for (uint32_t i = 0; s_lastPlayed && i < CCharacterSelection::s_characterList.Count(); i++) {
        if (CCharacterSelection::s_characterList[i].m_characterInfo.guid.m_guid == s_lastPlayed) {
            return static_cast<int32_t>(i);
        }
    }

    return saved;
}

int32_t Played(uint64_t guid, int32_t shown) {
    s_lastPlayed = guid;
    const int32_t position = PositionOf(guid);
    return position >= 0 ? position : shown;
}

void Forget() {
    g_used = false;
    s_places.clear();
    s_sent.clear();
    s_lastPlayed = 0;
}

}
