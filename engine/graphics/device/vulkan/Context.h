#pragma once

#include <array>
#include <functional>
#include <vector>
#include "engine/graphics/device/vulkan/Vk.h"

namespace GxVk {

struct Selection;

/**
 * What the GPU offers beyond what the client requires.
 *
 * Required, and refused at creation when missing: Vulkan 1.3, dynamic rendering, synchronization2, buffer device
 * addresses, timeline semaphores, maintenance4, descriptor indexing (update after bind, partially bound, update unused
 * while pending, runtime arrays, non uniform sampled images), the Vulkan memory model, demote to helper invocation, multi draw
 * indirect with a first instance, BC textures, anisotropy, clip distances, scalar block layout, shader draw parameters,
 * independent blend, precise occlusion queries, programs that run once for each sample or take what a vertex gives at a place of their
 * choice, host query reset, pixel programs that write a buffer, reads of an image past its edge that are bounded (robustImageAccess),
 * and two of the types of the game's vertices (R8G8B8A8_USCALED, R16G16_SSCALED). Depth clamp is enabled when present.
 */
struct Features {
    /// VK_EXT_extended_dynamic_state3: blend enable, blend equation and write mask are dynamic.
    bool dynamicBlend = false;
    /// VK_EXT_vertex_input_dynamic_state.
    bool dynamicVertexInput = false;
    /// A device local heap larger than 256 MB the CPU can map.
    bool mappedVideoMemory = false;
    bool fillModeNonSolid = false;
    bool meshShader = false;
    bool drawIndirectCount = false;
    /// A program says what the blend takes from what is below, beside its colour: one pipeline for several blends.
    bool dualSourceBlend = false;
    /// VK_EXT_depth_bias_control: the step of a depth bias has the same length at every depth, in every format.
    bool exactDepthBias = false;
    /// VK_EXT_graphics_pipeline_library: a pipeline is linked from parts made before, in much less time than it takes to compile.
    bool pipelineParts = false;
    /// A pipeline can be asked for on the condition that nothing has to be compiled for it.
    bool cacheControl = false;
    /// VK_EXT_sample_locations: the sample counts whose samples can be moved, 0 without it.
    VkSampleCountFlags movableSamples = 0;
    /// VK_EXT_full_screen_exclusive: the driver can be asked never to take the whole screen for itself.
    bool sharedScreen = false;
    /// VK_KHR_present_id and VK_KHR_present_wait: a thread can wait until a picture is on the screen.
    bool presentWait = false;
    /// A program may read and write a storage image without naming its format: shaderStorageImageReadWithoutFormat and
    /// shaderStorageImageWriteWithoutFormat.
    bool storageWithoutFormat = false;
    /// VK_EXT_pipeline_robustness: a pipeline can ask that nothing it writes behind the end of a buffer lands outside of that buffer.
    bool boundedPipelines = false;
    /// robustBufferAccess: every pipeline has that, whatever the settings say, as a device cannot change it later. Asked for only
    /// where a pipeline cannot ask for itself and where storageWithoutFormat lets the programs run that need it.
    bool boundedBuffers = false;
};

/**
 * The bytes of video memory the process has, and those it can have before Windows moves some of them out.
 */
struct VideoMemoryUse {
    uint64_t used = 0;
    uint64_t budget = 0;
    /// The part of it the blocks of the textures take (Context::m_textureMemory).
    uint64_t textureBlocks = 0;
    /// The same for the blocks the uploads are written in (m_uploadMemory).
    uint64_t uploadBlocks = 0;
    /// The budget is that of a test.
    bool forced = false;
};

class Releases;

/**
 * The instance, the GPU, the device and its queues: everything that lives as long as the graphics device.
 */
class Context {
    public:
    VkInstance m_instance = VK_NULL_HANDLE;
    VkPhysicalDevice m_physicalDevice = VK_NULL_HANDLE;
    VkPhysicalDeviceProperties m_properties = {};
    VkPhysicalDeviceMemoryProperties m_memory = {};
    VkDevice m_device = VK_NULL_HANDLE;
    /// The one graphics, compute and present family.
    uint32_t m_queueFamily = 0;
    VkQueue m_queue = VK_NULL_HANDLE;
    /// Of a family that computes and does not draw, for the work beside the draws (Frames::Beside). Null on a GPU without one, or when it
    /// is not wanted: everything is then made as for one queue.
    uint32_t m_secondFamily = 0;
    VkQueue m_secondQueue = VK_NULL_HANDLE;
    VmaAllocator m_allocator = VK_NULL_HANDLE;
    /**
     * Where the textures are (ImageDesc::texture), in small blocks: a block goes back to the driver once nothing is left in it. Null
     * on a GPU that has no such memory; the textures are then with the rest, as is one larger than a block.
     */
    VmaPool m_textureMemory = VK_NULL_HANDLE;
    VkDeviceSize m_textureBlockBytes = 0;
    /// The one of BufferMemory::UploadBlock, once there is one.
    VmaPool m_uploadMemory = VK_NULL_HANDLE;
    /// The one of ReserveTargets, and those before it that still hold a picture.
    VmaPool m_targetMemory = VK_NULL_HANDLE;
    std::vector<VmaPool> m_oldTargetMemory;
    /// The largest target it is for.
    VkExtent2D m_reservedTarget = {};
    /// The log has said once that video memory is full.
    bool m_toldSystemMemory = false;
    /// What the GPU is done with, some of it perhaps not destroyed yet: an object that finds no memory waits for it. Set by Frames.
    Releases* m_releases = nullptr;
    Features m_features;
#ifdef TOUNDRA_DEBUG_FEATURES
    /// For a test: whether an object is to be refused, by the name it is created with, as by a driver without memory.
    std::function<bool(const char* name)> m_refuses;
#endif
    /// How many targets the memory of the card did not take since the client started: they are in the memory of the system, or missing.
    static uint32_t TargetsOffCard();
    /// Takes those out of the count that came since it was this: they were given back, and are missed by nobody.
    static void ForgetTargetsOffCard(uint32_t since);
    bool Refuses([[maybe_unused]] const char* name) const {
#ifdef TOUNDRA_DEBUG_FEATURES
        return name && this->m_refuses && this->m_refuses(name);
#else
        return false;
#endif
    }

    /// The largest buffer the GPU takes: CreateBuffer has none above it. A test lowers it to be without memory.
    VkDeviceSize m_maxBufferBytes = 0;
    /// The images one descriptor set may hold, beside as many samplers as Bindless wants. WOW_VK_IMAGE_SLOTS (debug features) is the
    /// limit of a smaller card, and a test lowers it.
    uint32_t m_maxImageSlots = 0;
    /// D24_UNORM_S8_UINT; D32_SFLOAT_S8_UINT, then D16_UNORM_S8_UINT, on a GPU without it.
    VkFormat m_depthFormat = VK_FORMAT_UNDEFINED;
    /// Whether m_depthFormat is read with a linear filter; if not, a shadow map is read by its nearest texel.
    bool m_depthFiltered = false;
    /**
     * The steps of a depth bias in the whole range of depth, exact with Features::exactDepthBias. Without it, a step of D24 or
     * D16 can be twice as long: measured so for D24 on a driver of NVIDIA, and for D16 on one of AMD. Those of D32 are exact
     * from 0.5 on, which a view with a near plane at 0.2 reaches at 0.4 from the camera; they are half as long from 0.25 to
     * 0.5, and so on.
     */
    float m_depthSteps = 0.0f;

    /**
     * Creates everything for the GPU of SetWantedGpu, or the best one: a discrete one first, then an integrated, a virtual and a software one, and the
     * largest video memory among those of a kind.
     *
     * The validation layer is used when the environment variable WOW_VK_VALIDATION is 1; its messages go to
     * CGxDevice::Log and to the debugger's output.
     *
     * The second queue is made where the GPU has one.
     *
     * @return false when no GPU has what the client requires; the reason is in the graphics log
     */
    bool Create();
    void Destroy();
    /**
     * Whether Create would find a GPU; the graphics log says what each one lacks. To be called before the device exists:
     * it takes volk's pointers for an instance of its own.
     */
    static bool Supported();
    /**
     * Has the next device made on the GPU of a name, as EnumerateAdapters gives it; on the best one when the name is empty, or when that
     * GPU is gone or cannot run the client. A device that exists stays as it is.
     */
    static void SetWantedGpu(const char* name);
    /// Whether Create would take the GPU this one is made on.
    bool IsWantedGpu() const;

    struct Gpu {
        VkPhysicalDeviceProperties properties;
        VkDeviceSize videoMemory;
    };

    /// Those that have what the client requires, the best one first, whatever SetWantedGpu says.
    std::vector<Gpu> UsableGpus() const;

    Buffer CreateBuffer(VkDeviceSize size, VkBufferUsageFlags usage, BufferMemory memory, const char* name);
    void DestroyBuffer(Buffer& buffer);
    /**
     * Creates an image with its sampling view, and its target views when the usage draws into it.
     */
    Image CreateImage(const ImageDesc& desc);
    /**
     * Has the targets up to a size, but the small ones, made in blocks as large as all of those of a picture of the world together: one that is made again at
     * another size, over and over, finds its memory there and asks the driver for none. Each target has memory of its own, which is a little faster,
     * when the size is 0. Those there are stay where they are.
     */
    void ReserveTargets(VkExtent2D largest);
    void DestroyImage(Image& image);

    /**
     * Asks the driver: not for every frame. WOW_VK_BUDGET (debug features) is the budget in MB of a smaller card; WOW_VK_HEAP is the
     * memory in MB of one that has no more, where an allocation above it fails.
     */
    VideoMemoryUse VideoMemoryInUse();
    /// All the card has, for a part of the processor what it may have of the system's.
    uint64_t VideoMemorySize() const;

    /**
     * The largest sample count up to @p count that colour and depth targets both support.
     */
    VkSampleCountFlagBits Samples(uint32_t count) const;
    /**
     * What an image of a format can be used for.
     *
     * @param name  what WOW_VK_WITHOUT calls it (debug features: the extensions and the formats the GPU is to be without)
     */
    VkFormatFeatureFlags ImageFeatures(VkFormat format, const char* name) const;
    void Name(VkObjectType type, uint64_t handle, const char* name) const;

    /**
     * Lists the GPUs in the order they are chosen in, without a device, for the adapter queries made before one exists.
     */
    static bool EnumerateAdapters(std::vector<VkPhysicalDeviceProperties>& adapters);

    private:
    bool CreateInstance();
    bool ChooseGpu(Selection& selection);
    /// The device with its queues. One that is refused with two is asked for with one.
    bool CreateDevice(const Selection& selection);
    void CreateTextureMemory();
    /**
     * Has an object created in the memory of the card; when it is full, once more after what is being destroyed is gone; and then in
     * the memory of the system rather than not at all.
     *
     * @param allocation  what `create` makes it with
     * @param onCard  it belongs in the memory of the card
     * @param wasRefused  set when the memory of the card did not take it, if given
     */
    template<typename Function>
    VkResult Allocate(VmaAllocationCreateInfo& allocation, bool onCard, Function&& create, bool* wasRefused = nullptr);

    VkDebugUtilsMessengerEXT m_messenger = VK_NULL_HANDLE;
    /// The instance has VK_KHR_get_surface_capabilities2.
    bool m_surfaceQueries = false;
    uint32_t m_budgetNumber = 0;
};

/**
 * Checks a Vulkan call: writes a failure to the graphics log.
 *
 * @return true on success
 */
bool Check(VkResult result, const char* call);

} // namespace GxVk
