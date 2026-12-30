#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <vector>
#include "engine/programs/ProgramList.h"

namespace Programs {

/**
 * The folder of the client, as far as a server puts programs into it: WarcraftXL64.dll and the folders of Extensions. What it needs for that is in
 * the folder "Extensions.server" of Data, which may be on another disk:
 *
 *   lock      held while the programs are loaded, and by who changes them
 *   record    what a server put there, with its SHA-256
 *   pending   the list of a change that has begun: the change is ended before anything is loaded
 *   new\      the files of that change, whole and checked; also those of the next one while they are brought
 *   old\      programs that were in use when they were replaced; they go at a later start
 *   kept\     what the player had put where a file of the set had to go
 *   log.txt   what was done, for the player; written by who uses this class
 *
 * A change goes from one set to the next in one step, as seen by who loads: Check and Finish answer yes for a whole set only, the files that
 * have to be gone included. One thread uses it.
 */
class ProgramFolder {
    public:
    /// Gives the bytes of a file of the list. False with the reason. They are checked here.
    using ReadFunc = std::function<bool(const ListedFile& file, std::vector<uint8_t>& bytes, std::string& error)>;
    /// Asked again and again while another client has the folder. False: do not wait on.
    using WaitFunc = std::function<bool()>;

    enum class Verdict : uint8_t {
        Right, ///< the programs are those of the list, and nobody can write to them until LetGo
        Unrecorded, ///< the same, but the record does not say so
        Wrong, ///< something is missing, or another one, or has to go
        Unusable, ///< a folder leads to another place, or is none: `wrong` is the reason, and Install would fail with it
        Stopped, ///< WaitFunc said no
    };

    enum class Outcome : uint8_t {
        Done,
        NoRoom, ///< on the disk; nothing was changed
        Failed,
        Stopped,
    };

    /// Where the server's own folder is, for the folder of the program.
    static std::filesystem::path OwnPlace(const std::filesystem::path& client);

    /// @param client  the folder of the program
    ProgramFolder(const std::filesystem::path& client, WaitFunc wait);
    ~ProgramFolder();
    ProgramFolder(const ProgramFolder&) = delete;
    ProgramFolder& operator=(const ProgramFolder&) = delete;

    /// Holds the programs against a list. `wrong` is the path of one that is not as it says.
    Verdict Check(const ProgramList& list, std::string& wrong);
    /// Makes the folder what the list says. `text` is the one the list was read from.
    Outcome Install(const ProgramList& list, std::string_view text, const ReadFunc& read, std::string& error);
    /// Ends a change that was cut, from what lies here alone. Done at once when there is none.
    Outcome Finish(std::string& error);
    /// The programs are loaded: another client may change them now.
    void LetGo();

    /// The bytes the last Install wanted on the disk.
    uint64_t GetNeeded() const { return this->m_needed; }
    /// What the player should be able to read later, one line each; they are taken.
    std::vector<std::string> TakeNotes();

    private:
    static constexpr const char* OWN_FOLDER = "Extensions.server";
    class Hold;

    /** What the servers put here. */
    struct Record {
        bool isChanging = false;
        /// By folded path; more than one while a change goes on.
        std::multimap<std::string, Digest> put;
        /// Folders of extensions that were there before a server had anything in them, and still have files of the player. Folded.
        std::set<std::string> toClear;
    };

    /** What there is to do. */
    struct Work {
        /// Places in the files of the list.
        std::vector<size_t> bring;
        /// Files that have to go, from the client's folder.
        std::vector<std::filesystem::path> remove;
        /// What the player put where the set needs the place.
        std::vector<std::filesystem::path> keep;
        std::set<std::string> toClear;

        bool IsEmpty() const { return this->bring.empty() && this->remove.empty() && this->keep.empty(); }
    };

    std::filesystem::path m_client;
    std::filesystem::path m_own;
    WaitFunc m_wait;
    std::unique_ptr<Hold> m_lock;
    std::vector<std::unique_ptr<Hold>> m_programs;
    std::vector<std::string> m_notes;
    /// The folder of kept\ this start uses; empty until it needs one.
    std::filesystem::path m_kept;
    uint32_t m_moved = 0;
    uint64_t m_needed = 0;

    /// Whether Extensions, Extensions.server and the folders in that one are folders, or not there yet.
    bool IsUsable(std::string& reason) const;
    /// @param isAlone  to change something, else to load
    Outcome Lock(bool isAlone, std::string& error);
    bool ReadRecord(Record& record) const;
    bool WriteRecord(const Record& record, std::string& error) const;
    Work Look(const ProgramList& list, const Record& record, bool holds, std::string& wrong);
    void LookForKept(const std::filesystem::path& folder, const std::set<std::string>& listed, std::vector<std::filesystem::path>& keep) const;
    bool Swap(const ProgramList& list, const Record& before, const Work& work, std::string& error);
    /// Takes a file away: one of a server goes, one of the player is kept.
    bool TakeAway(const std::filesystem::path& path, const Record& record, std::string& error);
    bool Keep(const std::filesystem::path& path, std::string& error);
    bool MoveToOld(const std::filesystem::path& path, std::string& error);
    void Empty(const std::filesystem::path& folder) const;
    /// The folders above a file that went, up to that of its extension, when nothing is left in them.
    void RemoveEmpty(const std::filesystem::path& file) const;
    /// Where a file of a list waits in new\. Two lists never have the same name for two contents.
    std::filesystem::path WaitingPath(const ProgramList& list, size_t i) const;
    static Record RecordOf(const ProgramList& list);
};

} // namespace Programs
