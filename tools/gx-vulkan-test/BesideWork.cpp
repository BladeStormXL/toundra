// The work beside the draws of a submission: on a card with a second queue, on one without, and where a part of it is refused.
#include <cstdio>
#include <cstring>
#include <vector>
#include <windows.h>
#include "tools/gx-vulkan-test/Test.h"

using namespace GxVk;

namespace {

constexpr uint32_t SIDE = 64;
constexpr VkDeviceSize LARGE = 64ull * 1024 * 1024;

/**
 * What a frame does in it: the draws before give a value to a buffer, the work beside copies it, a long way, and clears a picture with
 * it; the draws at the same time write something else, and those after read both.
 */
struct Work {
    Context context;
    Frames frames;
    Buffer from;
    Buffer between;
    Buffer to;
    Buffer other;
    Buffer read;
    Image picture;

    bool Create(bool wantsSecondQueue, const char* refused);
    void Destroy();
    /// @param endsBeside  the draws after say where they start, and there are draws at the same time; without it all that comes after
    ///                    BeginBeside does
    void Frame(uint32_t value, bool endsBeside);
    /// Whether the last frame read what it was to: what the work beside wrote, and with endsBeside what the draws at the same time did.
    bool Holds(uint32_t value, bool endsBeside);
};

bool Work::Create(bool wantsSecondQueue, const char* refused) {
#ifdef WOWDECOMP_DEBUG_FEATURES
    if (refused) {
        this->context.m_refuses = [refused](const char* name) { return name && !strcmp(name, refused); };
    }
#endif

    if (!this->context.Create(wantsSecondQueue) || !this->frames.Create(this->context)) {
        return false;
    }

    constexpr VkBufferUsageFlags USAGE = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;

    for (Buffer* const buffer : { &this->from, &this->between, &this->to, &this->other }) {
        *buffer = this->context.CreateBuffer(LARGE, USAGE, BufferMemory::Device, "Beside");
    }

    this->read = this->context.CreateBuffer(3 * sizeof(uint32_t) * SIDE * SIDE, USAGE, BufferMemory::Readback, "Beside, read");
    ImageDesc desc;
    desc.format = VK_FORMAT_R32_UINT;
    desc.width = desc.height = SIDE;
    desc.usage = USAGE;
    desc.forBothQueues = true;
    desc.name = "Beside";
    this->picture = this->context.CreateImage(desc);
    return this->from.handle && this->between.handle && this->to.handle && this->other.handle && this->read.handle && this->picture.handle;
}

void Work::Destroy() {
    for (Buffer* const buffer : { &this->from, &this->between, &this->to, &this->other, &this->read }) {
        this->frames.Retire(*buffer);
    }

    this->frames.Retire(this->picture);
    // No wait before: the card may be at work on both queues.
    this->frames.Destroy();
    this->context.Destroy();
}

void ShowCopies(VkCommandBuffer commands) {
    VkMemoryBarrier2 barrier = { VK_STRUCTURE_TYPE_MEMORY_BARRIER_2 };
    barrier.srcStageMask = barrier.dstStageMask = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
    barrier.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_2_TRANSFER_READ_BIT | VK_ACCESS_2_TRANSFER_WRITE_BIT;
    VkDependencyInfo dependency = { VK_STRUCTURE_TYPE_DEPENDENCY_INFO };
    dependency.memoryBarrierCount = 1;
    dependency.pMemoryBarriers = &barrier;
    vkCmdPipelineBarrier2(commands, &dependency);
}

void Copy(VkCommandBuffer commands, const Buffer& from, const Buffer& to, VkDeviceSize size, VkDeviceSize at = 0) {
    const VkBufferCopy region = { from.size - size, at, size };
    vkCmdCopyBuffer(commands, from.handle, to.handle, 1, &region);
}

void Work::Frame(uint32_t value, bool endsBeside) {
    VkCommandBuffer commands = this->frames.Commands();
    // The frame before may still read what this one writes.
    ShowCopies(commands);
    vkCmdFillBuffer(commands, this->from.handle, 0, VK_WHOLE_SIZE, value);
    ShowCopies(commands);
    this->frames.BeginBeside();
    const VkCommandBuffer beside = this->frames.Beside();
    VkCommandBuffer work = beside ? beside : this->frames.Commands();

    if (beside) {
        ChangeQueue(this->picture);
    }

    for (uint32_t i = 0; i < 8; i++) {
        Copy(work, this->from, this->between, LARGE);
        ShowCopies(work);
        Copy(work, this->between, this->to, LARGE);
        ShowCopies(work);
    }

    const VkClearColorValue color = { .uint32 = { value, 0, 0, 0 } };
    constexpr VkImageSubresourceRange ALL = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    Transition(work, this->picture, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    vkCmdClearColorImage(work, this->picture.handle, this->picture.layout, &color, 1, &ALL);
    Transition(work, this->picture, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);

    if (beside) {
        ChangeQueue(this->picture);
    }

    if (endsBeside) {
        vkCmdFillBuffer(this->frames.Commands(), this->other.handle, 0, VK_WHOLE_SIZE, ~value);
        ShowCopies(this->frames.Commands());
        this->frames.EndBeside();
    }

    commands = this->frames.Commands();
    constexpr VkDeviceSize PART = sizeof(uint32_t) * SIDE * SIDE;
    Copy(commands, this->to, this->read, PART);

    if (endsBeside) {
        Copy(commands, this->other, this->read, PART, PART);
    }

    VkBufferImageCopy region = {};
    region.bufferOffset = 2 * PART;
    region.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    region.imageExtent = { SIDE, SIDE, 1 };
    vkCmdCopyImageToBuffer(commands, this->picture.handle, this->picture.layout, this->read.handle, 1, &region);
}

bool Work::Holds(uint32_t value, bool endsBeside) {
    this->frames.Finish();
    constexpr uint32_t WORDS = SIDE * SIDE;
    std::vector<uint32_t> words(3 * WORDS);
    memcpy(words.data(), this->read.mapped, words.size() * sizeof(uint32_t));
    bool holds = true;

    for (uint32_t i = 0; i < WORDS; i++) {
        holds = holds && words[i] == value && (!endsBeside || words[WORDS + i] == ~value) && words[2 * WORDS + i] == value;
    }

    return holds;
}

/// @param isBeside  whether there is to be work beside in this device
void CheckFrames(bool wantsSecondQueue, const char* refused, bool isBeside, const char* what) {
    printf("Work beside the draws, %s\n", what);
    Work work;

    if (!work.Create(wantsSecondQueue, refused)) {
        Expect(false, "the device is made");
        work.Destroy();
        return;
    }

    Expect(work.frames.CanBeginBeside() == isBeside, "there is a second queue only where there is to be one");
    bool holds = true;
    bool isHeld = true;
    uint32_t value = 0;

    // Several under way at once, then the last one is read; each kind after each other kind.
    for (const uint32_t kinds : { 0b1111u, 0b0000u, 0b0101u, 0b1010u, 0b0011u }) {
        for (uint32_t i = 0; i < 4; i++) {
            const bool endsBeside = (kinds >> i) & 1;
            work.Frame(++value, endsBeside);
            isHeld = isHeld && !work.frames.CanBeginBeside() && work.frames.HasBeside() == (isBeside && !endsBeside);

            if (i + 1 < 4) {
                work.frames.Submit();
            }
        }

        holds = holds && work.Holds(value, (kinds >> 3) & 1);
    }

    Expect(isHeld, "a submission has it once");
    Expect(holds, "what is drawn after it reads what it and the draws at the same time wrote, and it what was drawn before");

    // Begun, and nothing given to it: the draws go on.
    work.frames.BeginBeside();
    work.frames.EndBeside();
    vkCmdFillBuffer(work.frames.Commands(), work.read.handle, 0, VK_WHOLE_SIZE, 77);
    work.frames.BeginBeside();
    Expect(work.Holds(77, false) && work.frames.CanBeginBeside() == isBeside, "one without commands is nothing");
    work.Frame(78, true);
    work.frames.Submit();
    work.Frame(79, false);
    work.frames.Submit();
    Expect(!work.frames.Lost(), "and the device is not lost");
    // Under way.
    work.Destroy();
}

#ifdef WOWDECOMP_DEBUG_FEATURES
/// The second queue refuses what it is given: the device counts as lost, and nothing waits for ever.
void CheckRefusedWork() {
    printf("Work beside the draws, refused\n");
    Work work;

    if (!work.Create(true, nullptr)) {
        Expect(false, "the device is made");
        work.Destroy();
        return;
    }

    if (work.frames.CanBeginBeside()) {
        work.Frame(1, true);
        work.frames.Submit();
        Expect(!work.frames.Lost(), "the first is taken");
        work.context.m_refuses = [](const char* name) { return name && !strcmp(name, "Work beside"); };
        work.Frame(2, true);
        const uint64_t refused = work.frames.Submit();
        Expect(work.frames.Lost() && work.frames.Done(refused), "a refused one loses the device, and is over");
        work.Frame(3, false);
        work.frames.Finish();
        work.Frame(4, true);
    }

    work.Destroy();
}
#endif

} // namespace

void CheckBesideWork() {
    bool hasSecond = false;

    {
        Context context;
        hasSecond = context.Create() && context.m_secondQueue;
        printf("  the card has %s second queue\n", hasSecond ? "a" : "no");
        context.Destroy();
    }

    CheckFrames(true, nullptr, hasSecond, "as the card is");
    CheckFrames(false, nullptr, false, "not wanted");
#ifdef WOWDECOMP_DEBUG_FEATURES
    // On a card without one the first case is all of these.
    if (hasSecond) {
        CheckFrames(true, "Second queue", false, "its queue refused");
        SetEnvironmentVariableA("WOW_VK_WITHOUT", "SecondQueue");
        CheckFrames(true, nullptr, false, "a card with one family");
        SetEnvironmentVariableA("WOW_VK_WITHOUT", nullptr);
        CheckRefusedWork();
    }
#endif
}
