#pragma once

#include <array>
#include <deque>
#include <memory>
#include <span>
#include <utility>
#include <vector>
#include "engine/graphics/device/vulkan/Context.h"
#include "engine/graphics/device/vulkan/Releases.h"

namespace GxVk {

/**
 * Mapped memory of the submission being recorded, valid until the GPU has run it.
 */
struct Slice {
    uint8_t* data = nullptr;
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceSize offset = 0;
    VkDeviceAddress address = 0;
};

/**
 * Records and submits the GPU's work, numbers each submission on one timeline semaphore, and keeps what a submission
 * uses alive until the GPU has run it.
 *
 * A submission is two command buffers: the uploads, then the draws. A texture filled in the uploads is ready for every
 * draw of the submission, without a break in the render pass under way.
 *
 * Where the GPU has a second queue, a submission may have work beside its draws, once: it starts when what was recorded before BeginBeside
 * has run, and what is recorded after EndBeside waits for it. What is recorded between the two runs at the same time, and may neither write
 * what the work beside uses nor use what it writes. A submission that comes before EndBeside is whole all the same.
 */
class Frames {
    public:
    bool Create(Context& context);
    /**
     * Waits for the GPU, then destroys everything, retired objects included.
     */
    void Destroy();

    /// The draws' command buffer, opened when needed.
    VkCommandBuffer Commands();
    /// The uploads' command buffer: runs before every command of Commands().
    VkCommandBuffer Uploads();

    /// There is a second queue, and this submission has had no work beside its draws yet.
    bool CanBeginBeside() const { return this->m_hasBeside && !this->m_slots[this->m_slot].part; }
    /// No rendering may be open, here and at EndBeside: the draws go on in another command buffer. Nothing without CanBeginBeside.
    void BeginBeside();
    /**
     * The commands of the work beside: they compute and copy, and know no stage of the drawing. An image that comes from the draws, or
     * goes back to them, is to go through ChangeQueue.
     *
     * @return null outside of BeginBeside and EndBeside
     */
    VkCommandBuffer Beside();
    /// Beside was asked for, and EndBeside is still to come.
    bool HasBeside() const { return this->m_slots[this->m_slot].part == 1 && this->m_slots[this->m_slot].besideOpen; }
    /// Nothing without HasBeside: what follows waits for nothing.
    void EndBeside();

    /// The number of the submission being recorded.
    uint64_t Current() const { return this->m_current; }
    bool Done(uint64_t submission);
    /// Whether the last question already said so: the driver is not asked, which takes longer than most draws.
    bool KnownDone(uint64_t submission) const { return submission <= this->m_completed; }
    /// The semaphore that counts the submissions the GPU has run.
    VkSemaphore Timeline() const { return this->m_timeline; }
    /// What is recorded from here on belongs to a new frame: see TakeWaited.
    void BeginFrame();
    /**
     * How long Submit has waited, in nanoseconds since the last call, for submissions of the frames before: a frame that started later would have
     * waited less. What it waits for its own work, to read a result back, does not count.
     */
    int64_t TakeWaited() { return std::exchange(this->m_waited, 0); }
    /**
     * Whether the time the card works is measured, from the next submission on. What goes to the window is then apart from the draws, so that
     * they do not wait for the screen, nor their time.
     */
    void SetTimed(bool isTimed) { this->m_isTimed = isTimed; }
    /// How long the card has worked, in nanoseconds, on the submissions found done since the last call; 0 for none, or on one that has no clock.
    int64_t TakeCardTime() { return std::exchange(this->m_cardTime, 0); }
    /// What is recorded from here to the end of the submission is what the semaphore of Submit holds back. Nothing without SetTimed.
    void BeginWindow();
    /// Waits for a submission; the one being recorded is submitted first (no rendering may be open).
    void Wait(uint64_t submission);

    /**
     * Takes @p size bytes of mapped memory, for data the current submission reads once.
     */
    Slice Upload(VkDeviceSize size, VkDeviceSize alignment);

    /// Destroys an object once the current submission has run, without a wait for the driver: see Releases.
    void Retire(Buffer& buffer);
    void Retire(Image& image);
    void Retire(VkImageView view);
    void Retire(VkBufferView view);
    void Retire(VkPipeline pipeline);
    /// The same for a buffer the GPU is done with already.
    void Release(Buffer& buffer);

    /**
     * Submits what is recorded. At most FRAMES_IN_FLIGHT submissions wait: it blocks until the oldest one has run.
     *
     * @param wait    a binary semaphore the copies and blits of the draws' command buffer wait for, those after BeginWindow alone if it was called, or null
     * @param signal  a binary semaphore signalled at the end, or null
     * @return the submission's number
     */
    uint64_t Submit(VkSemaphore wait = VK_NULL_HANDLE, VkSemaphore signal = VK_NULL_HANDLE);
    /**
     * Submits what is recorded and waits for the GPU to have run it.
     */
    void Finish();

    /**
     * The device is lost, or it refused a submission, and what that one held with it: nothing is submitted any more,
     * every submission counts as done, and the device has to be made again.
     */
    bool Lost() const { return this->m_lost; }

    /// Video memory is short: fewer upload blocks wait for the next peak.
    void SetShort(bool isShort) { this->m_isShort = isShort; }
    bool IsShort() const { return this->m_isShort; }

    /// Called at the start of each draws' command buffer (the bindless set and other state that has to be bound again).
    void (*m_onBegin)(VkCommandBuffer commands, void* param) = nullptr;
    void* m_onBeginParam = nullptr;

    private:
    struct Retired {
        uint64_t submission = 0;
        Buffer buffer;
        Image image;
        VkImageView view = VK_NULL_HANDLE;
        VkBufferView bufferView = VK_NULL_HANDLE;
        VkPipeline pipeline = VK_NULL_HANDLE;
    };

    /// The draws before the work beside, those at the same time, and those that wait for it.
    static constexpr uint32_t DRAW_PARTS = 3;

    struct Slot {
        VkCommandPool pool = VK_NULL_HANDLE;
        VkCommandBuffer uploads = VK_NULL_HANDLE;
        /// The first alone without a second queue.
        std::array<VkCommandBuffer, DRAW_PARTS> draws = {};
        /// What goes to the window: see BeginWindow.
        VkCommandBuffer window = VK_NULL_HANDLE;
        VkCommandPool besidePool = VK_NULL_HANDLE;
        VkCommandBuffer beside = VK_NULL_HANDLE;
        /// The one of the draws being recorded: those before it are closed.
        uint32_t part = 0;
        bool uploadsOpen = false;
        bool drawsOpen = false;
        bool besideOpen = false;
        /// The draws are closed then.
        bool windowOpen = false;
        uint64_t submission = 0;
        /// The upload blocks this slot fills, the first m_block of them used.
        std::vector<Buffer> blocks;
        size_t block = 0;
        VkDeviceSize blockOffset = 0;
        /// For how many of its submissions in a row it had more of them than it keeps.
        uint32_t spared = 0;
        /// How many too many it had in each of these: those go, one with each submission.
        size_t tooMany = 0;
        /// Timestamps: the start of the uploads, the start of the draws, their end. Null on a card that has no clock.
        VkQueryPool times = VK_NULL_HANDLE;
        bool uploadsTimed = false;
        bool drawsTimed = false;
    };

    /// What the work beside needs. @return false with nothing of it made
    bool CreateBeside();
    void DestroyBeside();
    /// Closes the last command buffer of the draws of a submission.
    void EndDraws(Slot& slot, VkCommandBuffer draws);
    /// Closes the command buffer of the draws and goes on in the next one.
    void EndPart(Slot& slot);
    /**
     * Submits the work beside with the draws before it and those at the same time.
     *
     * @param before  with the uploads
     */
    void SubmitBeside(Slot& slot, std::span<const VkCommandBufferSubmitInfo> before, std::span<const VkCommandBufferSubmitInfo> meanwhile);
    void Collect();
    /// Goes on after a call that waits or submits failed: see Lost.
    void Lose(VkResult result);
    void CreateTimes(Slot& slot);
    /// Counts the time of a submission that has run.
    void ReadTimes(Slot& slot);
    /// The debug features measure every submission.
    bool HasTimes() const {
#ifdef TOUNDRA_DEBUG_FEATURES
        return true;
#else
        return this->m_isTimed;
#endif
    }

    Context* m_context = nullptr;
    VkSemaphore m_timeline = VK_NULL_HANDLE;
    /// Between the queues: one value lets the work beside start, the next one the draws that wait for it.
    VkSemaphore m_between = VK_NULL_HANDLE;
    uint64_t m_betweenValue = 0;
    bool m_hasBeside = false;
    uint64_t m_current = 1;
    uint64_t m_completed = 0;
    Slot m_slots[FRAMES_IN_FLIGHT];
    uint32_t m_slot = 0;
    std::deque<Retired> m_retired;
    std::unique_ptr<Releases> m_releases;
    /// The first submission of the frame under way.
    uint64_t m_frameFirst = 1;
    int64_t m_waited = 0;
    bool m_lost = false;
    bool m_isShort = false;
    bool m_isTimed = false;
    int64_t m_cardTime = 0;
    /// When the GPU ended the last submission counted: the next one is counted from there at the earliest.
    uint64_t m_timesEnd = 0;
};

/**
 * Records the barrier that takes an image to a layout and a use, and remembers them; nothing when the image is already
 * there, neither use writes, and an earlier barrier covers these stages and accesses. Never while rendering is open, unless
 * the image is known to be there.
 */
void Transition(VkCommandBuffer commands, Image& image, VkImageLayout layout, VkPipelineStageFlags2 stages, VkAccessFlags2 access);

/**
 * An image of both queues goes from the commands of one to those of the other. The semaphore between them says that all that was done
 * with it is over: its next barrier names no stage that only one of the queues knows.
 */
void ChangeQueue(Image& image);

} // namespace GxVk
