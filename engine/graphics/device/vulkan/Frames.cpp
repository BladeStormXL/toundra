#include "engine/graphics/device/vulkan/Frames.h"
#include <algorithm>
#include <cstdlib>
#include "engine/graphics/device/CGxDevice.h"
#include "engine/graphics/device/GxPerf.h"
#include "engine/graphics/device/vulkan/FoldCheck.h"
#include "engine/platform/PreciseSleep.h"

namespace GxVk {

static constexpr VkDeviceSize BLOCK_BYTES = 8ull * 1024 * 1024;
/// Upload blocks a slot keeps above what its last submissions filled: a loading screen's peak is given back.
static constexpr size_t SPARE_BLOCKS = 4;
/// While video memory is short: what the last submissions filled is enough.
static constexpr size_t FEW_SPARE_BLOCKS = 0;
/// For so many submissions of a slot in a row a block has to have been one too many: a scene that reads its files needs more of them
/// at one time than at another, and would give them back only to take them again.
static constexpr uint32_t SPARE_SUBMISSIONS = 120;
/// The same while video memory is short: still long enough for a scene that streams not to give and take one over and over.
static constexpr uint32_t FEW_SPARE_SUBMISSIONS = 30;
static constexpr VkBufferUsageFlags BLOCK_USAGE = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT
    | VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT;

static constexpr VkAccessFlags2 WRITES = VK_ACCESS_2_SHADER_WRITE_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT
    | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_TRANSFER_WRITE_BIT | VK_ACCESS_2_HOST_WRITE_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;

static bool Begin(VkCommandBuffer commands) {
    VkCommandBufferBeginInfo info = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    info.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    return Check(vkBeginCommandBuffer(commands, &info), "vkBeginCommandBuffer");
}

/// A semaphore that counts, from 0.
static VkSemaphore CreateCounter(const Context& context, const char* name) {
    VkSemaphoreTypeCreateInfo type = { VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO };
    type.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
    VkSemaphoreCreateInfo info = { VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, &type };
    VkSemaphore semaphore = VK_NULL_HANDLE;

    if (!Check(vkCreateSemaphore(context.m_device, &info, nullptr, &semaphore), "vkCreateSemaphore")) {
        return VK_NULL_HANDLE;
    }

    context.Name(VK_OBJECT_TYPE_SEMAPHORE, reinterpret_cast<uint64_t>(semaphore), name);
    return semaphore;
}

static VkCommandPool CreatePool(const Context& context, uint32_t family) {
    VkCommandPoolCreateInfo info = { VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
    info.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
    info.queueFamilyIndex = family;
    VkCommandPool pool = VK_NULL_HANDLE;
    return Check(vkCreateCommandPool(context.m_device, &info, nullptr, &pool), "vkCreateCommandPool") ? pool : VK_NULL_HANDLE;
}

static bool AllocateCommands(const Context& context, VkCommandPool pool, std::span<VkCommandBuffer> commands, const char* name) {
    VkCommandBufferAllocateInfo info = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
    info.commandPool = pool;
    info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    info.commandBufferCount = static_cast<uint32_t>(commands.size());

    if (!pool || !Check(vkAllocateCommandBuffers(context.m_device, &info, commands.data()), "vkAllocateCommandBuffers")) {
        return false;
    }

    for (const VkCommandBuffer made : commands) {
        context.Name(VK_OBJECT_TYPE_COMMAND_BUFFER, reinterpret_cast<uint64_t>(made), name);
    }

    return true;
}

bool Frames::Create(Context& context) {
    this->m_context = &context;
    this->m_releases = std::make_unique<Releases>(context);
    context.m_releases = this->m_releases.get();
    this->m_timeline = CreateCounter(context, "Timeline");
    bool isMade = this->m_timeline != VK_NULL_HANDLE;

    for (Slot& slot : this->m_slots) {
        slot.pool = isMade ? CreatePool(context, context.m_queueFamily) : VK_NULL_HANDLE;
        isMade = isMade && AllocateCommands(context, slot.pool, { &slot.uploads, 1 }, "Uploads") && AllocateCommands(context, slot.pool, std::span(slot.draws).first(1), "Draws")
            && AllocateCommands(context, slot.pool, { &slot.window, 1 }, "To the window");

        if (isMade) {
            this->CreateTimes(slot);
        }
    }

    if (!isMade) {
        this->Destroy();
        return false;
    }

    this->m_hasBeside = context.m_secondQueue && this->CreateBeside();
    return true;
}

bool Frames::CreateBeside() {
    const Context& context = *this->m_context;
    this->m_between = CreateCounter(context, "Between the queues");
    bool isMade = this->m_between != VK_NULL_HANDLE;

    for (Slot& slot : this->m_slots) {
        slot.besidePool = isMade ? CreatePool(context, context.m_secondFamily) : VK_NULL_HANDLE;
        isMade = isMade && AllocateCommands(context, slot.besidePool, { &slot.beside, 1 }, "Beside the draws") && AllocateCommands(context, slot.pool, std::span(slot.draws).subspan(1), "Draws");
    }

    if (!isMade) {
        this->DestroyBeside();
    }

    return isMade;
}

void Frames::DestroyBeside() {
    // Null ones are nothing to destroy.
    for (Slot& slot : this->m_slots) {
        vkDestroyCommandPool(this->m_context->m_device, slot.besidePool, nullptr);
        slot.besidePool = VK_NULL_HANDLE;
        slot.beside = VK_NULL_HANDLE;
    }

    vkDestroySemaphore(this->m_context->m_device, this->m_between, nullptr);
    this->m_between = VK_NULL_HANDLE;
    this->m_hasBeside = false;
}

void Frames::Destroy() {
    if (!this->m_context) {
        return;
    }

    Context& context = *this->m_context;
    vkDeviceWaitIdle(context.m_device);

    // The commands being recorded never run: what they hold can go too.
    this->m_completed = this->m_current;
    this->Collect();
    context.m_releases = nullptr;
    this->m_releases.reset();
    this->DestroyBeside();

    for (Slot& slot : this->m_slots) {
        for (Buffer& block : slot.blocks) {
            context.DestroyBuffer(block);
        }

        vkDestroyQueryPool(context.m_device, slot.times, nullptr);

        if (slot.pool) {
            vkDestroyCommandPool(context.m_device, slot.pool, nullptr);
        }
    }

    if (this->m_timeline) {
        vkDestroySemaphore(context.m_device, this->m_timeline, nullptr);
    }

    *this = Frames();
}

VkCommandBuffer Frames::Commands() {
    Slot& slot = this->m_slots[this->m_slot];

    if (slot.windowOpen) {
        return slot.window;
    }

    const VkCommandBuffer draws = slot.draws[slot.part];

    if (!slot.drawsOpen) {
        slot.drawsOpen = Begin(draws);

        if (!slot.part) {
            slot.drawsTimed = this->HasTimes() && slot.times && slot.drawsOpen;

            if (slot.drawsTimed) {
                vkCmdWriteTimestamp2(draws, VK_PIPELINE_STAGE_2_NONE, slot.times, 1);
            }
        }

        if (this->m_onBegin) {
            this->m_onBegin(draws, this->m_onBeginParam);
        }
    }

    return draws;
}

void Frames::BeginWindow() {
    Slot& slot = this->m_slots[this->m_slot];

    if (!this->m_isTimed || !slot.times || slot.windowOpen || !Begin(slot.window)) {
        return;
    }

    this->EndDraws(slot, this->Commands());
    slot.windowOpen = true;

    if (this->m_onBegin) {
        this->m_onBegin(slot.window, this->m_onBeginParam);
    }
}

void Frames::EndDraws(Slot& slot, VkCommandBuffer draws) {
    if (slot.drawsTimed) {
        vkCmdWriteTimestamp2(draws, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, slot.times, 2);
    }

    Check(vkEndCommandBuffer(draws), "vkEndCommandBuffer (draws)");
}

void Frames::EndPart(Slot& slot) {
    Check(vkEndCommandBuffer(this->Commands()), "vkEndCommandBuffer (part of the draws)");
    slot.drawsOpen = false;
    slot.part++;
}

void Frames::BeginBeside() {
    if (this->CanBeginBeside()) {
        this->EndPart(this->m_slots[this->m_slot]);
    }
}

VkCommandBuffer Frames::Beside() {
    Slot& slot = this->m_slots[this->m_slot];

    if (slot.part != 1) {
        return VK_NULL_HANDLE;
    }

    if (!slot.besideOpen) {
        slot.besideOpen = Begin(slot.beside);
    }

    return slot.besideOpen ? slot.beside : VK_NULL_HANDLE;
}

void Frames::EndBeside() {
    if (this->HasBeside()) {
        this->EndPart(this->m_slots[this->m_slot]);
    }
}

VkCommandBuffer Frames::Uploads() {
    Slot& slot = this->m_slots[this->m_slot];

    if (!slot.uploadsOpen) {
        slot.uploadsOpen = Begin(slot.uploads);
        slot.uploadsTimed = this->HasTimes() && slot.times && slot.uploadsOpen;

        if (slot.uploadsTimed) {
            vkCmdWriteTimestamp2(slot.uploads, VK_PIPELINE_STAGE_2_NONE, slot.times, 0);
        }
    }

    return slot.uploads;
}

void Frames::BeginFrame() {
    this->m_frameFirst = this->m_current;
    this->m_waited = 0;
}

void Frames::Lose(VkResult result) {
    // Any other error leaves the GPU at work on what it was given before, and what that uses is about to be destroyed.
    if (result != VK_ERROR_DEVICE_LOST) {
        vkDeviceWaitIdle(this->m_context->m_device);
    }

    this->m_lost = true;
}

bool Frames::Done(uint64_t submission) {
    if (submission <= this->m_completed) {
        return true;
    }

    if (submission >= this->m_current) {
        return false;
    }

    uint64_t value = 0;

    if (!this->m_lost) {
        const VkResult result = vkGetSemaphoreCounterValue(this->m_context->m_device, this->m_timeline, &value);

        if (!Check(result, "vkGetSemaphoreCounterValue")) {
            this->Lose(result);
        }
    }

    // A lost device runs nothing more: everything submitted is over, or a caller would ask forever.
    if (this->m_lost) {
        value = UINT64_MAX;
    }

    this->m_completed = std::max(this->m_completed, std::min(value, this->m_current - 1));
    return submission <= this->m_completed;
}

void Frames::Wait(uint64_t submission) {
    if (submission <= this->m_completed) {
        return;
    }

    if (submission >= this->m_current) {
        this->Submit();
        submission = this->m_current - 1;
    }

    if (!this->m_lost) {
        VkSemaphoreWaitInfo info = { VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO };
        info.semaphoreCount = 1;
        info.pSemaphores = &this->m_timeline;
        info.pValues = &submission;

        const VkResult result = vkWaitSemaphores(this->m_context->m_device, &info, UINT64_MAX);

        if (!Check(result, "vkWaitSemaphores")) {
            this->Lose(result);
        }
    }

    this->m_completed = std::max(this->m_completed, this->m_lost ? this->m_current - 1 : submission);
}

Slice Frames::Upload(VkDeviceSize size, VkDeviceSize alignment) {
    Slot& slot = this->m_slots[this->m_slot];
    Slice slice;

    if (size > BLOCK_BYTES) {
        Buffer buffer = this->m_context->CreateBuffer(size, BLOCK_USAGE, BufferMemory::Upload, "Upload (large)");
        slice = { buffer.mapped, buffer.handle, 0, buffer.address };
#ifdef TOUNDRA_DEBUG_FEATURES
        FoldCheck::Get().NoteUpload(slice, size);
#endif
        this->Retire(buffer);
        return slice;
    }

    // Not always a power of two: a vertex buffer's place is a multiple of its stride.
    VkDeviceSize offset = slot.blockOffset;

    if (alignment > 1) {
        offset = (alignment & (alignment - 1)) == 0 ? (offset + alignment - 1) & ~(alignment - 1) : (offset + alignment - 1) / alignment * alignment;
    }

    if (slot.block == 0 || offset + size > BLOCK_BYTES) {
        if (slot.block == slot.blocks.size()) {
            Buffer buffer = this->m_context->CreateBuffer(BLOCK_BYTES, BLOCK_USAGE, BufferMemory::UploadBlock, "Upload");

            if (!buffer.handle) {
                return slice;
            }

            slot.blocks.push_back(buffer);
        }

        slot.block++;
        offset = 0;
    }

    const Buffer& block = slot.blocks[slot.block - 1];
    slot.blockOffset = offset + size;
    slice.data = block.mapped + offset;
    slice.buffer = block.handle;
    slice.offset = offset;
    slice.address = block.address + offset;
#ifdef TOUNDRA_DEBUG_FEATURES
    FoldCheck::Get().NoteUpload(slice, size);
#endif
    return slice;
}

void Frames::Retire(Buffer& buffer) {
    if (buffer.handle) {
        Retired& retired = this->m_retired.emplace_back();
        retired.submission = this->m_current;
        retired.buffer = buffer;
    }

    buffer = Buffer();
}

void Frames::Retire(Image& image) {
    if (image.handle) {
        Retired& retired = this->m_retired.emplace_back();
        retired.submission = this->m_current;
        retired.image = image;
    }

    image = Image();
}

void Frames::Retire(VkImageView view) {
    if (view) {
        Retired& retired = this->m_retired.emplace_back();
        retired.submission = this->m_current;
        retired.view = view;
    }
}

void Frames::Retire(VkBufferView view) {
    if (view) {
        Retired& retired = this->m_retired.emplace_back();
        retired.submission = this->m_current;
        retired.bufferView = view;
    }
}

void Frames::Retire(VkPipeline pipeline) {
    if (pipeline) {
        Retired& retired = this->m_retired.emplace_back();
        retired.submission = this->m_current;
        retired.pipeline = pipeline;
    }
}

void Frames::Release(Buffer& buffer) {
    this->m_releases->Add(buffer);
    buffer = Buffer();
}

void Frames::Collect() {
    while (!this->m_retired.empty() && this->m_retired.front().submission <= this->m_completed) {
        const Retired& retired = this->m_retired.front();
        this->m_releases->Add(retired.view);
        this->m_releases->Add(retired.bufferView);
        this->m_releases->Add(retired.image);
        this->m_releases->Add(retired.buffer);
        this->m_releases->Add(retired.pipeline);
        this->m_retired.pop_front();
    }
}

/**
 * Makes everything the uploads wrote visible to the draws that follow.
 */
static void EndUploads(VkCommandBuffer commands, bool meshShader) {
    VkMemoryBarrier2 barrier = { VK_STRUCTURE_TYPE_MEMORY_BARRIER_2 };
    barrier.srcStageMask = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
    barrier.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    barrier.dstStageMask = VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT | VK_PIPELINE_STAGE_2_VERTEX_INPUT_BIT | VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT
        | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
    barrier.dstAccessMask = VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_2_INDEX_READ_BIT | VK_ACCESS_2_VERTEX_ATTRIBUTE_READ_BIT
        | VK_ACCESS_2_UNIFORM_READ_BIT | VK_ACCESS_2_SHADER_READ_BIT | VK_ACCESS_2_TRANSFER_READ_BIT | VK_ACCESS_2_TRANSFER_WRITE_BIT;

    if (meshShader) {
        barrier.dstStageMask |= VK_PIPELINE_STAGE_2_MESH_SHADER_BIT_EXT;
    }

    VkDependencyInfo dependency = { VK_STRUCTURE_TYPE_DEPENDENCY_INFO };
    dependency.memoryBarrierCount = 1;
    dependency.pMemoryBarriers = &barrier;
    vkCmdPipelineBarrier2(commands, &dependency);
}

/**
 * Debug feature: the environment variable WOW_VK_LOSE_DEVICE has each device lost at its nth submission, or with "n,times" only
 * the first ones: the game gives up when it loses too many in a row.
 */
static bool InjectedLoss(uint64_t submission) {
#ifdef TOUNDRA_DEBUG_FEATURES
    static uint64_t s_lossAt;
    static uint64_t s_left = [] {
        char value[32] = {};
        char* end = value;
        GetEnvironmentVariableA("WOW_VK_LOSE_DEVICE", value, sizeof(value));
        s_lossAt = strtoull(value, &end, 10);
        return *end == ',' ? strtoull(end + 1, nullptr, 10) : UINT64_MAX;
    }();

    if (submission != s_lossAt || !s_left) {
        return false;
    }

    s_left--;
    return true;
#else
    return false;
#endif
}

void Frames::CreateTimes(Slot& slot) {
    const VkPhysicalDeviceLimits& limits = this->m_context->m_properties.limits;
    VkQueryPoolCreateInfo info = { VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO };
    info.queryType = VK_QUERY_TYPE_TIMESTAMP;
    info.queryCount = 3;

    if (limits.timestampComputeAndGraphics && Check(vkCreateQueryPool(this->m_context->m_device, &info, nullptr, &slot.times), "vkCreateQueryPool (times)")) {
        vkResetQueryPool(this->m_context->m_device, slot.times, 0, info.queryCount);
    }
}

void Frames::ReadTimes(Slot& slot) {
    if (!slot.uploadsTimed && !slot.drawsTimed) {
        return;
    }

    const VkDevice device = this->m_context->m_device;
    uint64_t start = 0;
    uint64_t end = 0;

    if (slot.drawsTimed && vkGetQueryPoolResults(device, slot.times, slot.uploadsTimed ? 0 : 1, 1, sizeof(start), &start, sizeof(start), VK_QUERY_RESULT_64_BIT) == VK_SUCCESS
        && vkGetQueryPoolResults(device, slot.times, 2, 1, sizeof(end), &end, sizeof(end), VK_QUERY_RESULT_64_BIT) == VK_SUCCESS) {
        start = std::max(start, this->m_timesEnd);

        if (end > start) {
            const double nanoseconds = static_cast<double>(end - start) * this->m_context->m_properties.limits.timestampPeriod;
            this->m_cardTime += static_cast<int64_t>(nanoseconds);
#ifdef TOUNDRA_DEBUG_FEATURES
            GxPerfAdd(GxPerf_GpuMicroseconds, static_cast<uint32_t>(nanoseconds * 0.001 + 0.5));
#endif
        }

        this->m_timesEnd = end;
    }

    vkResetQueryPool(device, slot.times, 0, 3);
    slot.uploadsTimed = false;
    slot.drawsTimed = false;
}

static VkCommandBufferSubmitInfo InfoOf(VkCommandBuffer commands) {
    return { VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO, nullptr, commands, 0 };
}

static VkSemaphoreSubmitInfo InfoOf(VkSemaphore semaphore, uint64_t value, VkPipelineStageFlags2 stages) {
    return { VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO, nullptr, semaphore, value, stages, 0 };
}

static VkSubmitInfo2 BatchOf(std::span<const VkCommandBufferSubmitInfo> commands) {
    VkSubmitInfo2 batch = { VK_STRUCTURE_TYPE_SUBMIT_INFO_2 };
    batch.commandBufferInfoCount = static_cast<uint32_t>(commands.size());
    batch.pCommandBufferInfos = commands.data();
    return batch;
}

void Frames::SubmitBeside(Slot& slot, std::span<const VkCommandBufferSubmitInfo> before, std::span<const VkCommandBufferSubmitInfo> meanwhile) {
    Check(vkEndCommandBuffer(slot.beside), "vkEndCommandBuffer (beside)");

    if (this->m_lost) {
        return;
    }

    const VkSemaphoreSubmitInfo start = InfoOf(this->m_between, ++this->m_betweenValue, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT);
    const VkSemaphoreSubmitInfo end = InfoOf(this->m_between, ++this->m_betweenValue, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT);
    VkSubmitInfo2 draws[2] = { BatchOf(before), BatchOf(meanwhile) };
    draws[0].signalSemaphoreInfoCount = 1;
    draws[0].pSignalSemaphoreInfos = &start;
    const VkCommandBufferSubmitInfo work = InfoOf(slot.beside);
    VkSubmitInfo2 beside = BatchOf({ &work, 1 });
    beside.waitSemaphoreInfoCount = 1;
    beside.pWaitSemaphoreInfos = &start;
    beside.signalSemaphoreInfoCount = 1;
    beside.pSignalSemaphoreInfos = &end;

    // In this order nothing waits for what a refusal has left out.
    VkResult result = vkQueueSubmit2(this->m_context->m_queue, meanwhile.empty() ? 1 : 2, draws, VK_NULL_HANDLE);

    if (result == VK_SUCCESS) {
        result = this->m_context->Refuses("Work beside") ? VK_ERROR_UNKNOWN : vkQueueSubmit2(this->m_context->m_secondQueue, 1, &beside, VK_NULL_HANDLE);
    }

    if (!Check(result, "vkQueueSubmit2 (beside)")) {
        this->Lose(result);
    }
}

uint64_t Frames::Submit(VkSemaphore wait, VkSemaphore signal) {
#ifdef TOUNDRA_DEBUG_FEATURES
    FoldCheck::Get().Look();
#endif

    Slot& slot = this->m_slots[this->m_slot];
    VkCommandBufferSubmitInfo commands[1 + DRAW_PARTS] = {};
    uint32_t commandCount = 0;

    if (slot.uploadsOpen) {
        EndUploads(slot.uploads, this->m_context->m_features.meshShader);
        Check(vkEndCommandBuffer(slot.uploads), "vkEndCommandBuffer (uploads)");
        commands[commandCount++] = InfoOf(slot.uploads);
    }

    const uint32_t uploadCount = commandCount;

    for (uint32_t part = 0; part < slot.part; part++) {
        commands[commandCount++] = InfoOf(slot.draws[part]);
    }

    // What has gone with the work beside.
    uint32_t first = 0;

    if (slot.besideOpen) {
        first = commandCount;
        const std::span<const VkCommandBufferSubmitInfo> closed = std::span(commands).first(first);
        this->SubmitBeside(slot, closed.first(uploadCount + 1), closed.subspan(uploadCount + 1));
    }

    if (slot.drawsOpen) {
        const VkCommandBuffer draws = slot.draws[slot.part];

        // BeginWindow has closed them.
        if (!slot.windowOpen) {
            this->EndDraws(slot, draws);
        }

        commands[commandCount++] = InfoOf(draws);
    }

    VkSemaphoreSubmitInfo waits[2] = {};
    uint32_t waitCount = 0;

    // The first one, so that what does not go to the window can leave it out.
    if (wait) {
        waits[waitCount++] = InfoOf(wait, 0, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT);
    }

    if (slot.besideOpen) {
        waits[waitCount++] = InfoOf(this->m_between, this->m_betweenValue, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT);
    }

    const VkCommandBufferSubmitInfo window = InfoOf(slot.window);

    const VkSemaphoreSubmitInfo signals[2] = { InfoOf(this->m_timeline, this->m_current, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT), InfoOf(signal, 0, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT) };

    // A semaphore holds back its whole batch: the uploads go in one of their own, so that they do not wait for the window.
    VkSubmitInfo2 batches[2] = {};
    uint32_t batchCount = 0;

    if (slot.windowOpen) {
        Check(vkEndCommandBuffer(slot.window), "vkEndCommandBuffer (window)");
        VkSubmitInfo2& draws = batches[batchCount++];
        draws = BatchOf({ commands + first, commandCount - first });
        draws.waitSemaphoreInfoCount = slot.besideOpen ? 1 : 0;
        draws.pWaitSemaphoreInfos = waits + waitCount - draws.waitSemaphoreInfoCount;
    } else if (wait && !first && uploadCount) {
        batches[batchCount++] = BatchOf({ commands, 1 });
        first = 1;
    }

    VkSubmitInfo2& last = batches[batchCount++];
    last = slot.windowOpen ? BatchOf({ &window, 1 }) : BatchOf({ commands + first, commandCount - first });
    last.waitSemaphoreInfoCount = waitCount;
    last.pWaitSemaphoreInfos = waits;
    last.signalSemaphoreInfoCount = signal ? 2 : 1;
    last.pSignalSemaphoreInfos = signals;

    if (!this->m_lost) {
        const VkResult result = InjectedLoss(this->m_current) ? VK_ERROR_UNKNOWN : vkQueueSubmit2(this->m_context->m_queue, batchCount, batches, VK_NULL_HANDLE);

        if (!Check(result, "vkQueueSubmit2")) {
            this->Lose(result);
        }
    }

    slot.uploadsOpen = false;
    slot.drawsOpen = false;
    slot.besideOpen = false;
    slot.windowOpen = false;
    slot.part = 0;
    slot.submission = this->m_current;
    const uint64_t submission = this->m_current++;

    // The next slot is the oldest submission: the CPU goes on once the GPU has run it.
    this->m_slot = (this->m_slot + 1) % FRAMES_IN_FLIGHT;
    Slot& next = this->m_slots[this->m_slot];
    const bool isEarlier = next.submission < this->m_frameFirst && !this->KnownDone(next.submission);
    const uint64_t before = isEarlier ? OsGetTimeNs() : 0;
    this->Wait(next.submission);
    this->m_waited += isEarlier ? static_cast<int64_t>(OsGetTimeNs() - before) : 0;
    this->ReadTimes(next);
    this->Done(submission);
    this->Collect();
    Check(vkResetCommandPool(this->m_context->m_device, next.pool, 0), "vkResetCommandPool");

    if (next.besidePool) {
        Check(vkResetCommandPool(this->m_context->m_device, next.besidePool, 0), "vkResetCommandPool (beside)");
    }

    const size_t kept = next.block + (this->m_isShort ? FEW_SPARE_BLOCKS : SPARE_BLOCKS);

    if (next.blocks.size() <= kept) {
        next.spared = 0;
    } else {
        const size_t tooMany = next.blocks.size() - kept;
        next.tooMany = next.spared++ ? std::min(next.tooMany, tooMany) : tooMany;

        // One at a time: a loading screen leaves a hundred of them.
        if (next.spared > (this->m_isShort ? FEW_SPARE_SUBMISSIONS : SPARE_SUBMISSIONS)) {
            this->Release(next.blocks.back());
            next.blocks.pop_back();
            next.spared = --next.tooMany ? next.spared : 0;
        }
    }

    next.block = 0;
    next.blockOffset = 0;
    return submission;
}

void Frames::Finish() {
    this->Wait(this->Submit());
    this->Collect();
    this->m_releases->Finish();
}

void Transition(VkCommandBuffer commands, Image& image, VkImageLayout layout, VkPipelineStageFlags2 stages, VkAccessFlags2 access) {
    const bool reads = layout == image.layout && !((access | image.access) & WRITES);

    if (reads && !(stages & ~image.stages) && !(access & ~image.access)) {
        return;
    }

    VkImageMemoryBarrier2 barrier = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2 };
    barrier.srcStageMask = image.stages;
    barrier.srcAccessMask = image.access & WRITES;
    barrier.dstStageMask = stages;
    barrier.dstAccessMask = access;
    barrier.oldLayout = image.layout;
    barrier.newLayout = layout;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image.handle;
    barrier.subresourceRange = { image.aspect, 0, VK_REMAINING_MIP_LEVELS, 0, VK_REMAINING_ARRAY_LAYERS };
    VkDependencyInfo dependency = { VK_STRUCTURE_TYPE_DEPENDENCY_INFO };
    dependency.imageMemoryBarrierCount = 1;
    dependency.pImageMemoryBarriers = &barrier;
    vkCmdPipelineBarrier2(commands, &dependency);

    // A write must wait for every reader, not only for the last one.
    image.layout = layout;
    image.stages = reads ? image.stages | stages : stages;
    image.access = reads ? image.access | access : access;
    image.writes += (access & WRITES) != 0;
}

void ChangeQueue(Image& image) {
    image.stages = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    image.access = VK_ACCESS_2_NONE;
}

} // namespace GxVk
