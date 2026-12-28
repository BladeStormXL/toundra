#include "engine/graphics/device/vulkan/PresentTimes.h"
#include <algorithm>
#include "engine/graphics/device/CGxDevice.h"
#include "engine/platform/PreciseSleep.h"

namespace GxVk {

static constexpr uint64_t SLICE_NS = 10000000;
/// A frame of the card longer than that, or a picture that takes so long to show, teaches nothing: a window that is covered or minimized may never show it.
static constexpr int64_t FINISH_LIMIT_NS = 1000000000;
static constexpr int64_t SHOW_LIMIT_NS = 100000000;
/// A driver may round no wait up to the shortest it knows: an answer that took longer came during that one.
static constexpr int64_t AT_ONCE_NS = 200000;
/// A moment that is known that well is good enough for the refreshes of a screen.
static constexpr int64_t KNOWN_NS = 1000000;
static constexpr int64_t PERIOD_READ_NS = 1000000000;
static constexpr size_t MOST_FRAMES = 8;

static int64_t Now() {
    return static_cast<int64_t>(OsGetTimeNs());
}

PresentTimes::PresentTimes(Context& context, VkSemaphore timeline, HWND window) : m_context(context), m_timeline(timeline), m_window(window) {
    this->m_cardThread = std::jthread([this](const std::stop_token& stop) { this->WatchCard(stop); });
    this->m_screenThread = std::jthread([this](const std::stop_token& stop) { this->WatchScreen(stop); });
}

PresentTimes::~PresentTimes() {
    this->Leave();
}

void PresentTimes::Add(const Frame& frame) {
    {
        const std::lock_guard lock(this->m_mutex);

        if (this->m_given.size() == MOST_FRAMES) {
            this->m_given.pop_front();
        }

        this->m_given.push_back(frame);
    }

    this->m_changed.notify_all();
}

void PresentTimes::Leave() {
    std::unique_lock lock(this->m_mutex);
    this->m_given.clear();
    this->m_finished.clear();
    this->m_leaves = true;
    this->m_changed.wait(lock, [this] { return !this->m_busy; });
    this->m_finished.clear();
    this->m_leaves = false;
    this->m_plan.Reset();
}

RefreshPlan::Start PresentTimes::Next(uint64_t number, int64_t now) {
    const std::lock_guard lock(this->m_mutex);

    if (!this->m_isFasterTold && this->m_plan.GetState() == RefreshPlan::State::Faster) {
        this->m_isFasterTold = true;
        CGxDevice::Log("Vulkan: the screen shows pictures faster than it says, frames are not started by its refreshes for some seconds");
    }

    return this->m_plan.Next(number, now);
}

RefreshPlan::State PresentTimes::PlanState() {
    const std::lock_guard lock(this->m_mutex);
    return this->m_plan.GetState();
}

#ifdef WOWDECOMP_DEBUG_FEATURES
void PresentTimes::ShownBy(uint64_t number, int64_t moment) {
    const std::lock_guard lock(this->m_mutex);
    const auto frame = std::ranges::find(this->m_over, number, &Frame::number);

    if (frame != this->m_over.end() && !frame->shown) {
        frame->shown = std::max(moment, frame->finished);
    }
}

std::vector<PresentTimes::Frame> PresentTimes::Take() {
    const std::lock_guard lock(this->m_mutex);
    return std::exchange(this->m_over, {});
}
#endif

template <typename Ask> bool PresentTimes::WaitFor(const std::stop_token& stop, int64_t limit, bool& isAtOnce, Ask ask) {
    const int64_t begin = Now();
    const int64_t end = begin + limit;
    uint64_t wait = 0;

    do {
        {
            const std::lock_guard lock(this->m_mutex);

            if (this->m_leaves || stop.stop_requested()) {
                return false;
            }
        }

        const VkResult result = ask(wait);

        if (result != VK_TIMEOUT) {
            isAtOnce = !wait && Now() - begin < AT_ONCE_NS;
            return result >= VK_SUCCESS;
        }

        wait = SLICE_NS;
    } while (Now() < end);

    return false;
}

void PresentTimes::ReadPeriod() {
    const int64_t now = Now();

    if (this->m_periodRead && now < this->m_periodRead + PERIOD_READ_NS) {
        return;
    }

    this->m_periodRead = now;
    // The window may have gone to another screen, or the screen to another mode.
    MONITORINFOEXW monitor = {};
    monitor.cbSize = sizeof(monitor);
    DEVMODEW mode = {};
    mode.dmSize = sizeof(mode);
    const bool isKnown = GetMonitorInfoW(MonitorFromWindow(this->m_window, MONITOR_DEFAULTTONEAREST), &monitor) && EnumDisplaySettingsW(monitor.szDevice, ENUM_CURRENT_SETTINGS, &mode)
        && mode.dmDisplayFrequency > 1;
    const std::lock_guard lock(this->m_mutex);
    this->m_plan.SetPeriod(isKnown ? 1000000000 / static_cast<int64_t>(mode.dmDisplayFrequency) : 0);
}

void PresentTimes::Close(const Frame& frame) {
    if (frame.shown && !this->m_leaves) {
        this->m_plan.Add({ frame.number, frame.start, frame.aim, frame.finished, frame.shown, frame.isLate });
    }

#ifdef WOWDECOMP_DEBUG_FEATURES
    if (this->m_over.size() < 100000) {
        this->m_over.push_back(frame);
    }
#endif
}

void PresentTimes::WatchCard(const std::stop_token& stop) {
    std::unique_lock lock(this->m_mutex);

    while (this->m_changed.wait(lock, stop, [this] { return !this->m_given.empty(); })) {
        Frame frame = this->m_given.front();
        this->m_given.pop_front();
        this->m_busy++;
        lock.unlock();

        const bool isFinished = this->WaitFor(stop, FINISH_LIMIT_NS, frame.isFinishLate, [&](uint64_t wait) {
            VkSemaphoreWaitInfo info = { VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO };
            info.semaphoreCount = 1;
            info.pSemaphores = &this->m_timeline;
            info.pValues = &frame.submission;
            return vkWaitSemaphores(this->m_context.m_device, &info, wait);
        });
        frame.finished = Now();

        lock.lock();
        this->m_busy--;

        if (isFinished && frame.swapchain) {
            if (this->m_finished.size() == MOST_FRAMES) {
                this->m_finished.pop_front();
            }

            this->m_finished.push_back(frame);
        } else if (isFinished) {
            this->Close(frame);
        }

        this->m_changed.notify_all();
    }
}

void PresentTimes::WatchScreen(const std::stop_token& stop) {
    std::unique_lock lock(this->m_mutex);

    while (this->m_changed.wait(lock, stop, [this] { return !this->m_finished.empty(); })) {
        Frame frame = this->m_finished.front();
        this->m_finished.pop_front();
        this->m_busy++;
        lock.unlock();
        this->ReadPeriod();
        bool isAtOnce = false;
        const bool isShown = this->WaitFor(stop, SHOW_LIMIT_NS, isAtOnce, [&](uint64_t wait) {
            return vkWaitForPresentKHR(this->m_context.m_device, frame.swapchain, frame.number, wait);
        });
        const int64_t now = Now();
        frame.shown = isShown ? now : 0;
        // No picture is shown before it is finished: one that is there right after that was seen in time.
        frame.isLate = isAtOnce && (frame.isFinishLate || now - frame.finished > KNOWN_NS);
        lock.lock();
        this->m_busy--;
        this->Close(frame);
        this->m_changed.notify_all();
    }
}

} // namespace GxVk
