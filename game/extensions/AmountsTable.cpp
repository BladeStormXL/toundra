#include "game/extensions/Amounts.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <span>
#include <utility>
#include "game/entities/objects/Types.h"
#include "game/entities/units/Unit.h"
#include "game/entities/units/UnitAuras.h"
#include "game/extensions/Common.h"
#include "game/extensions/Tables.h"

// The table "amounts": one factor for each kind of number, and how a multiplied number is written.

namespace Amounts {
    struct Factors {
        // The last one, always 1, is the one of Kind::None.
        std::array<double, EXT_AMOUNT_KINDS + 1> of;
        uint32_t flags = 0;
        std::string thousands = ",";
        std::string decimal = ".";

        Factors() {
            this->of.fill(1.0);
        }
    };

    static Factors s_factors;
    bool g_multiplied;

    static double FactorOf(Kind kind) {
        return s_factors.of[static_cast<uint32_t>(kind)];
    }

    double Multiply(Kind kind, double value) {
        return value * FactorOf(kind);
    }

    double ShownToCut(Kind kind, float value) {
        // What the float itself is off by, and a few steps of a calculation.
        constexpr double TOLERANCE = 1e-6;
        const double shown = Shown(kind, value);
        const double nearest = std::round(shown);
        return std::fabs(shown - nearest) <= std::fabs(shown) * TOLERANCE ? nearest : shown;
    }

    Kind OfPower(int32_t powerType) {
        return powerType == POWER_TYPE_MANA ? Kind::Mana : Kind::None;
    }

    bool HasFactor(Kind kind) {
        return FactorOf(kind) != 1.0;
    }

    Kind Together(Kinds kinds) {
        std::optional<Kind> first;

        for (uint32_t i = 0; i <= EXT_AMOUNT_KINDS; i++) {
            const Kind kind = static_cast<Kind>(i);

            if (!kinds.Has(kind)) {
                continue;
            }

            if (first && FactorOf(*first) != FactorOf(kind)) {
                return Kind::None;
            }

            first = first.value_or(kind);
        }

        return first.value_or(Kind::None);
    }

    // ---- The texts

    static std::string Digits(double whole) {
        std::string text(static_cast<size_t>(snprintf(nullptr, 0, "%.0f", whole)), '\0');
        snprintf(text.data(), text.size() + 1, "%.0f", whole);
        return text;
    }

    static std::string Grouped(std::string digits) {
        const size_t first = digits.starts_with('-') ? 1 : 0;

        for (size_t at = digits.size(); at > first + 3;) {
            at -= 3;
            digits.insert(at, s_factors.thousands);
        }

        return digits;
    }

    static std::string Short(double value) {
        constexpr std::array UNITS = { 'K', 'M', 'B', 'T', 'Q' };
        // 45 x 1.4 is a hair under 63.
        constexpr double TOLERANCE = 1e-12;
        const double whole = std::trunc(std::fabs(value) * (1.0 + TOLERANCE));
        std::string text = value < 0.0 && whole > 0.0 ? "-" : "";

        if (whole < 1000.0) {
            return text + Digits(whole);
        }

        size_t unit = 0;
        double one = 1000.0;

        while (unit + 1 < UNITS.size() && whole >= one * 1000.0) {
            one *= 1000.0;
            unit++;
        }

        // Cut, not rounded: 1999 is 1.9K. A tenth is written only below ten units.
        const double tenths = std::floor(whole / (one / 10.0));
        text += Digits(std::floor(whole / one));

        if (tenths < 100.0 && std::fmod(tenths, 10.0) != 0.0) {
            text += "." + Digits(std::fmod(tenths, 10.0));
        }

        return text + UNITS[unit];
    }

    std::string Print(Kind kind, double value) {
        // The sum turns -0 into 0.
        std::string digits = Digits(std::round(Shown(kind, value)) + 0.0);
        return HasFactor(kind) && (s_factors.flags & EXT_AMOUNTS_GROUPED) ? Grouped(std::move(digits)) : digits;
    }

    std::string PrintMultiplied(double shown) {
        const double tenths = std::round(shown * 10.0);
        const double decimal = std::fmod(std::fabs(tenths), 10.0);
        const std::string whole = Digits(std::floor(std::fabs(tenths) / 10.0));
        const std::string text = (tenths < 0.0 ? "-" : "") + (s_factors.flags & EXT_AMOUNTS_GROUPED ? Grouped(whole) : whole);
        return decimal == 0.0 ? text : text + s_factors.decimal + Digits(decimal);
    }

    Both<int32_t> Cut(Kind kind, float value) {
        return { static_cast<int32_t>(value), std::trunc(ShownToCut(kind, value)) };
    }

    Both<double> Exact(Kind kind, double value) {
        return { value, Shown(kind, value) };
    }

    std::string Reprint(Kind kind, const char* number) {
        const double value = strtod(number, nullptr);

        if (!HasFactor(kind) || !std::isfinite(value)) {
            return number;
        }

        return strchr(number, '.') ? PrintMultiplied(Multiply(kind, value)) : Print(kind, value);
    }

    std::string AsText(Kind kind, int32_t value) {
        return Print(kind, value);
    }

    std::string AsText(Kind kind, double value) {
        // What the client would write is what is multiplied.
        std::string written(static_cast<size_t>(snprintf(nullptr, 0, "%.1f", value)), '\0');
        snprintf(written.data(), written.size() + 1, "%.1f", value);
        return Reprint(kind, written.c_str());
    }

    std::string AsText(Kind, const char* text) {
        return text;
    }

    std::string AsText(Kind, char letter) {
        return std::string(1, letter);
    }

    std::string AsTexts(std::string_view format) {
        std::string texts;

        for (size_t at = 0; at < format.size(); at++) {
            texts += format[at];

            if (format[at] != '%') {
                continue;
            }

            // Flags, a width, a precision and a size, up to the letter; "2$" says which argument, and stays.
            const size_t letter = format.find_first_not_of("0123456789$.+-# hlLjztIw", at + 1);

            if (letter == std::string_view::npos) {
                break;
            }

            const std::string_view between = format.substr(at + 1, letter - at - 1);
            const bool isText = format[letter] == 's' || format[letter] == '%';
            texts += isText ? between : between.substr(0, between.find('$') + 1);
            texts += isText ? format[letter] : 's';
            at = letter;
        }

        return texts;
    }

    std::string PrintOverHead(Kind kind, double value) {
        return HasFactor(kind) && (s_factors.flags & EXT_AMOUNTS_SHORT) ? Short(Multiply(kind, value)) : Print(kind, value);
    }

    // ---- What the extension gives

    static bool IsFactor(double factor) {
        return factor > 0.0 && factor <= EXT_AMOUNT_FACTOR_MOST;
    }

    static bool ReadSeparator(const char* given, std::string& separator) {
        constexpr size_t LONGEST = 7;

        if (!given) {
            return true;
        }

        const size_t length = strnlen(given, LONGEST + 1);

        if (!length || length > LONGEST) {
            return false;
        }

        separator.assign(given, length);
        return true;
    }

    static std::optional<Factors> Read(const ext_amount_factors& given) {
        if (given.struct_size < sizeof(ext_amount_factors) || (given.flags & ~(EXT_AMOUNTS_SHORT | EXT_AMOUNTS_GROUPED)) || (given.count && !given.factors)) {
            return std::nullopt;
        }

        Factors read;
        read.flags = given.flags;

        for (uint32_t i = 0; i < std::min(given.count, EXT_AMOUNT_KINDS); i++) {
            read.of[i] = given.factors[i];

            if (!IsFactor(read.of[i])) {
                return std::nullopt;
            }
        }

        if (!ReadSeparator(given.thousands, read.thousands) || !ReadSeparator(given.decimal, read.decimal)) {
            return std::nullopt;
        }

        return read;
    }

    static void Take(Factors factors) {
        s_factors = std::move(factors);
        g_multiplied = std::ranges::any_of(s_factors.of, [](double factor) { return factor != 1.0; });
    }
}

namespace ExtensionTables {
    static int ApiSetFactors(const ext_amount_factors* factors) {
        if (!OnMainThread()) {
            return 0;
        }

        std::optional<Amounts::Factors> read = factors ? Amounts::Read(*factors) : Amounts::Factors();

        if (!read) {
            return 0;
        }

        Amounts::Take(std::move(*read));
        return 1;
    }

    // ---- The names of the enchantments

    int (*g_enchantmentText)(uint32_t enchantment, const char* name, int32_t value, char* out, uint32_t size);

    struct EnchantmentCall {
        uint32_t enchantment;
        const char* name;
        int32_t value;
        std::span<char> out;
        bool written;
    };

    static void EnchantmentBody(void* user) {
        EnchantmentCall* call = static_cast<EnchantmentCall*>(user);
        call->written = g_enchantmentText(call->enchantment, call->name, call->value, call->out.data(), static_cast<uint32_t>(call->out.size())) != 0;
    }

    bool EnchantmentTextWork(uint32_t enchantment, const char* name, int32_t value, std::span<char> out) {
        if (!OnMainThread()) {
            return false;
        }

        EnchantmentCall call = { enchantment, name, value, out, false };
        out.front() = '\0';

        {
            // The tooltip is half written: a script, or a change of a widget, could write it again from its start.
            const RefusingMainThread refusing;
            RunFunction("amounts", "set_enchantment_text", EnchantmentBody, &call);
        }

        out.back() = '\0';
        return call.written && out.front();
    }

    static int ApiSetEnchantmentText(int (*fn)(uint32_t enchantment, const char* name, int32_t value, char* out, uint32_t size)) {
        if (!OnMainThread()) {
            return 0;
        }

        g_enchantmentText = fn;
        return 1;
    }

    // ---- The points of the effects

    int (*g_effectPoints)(ext_effect_points* points);
    static AuraPlace s_writtenAura;

    WritesAura::WritesAura(const AuraPlace& aura) : m_outer(std::exchange(s_writtenAura, aura)) {}

    WritesAura::~WritesAura() {
        s_writtenAura = this->m_outer;
    }

    struct PointsCall {
        ext_effect_points points;
        int answer;
    };

    static void PointsBody(void* user) {
        PointsCall* call = static_cast<PointsCall*>(user);
        call->answer = g_effectPoints(&call->points);
    }

    static bool IsPoints(float value) {
        constexpr float MOST = 1e9f;
        return value >= -MOST && value <= MOST;
    }

    int EffectPoints(ext_effect_points& points) {
        if (!g_effectPoints || !OnMainThread()) {
            return 0;
        }

        PointsCall call = { points, 0 };
        call.points.struct_size = sizeof(call.points);
        call.points.unit = s_writtenAura.unit;
        call.points.slot = s_writtenAura.slot;

        {
            // The text is half worked out: another one asked from here would ask again without end.
            const RefusingMainThread refusing;
            RunFunction("amounts", "set_effect_points", PointsBody, &call);
        }

        if ((call.answer != 1 && call.answer != 2) || !IsPoints(call.points.lowest) || !IsPoints(call.points.highest)) {
            return 0;
        }

        points.lowest = call.points.lowest;
        points.highest = call.points.highest;
        return call.answer;
    }

    static int ApiSetEffectPoints(int (*fn)(ext_effect_points* points)) {
        if (!OnMainThread()) {
            return 0;
        }

        g_effectPoints = fn;
        return 1;
    }

    // ---- The auras

    static uint32_t ApiAuraEffects(uint64_t guid, uint32_t slot) {
        if (!OnMainThread()) {
            return 0;
        }

        const Unit unit = Unit::Find(WOWGUID{ guid });
        const AuraData* const aura = unit ? Units::GetAura(unit, slot) : nullptr;
        // An emptied slot keeps what it held but its spell.
        return aura && aura->m_spellId ? aura->m_effects : 0;
    }

    void AmountsForget() {
        StopServing();
        Amounts::Take({});
        g_enchantmentText = nullptr;
        g_effectPoints = nullptr;
    }

    const ext_amounts_api g_amounts = {
        sizeof(ext_amounts_api),
        EXT_AMOUNTS_VERSION,
        ApiSetFactors,
        ApiSetEnchantmentText,
        ApiSetEffectPoints,
        ApiAuraEffects,
    };
}
