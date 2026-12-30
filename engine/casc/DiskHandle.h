#pragma once

#include <cstdint>
#include <filesystem>
#include <span>
#include <utility>
#include "engine/casc/Bytes.h"

namespace Casc {

enum class DiskMode : uint8_t {
    Read, ///< of a file nobody writes
    ReadShared, ///< of a file somebody may write
    WriteAlone, ///< nobody else writes it; made when it is not there
    WriteNew, ///< the same for one that must not be there yet
    ReadAlone, ///< nobody else has it open in any way, and it may be deleted; a link itself, not what it leads to
};

/** An open file of this computer. Any thread reads it, several at once. */
class DiskHandle {
    public:
    DiskHandle() = default;
    /// When it cannot be opened, the reason is the last error of the system.
    DiskHandle(const std::filesystem::path& path, DiskMode mode);
    ~DiskHandle();
    DiskHandle(DiskHandle&& other) noexcept : m_file(std::exchange(other.m_file, nullptr)) {}
    DiskHandle& operator=(DiskHandle&& other) noexcept;

    explicit operator bool() const { return this->m_file != nullptr; }
    /// False when the system does not tell.
    bool GetSize(uint64_t& size) const;
    /// False when the file does not hold them all, or the disk does not give them.
    bool ReadAt(uint64_t at, std::span<uint8_t> out) const;
    bool WriteAt(uint64_t at, Bytes bytes) const;
    bool SetSize(uint64_t size) const;
    /// Parts nobody has written take no room and no time, where the disk can do that.
    void AllowHoles() const;
    /// Returns when the disk itself has all that was written.
    bool Flush() const;
    /// Whether it is a file that has this name alone, and no link. Of one opened with ReadAlone.
    bool IsPlain() const;
    /// The file is gone once this is closed. Of one opened with ReadAlone.
    bool Delete() const;

    private:
    /// A HANDLE; null for none.
    void* m_file = nullptr;
};

} // namespace Casc
