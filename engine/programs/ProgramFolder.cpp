#include "engine/programs/ProgramFolder.h"
#include <algorithm>
#include <chrono>
#include <optional>
#include <system_error>
#include <thread>
#include <utility>
#include <windows.h>
#include "engine/casc/Utf8Path.h"
#include "engine/programs/Disk.h"

namespace Programs {

namespace fs = std::filesystem;
using namespace std::chrono_literals;
using namespace Disk;

namespace {

/// Between two tries.
constexpr std::chrono::milliseconds PAUSE = 50ms;
/// Left free on the disk after a change.
constexpr uint64_t SPARE = 16 << 20;
constexpr size_t MOST_RECORD = 4 << 20;
/// Folders in folders of an extension.
constexpr int MOST_DEPTH = 16;

/// Whole, without a last separator.
fs::path Tidy(const fs::path& folder) {
    std::error_code failed;
    const fs::path whole = fs::absolute(folder, failed);
    const fs::path tidy = (failed ? folder : whole).lexically_normal();
    return tidy.has_filename() ? tidy : tidy.parent_path();
}

} // namespace

// ---- Hold

/** An open file nobody else can write to, rename or delete. */
class ProgramFolder::Hold {
    public:
    /// To read it, while others may read it too.
    explicit Hold(const fs::path& path) { this->Open(path, GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING); }

    /// The file of the lock, made when it is not there.
    Hold(const fs::path& path, bool isAlone) { this->Open(path, isAlone ? GENERIC_READ | GENERIC_WRITE : GENERIC_READ, isAlone ? 0 : FILE_SHARE_READ, OPEN_ALWAYS); }

    ~Hold() {
        if (this->m_file != INVALID_HANDLE_VALUE) {
            CloseHandle(this->m_file);
        }
    }

    Hold(const Hold&) = delete;
    Hold& operator=(const Hold&) = delete;

    explicit operator bool() const { return this->m_file != INVALID_HANDLE_VALUE; }
    DWORD GetError() const { return this->m_error; }

    bool HasSize(uint64_t size) const {
        LARGE_INTEGER bytes;
        return GetFileSizeEx(this->m_file, &bytes) && static_cast<uint64_t>(bytes.QuadPart) == size;
    }

    bool GetDigest(Digest& digest) const {
        std::vector<uint8_t> part(1 << 18);
        Hasher hasher;

        if (!SetFilePointerEx(this->m_file, {}, nullptr, FILE_BEGIN)) {
            return false;
        }

        while (true) {
            DWORD count = 0;

            if (!ReadFile(this->m_file, part.data(), static_cast<DWORD>(part.size()), &count, nullptr)) {
                return false;
            }

            if (!count) {
                return hasher.Finish(digest);
            }

            hasher.Add(Casc::Bytes(part).first(count));
        }
    }

    private:
    HANDLE m_file = INVALID_HANDLE_VALUE;
    DWORD m_error = 0;

    void Open(const fs::path& path, DWORD access, DWORD share, DWORD how) {
        this->m_file = CreateFileW(Long(path).c_str(), access, share, nullptr, how, FILE_ATTRIBUTE_NORMAL, nullptr);
        this->m_error = this->m_file == INVALID_HANDLE_VALUE ? GetLastError() : 0;
    }
};

// ---- The record

ProgramFolder::ProgramFolder(const fs::path& client, WaitFunc wait) : m_client(Tidy(client)), m_own(OwnPlace(m_client)), m_wait(std::move(wait)) {
    // Until build 4940 it lay beside Extensions. When it cannot be moved, what it knew is only which files a server had put there.
    if (const fs::path former = this->m_client / OWN_FOLDER; IsFolder(former) && !IsThere(this->m_own)) {
        std::string reason;

        if (!MakeFolder(this->m_own.parent_path(), reason) || !Move(former, this->m_own, reason)) {
            this->m_notes.push_back(reason);
        }
    }
}

fs::path ProgramFolder::OwnPlace(const fs::path& client) {
    return client / "Data" / OWN_FOLDER;
}

ProgramFolder::~ProgramFolder() = default;

ProgramFolder::Record ProgramFolder::RecordOf(const ProgramList& list) {
    Record record;

    for (const ListedFile& file : list.files) {
        // The settings are the player's from the moment they are there.
        if (!file.isSettings) {
            record.put.emplace(FoldPath(file.path), file.digest);
        }
    }

    return record;
}

/// False when there is none, or none that can be read: nothing is then known to come from a server.
bool ProgramFolder::ReadRecord(Record& record) const {
    const std::optional<std::vector<uint8_t>> bytes = ReadSmall(this->m_own / "record", MOST_RECORD);

    if (!bytes) {
        return false;
    }

    const std::string text(bytes->begin(), bytes->end());
    std::string_view rest = text;
    Record read;

    for (size_t line = 0; !rest.empty(); line++) {
        const size_t end = rest.find('\n');

        if (end == std::string_view::npos) {
            return false;
        }

        std::string_view one = rest.substr(0, end);
        rest.remove_prefix(end + 1);

        if (line == 0) {
            if (one != "toundra-record 1") {
                return false;
            }
        } else if (line == 1) {
            if (one != "whole" && one != "changing") {
                return false;
            }

            read.isChanging = one == "changing";
        } else if (one.starts_with("clear ")) {
            one.remove_prefix(6);

            // The path of a file in it is one of a list.
            if (!IsProgramPath(std::string(EXTENSIONS_FOLDER) + std::string(one.substr(std::min(one.size(), EXTENSIONS_FOLDER.size()))) + "\\a.dll")) {
                return false;
            }

            read.toClear.emplace(one);
        } else {
            Digest digest;

            if (!one.starts_with("put ") || one.size() < 70 || !Digest::Parse(one.substr(4, 64), digest) || one[68] != ' ') {
                return false;
            }

            one.remove_prefix(69);
            // Folded, but for the names a path has to begin with.
            const std::string path = one == FoldPath(HOST_FILE) ? std::string(HOST_FILE) : std::string(EXTENSIONS_FOLDER) + std::string(one.substr(std::min(one.size(), EXTENSIONS_FOLDER.size())));

            if (FoldPath(path) != one || !IsProgramPath(path) || IsSettingsPath(path)) {
                return false;
            }

            read.put.emplace(one, digest);
        }
    }

    record = std::move(read);
    return true;
}

bool ProgramFolder::WriteRecord(const Record& record, std::string& error) const {
    std::string text = std::string("toundra-record 1\n") + (record.isChanging ? "changing\n" : "whole\n");

    for (const std::string& folder : record.toClear) {
        text += "clear " + folder + "\n";
    }

    for (const auto& [path, digest] : record.put) {
        text += "put " + digest.Text() + " " + path + "\n";
    }

    return WriteWhole(this->m_own / "record", text, error);
}

// ---- What there is to do

bool ProgramFolder::IsUsable(std::string& reason) const {
    for (const fs::path& folder : { this->m_client / Casc::PathOf(EXTENSIONS_FOLDER.substr(0, EXTENSIONS_FOLDER.size() - 1)), this->m_own, this->m_own / "new", this->m_own / "old", this->m_own / "kept" }) {
        if (IsThere(folder) && !IsFolder(folder)) {
            reason = Casc::TextOf(folder) + " is a link to another place, or no folder. The programs of a server need a folder of their own there: put one in its place";
            return false;
        }
    }

    return true;
}

/// Everything in a folder the list does not name, but the settings of extensions.
void ProgramFolder::LookForKept(const fs::path& folder, const std::set<std::string>& listed, std::vector<fs::path>& keep) const {
    std::error_code failed;

    for (fs::directory_iterator it(folder, failed), end; !failed && it != end; it.increment(failed)) {
        const fs::path& path = it->path();
        const std::string name = FoldPath(Casc::TextOf(path.lexically_relative(this->m_client)));
        const auto below = listed.lower_bound(name + "\\");

        if (listed.contains(name)) {
            continue;
        }

        if (IsFolder(path) && std::ranges::count(name, '\\') < MOST_DEPTH) {
            this->LookForKept(path, listed, keep);
        } else if ((below == listed.end() || !below->starts_with(name + "\\")) && (!IsSettingsPath(name) || IsFolder(path))) {
            // What is where the set needs a folder is found by Look.
            keep.push_back(path);
        }
    }
}

/// @param holds  the programs that are right are held from here on
ProgramFolder::Work ProgramFolder::Look(const ProgramList& list, const Record& record, bool holds, std::string& wrong) {
    Work work;
    std::set<std::string> listed;
    std::set<fs::path> blocked;

    for (const ListedFile& file : list.files) {
        listed.insert(FoldPath(file.path));
    }

    // A file, or a link to another place, where the set needs a folder.
    const auto isBlocked = [&](const std::string& path) {
        for (size_t at = path.find('\\', EXTENSIONS_FOLDER.size()); at != std::string::npos; at = path.find('\\', at + 1)) {
            const fs::path folder = this->m_client / Casc::PathOf(path.substr(0, at));

            if (blocked.contains(folder) || (IsThere(folder) && !IsFolder(folder))) {
                blocked.insert(folder);
                return true;
            }
        }

        return false;
    };

    for (size_t i = 0; i < list.files.size(); i++) {
        const ListedFile& file = list.files[i];
        const fs::path path = this->m_client / Casc::PathOf(file.path);

        if (!isBlocked(file.path)) {
            if (file.isSettings) {
                if (IsThere(path)) {
                    continue;
                }
            } else {
                auto held = std::make_unique<Hold>(path);
                Digest digest;

                // Somebody may have it for a moment.
                for (int tries = 0; !*held && IsHeld(held->GetError()) && !IsFolder(path) && tries < 20; tries++) {
                    std::this_thread::sleep_for(PAUSE);
                    held = std::make_unique<Hold>(path);
                }

                if (*held && held->HasSize(file.size) && held->GetDigest(digest) && digest == file.digest) {
                    if (holds) {
                        this->m_programs.push_back(std::move(held));
                    }

                    continue;
                }
            }
        }

        wrong = file.path;
        work.bring.push_back(i);
    }

    // What a server put here before and the list has no more, and what nobody may load any more.
    std::set<std::string> going;

    for (const auto& [path, digest] : record.put) {
        going.insert(path);
    }

    for (const std::string& path : list.gone) {
        going.insert(FoldPath(path));
    }

    for (const std::string& path : going) {
        // Through a link lies a file of another place: the link goes, and the file stays.
        if (const fs::path file = this->m_client / Casc::PathOf(path); !listed.contains(path) && !isBlocked(path) && IsThere(file)) {
            wrong = path;
            work.remove.push_back(file);
        }
    }

    work.keep.assign(blocked.begin(), blocked.end());

    // A folder of the set that no server has put anything into: what is in it is the player's.
    for (const std::string& path : listed) {
        const std::string folder = ExtensionOf(path);
        const auto known = record.put.lower_bound(folder + "\\");

        if (!folder.empty() && (known == record.put.end() || !known->first.starts_with(folder + "\\"))) {
            work.toClear.insert(folder);
        }
    }

    work.toClear.insert(record.toClear.begin(), record.toClear.end());

    for (const std::string& folder : work.toClear) {
        if (const fs::path place = this->m_client / Casc::PathOf(folder); IsFolder(place)) {
            this->LookForKept(place, listed, work.keep);
        }
    }

    // Gone goes by itself: see TakeAway.
    std::erase_if(work.keep, [&](const fs::path& path) { return std::ranges::find(work.remove, path) != work.remove.end() || going.contains(FoldPath(Casc::TextOf(path.lexically_relative(this->m_client)))); });

    if (!work.keep.empty()) {
        wrong = Casc::TextOf(work.keep.front().lexically_relative(this->m_client));
    }

    return work;
}

// ---- The lock

ProgramFolder::Outcome ProgramFolder::Lock(bool isAlone, std::string& error) {
    this->LetGo();

    if (std::string reason; !IsFolder(this->m_own) && !MakeFolder(this->m_own, reason) && isAlone) {
        error = reason;
        return Outcome::Failed;
    }

    while (true) {
        auto lock = std::make_unique<Hold>(this->m_own / "lock", isAlone);

        if (*lock) {
            this->m_lock = std::move(lock);
            return Outcome::Done;
        }

        if (lock->GetError() != ERROR_SHARING_VIOLATION) {
            // Who cannot write there changes nothing, and somebody who can has to take no lock from it.
            if (!isAlone) {
                return Outcome::Done;
            }

            error = Casc::TextOf(this->m_own) + " cannot be written: " + ReasonOf(lock->GetError());
            return Outcome::Failed;
        }

        if (!this->m_wait()) {
            return Outcome::Stopped;
        }

        std::this_thread::sleep_for(PAUSE);
    }
}

void ProgramFolder::LetGo() {
    this->m_programs.clear();
    this->m_lock.reset();
}

ProgramFolder::Verdict ProgramFolder::Check(const ProgramList& list, std::string& wrong) {
    if (!this->IsUsable(wrong)) {
        return Verdict::Unusable;
    }

    if (std::string error; this->Lock(false, error) == Outcome::Stopped) {
        return Verdict::Stopped;
    }

    Record record;
    const bool hasRecord = this->ReadRecord(record);
    const Work work = this->Look(list, record, true, wrong);

    // A change that was cut before its end is ended by Install.
    if (!work.IsEmpty() || record.isChanging) {
        if (work.IsEmpty()) {
            wrong = OWN_FOLDER;
        }

        this->LetGo();
        return Verdict::Wrong;
    }

    // Those that were in use when they were replaced. One that still is stays.
    this->Empty(this->m_own / "old");
    return hasRecord && record.put == RecordOf(list).put && record.toClear.empty() && !IsThere(this->m_own / "pending") ? Verdict::Right : Verdict::Unrecorded;
}

// ---- The change

void ProgramFolder::Empty(const fs::path& folder) const {
    std::error_code failed;

    // Not through a link: it would empty another folder.
    if (!IsFolder(folder)) {
        return;
    }

    for (fs::directory_iterator it(folder, failed), end; !failed && it != end; it.increment(failed)) {
        DeleteFileW(Long(it->path()).c_str());
    }
}

void ProgramFolder::RemoveEmpty(const fs::path& file) const {
    for (fs::path folder = file.parent_path(); folder != this->m_client && folder.parent_path() != this->m_client; folder = folder.parent_path()) {
        if (!RemoveDirectoryW(Long(folder).c_str())) {
            break;
        }
    }
}

fs::path ProgramFolder::WaitingPath(const ProgramList& list, size_t i) const {
    return this->m_own / "new" / (std::to_string(i) + "-" + list.files[i].digest.Text());
}

bool ProgramFolder::MoveToOld(const fs::path& path, std::string& error) {
    const fs::path folder = this->m_own / "old";

    if (!MakeFolder(folder, error)) {
        return false;
    }

    const std::string name = std::to_string(std::chrono::system_clock::now().time_since_epoch().count()) + "-" + std::to_string(this->m_moved++);

    if (!Move(path, folder / name, error)) {
        return false;
    }

    // Not one that a client has loaded.
    DeleteFileW(Long(folder / name).c_str());
    return true;
}

bool ProgramFolder::Keep(const fs::path& path, std::string& error) {
    if (this->m_kept.empty()) {
        const auto seconds = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
        const fs::path folder = this->m_own / "kept";
        int number = 0;

        do {
            this->m_kept = folder / (std::to_string(seconds) + (number ? "-" + std::to_string(number) : ""));
            number++;
        } while (IsThere(this->m_kept));
    }

    const fs::path name = path.lexically_relative(this->m_client);
    const fs::path place = this->m_kept / name;

    if (!MakeFolder(place.parent_path(), error) || !Move(path, place, error)) {
        return false;
    }

    this->m_notes.push_back(Casc::TextOf(name) + " was where a file of the server goes, or one that must not be loaded any more: it is kept as " + Casc::TextOf(place.lexically_relative(this->m_client)));
    return true;
}

bool ProgramFolder::TakeAway(const fs::path& path, const Record& record, std::string& error) {
    if (!IsThere(path)) {
        return true;
    }

    bool isOurs = false;

    if (!IsFolder(path) && !IsLink(path)) {
        const Hold held(path);
        Digest digest;

        if (held && held.GetDigest(digest)) {
            const auto [first, last] = record.put.equal_range(FoldPath(Casc::TextOf(path.lexically_relative(this->m_client))));
            isOurs = std::any_of(first, last, [&digest](const auto& put) { return put.second == digest; });
        }
    }

    return isOurs ? this->MoveToOld(path, error) : this->Keep(path, error);
}

/// The files of `work.bring` lie in new\.
bool ProgramFolder::Swap(const ProgramList& list, const Record& before, const Work& work, std::string& error) {
    Record during = before;
    during.isChanging = true;
    during.toClear = work.toClear;
    during.put.merge(RecordOf(list).put);

    if (!this->WriteRecord(during, error)) {
        return false;
    }

    for (const fs::path& path : work.keep) {
        if (IsThere(path) && !this->Keep(path, error)) {
            return false;
        }

        this->RemoveEmpty(path);
    }

    for (const fs::path& path : work.remove) {
        if (!this->TakeAway(path, before, error)) {
            return false;
        }

        this->RemoveEmpty(path);
    }

    for (const size_t i : work.bring) {
        const ListedFile& file = list.files[i];
        const fs::path path = this->m_client / Casc::PathOf(file.path);
        const fs::path made = this->WaitingPath(list, i);

        if (!MakeFolder(path.parent_path(), error)) {
            return false;
        }

        if (file.isSettings ? !IsThere(path) : this->TakeAway(path, before, error)) {
            if (!Move(made, path, error)) {
                return false;
            }
        } else if (!file.isSettings) {
            return false;
        }
    }

    if (!this->WriteRecord(RecordOf(list), error)) {
        return false;
    }

    uint32_t reason = 0;

    if (const fs::path pending = this->m_own / "pending"; !Insist([&] { return DeleteFileW(Long(pending).c_str()) || GetLastError() == ERROR_FILE_NOT_FOUND; }, reason)) {
        error = Casc::TextOf(pending) + " cannot be deleted: " + ReasonOf(reason);
        return false;
    }

    this->Empty(this->m_own / "new");
    return true;
}

ProgramFolder::Outcome ProgramFolder::Install(const ProgramList& list, std::string_view text, const ReadFunc& read, std::string& error) {
    if (!this->IsUsable(error)) {
        return Outcome::Failed;
    }

    if (const Outcome outcome = this->Lock(true, error); outcome != Outcome::Done) {
        return outcome;
    }

    Record record;
    this->ReadRecord(record);
    // Another client may have done it meanwhile.
    std::string wrong;
    const Work work = this->Look(list, record, false, wrong);
    const fs::path made = this->m_own / "new";
    this->m_needed = SPARE;

    for (const size_t i : work.bring) {
        this->m_needed += list.files[i].size;
    }

    std::error_code failed;

    if (const fs::space_info disk = fs::space(this->m_own, failed); !failed && !work.bring.empty() && disk.available < this->m_needed) {
        this->LetGo();
        return Outcome::NoRoom;
    }

    std::vector<fs::path> written;
    // A change that was cut before keeps its list and its files until this one has all of its own: it can still be ended from them.
    const auto giveUp = [&] {
        for (const fs::path& path : written) {
            DeleteFileW(Long(path).c_str());
        }

        this->LetGo();
        return Outcome::Failed;
    };

    if (!MakeFolder(made, error)) {
        return giveUp();
    }

    for (const size_t i : work.bring) {
        const ListedFile& file = list.files[i];
        const fs::path place = this->WaitingPath(list, i);
        std::vector<uint8_t> bytes;
        Digest digest;

        if (const Hold held(place); held && held.GetDigest(digest) && digest == file.digest) {
            continue;
        }

        if (!read(file, bytes, error)) {
            return giveUp();
        }

        if (bytes.size() != file.size || !Digest::Of(bytes, digest) || digest != file.digest) {
            error = file.path + ": the server gives another file than its list names";
            return giveUp();
        }

        DeleteFileW(Long(place).c_str());
        written.push_back(place);

        if (!WriteNew(place, bytes, error)) {
            return giveUp();
        }
    }

    if (const fs::path pending = this->m_own / "pending"; (!work.IsEmpty() || IsThere(pending)) && !WriteWhole(pending, text, error)) {
        return giveUp();
    }

    // From here on the change can be ended without the server.
    written.clear();

    if (!this->Swap(list, record, work, error)) {
        return giveUp();
    }

    this->LetGo();
    return Outcome::Done;
}

ProgramFolder::Outcome ProgramFolder::Finish(std::string& error) {
    const fs::path pending = this->m_own / "pending";
    Record record;
    this->ReadRecord(record);

    if (!record.isChanging && !IsThere(pending)) {
        return Outcome::Done;
    }

    if (!this->IsUsable(error)) {
        return Outcome::Failed;
    }

    if (const Outcome outcome = this->Lock(true, error); outcome != Outcome::Done) {
        return outcome;
    }

    // Another client may have ended it meanwhile.
    record = {};
    this->ReadRecord(record);

    if (!record.isChanging && !IsThere(pending)) {
        this->LetGo();
        return Outcome::Done;
    }

    const auto giveUp = [&](const std::string& reason) {
        this->LetGo();
        error = reason;
        return Outcome::Failed;
    };
    const std::optional<std::vector<uint8_t>> text = ReadSmall(pending, ProgramList::MOST_BYTES);
    ProgramList list;

    if (!text) {
        return giveUp("the list of the change is not here");
    }

    if (!ProgramList::Parse(std::string(text->begin(), text->end()), list, error)) {
        return giveUp(error);
    }

    std::string wrong;
    Work work = this->Look(list, record, false, wrong);

    // A file of settings the player deleted since is no reason to stop.
    std::erase_if(work.bring, [&](size_t i) { return list.files[i].isSettings && !IsThere(this->WaitingPath(list, i)); });

    for (const size_t i : work.bring) {
        const Hold held(this->WaitingPath(list, i));
        Digest digest;

        if (!held || !held.GetDigest(digest) || digest != list.files[i].digest) {
            return giveUp(list.files[i].path + " is not here");
        }
    }

    if (!this->Swap(list, record, work, error)) {
        return giveUp(error);
    }

    this->LetGo();
    return Outcome::Done;
}

std::vector<std::string> ProgramFolder::TakeNotes() {
    return std::exchange(this->m_notes, {});
}

} // namespace Programs
