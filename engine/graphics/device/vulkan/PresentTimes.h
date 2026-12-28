#pragma once

#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>
#include "engine/graphics/device/FrameStart.h"
#include "engine/graphics/device/vulkan/Context.h"

namespace GxVk {

/**
 * Watches when the pictures given to the window are finished by the card and shown by the screen, each from a thread of its own, as a picture is
 * finished while the one before still waits to be shown. From that it says when the next frame may start (RefreshPlan). The main thread never waits
 * for the driver here: only Leave waits, for the end of a short wait of the threads.
 */
class PresentTimes {
    public:
    struct Frame {
        /// Null when the driver cannot be asked when it is shown.
        VkSwapchainKHR swapchain = VK_NULL_HANDLE;
        /// Its present id.
        uint64_t number = 0;
        uint64_t submission = 0;
        int64_t start = 0;
        int64_t aim = 0;
#ifdef WOWDECOMP_DEBUG_FEATURES
        int64_t input = 0;
#endif
        int64_t finished = 0;
        /// 0 when it is not known.
        int64_t shown = 0;
        /// The card had finished it already when that was first asked: at some moment before finished.
        bool isFinishLate = false;
        /// See RefreshPlan::Outcome.
        bool isLate = false;
    };

    /// @param timeline  of Frames
    PresentTimes(Context& context, VkSemaphore timeline, HWND window);
    /// The swapchain and the semaphore still have to be there.
    ~PresentTimes();
    PresentTimes(const PresentTimes&) = delete;
    PresentTimes& operator=(const PresentTimes&) = delete;

    /// A frame that was just given to the window.
    void Add(const Frame& frame);
    /// Forgets every frame: once it returns the thread uses no swapchain, which can be destroyed.
    void Leave();
    RefreshPlan::Start Next(uint64_t number, int64_t now);
    RefreshPlan::State PlanState();

#ifdef WOWDECOMP_DEBUG_FEATURES
    /// For a measure: that picture was on the screen at that moment at the latest.
    void ShownBy(uint64_t number, int64_t moment);
    /// The frames that are over since the last call.
    std::vector<Frame> Take();
#endif

    private:
    void WatchCard(const std::stop_token& stop);
    void WatchScreen(const std::stop_token& stop);
    /// With the lock: the frame is over.
    void Close(const Frame& frame);
    /**
     * Asks again and again for a short time, so that Leave never waits long.
     *
     * @param ask  is given how long it may wait, in nanoseconds
     * @param isAtOnce  the answer was there before the first question
     * @return false when the time is over, the call fails, or Leave was called
     */
    template <typename Ask> bool WaitFor(const std::stop_token& stop, int64_t limit, bool& isAtOnce, Ask ask);
    void ReadPeriod();

    Context& m_context;
    VkSemaphore m_timeline;
    HWND m_window;
    std::mutex m_mutex;
    std::condition_variable_any m_changed;
    /// Given to the window, the one the card is at work on first.
    std::deque<Frame> m_given;
    /// Finished, the one the screen is to show first.
    std::deque<Frame> m_finished;
    /// How many of the threads are at work on a frame that is in neither list.
    uint32_t m_busy = 0;
    bool m_leaves = false;
    /// The log says it once that the screen is faster than it tells.
    bool m_isFasterTold = false;
    RefreshPlan m_plan;
    int64_t m_periodRead = 0;
#ifdef WOWDECOMP_DEBUG_FEATURES
    std::vector<Frame> m_over;
#endif
    /// The last members: they use the others.
    std::jthread m_cardThread;
    std::jthread m_screenThread;
};

} // namespace GxVk
