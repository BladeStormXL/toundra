#pragma once

#include <memory>
#include <utility>
#include <vector>
#include "engine/graphics/device/vulkan/Frames.h"
#include "engine/graphics/device/vulkan/PresentTimes.h"

namespace GxVk {

class LastCopyPass;

/**
 * The window's images. The client draws into its own back buffer; presenting copies it to one of these.
 */
class Swapchain {
    public:
    /// What the window's images are.
    static constexpr VkFormat FORMAT = VK_FORMAT_B8G8R8A8_UNORM;

    bool Create(Context& context, Frames& frames, HWND window);
    void Destroy();

    /**
     * Presents an image: records the copy (a blit when the sizes differ), submits everything recorded so far, and queues
     * the window's image. The swapchain is made again when the window's size or the wait for the vertical sync changed.
     *
     * @param source  the single sampled image to show; left in the layout it was read in
     * @param pass  ready for the source and FORMAT, it draws the copy; null for a plain one, which a window that cannot be drawn into gets too
     * @return false when nothing could be shown (a minimized window): the frame is submitted all the same
     */
    bool Present(Image& source, bool vsync, LastCopyPass* pass = nullptr);

    /// How long Present has waited for an image of the window, in nanoseconds since the last call.
    int64_t TakeWaited() { return std::exchange(this->m_waited, 0); }
    /**
     * With vertical sync, when the next frame may start and still reach its refresh; 0 for at once. 0 too where the driver does not say when a picture is
     * shown.
     */
    int64_t NextStart(int64_t now);
    /// Why NextStart gives none, for a check; NoPeriod too where no picture was followed.
    RefreshPlan::State PlanState() { return this->m_times ? this->m_times->PlanState() : RefreshPlan::State::NoPeriod; }
    /**
     * The next frame starts.
     *
     * @param follows  when it is shown matters: NextStart is going to be asked
     * @param isPlanned  nothing else held it back beyond what NextStart said: whether it reaches its refresh tells how good the plan is
     */
    void BeginFrame(int64_t now, bool follows, bool isPlanned);
#ifdef WOWDECOMP_DEBUG_FEATURES
    /// For a measure: every frame is followed, whatever BeginFrame says.
    void FollowAll() { this->m_followsAll = true; }
    std::vector<PresentTimes::Frame> TakeTimes() { return this->m_times ? this->m_times->Take() : std::vector<PresentTimes::Frame>(); }
#endif

    private:
    bool CreateSurface();
    /// Destroys the swapchain and what belongs to its images; the GPU and the presentations must be done with them.
    void DestroyImages();
    /**
     * Makes the surface again when a call says that it is lost: the driver can lose it with the window alive.
     */
    void CheckSurface(VkResult result);
    bool Recreate(bool vsync);

    Context* m_context = nullptr;
    Frames* m_frames = nullptr;
    HWND m_window = nullptr;
    VkSurfaceKHR m_surface = VK_NULL_HANDLE;
    VkSwapchainKHR m_swapchain = VK_NULL_HANDLE;
    VkExtent2D m_extent = {};
    /// The window's size when the swapchain was made.
    SIZE m_client = {};
    bool m_vsync = false;
    bool m_stale = true;
    /// It was presented once without VK_SUBOPTIMAL_KHR.
    bool m_optimal = false;
    std::vector<VkImage> m_images;
    /// Of each image, to draw into it; none when the surface does not allow it.
    std::vector<VkImageView> m_views;
    /// Signalled by the submission that fills image i, waited for by its presentation.
    std::vector<VkSemaphore> m_rendered;
    /// Signalled when an image is acquired: one for each submission in flight, and one more.
    std::vector<VkSemaphore> m_acquired;
    uint32_t m_acquire = 0;
    int64_t m_waited = 0;
    /// Made by the first frame that is followed.
    std::unique_ptr<PresentTimes> m_times;
    /// The number of the last picture given to the window, over all its swapchains.
    uint64_t m_number = 0;
    /// The frame under way: see BeginFrame. Its aim is that of the last NextStart.
    PresentTimes::Frame m_frame;
    bool m_follows = false;
#ifdef WOWDECOMP_DEBUG_FEATURES
    bool m_followsAll = false;
    /// The number of the last picture each image showed.
    std::vector<uint64_t> m_numbers;
#endif
};

} // namespace GxVk
