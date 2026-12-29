#pragma once

#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace System_SFile {

/**
 * The files of a folder opened as an archive (Data\patch-x.MPQ\ with loose files). Such an archive has no table of names:
 * each file the client looks for is asked of the disk, once for each folder above the archive that has it. The folder is
 * listed when it opens, and again after the system says its tree changed: a file the list has not is not asked of the disk.
 * The list only answers "not there"; a file it has, and every name it cannot answer for, still goes to the disk.
 */
class DirectPathIndex {
    public:
    /** The number of the file of a name, given from the folder; 0 for none. */
    using NUMBER_OF = uint32_t (*)(const char* name);

    /**
     * `directory` is the absolute path of the folder, in UTF-8 as the engine's paths are, with its last separator. `numberOf` is asked for
     * each file listed, so that FindNumber answers; null when nobody asks.
     */
    explicit DirectPathIndex(const char* directory, NUMBER_OF numberOf = nullptr);
    ~DirectPathIndex();

    /** False when the folder surely has no file of this name, given from the folder. */
    bool MayHaveFile(const char* name);
    /** The name, given from the folder, of a file listed with this number: any of them when there are several. */
    bool FindNumber(uint32_t number, std::string& name);

    private:
    std::mutex m_lock;
    // In the system's code page, as the folder holding it.
    std::string m_directory;
    std::string m_parent;
    NUMBER_OF m_numberOf;
    // The hashed names of the files, sorted.
    std::vector<uint64_t> m_files;
    // Also those of a folder whose list cannot stand for it.
    std::unordered_map<uint32_t, std::string> m_numbers;
    // Tells a change in the folder's tree; null while the folder cannot be listed.
    void* m_change = nullptr;
    // Tells a folder renamed, made or removed next to it: the folder itself may be another one then.
    void* m_parentChange = nullptr;
    uint64_t m_listedAt = 0;
    bool m_listed = false;
    bool m_changed = false;

    bool IsCurrent();
    void Open();
    void List();
    bool ListFolder(const std::string& folder, const std::string& prefix);
};

}
