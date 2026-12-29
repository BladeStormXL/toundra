#include "engine/core/files/StorageFiles.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include "engine/core/files/DirectPathIndex.h"
#include "engine/core/files/File.h"
#include "engine/core/files/SFile2-Core.h"
#include "engine/casc/NameHash.h"
#include "engine/casc/Utf8Path.h"
#include "engine/casc/download/ServerSource.h"

namespace {

/// What the engine keeps a path in.
constexpr size_t PATH_BYTES = 260;

struct LooseFolder {
    std::string path;
    std::unique_ptr<System_SFile::DirectPathIndex> index;
};

/// Where the name of a number is in the list of names. The names themselves are read again: few are asked for.
struct NamePlace {
    uint32_t number;
    uint32_t at;
};

/** A file BringForLater asked for. */
struct Later {
    bool isComing;
    /// When it is worth to ask once more for one that could not be had.
    std::chrono::steady_clock::time_point askAgain;
};

constexpr std::chrono::minutes ASK_AGAIN(5);

struct State {
    std::unique_ptr<Casc::Storage> storage;
    /// Null when all the files are on this computer.
    Casc::ServerSource* server = nullptr;
    /// By number, until they came.
    std::unordered_map<uint32_t, Later> later;
    std::mutex laterLock;
    /// In the order of the numbers; null until one is asked for. The lock is for its making.
    std::unique_ptr<std::vector<NamePlace>> names;
    std::mutex namesLock;
    uint32_t language = 0;
    std::vector<LooseFolder> loose;
    std::vector<std::string> loosePaths;
    std::atomic<bool> mounted;
};

/// Never destroyed: another thread may still read a file while the process ends.
State& s_state = *new State;

char Plain(char c) {
    return c == '/' ? '\\' : c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

std::string Plain(std::string_view text) {
    std::string plain(text);
    std::transform(plain.begin(), plain.end(), plain.begin(), [](char c) { return Plain(c); });
    return plain;
}

/// `prefix` as Plain gives it.
bool StartsWith(std::string_view name, std::string_view prefix) {
    return name.size() >= prefix.size() && std::equal(prefix.begin(), prefix.end(), name.begin(), [](char a, char b) { return a == Plain(b); });
}

std::filesystem::path FromClient(const std::string& folder) {
    std::error_code failed;
    const std::filesystem::path path = Casc::PathOf(SFile::m_basePath) / Casc::PathOf(folder);
    const std::filesystem::path whole = std::filesystem::absolute(path, failed);
    return (failed ? path : whole).lexically_normal().make_preferred();
}

bool FindLooseIn(const LooseFolder& folder, const char* name, std::string& path) {
    if (folder.path.size() + strlen(name) >= PATH_BYTES || !folder.index->MayHaveFile(name)) {
        return false;
    }

    Toundra::File::FileInfo info;
    path = folder.path + name;
    return Toundra::File::GetFileInfo(path.c_str(), &info) && info.m_regularFile;
}

/// By its name, null for none, and by its number, 0 for none.
bool FindLoose(const char* name, uint32_t number, std::string& path) {
    // Never out of the folder.
    if (name && (name[0] == '\\' || name[0] == '/' || strchr(name, ':') || strstr(name, ".."))) {
        name = nullptr;
    }

    std::string numbered;

    return std::ranges::any_of(s_state.loose, [&](const LooseFolder& folder) {
        return (name && FindLooseIn(folder, name, path)) || (number && folder.index->FindNumber(number, numbered) && FindLooseIn(folder, numbered.c_str(), path));
    });
}

/// Calls `tell` with each name of the storage that starts with `prefix`, as Plain gives it, and that a read finds, with its file and its place
/// in the list, until it answers false.
template<typename T>
void EachName(std::string_view prefix, T tell) {
    std::vector<uint8_t> list;

    if (!s_state.mounted || !s_state.storage->ReadFile(Casc::Storage::NAME_LIST, s_state.language, list)) {
        return;
    }

    const Casc::Catalogue& catalogue = s_state.storage->GetCatalogue();
    std::string name;

    for (auto at = list.begin(); at != list.end();) {
        const auto end = std::find(at, list.end(), '\n');
        const auto place = static_cast<uint32_t>(at - list.begin());
        name.assign(at, end);
        at = end == list.end() ? end : end + 1;

        if (!name.empty() && name.back() == '\r') {
            name.pop_back();
        }

        Casc::CatalogueEntry entry;

        // The list has the names of all the languages.
        if (!name.empty() && StartsWith(name, prefix) && catalogue.FindName(Casc::NameHash(name), s_state.language, entry) && !tell(name, entry, place)) {
            return;
        }
    }
}

/// The number of the file a loose one stands for.
uint32_t NumberOfLoose(const char* name) {
    const FileKey file(name);
    Casc::CatalogueEntry entry;

    if (file.IsNumber()) {
        // One named with digits alone stands for nothing.
        return strchr(name, '\\') ? file.GetNumber() : 0;
    }

    return s_state.storage->GetCatalogue().FindName(Casc::NameHash(name), s_state.language, entry) ? entry.number : 0;
}

} // namespace

StorageFiles::Arrival& StorageFiles::Arrival::operator=(Arrival&& other) noexcept {
    if (this != &other) {
        this->GiveUp();
        this->m_group = std::exchange(other.m_group, nullptr);
        this->m_priority = other.m_priority;
    }

    return *this;
}

void StorageFiles::Arrival::SetPriority(Casc::Priority priority) {
    if (this->m_group && this->m_priority != priority) {
        this->m_group->SetPriority(priority);
        this->m_priority = priority;
    }
}

void StorageFiles::Arrival::GiveUp() {
    if (this->m_group && !this->m_group->HasEnded()) {
        this->m_group->Cancel();
    }

    this->m_group = nullptr;
}

void StorageFiles::Take(std::unique_ptr<Casc::Storage> storage, Casc::ServerSource* server) {
    s_state.mounted = false;
    s_state.names.reset();
    s_state.loose.clear();
    s_state.loosePaths.clear();
    s_state.storage = std::move(storage);
    s_state.server = server;
}

bool StorageFiles::Open(const std::string& folder, const std::string& product, const std::string& cataloguePath, std::string& error) {
    StorageFiles::Take(nullptr);
    auto storage = std::make_unique<Casc::Storage>(std::make_unique<Casc::FolderSource>(Casc::TextOf(FromClient(folder)), product));

    if (!storage->Open(cataloguePath.empty() ? cataloguePath : Casc::TextOf(FromClient(cataloguePath)), error)) {
        return false;
    }

    StorageFiles::Take(std::move(storage));
    return true;
}

bool StorageFiles::IsOpen() {
    return s_state.storage != nullptr;
}

bool StorageFiles::HasServer() {
    return s_state.server != nullptr;
}

bool StorageFiles::IsMounted() {
    return s_state.mounted;
}

uint32_t StorageFiles::GetLanguages() {
    return s_state.storage ? s_state.storage->GetCatalogue().GetLanguages() : 0;
}

std::string StorageFiles::Describe() {
    if (!s_state.storage) {
        return {};
    }

    const Casc::Catalogue& catalogue = s_state.storage->GetCatalogue();
    return s_state.storage->Describe() + ", build " + catalogue.GetBuild().Text() + ", " + std::to_string(catalogue.GetCount()) + " files, " + std::to_string(catalogue.GetLeftOut()) + " not there, list of files " + (s_state.storage->WasCatalogueMade() ? "made" : "kept from before");
}

void StorageFiles::Mount(uint32_t language, const std::vector<std::string>& looseFolders) {
    if (!s_state.storage) {
        return;
    }

    s_state.language = language;
    s_state.names.reset();

    for (const std::string& folder : looseFolders) {
        std::string path = Casc::TextOf(FromClient(folder));

        if (path.back() != '\\') {
            path += '\\';
        }

        auto index = std::make_unique<System_SFile::DirectPathIndex>(path.c_str(), NumberOfLoose);
        s_state.loosePaths.push_back(path);
        s_state.loose.push_back({ std::move(path), std::move(index) });
    }

    s_state.mounted = true;
}

bool StorageFiles::FindStored(FileKey file, Casc::CatalogueEntry& entry) {
    if (!s_state.mounted || file.IsEmpty()) {
        return false;
    }

    const Casc::Catalogue& catalogue = s_state.storage->GetCatalogue();
    return file.IsNumber() ? catalogue.FindNumber(file.GetNumber(), s_state.language, entry) : catalogue.FindName(Casc::NameHash(file.GetName()), s_state.language, entry);
}

bool StorageFiles::Find(FileKey file, Place& place) {
    place.loosePath.clear();

    if (!s_state.mounted || file.IsEmpty()) {
        return false;
    }

    const bool isStored = StorageFiles::FindStored(file, place.entry);
    place.number = isStored ? place.entry.number : file.GetNumber();

    if (!s_state.loose.empty() && FindLoose(file.GetName(), place.number, place.loosePath)) {
        return true;
    }

    place.loosePath.clear();
    return isStored;
}

std::unique_ptr<Casc::PackedFile> StorageFiles::OpenFile(const Casc::CatalogueEntry& entry, Casc::WhenAbsent absent) {
    return s_state.storage->OpenFile(entry, absent);
}

bool StorageFiles::IsHere(const Casc::CatalogueEntry& entry) {
    return !s_state.server || s_state.storage->IsHere(entry);
}

StorageFiles::Arrival StorageFiles::Bring(std::span<const Casc::CatalogueEntry> files, Casc::Priority priority, Casc::GroupEnd end) {
    if (std::ranges::all_of(files, StorageFiles::IsHere)) {
        return {};
    }

    Casc::FileList list(*s_state.storage, s_state.language);

    for (const Casc::CatalogueEntry& file : files) {
        list.Add(file);
    }

    std::shared_ptr<Casc::FileGroup> group = s_state.server->Plan(list);
    s_state.server->Start(group, priority, std::move(end));
    return Arrival(std::move(group), priority);
}

bool StorageFiles::BringForLater(const Casc::CatalogueEntry& file) {
    if (StorageFiles::IsHere(file)) {
        return false;
    }

    {
        const std::scoped_lock lock(s_state.laterLock);
        const auto [asked, isNew] = s_state.later.try_emplace(file.number);

        if (!isNew && (asked->second.isComing || std::chrono::steady_clock::now() < asked->second.askAgain)) {
            return asked->second.isComing;
        }

        asked->second.isComing = true;
    }

    Casc::FileList list(*s_state.storage, s_state.language);
    list.Add(file);
    fprintf(stderr, "storage: file %u is not here yet\n", file.number);
    s_state.server->Start(s_state.server->Plan(list), Casc::Priority::Soon, [number = file.number](const Casc::FileGroup& group) {
        const std::scoped_lock lock(s_state.laterLock);

        if (group.GetState() == Casc::GroupState::Failed) {
            s_state.later[number] = { false, group.GetAbsent() ? std::chrono::steady_clock::time_point::max() : std::chrono::steady_clock::now() + ASK_AGAIN };
        } else {
            s_state.later.erase(number);
        }
    });
    return true;
}

const std::vector<std::string>& StorageFiles::GetLooseFolders() {
    return s_state.loosePaths;
}

std::string StorageFiles::NameOf(uint32_t number) {
    if (!number || !s_state.mounted) {
        return {};
    }

    {
        const std::lock_guard lock(s_state.namesLock);

        if (!s_state.names) {
            auto names = std::make_unique<std::vector<NamePlace>>();
            EachName({}, [&names](const std::string&, const Casc::CatalogueEntry& entry, uint32_t at) {
                names->push_back({ entry.number, at });
                return true;
            });
            std::ranges::stable_sort(*names, {}, &NamePlace::number);
            names->shrink_to_fit();
            s_state.names = std::move(names);
        }
    }

    const std::vector<NamePlace>& places = *s_state.names;
    const auto found = std::ranges::lower_bound(places, number, {}, &NamePlace::number);
    Casc::CatalogueEntry list;

    if (found == places.end() || found->number != number || !StorageFiles::FindStored(Casc::Storage::NAME_LIST.data(), list) || found->at >= list.size) {
        return {};
    }

    uint8_t text[PATH_BYTES];
    const size_t size = std::min<size_t>(sizeof(text), list.size - found->at);

    if (StorageFiles::OpenFile(list)->Read(found->at, { text, size }) != Casc::ReadResult::Read) {
        return {};
    }

    const uint8_t* const end = std::find_if(text, text + size, [](uint8_t c) { return c == '\r' || c == '\n'; });
    // One that is longer is no path of the engine.
    return end == text + sizeof(text) ? std::string() : std::string(static_cast<const uint8_t*>(text), end);
}

void StorageFiles::EachStored(const std::function<bool(const std::string& name, const Casc::CatalogueEntry& entry)>& tell) {
    EachName({}, [&tell](const std::string& name, const Casc::CatalogueEntry& entry, uint32_t) { return tell(name, entry); });
}

void StorageFiles::ListStored(std::string_view prefix, int32_t (*callback)(const char* name, void* param), void* param) {
    EachName(Plain(prefix), [callback, param](const std::string& name, const Casc::CatalogueEntry&, uint32_t) { return callback(name.c_str(), param) != 0; });
}

void StorageFiles::List(std::string_view prefix, int32_t (*callback)(const char* name, void* param), void* param) {
    struct Rest {
        std::unordered_set<std::string> told;
        int32_t (*callback)(const char* name, void* param);
        void* param;
        bool ended = false;

        bool Tell(const char* name) {
            this->ended = this->ended || !this->callback(name, this->param);
            return !this->ended;
        }
    };

    Rest rest = { {}, callback, param };
    const std::string plain = Plain(prefix);
    // As the caller writes it.
    const std::string_view folder = prefix.substr(0, plain.rfind('\\') + 1);

    for (const std::string& loose : s_state.loosePaths) {
        const std::filesystem::path root = Casc::PathOf(loose);
        std::error_code failed;

        for (std::filesystem::recursive_directory_iterator it(root / Casc::PathOf(folder), failed), end; !failed && it != end; it.increment(failed)) {
            std::error_code unknown;

            if (!it->is_regular_file(unknown)) {
                continue;
            }

            const std::string name = Casc::TextOf(it->path().lexically_relative(root));

            if (StartsWith(name, plain) && rest.told.insert(Plain(name)).second && !rest.Tell(name.c_str())) {
                return;
            }
        }
    }

    StorageFiles::ListStored(prefix, [](const char* name, void* other) -> int32_t {
        Rest& all = *static_cast<Rest*>(other);
        return all.told.contains(Plain(std::string_view(name))) || all.Tell(name);
    }, &rest);
}
