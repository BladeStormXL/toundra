#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

struct CVar;

/**
 * Settings that an extension declares. Each is a CVar like those of the client, with CVAR_DECLARED: it is kept in the file of the machine, of the
 * account or of the character, and what differs from the client's own is here.
 *   - It stays declared when the account or the character goes, back at its default. Before a file is read for another one, all are at their default.
 *   - A line counts only in the file its setting belongs to. What the file of the machine holds under the name of a setting of the account or of
 *     the character is written back as it was, and never used.
 *   - A name of the client's stays the client's, also when the client registers it later.
 * All of it is of the main thread, but for AccountEnded: a login is answered on the thread of its connection.
 * Until something is declared g_any is false, and the places that read a line, save or change a setting test that or the flag, and do no more.
 */
namespace DeclaredVars {

constexpr uint32_t MOST = 512;
constexpr size_t LONGEST_NAME = 63;
/// The bytes of a name and its value together. The 32-bit client, which may share the file of the machine, writes a line into 260 bytes with a zero
/// at the end: a longer one loses its quote and its line end, and takes the next setting with it when it is read.
constexpr size_t LONGEST_TOGETHER = 251;
/// The most bytes the lines of the account take in its file, and those of the character in its own.
constexpr size_t MOST_SAVED = 32768;

enum class Why : uint32_t {
    None = 0,
    Set = 1,
    Read = 2,
    Ended = 3,
};

using ChangedFn = void (*)(const char* name, const char* value, Why why);
using NoteFn = void (*)(const char* text);

extern bool g_any;
extern std::atomic<bool> g_isAccountGone;

// ---- For who declares

/// @param scope a CVAR_ARCHIVE_SCOPE @return false for a name of the client's, for another default or scope than before, and over the limits
bool Declare(const char* name, const char* value, uint32_t scope);
/// As SetCVar. @return false when it is not declared, when the value cannot be saved, and for the setting that is being told
bool Set(const char* name, const char* value);
/// The default of a setting declared before the files of the machine were read; else null.
const char* Waiting(const char* name);
/// Told after each change of a declared setting; null for nobody. It must return, and may declare, set and call this.
void SetChanged(ChangedFn fn);
/// Where a line for the log goes.
void SetNote(NoteFn fn);

// ---- For the start of the client and for ConsoleVar.cpp

/// The files of the machine were read: what was declared until now becomes settings.
void Start();
/// All settings are gone.
void End();
/// Around the lines of a file. The first file of an account or of a character finds its settings at their default.
void BeginRead(uint32_t scope);
void EndRead();
/// Before a declared setting is read, set or saved: what AccountEnded left to do. Nothing on another thread.
void SettleWork();
inline void Settle() {
    if (g_isAccountGone.load(std::memory_order_acquire)) {
        SettleWork();
    }
}
/// At each frame, on the login screens too.
void Update();
/// One line of the file that is read. @return false when its name is not declared
bool ReadLine(const char* line);
/// The settings of the character of before are gone, and the files are read again for the next one.
void CharacterEnded();
/// Those of the account are, on any thread: the main one puts them back and tells it.
void AccountEnded();
/// Before a value is written. @return false when the old one stays
bool Accepts(CVar& var, const char* value);
/// After another value was written, outside a file.
void Changed(const CVar& var);
/// The client registers a declared name: it is the client's from here on. @return what a file of the machine would have made of it, or null
CVar* GiveToClient(CVar* var);
/// The client registers a console command of that name. @return whether the command there is only the one of a declared setting
bool GivesCommand(const char* name);
/// Before the lines of a scope are written: which of them there is room for.
void BeginSave(uint32_t scope);
bool IsSaved(const CVar& var);
/// Gives the lines of the machine's file that are not used. @return false as soon as the callback does
bool WriteUnusedLines(int32_t (*callback)(const char* name, const char* value, void* arg), void* arg);

} // namespace DeclaredVars
