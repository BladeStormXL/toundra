#include "tools/scripted-world/AmountTexts.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include "game/extensions/Common.h"
#include "tools/scripted-world/ScriptedWorld.h"

static const std::map<char, uint32_t> KINDS = {
    { 'd', EXT_AMOUNT_DAMAGE }, { 'h', EXT_AMOUNT_HEALING }, { 'a', EXT_AMOUNT_ABSORB }, { 'w', EXT_AMOUNT_WEAPON_DAMAGE },
    { 't', EXT_AMOUNT_STAT }, { 'r', EXT_AMOUNT_RATING }, { 'p', EXT_AMOUNT_ATTACK_POWER }, { 's', EXT_AMOUNT_SPELL_POWER },
    { 'A', EXT_AMOUNT_ARMOR }, { 'b', EXT_AMOUNT_BLOCK }, { 'R', EXT_AMOUNT_RESISTANCE }, { 'H', EXT_AMOUNT_HEALTH }, { 'm', EXT_AMOUNT_MANA },
};

void Give(const Factors& factors, uint32_t flags, const char* thousands, const char* decimal) {
    const ext_amount_factors given = { sizeof(given), flags, factors.data(), EXT_AMOUNT_KINDS, thousands, decimal };
    Check(ExtensionTables::g_amounts.set_factors(&given) == 1, "the factors are taken");
}

bool RefusesInside() {
    char text[64];
    const bool isRefused = !ExtensionTables::g_amounts.set_factors(nullptr) && !ExtensionTables::g_spells.description(133, text, sizeof(text)) && !ExtensionTables::g_lua.state();
    return isRefused && ExtensionTables::g_rows.find("Spell", nullptr);
}

Factors AllOf(double factor) {
    Factors factors;
    factors.fill(factor);
    return factors;
}

std::string Multiplied(const std::string& real, const std::string& kinds) {
    std::string text;
    size_t count = 0;

    for (size_t at = 0; at < real.size();) {
        if (real[at] < '0' || real[at] > '9') {
            text += real[at++];
            continue;
        }

        size_t next = std::min(real.find_first_not_of("0123456789", at), real.size());

        if (next + 1 < real.size() && real[next] == '.' && isdigit(static_cast<uint8_t>(real[next + 1]))) {
            next = std::min(real.find_first_not_of("0123456789", next + 1), real.size());
        }

        const std::string number = real.substr(at, next - at);
        at = next;

        if (count == kinds.size()) {
            return "?";
        }

        const char kind = kinds[count++];

        if (kind == '-') {
            text += number;
            continue;
        }

        std::array<char, 40> written;
        snprintf(written.data(), written.size(), "%.15g", std::round(strtod(number.c_str(), nullptr) * PRIMES[KINDS.at(kind)] * 10.0) / 10.0);
        text += written.data();
    }

    return count == kinds.size() ? text : "?";
}

std::string WithoutNumbers(const std::string& text) {
    std::string rest;

    for (const char letter : text) {
        if (!strchr("0123456789.", letter)) {
            rest += letter;
        }
    }

    return rest;
}

void Same(const std::string& what, const std::string& seen, const std::string& expected) {
    Check(seen == expected, "%s: \"%s\" (%s)", what.c_str(), seen.c_str(), expected.c_str());
}
