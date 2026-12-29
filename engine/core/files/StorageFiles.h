#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include "engine/core/files/FileKey.h"
#include "engine/casc/Catalogue.h"
#include "engine/casc/PackedFile.h"
#include "engine/casc/Storage.h"
#include "engine/casc/download/FileGroup.h"

namespace Casc {

class ServerSource;

}

/**
 * The files of the game out of a storage in Blizzard's network format (engine/casc) and of the loose folders over it, in place
 * of the archives. SFile asks it last; without a storage none of it answers.
 *
 * Open and Mount are for the thread that starts the client, while no other one asks for files. The others are for any thread. The
 * storage stays open until the process ends.
 */
namespace StorageFiles {

/** Files on their way to this computer. They are wanted for as long as somebody holds it: what nobody wants any more is not brought. */
class Arrival {
    public:
    Arrival() = default;
    Arrival(std::shared_ptr<Casc::FileGroup> group, Casc::Priority priority) : m_group(std::move(group)), m_priority(priority) {}
    ~Arrival() { this->GiveUp(); }
    Arrival(Arrival&& other) noexcept : m_group(std::exchange(other.m_group, nullptr)), m_priority(other.m_priority) {}
    Arrival& operator=(Arrival&& other) noexcept;

    /// False when nothing has to come.
    explicit operator bool() const { return this->m_group != nullptr; }
    bool HasEnded() const { return !this->m_group || this->m_group->HasEnded(); }
    /// It has ended without all of its files: the server does not have them, or not whole, or the game closes.
    bool HasFailed() const { return this->m_group && (this->m_group->GetState() == Casc::GroupState::Failed || this->m_group->GetState() == Casc::GroupState::Cancelled); }
    uint64_t GetBytes() const { return this->m_group ? this->m_group->GetBytes() : 0; }
    uint64_t GetBytesDone() const { return this->m_group ? this->m_group->GetBytesDone() : 0; }
    /// Costs nothing when it is the one it has.
    void SetPriority(Casc::Priority priority);

    private:
    std::shared_ptr<Casc::FileGroup> m_group;
    Casc::Priority m_priority = Casc::Priority::Rest;

    void GiveUp();
};

/** Where a file is: in a loose folder, or in the storage. */
struct Place {
    /// The path of the loose file; empty for one of the storage.
    std::string loosePath;
    /// Its number; 0 for a loose file whose name the storage does not know.
    uint32_t number = 0;
    /// For one of the storage.
    Casc::CatalogueEntry entry;
};

/**
 * Finds the storage and which files it has. Nothing of it is found by its name before Mount.
 *
 * @param folder         as a web server gives it, with v2/products in it; from the folder of the client, or a whole path
 * @param product        empty: the only one of the folder
 * @param cataloguePath  the file the list of its files is kept in
 * @return false with the reason
 */
bool Open(const std::string& folder, const std::string& product, const std::string& cataloguePath, std::string& error);
/// The same with one that is open already, and the server its files come from when there is one: the storage owns it.
void Take(std::unique_ptr<Casc::Storage> storage, Casc::ServerSource* server = nullptr);
bool IsOpen();
/// Whether its files come from a server: only then one may not be here.
bool HasServer();
/// Whether its files are found: from Mount on.
bool IsMounted();
/// The languages (Casc::Language) the files of the storage are for.
uint32_t GetLanguages();
/// Which storage it is and what it holds, for a log.
std::string Describe();

/**
 * From here on its files are found: those for `language` and those for all, never one for another language only.
 *
 * @param looseFolders  folders with the tree of the game, asked before the storage, the first one first
 */
void Mount(uint32_t language, const std::vector<std::string>& looseFolders);

/**
 * Finds a file by its name or by its number. The name of a file of the storage and its number are one file in the loose folders too: one
 * that lies there under that name, or as "fdid\<number>.<extension>" with any extension, is found both ways.
 */
bool Find(FileKey file, Place& place);
/// The same in the storage only.
bool FindStored(FileKey file, Casc::CatalogueEntry& entry);
/// Never null; its Check says whether it can be read.
std::unique_ptr<Casc::PackedFile> OpenFile(const Casc::CatalogueEntry& entry, Casc::WhenAbsent absent = Casc::WhenAbsent::Wait);

/// Whether the bytes of a file are on this computer, true for all without a server. Asks neither the disk nor the network.
bool IsHere(const Casc::CatalogueEntry& entry);
/**
 * Has files come that are not here. Empty when all of them are, and `end` is not called.
 *
 * @param end  see Casc::GroupEnd
 */
Arrival Bring(std::span<const Casc::CatalogueEntry> files, Casc::Priority priority, Casc::GroupEnd end = {});
/**
 * Has one come that nobody waits for: the next one who asks for it finds it.
 *
 * @return whether it is on its way: false when it is here, and when it could not be had. The server is asked once for one it does not have,
 *         and again after some minutes for one that came damaged or not whole
 */
bool BringForLater(const Casc::CatalogueEntry& file);

/// The name the list of the storage gives to a number, empty for none. The first call reads the whole list, each one a part of it.
std::string NameOf(uint32_t number);

/// Whole paths, with their last separator, in the order they are asked in.
const std::vector<std::string>& GetLooseFolders();
/// Each name of the storage that a read finds, with its file. An answer of false ends it.
void EachStored(const std::function<bool(const std::string& name, const Casc::CatalogueEntry& entry)>& tell);
/// The names of the storage that start with `prefix`, in any case, and that a read finds.
void ListStored(std::string_view prefix, int32_t (*callback)(const char* name, void* param), void* param);
/// The same, with those of the loose folders first. Each name is told once, whatever its case. A callback that answers 0 ends it.
void List(std::string_view prefix, int32_t (*callback)(const char* name, void* param), void* param);

} // namespace StorageFiles
