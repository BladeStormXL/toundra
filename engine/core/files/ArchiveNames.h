#pragma once

#include <cstdint>

/**
 * The names of the files the newer data names by number. The archives know a file by its name only: without a storage a number has
 * to become one, and this is the only place where it does. It goes with the archives.
 */
namespace ArchiveNames {

/**
 * The name the tables ModelFilePath, TextureFilePath and SoundFilePath give to a file, else "fdid\<number>.<extension>" when a file of that
 * name is there. The tables are read from the open archives the first time; one that is refused is said once.
 *
 * @return null for a file without a name; else a text that stays for the life of the program. Any thread may ask
 */
const char* Find(uint32_t number);

} // namespace ArchiveNames
