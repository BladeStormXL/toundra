#pragma once

#ifdef TOUNDRA_DEBUG_FEATURES

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <variant>
#include <vector>
#include <ankerl/unordered_dense.h>
#include "engine/graphics/device/modern-programs/KnownFields.h"
#include "engine/graphics/device/vulkan/Frames.h"

namespace GxVk {

/**
 * Debug feature, with WOW_VK_CHECK_FOLDS: looks at every draw made with a folded pipeline once more when its submission goes, from the bytes the
 * card reads for it. It follows what is written to the memory of the card in the order the card does it, the uploads first and then the commands, so
 * it also finds a block that is written over after the pipeline was chosen. The log has what it found.
 */
class FoldCheck {
    public:
    /// That of the client. It is on with the variable of the environment.
    static FoldCheck& Get();
    explicit FoldCheck(bool isOn) : m_isOn(isOn) {}

    bool IsOn() const { return this->m_isOn; }
    struct Found {
        uint64_t draws = 0;
        /// Of these, those whose bytes have another value than their pipeline was made for, and those nobody wrote the bytes of.
        uint64_t different = 0;
        uint64_t unread = 0;
        /// Of all draws, folded or not, those a pipeline was bound for.
        uint64_t binds = 0;
        uint64_t submissions = 0;
    };

    /// Since the last Forget.
    const Found& WhatFound() const { return this->m_found; }
    /// Memory the card reads where it was written, for this submission.
    void NoteUpload(const Slice& slice, VkDeviceSize bytes);
    /// @param from  mapped memory that is full by the time the submission goes
    /// @param isUpload  it runs before all draws of the submission
    void NoteCopy(bool isUpload, VkDeviceAddress to, const uint8_t* from, VkDeviceSize bytes);
    /// In the uploads, from one buffer of the card to another.
    void NoteMove(VkDeviceAddress to, VkDeviceAddress from, VkDeviceSize bytes);
    /// What a pipeline was given. Null for one that is not there.
    void NotePipeline(VkPipeline pipeline, ModernPrograms::OfferedFields given, const ModernPrograms::FieldValues& values);
    /**
     * @param record   that of the pixels
     * @param isBound  the pipeline was bound for this draw
     */
    void NoteDraw(VkPipeline pipeline, VkDeviceAddress record, bool isBound);
    /// The submission is about to go.
    void Look();
    /// The pipelines are gone. The log is told what was found since the last time.
    void Forget();

    private:
    struct Copy {
        VkDeviceAddress to = 0;
        const uint8_t* from = nullptr;
        /// Of the card, for a move.
        VkDeviceAddress moved = 0;
        VkDeviceSize bytes = 0;
    };

    struct Draw {
        VkPipeline pipeline = VK_NULL_HANDLE;
        VkDeviceAddress record = 0;
    };

    struct Given {
        ModernPrograms::OfferedFields fields;
        ModernPrograms::FieldValues values;
    };

    struct Upload {
        VkDeviceAddress address = 0;
        const uint8_t* data = nullptr;
        VkDeviceSize bytes = 0;
    };

    static constexpr size_t PAGE_BYTES = 4096;
    using Page = std::array<std::byte, PAGE_BYTES>;

    void Do(const Copy& copy);
    void Look(const Draw& draw);
    /// @return false when nobody wrote there
    bool Read(VkDeviceAddress address, std::span<std::byte> to) const;
    void Write(VkDeviceAddress address, std::span<const std::byte> from);
    void Say() const;

    bool m_isOn = false;
    std::vector<Copy> m_uploads;
    /// In their order.
    std::vector<std::variant<Copy, Draw>> m_commands;
    /// Sorted by address before it is read.
    std::vector<Upload> m_mapped;
    ankerl::unordered_dense::map<uint64_t, std::unique_ptr<Page>> m_pages;
    ankerl::unordered_dense::map<VkPipeline, Given> m_given;
    Found m_found;
};

} // namespace GxVk

#endif
