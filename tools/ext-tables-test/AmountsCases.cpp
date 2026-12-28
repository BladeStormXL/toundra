// The table "amounts" without a world: what it refuses, the factor of each kind and how a multiplied number is written. What
// a fight shows belongs to the scene "amounts" of tools/scripted-world.
#include <array>
#include <cstdint>
#include <cstring>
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
    // A product a hair under the whole number is that number; one that is really under it is cut.
    CHECK(GiveDamage(1.4, EXT_AMOUNTS_SHORT) == 1 && Short(45) == "63" && Short(-45) == "-63" && Short(44) == "61" && Short(-0.5) == "0");
    CHECK(GiveDamage(2.3, EXT_AMOUNTS_SHORT) == 1 && Short(50000) == "115K" && Short(-50000) == "-115K" && Short(49999) == "114K");
    CHECK(GiveDamage(1.1, EXT_AMOUNTS_SHORT) == 1 && Short(3e6) == "3.3M" && Short(1e9) == "1.1B");
    CHECK(GiveDamage(1000, EXT_AMOUNTS_SHORT | EXT_AMOUNTS_GROUPED) == 1);
    CHECK(Amounts::Print(Kind::Damage, 1234) == "1,234,000" && Amounts::PrintOverHead(Kind::Healing, 1234) == "1234");
    CHECK(Amounts::OfPower(POWER_TYPE_MANA) == Kind::Mana && Amounts::OfPower(POWER_TYPE_HEALTH) == Kind::None && Amounts::OfPower(POWER_TYPE_ENERGY) == Kind::None);
    CHECK(s_api.set_factors(nullptr) == 1);
}

static void SpellTextCases() {
    Case("amounts: the numbers of a text, with a decimal and in a format");
    constexpr uint32_t GROUPED = EXT_AMOUNTS_GROUPED;
    CHECK(Give(Whole(GROUPED, nullptr, ",")) == 1);
    CHECK(Amounts::Reprint(Kind::Damage, "1234") == "3,702" && Amounts::Reprint(Kind::Damage, "-0") == "0" && Amounts::Reprint(Kind::Damage, "inf") == "inf");
    CHECK(Amounts::Reprint(Kind::Damage, "2.5") == "7,5" && Amounts::Reprint(Kind::Damage, "-2.50") == "-7,5" && Amounts::Reprint(Kind::Healing, "2.40") == "12" && Amounts::Reprint(Kind::Damage, "1234.56") == "3,703,7");
    CHECK(Amounts::Reprint(Kind::None, "1234.50") == "1234.50" && Amounts::AsText(Kind::Damage, 12.34) == "36,9");
    CHECK(GiveDamage(1.5, GROUPED) == 1 && Amounts::Reprint(Kind::Damage, "0.3") == "0.5" && Amounts::Reprint(Kind::Damage, "1") == "2" && Amounts::Reprint(Kind::Healing, "1.25") == "1.25");

    CHECK(Give(Whole(GROUPED)) == 1);
    CHECK(Amounts::AsTexts("%d a %.1f 100%% %s %.3s %2$d%1$-5.2f %+d%") == "%s a %s 100%% %s %.3s %2$s%1$s %s%");
    CHECK(Amounts::AsTexts("%ld %c %x %hu") == "%s %s %s %s");
    // As the client sets it at its start: a format may say which argument it takes.
    int32_t ordered = 1;
    StormSetOption(STORM_OPTION_ORDERED_PRINTF_ENABLED, &ordered, sizeof(ordered));
    std::array<char, 32> text;
    Amounts::Write(text.data(), text.size(), Kind::Mana, "%d %s", 1000, "Mana");
    CHECK(!strcmp(text.data(), "47,000 Mana"));
    Amounts::Write(text.data(), text.size(), Kind::Mana, "%2$d for %1$d", 1000, 5);
    CHECK(!strcmp(text.data(), "235 for 47,000"));
    Amounts::Write(text.data(), text.size(), Kind::None, "%d %.1f", 1000, 2.5f);
    CHECK(!strcmp(text.data(), "1000 2.5"));
    // A sign, and numbers worked out before: the client writes 100 and 151, or cuts what was multiplied.
    const auto Weapon = [&] { Amounts::Write(text.data(), text.size(), Kind::WeaponDamage, "%c%d - %d, %.1f", '+', Amounts::Cut(Kind::WeaponDamage, 100.4f), Amounts::Both<int32_t>{ 151, 1505.0 }, Amounts::Exact(Kind::WeaponDamage, 12.34)); };
    Weapon();
    CHECK(!strcmp(text.data(), "+1,305 - 1,505, 160.4"));
    CHECK(s_api.set_factors(nullptr) == 1);
    Weapon();
    CHECK(!strcmp(text.data(), "+100 - 151, 12.3"));
    CHECK(Give(Whole(GROUPED)) == 1);
    // Cut, and always ended.
    Amounts::Write(text.data(), 6, Kind::Mana, "%d", 1000000);
    CHECK(!strcmp(text.data(), "47,00"));

    Case("amounts: a number of several kinds");
    Amounts::Kinds kinds;
    CHECK(Amounts::Together(kinds) == Kind::None);
    kinds.Add(Kind::Damage);
    CHECK(Amounts::Together(kinds) == Kind::Damage);
    kinds.Add(Kind::Healing);
    CHECK(Amounts::Together(kinds) == Kind::None);
    const std::array<double, 2> same = { 4.0, 4.0 };
    CHECK(Give({ sizeof(ext_amount_factors), 0, same.data(), 2, nullptr, nullptr }) == 1 && Amounts::Multiply(Amounts::Together(kinds), 10.0) == 40.0);
    kinds.Add(Kind::None);
    CHECK(Amounts::Together(kinds) == Kind::None);
    CHECK(s_api.set_factors(nullptr) == 1);
}

void AmountsCases() {
    RefusalCases();
    TextCases();
    SpellTextCases();
}
