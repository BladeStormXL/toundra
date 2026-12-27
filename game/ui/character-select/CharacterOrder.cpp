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
// The character followed in the lists that do not hold that one, 0 without one.
static uint64_t s_standIn;

static uint32_t PlaceOf(uint64_t guid) {
    const auto found = s_places.find(guid);
    return found != s_places.end() ? found->second : MOST;
}

/// The position the character has in the last list, in the order given; -1 when it is not in it.
static int32_t PositionOf(uint64_t guid) {
    const auto self = std::find(s_sent.begin(), s_sent.end(), guid);

    if (!guid || self == s_sent.end()) {
        return -1;
    }

    const uint32_t place = PlaceOf(guid);
    const auto before = std::count_if(s_sent.begin(), s_sent.end(), [place](uint64_t other) { return PlaceOf(other) < place; });
    // Those the order does not name follow one another as they were sent.
    const auto beside = place == MOST ? std::count_if(s_sent.begin(), self, [](uint64_t other) { return PlaceOf(other) == MOST; }) : 0;
    return static_cast<int32_t>(before + beside);
}

/// The position in the order given of the character followed; -1 when the last list holds none.
static int32_t PositionFollowed() {
    const int32_t position = PositionOf(s_lastPlayed);
    return position >= 0 ? position : PositionOf(s_standIn);
}

/// The number the client kept is a position in `characters`, those of the last list: when none of them is known, the one
/// it names is followed from here on. Past the end it is the first, which is the one selected then.
static void Know(std::span<const CHARACTER_INFO> characters) {
    if (!g_lastCharacterIndexVar || characters.empty() || PositionFollowed() >= 0) {
        return;
    }

    const uint32_t saved = static_cast<uint32_t>(g_lastCharacterIndexVar->m_intValue);
    const bool named = saved < characters.size();
    uint64_t& followed = named && !s_lastPlayed ? s_lastPlayed : s_standIn;
    followed = characters[named ? saved : 0].guid.m_guid;
}

/// Keeps the position of the character followed true. Without one in the last list it is left alone.
static void Keep() {
    const int32_t position = PositionFollowed();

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

/// The place a character has in the list shown, -1 when it is not in it.
static int32_t PlaceShown(uint64_t guid) {
    for (uint32_t i = 0; i < CCharacterSelection::s_characterList.Count(); i++) {
        if (CCharacterSelection::s_characterList[i].m_characterInfo.guid.m_guid == guid) {
            return static_cast<int32_t>(i);
        }
    }

    return -1;
}

int32_t Selected(int32_t saved) {
    for (const uint64_t guid : { s_lastPlayed, s_standIn }) {
        const int32_t place = guid ? PlaceShown(guid) : -1;

        if (place >= 0) {
            return place;
        }
    }

    return saved;
}

int32_t Played(uint64_t guid, int32_t shown) {
    s_lastPlayed = guid;
    s_standIn = 0;
    const int32_t position = PositionOf(guid);
    return position >= 0 ? position : shown;
}

void Forget() {
    g_used = false;
    s_places.clear();
    s_sent.clear();
    s_lastPlayed = 0;
    s_standIn = 0;
}

}
