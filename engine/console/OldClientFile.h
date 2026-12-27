#pragma once

/**
 * The file of the settings has a second reader: the old 32-bit client, when both are in one folder. Each writes the whole file as it ends. A line
 * the old client does not know it writes back as it was, but of a setting it knows it
 *   - refuses what it cannot do and forgets the line (groundEffectDist over 140),
 *   - brings the value down, or takes it and suffers (farclip, groundEffectDensity),
 *   - leaves the line out when the value is its own default, which is not always ours.
 * So the settings of the graphics that both have are written here under a name of our own, the usual one and 64, and the lines of the old client
 * are written back untouched. In the console and for the interface a setting has its usual name alone.
 *
 * When there is no old client any more, this goes with its calls: Read in the start of the client, the others in ConsoleVar.cpp.
 * The names with 64 are then to be read once more as the usual ones.
 */
namespace OldClientFile {

/// Once, when the file was read and before a setting is made. Without it every setting is written under its usual name.
void Read();

/// The name a setting has in the file. It is good until the next call.
const char* NameOf(const char* setting);

/// Whether it is one of those names itself, which no setting of this client has: only what is typed or read after the file can make it.
bool IsOwnName(const char* setting);

/// Gives the lines of the old client, as they were read. @return false as soon as the callback does
bool WriteOldLines(int (*callback)(const char* name, const char* value, void* arg), void* arg);

} // namespace OldClientFile
