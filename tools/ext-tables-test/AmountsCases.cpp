// The table "amounts" without a world: what it refuses, the factor of each kind and how a multiplied number is written. What
// a fight shows belongs to the scene "amounts" of tools/scripted-world.
#include <array>
#include <cstdint>
#include <limits>
#include <string>
#include <thread>
#include "game/entities/objects/Types.h"
#include "game/extensions/Amounts.h"
#include "game/extensions/Common.h"
#include "tools/ext-tables-test/Checks.h"

using Amounts::Kind;

static const ext_amounts_api& s_api = ExtensionTables::g_amounts;

/// A factor for each kind, all different.
static std::array<double, EXT_AMOUNT_KINDS> s_factors = { 3, 5, 7, 11, 13, 17, 19, 23, 29, 31, 37, 41, 43, 47 };

static ext_amount_factors Whole(uint32_t flags = 0, const char* thousands = nullptr, const char* decimal = nullptr) {
    return { sizeof(ext_amount_factors), flags, s_factors.data(), EXT_AMOUNT_KINDS, thousands, decimal };
}

static int Give(const ext_amount_factors& factors) {
    return s_api.set_factors(&factors);
}

/// The factors in place are those of the list, for every kind.
static bool AreIn() {
    for (uint32_t i = 0; i < EXT_AMOUNT_KINDS; i++) {
        if (Amounts::Shown(static_cast<Kind>(i), 10.0) != s_factors[i] * 10.0) {
            return false;
        }
    }

    return Amounts::Shown(Kind::None, 10.0) == 10.0;
}

/// One factor for the damage alone.
static int GiveDamage(double factor, uint32_t flags, const char* thousands = nullptr) {
    return Give({ sizeof(ext_amount_factors), flags, &factor, 1, thousands, nullptr });
}

static void RefusalCases() {
    Case("amounts: a damaged list is refused whole, and the one before stays");
    CHECK(!Amounts::g_multiplied && Amounts::Shown(Kind::Damage, -7.0) == -7.0);
    CHECK(Give(Whole()) == 1 && AreIn());

    for (const double factor : { 0.0, -1.0, 1.1e9, std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN() }) {
        auto damaged = s_factors;
        damaged.back() = factor;
        ext_amount_factors given = Whole();
        given.factors = damaged.data();
        CHECK(Give(given) == 0 && AreIn());
    }

    ext_amount_factors small = Whole();
    small.struct_size--;
    ext_amount_factors nothing = Whole();
    nothing.factors = nullptr;
    CHECK(Give(small) == 0 && Give(nothing) == 0 && Give(Whole(4)) == 0 && AreIn());
    CHECK(Give(Whole(0, "")) == 0 && Give(Whole(0, nullptr, "")) == 0 && Give(Whole(0, "12345678")) == 0 && Give(Whole(0, nullptr, "12345678")) == 0 && AreIn());
    std::thread([]() { CHECK(s_api.set_factors(nullptr) == 0 && GiveDamage(2.0, 0) == 0); }).join();
    CHECK(AreIn());

    // A longer list, of a later header: what this client does not know is not read.
    ext_amount_factors longer = Whole(0, "1234567", "1234567");
    longer.count = 0xFFFFFFFF;
    CHECK(Give(longer) == 1 && AreIn());

    // A shorter one: the rest is real.
    CHECK(GiveDamage(1e9, 0) == 1 && Amounts::Shown(Kind::Damage, 2.0) == 2e9 && Amounts::Shown(Kind::Healing, 2.0) == 2.0);

    // Nothing to multiply is no factor at all.
    CHECK(GiveDamage(1.0, EXT_AMOUNTS_SHORT | EXT_AMOUNTS_GROUPED) == 1 && !Amounts::g_multiplied && Amounts::PrintOverHead(Kind::Damage, 1234567) == "1234567");
    CHECK(Give({ sizeof(ext_amount_factors), 0, nullptr, 0, nullptr, nullptr }) == 1 && !Amounts::g_multiplied);
    CHECK(Give(Whole()) == 1 && Amounts::g_multiplied && s_api.set_factors(nullptr) == 1 && !Amounts::g_multiplied);
}

static void TextCases() {
    Case("amounts: whole, grouped and short");
    CHECK(Amounts::Print(Kind::Damage, 2147483647) == "2147483647" && Amounts::Print(Kind::Damage, -5) == "-5" && Amounts::Print(Kind::Damage, 0) == "0");
    // To the nearest one, half away from zero.
    CHECK(GiveDamage(1.5, 0) == 1 && Amounts::Print(Kind::Damage, 3) == "5" && Amounts::Print(Kind::Damage, -3) == "-5" && Amounts::Print(Kind::Damage, -0.1) == "0");
    CHECK(GiveDamage(1e9, 0) == 1 && Amounts::Print(Kind::Damage, 2147483647) == "2147483647000000000");
    CHECK(GiveDamage(1000, EXT_AMOUNTS_GROUPED) == 1 && Amounts::Print(Kind::Damage, 1) == "1,000" && Amounts::Print(Kind::Damage, -123) == "-123,000" && Amounts::Print(Kind::Damage, 0.5) == "500");
    CHECK(Amounts::PrintOverHead(Kind::Damage, 1234567) == "1,234,567,000" && Amounts::Print(Kind::Healing, 1234567) == "1234567");
    // A separator of several bytes, as the French one.
    CHECK(GiveDamage(1000, EXT_AMOUNTS_GROUPED, "\xC2\xA0") == 1 && Amounts::Print(Kind::Damage, 1000) == "1\xC2\xA0" "000\xC2\xA0" "000");

    const auto Short = [](double amount) { return Amounts::PrintOverHead(Kind::Damage, amount); };
    CHECK(GiveDamage(1000, EXT_AMOUNTS_SHORT | EXT_AMOUNTS_GROUPED) == 1);
    CHECK(Short(0.9999) == "999" && Short(1) == "1K" && Short(1.05) == "1K" && Short(1.999) == "1.9K" && Short(9.999) == "9.9K" && Short(10.5) == "10K" && Short(999.999) == "999K");
    CHECK(Short(1000) == "1M" && Short(-1250) == "-1.2M" && Short(1e6) == "1B" && Short(1.2e9) == "1.2T" && Short(1e12) == "1Q" && Short(1.234e15) == "1234Q");
    CHECK(Amounts::Print(Kind::Damage, 1234) == "1,234,000" && Amounts::PrintOverHead(Kind::Healing, 1234) == "1234");
    CHECK(Amounts::OfPower(POWER_TYPE_MANA) == Kind::Mana && Amounts::OfPower(POWER_TYPE_HEALTH) == Kind::None && Amounts::OfPower(POWER_TYPE_ENERGY) == Kind::None);
    CHECK(s_api.set_factors(nullptr) == 1);
}

void AmountsCases() {
    RefusalCases();
    TextCases();
}
