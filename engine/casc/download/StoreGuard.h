#pragma once

#include <filesystem>
#include <string>

namespace Casc {

/**
 * Tells whether another program uses the same store. The system keeps the count, and forgets it with the last of them, however they end. One
 * that ended by itself while others go on is still counted: they are then taken for more than they are.
 */
class StoreGuard {
    public:
    StoreGuard() = default;
    ~StoreGuard();
    StoreGuard(const StoreGuard&) = delete;
    StoreGuard& operator=(const StoreGuard&) = delete;

    /// Once, for a folder that is there.
    void Enter(const std::filesystem::path& folder);
    /// False when that cannot be known, too.
    bool IsAlone() const;

    /** While one is open nobody else goes through one: for what must not change between a look and a word. */
    class Door {
        public:
        /// @param wait  how long another one is waited for, in milliseconds
        Door(const StoreGuard& guard, uint32_t wait);
        ~Door();
        Door(const Door&) = delete;
        Door& operator=(const Door&) = delete;

        explicit operator bool() const { return this->m_isOpen; }

        private:
        const StoreGuard& m_guard;
        bool m_isOpen;
    };

    private:
    // HANDLEs; null when the system refuses them.

    /// A semaphore with one count for each user.
    void* m_users = nullptr;
    /// A mutex.
    void* m_door = nullptr;
    bool m_isCounted = false;
};

/// Whether each folder of the way to this one, and itself, is a folder and no link to another place.
bool IsPlainFolder(const std::filesystem::path& folder);

} // namespace Casc
