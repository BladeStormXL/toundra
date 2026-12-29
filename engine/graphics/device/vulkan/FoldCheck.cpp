#include "engine/graphics/device/vulkan/FoldCheck.h"

#ifdef TOUNDRA_DEBUG_FEATURES

#include <algorithm>
#include <bit>
#include <cstdlib>
#include <cstring>
#include <smmintrin.h>
#include "engine/graphics/device/CGxDevice.h"

namespace GxVk {

namespace Modern = ModernPrograms;

namespace {

/// memcpy from memory the card reads: that is slow to read back, but for whole lines with this instruction.
__attribute__((target("sse4.1"))) void CopyMapped(std::span<std::byte> to, const std::byte* from) {
    constexpr size_t PART = sizeof(__m128i);
    size_t done = 0;

    if (std::bit_cast<uintptr_t>(from) % PART == 0) {
        for (; done + PART <= to.size(); done += PART) {
            const __m128i value = _mm_stream_load_si128(static_cast<const void*>(from + done));
            memcpy(to.data() + done, &value, PART);
        }
    }

    memcpy(to.data() + done, from + done, to.size() - done);
}

} // namespace

FoldCheck& FoldCheck::Get() {
    static const char* const s_value = getenv("WOW_VK_CHECK_FOLDS");
    static FoldCheck s_check(s_value && *s_value && *s_value != '0');
    return s_check;
}

void FoldCheck::NoteUpload(const Slice& slice, VkDeviceSize bytes) {
    if (this->m_isOn && slice.data) {
        this->m_mapped.push_back({ slice.address, slice.data, bytes });
    }
}

void FoldCheck::NoteCopy(bool isUpload, VkDeviceAddress to, const uint8_t* from, VkDeviceSize bytes) {
    if (!this->m_isOn) {
        return;
    }

    const Copy copy = { to, from, 0, bytes };

    if (isUpload) {
        this->m_uploads.push_back(copy);
    } else {
        this->m_commands.emplace_back(copy);
    }
}

void FoldCheck::NoteMove(VkDeviceAddress to, VkDeviceAddress from, VkDeviceSize bytes) {
    if (this->m_isOn) {
        this->m_uploads.push_back({ to, nullptr, from, bytes });
    }
}

void FoldCheck::NotePipeline(VkPipeline pipeline, Modern::OfferedFields given, const Modern::FieldValues& values) {
    if (this->m_isOn && pipeline) {
        this->m_given[pipeline] = { given, values };
    }
}

void FoldCheck::NoteDraw(VkPipeline pipeline, VkDeviceAddress record, bool isBound) {
    this->m_found.binds += isBound;

    if (this->m_isOn && this->m_given.contains(pipeline)) {
        this->m_commands.emplace_back(Draw{ pipeline, record });
    }
}

void FoldCheck::Look() {
    if (!this->m_isOn) {
        return;
    }

    std::ranges::sort(this->m_mapped, {}, &Upload::address);

    for (const Copy& copy : this->m_uploads) {
        this->Do(copy);
    }

    for (const std::variant<Copy, Draw>& command : this->m_commands) {
        if (const Copy* const copy = std::get_if<Copy>(&command)) {
            this->Do(*copy);
        } else {
            this->Look(std::get<Draw>(command));
        }
    }

    this->m_uploads.clear();
    this->m_commands.clear();
    this->m_mapped.clear();

    constexpr uint64_t SAY_EVERY = 1000;

    if (++this->m_found.submissions % SAY_EVERY == 0) {
        this->Say();
    }
}

void FoldCheck::Do(const Copy& copy) {
    if (copy.from) {
        this->Write(copy.to, std::as_bytes(std::span(copy.from, copy.bytes)));
        return;
    }

    Page page;

    for (VkDeviceSize done = 0; done < copy.bytes; done += PAGE_BYTES) {
        const std::span<std::byte> part = std::span(page).first(std::min<VkDeviceSize>(PAGE_BYTES, copy.bytes - done));

        if (this->Read(copy.moved + done, part)) {
            this->Write(copy.to + done, part);
        }
    }
}

void FoldCheck::Look(const Draw& draw) {
    const Given& given = this->m_given[draw.pipeline];
    const std::span fields = Modern::KnownFields();
    this->m_found.draws++;
    bool isRead = true;
    bool isDifferent = false;

    for (uint32_t bits = given.fields.bits; bits; bits &= bits - 1) {
        const uint32_t number = static_cast<uint32_t>(std::countr_zero(bits));
        const Modern::KnownField& field = fields[number];
        std::array<std::byte, sizeof(uint64_t)> address = {};
        std::array<std::byte, sizeof(uint32_t)> value = {};

        if (!this->Read(draw.record + field.blockRegister * sizeof(uint64_t), address) || !this->Read(std::bit_cast<uint64_t>(address) + field.byteOffset, value)) {
            isRead = false;
            continue;
        }

        if (const uint32_t word = std::bit_cast<uint32_t>(value); word != given.values.words[number]) {
            constexpr uint64_t MOST_LINES = 40;
            isDifferent = true;

            if (this->m_found.different < MOST_LINES) {
                CGxDevice::Log("Vulkan: folded pipelines: WRONG, submission %llu: field %u is %08x in block %u of a draw, and its pipeline was made for %08x", static_cast<unsigned long long>(this->m_found.submissions), number, word,
                    field.blockRegister, given.values.words[number]);
            }
        }
    }

    this->m_found.unread += !isRead;
    this->m_found.different += isDifferent;
}

bool FoldCheck::Read(VkDeviceAddress address, std::span<std::byte> to) const {
    // The last one that starts at the address or before it.
    const auto after = std::ranges::upper_bound(this->m_mapped, address, {}, &Upload::address);

    if (after != this->m_mapped.begin()) {
        const Upload& upload = *(after - 1);

        if (address + to.size() <= upload.address + upload.bytes) {
            memcpy(to.data(), upload.data + (address - upload.address), to.size());
            return true;
        }
    }

    for (size_t done = 0; done < to.size();) {
        const auto page = this->m_pages.find((address + done) / PAGE_BYTES);

        if (page == this->m_pages.end()) {
            return false;
        }

        const size_t start = static_cast<size_t>((address + done) % PAGE_BYTES);
        const size_t part = std::min(PAGE_BYTES - start, to.size() - done);
        memcpy(to.data() + done, page->second->data() + start, part);
        done += part;
    }

    return true;
}

void FoldCheck::Write(VkDeviceAddress address, std::span<const std::byte> from) {
    for (size_t done = 0; done < from.size();) {
        std::unique_ptr<Page>& page = this->m_pages[(address + done) / PAGE_BYTES];

        if (!page) {
            page = std::make_unique<Page>();
        }

        const size_t start = static_cast<size_t>((address + done) % PAGE_BYTES);
        const size_t part = std::min(PAGE_BYTES - start, from.size() - done);
        CopyMapped(std::span(*page).subspan(start, part), from.data() + done);
        done += part;
    }
}

void FoldCheck::Say() const {
    CGxDevice::Log("Vulkan: folded pipelines: %llu draws looked at in %llu submissions, %llu DIFFERENT, %llu not found in memory, %zu pipelines, %llu changes of pipeline", static_cast<unsigned long long>(this->m_found.draws),
        static_cast<unsigned long long>(this->m_found.submissions), static_cast<unsigned long long>(this->m_found.different), static_cast<unsigned long long>(this->m_found.unread), this->m_given.size(),
        static_cast<unsigned long long>(this->m_found.binds));
}

void FoldCheck::Forget() {
    if (this->m_isOn && this->m_found.submissions) {
        this->Say();
    }

    this->m_given.clear();
    this->m_commands.clear();
    this->m_uploads.clear();
    this->m_mapped.clear();
    this->m_pages.clear();
    this->m_found = {};
}

} // namespace GxVk

#endif
