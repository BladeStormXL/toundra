#include "engine/console/ChangedVars.h"
#include <algorithm>
#include <cstddef>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>
#include "engine/console/ConsoleVar.h"
#include "engine/storm/storm.h"

namespace {

struct Changed {
    std::string name;
    /// The value the function knows.
    std::string before;
};

ChangedVars::ChangedFn s_told;
std::mutex s_lock;
/// In the order they changed, each once.
std::vector<Changed> s_changed;
thread_local bool s_isReading;

bool IsSame(const std::string& one, const std::string& other) {
    return !SStrCmpI(one.c_str(), other.c_str(), STORM_MAX_STR);
}

std::string ValueOf(const CVar& var) {
    return var.m_stringValue.m_str ? var.m_stringValue.m_str : "";
}

/// As GetCVar of a script, which knows neither a line of a file nobody has registered nor what is hidden from it.
bool IsReadable(const CVar& var) {
    return (var.m_flags & (CVAR_FLAGS::CVAR_CODE_REGISTERED | CVAR_FLAGS::CVAR_UNKNOWN_80)) && !(var.m_flags & CVAR_FLAGS::CVAR_HIDDEN);
}

std::optional<Changed> TakeFirst() {
    const std::lock_guard lock(s_lock);

    if (s_changed.empty()) {
        return std::nullopt;
    }

    Changed first = std::move(s_changed.front());
    s_changed.erase(s_changed.begin());
    return first;
}

size_t Count() {
    const std::lock_guard lock(s_lock);
    return s_changed.size();
}

} // namespace

std::atomic<bool> ChangedVars::g_isAsked;

ChangedVars::Reading::Reading() : m_wasReading(std::exchange(s_isReading, true)) {
}

ChangedVars::Reading::~Reading() {
    s_isReading = m_wasReading;
}

void ChangedVars::SetChanged(ChangedFn fn) {
    const std::lock_guard lock(s_lock);
    // A function is told nothing of what changed before it was set.
    s_changed.clear();
    s_told = fn;
    g_isAsked.store(fn != nullptr, std::memory_order_release);
}

void ChangedVars::NoteWork(const CVar& var) {
    if (s_isReading || !IsReadable(var)) {
        return;
    }

    const std::lock_guard lock(s_lock);

    if (std::ranges::none_of(s_changed, [&](const Changed& one) { return IsSame(one.name, var.m_key.m_str); })) {
        s_changed.push_back({ var.m_key.m_str, ValueOf(var) });
    }
}

void ChangedVars::Update() {
    if (!g_isAsked.load(std::memory_order_acquire)) {
        return;
    }

    // Those of now: what the function sets waits for the next frame, or two settings that answer each other would never end.
    for (size_t left = Count(); left && s_told; left--) {
        const std::optional<Changed> changed = TakeFirst();

        if (!changed) {
            return;
        }

        const CVar* const var = CVar::LookupRegistered(changed->name.c_str());

        if (!var || !IsReadable(*var)) {
            continue;
        }

        // Copied: the function may set it again.
        const std::string value = ValueOf(*var);

        if (!IsSame(value, changed->before)) {
            s_told(changed->name.c_str(), value.c_str());
        }
    }
}

void ChangedVars::End() {
    const std::lock_guard lock(s_lock);
    s_changed.clear();
}
