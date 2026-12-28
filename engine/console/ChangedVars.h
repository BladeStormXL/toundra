#pragma once

#include <atomic>

struct CVar;

/**
 * Tells one function of the settings that have another value than before, whoever gave it to them: a script, the console, the client or an extension.
 *
 * They are told at the next frame, on the main thread, each once and with the value it has then. So a setting that another thread changes, or that
 * the client changes in the middle of its work, is told when that work is done; and one the function sets itself comes a frame later. What a file
 * gives is no change, and neither is the value a setting begins with.
 *
 * Until a function asks, a setting that changes costs the test of g_isAsked.
 */
namespace ChangedVars {

using ChangedFn = void (*)(const char* name, const char* value);

extern std::atomic<bool> g_isAsked;

/// Null for nobody. What changed before is not told.
void SetChanged(ChangedFn fn);
/// At each frame, on the login screens too.
void Update();
/// All settings are gone.
void End();

/// The lines of a file are read on this thread, until it goes.
class Reading {
    public:
    Reading();
    Reading(const Reading&) = delete;
    Reading& operator=(const Reading&) = delete;
    ~Reading();

    private:
    const bool m_wasReading;
};

void NoteWork(const CVar& var);

/// Before a value takes the place of another one. On any thread.
inline void Note(const CVar& var) {
    if (g_isAsked.load(std::memory_order_acquire)) {
        NoteWork(var);
    }
}

} // namespace ChangedVars
