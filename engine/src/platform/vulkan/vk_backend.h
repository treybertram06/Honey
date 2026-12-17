#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <thread>
#include <unordered_map>
#include <vector>

#define GLFW_INCLUDE_VULKAN
#include <GLFW/glfw3.h>
#include <vulkan/vulkan.h>

#include "vk_descriptor_heap.h"
#include "vk_one_shot_compute_pass.h"
#include "vk_pipeline_cache_blob.h"
#include "vk_queue_lease.h"

namespace Honey {

    static void set_debug_name(VkDevice device, VkObjectType type, uint64_t handle, const char* name) {
#if defined(BUILD_DEBUG)
        if (!device || !name)
            return;

        auto fpSetName = reinterpret_cast<PFN_vkSetDebugUtilsObjectNameEXT>(
            vkGetDeviceProcAddr(device, "vkSetDebugUtilsObjectNameEXT"));
        if (!fpSetName)
            return;

        VkDebugUtilsObjectNameInfoEXT info{};
        info.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_OBJECT_NAME_INFO_EXT;
        info.objectType = type;
        info.objectHandle = handle;
        info.pObjectName = name;

        fpSetName(device, &info);
#else
        (void)device; (void)type; (void)handle; (void)name;
#endif
    }

    class VulkanBackend {
    public:
        VulkanBackend() = default;
        ~VulkanBackend();

        VulkanBackend(const VulkanBackend&) = delete;
        VulkanBackend& operator=(const VulkanBackend&) = delete;

        void init();
        void shutdown();
        bool initialized() const { return m_initialized; }

        VkInstance instance() const { return m_instance; }
        VkPhysicalDevice physical_device() const { return m_physical_device; }
        VkDevice device() const { return m_device; }

        VulkanDescriptorHeap* get_descriptor_heap() { return m_descriptor_heap.get(); }
        void bind_descriptor_heaps(VkCommandBuffer cmd) { if (m_descriptor_heap) m_descriptor_heap->bind(cmd); }

        const VulkanPipelineCacheBlob& get_pipeline_cache() const { return m_pipeline_cache; }
        VkInstance get_instance() const { return m_instance; }
        VkPhysicalDevice get_physical_device() const { return m_physical_device; }
        VkDevice get_device() const { return m_device; }
        uint32_t get_graphics_queue_family_index() const { return m_families.graphics_family; }
        uint32_t get_compute_queue_family_index() const { return m_families.compute_family; }
        VkQueue get_graphics_queue() const { return !m_graphics_queues.empty() ? m_graphics_queues[0] : VK_NULL_HANDLE; }
        VkQueue get_compute_queue() const {
            if (!m_compute_queues.empty())
                return m_compute_queues[0];
            return !m_graphics_queues.empty() ? m_graphics_queues[0] : VK_NULL_HANDLE;
        }
        bool has_dedicated_compute_queue() const { return m_has_dedicated_compute_queue; }
        bool supports_timeline_semaphore() const { return m_timeline_semaphore_supported; }
        bool supports_mesh_shader() const { return m_mesh_shader_supported; }

        VkDescriptorPool get_imgui_descriptor_pool() const { return m_imgui_descriptor_pool; }
        VkSampler get_imgui_sampler() const { return m_imgui_sampler; }

        uint32_t get_min_image_count() const  { return m_min_image_count; }
        uint32_t get_image_count() const      { return m_image_count; }

        VkSampler get_sampler_nearest() const { return m_sampler_nearest; }
        VkSampler get_sampler_linear() const { return m_sampler_linear; }
        VkSampler get_sampler_anisotropic() const { return m_sampler_aniso; }


        VkCommandBuffer begin_single_time_commands();
        void end_single_time_commands(VkCommandBuffer cmd);

        // Acquire queues for a window/surface. If unique queues are not available, returns shared queues.
        VulkanQueueLease acquire_queue_lease(VkSurfaceKHR surface);

        // Called by contexts on destruction (optional if you choose to just keep leases until shutdown).
        void release_queue_lease(const VulkanQueueLease& lease);

        // Shared-queue mutexes (used when lease.shared* is true)
        std::mutex& graphics_mutex() { return m_shared_graphics_mutex; }
        std::mutex& present_mutex() { return m_shared_present_mutex; }

        // vkDeviceWaitIdle requires host access to *every* VkQueue of the device to be externally
        // synchronized (it behaves like vkQueueWaitIdle on all of them). Other threads (upload thread,
        // immediate_submit callers) submit to shared queues under the mutexes above, so a raw
        // vkDeviceWaitIdle races them. Always wait for the device through this helper.
        void device_wait_idle();

        // Holds every shared queue mutex for the returned lock's lifetime. For code we don't control
        // that submits, presents or waits on the device's queues without our locks (ImGui's
        // multi-viewport platform windows), so it can't race the upload thread / immediate_submit.
        [[nodiscard]] std::scoped_lock<std::mutex, std::mutex, std::mutex> lock_all_queues() {
            return std::scoped_lock(m_shared_graphics_mutex, m_shared_compute_mutex, m_shared_present_mutex);
        }

        // Thread-safe helper for one-off GPU work (uploads, layout transitions, etc.).
        // Serializes through an internal mutex and blocks until completion.
        void immediate_submit(const std::function<void(VkCommandBuffer)>& record);
        void immediate_submit(const char* debug_label, const std::function<void(VkCommandBuffer)>& record);

        void render_imgui_on_current_swapchain_image(VkCommandBuffer cmd, VkImageView target_view, VkExtent2D extent);

        float get_max_anisotropy() const { return m_max_anisotropy; }

        // True between ImGui_ImplVulkan_Init and ImGui_ImplVulkan_Shutdown (driven by ImGuiLayer).
        // Gate every ImGui_ImplVulkan_RemoveTexture on this: once ImGui's renderer is gone, sets still
        // allocated from m_imgui_descriptor_pool are reclaimed when shutdown_imgui_resources() destroys it.
        bool imgui_renderer_live() const { return m_imgui_renderer_live; }
        void set_imgui_renderer_live(bool live) { m_imgui_renderer_live = live; }

        static const char* vk_result_to_string(VkResult res);

        // Streaming upload
        struct BufferUploadDesc {
            VkBuffer      dst_buffer  = VK_NULL_HANDLE;
            VkDeviceSize  dst_offset  = 0;
            const void*   src_data    = nullptr;
            VkDeviceSize  size       = 0;
        };

        struct ImageUploadDesc {
            VkImage       dst_image   = VK_NULL_HANDLE;
            uint32_t      width      = 0;
            uint32_t      height     = 0;
            uint32_t      mip_level   = 0;
            uint32_t      array_layer = 0;
            // >1: src_data fills mip 0 and the remaining levels are blitted down from it on the
            // upload queue (requires mip_level == 0). Every level ends up in final_layout.
            uint32_t      mip_levels  = 1;
            VkImageLayout initial_layout = VK_IMAGE_LAYOUT_UNDEFINED;
            VkImageLayout final_layout   = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            const void*   src_data       = nullptr;
            VkDeviceSize  size          = 0;
            std::function<void()> on_complete;
            std::shared_ptr<void> keep_alive;
        };

        void queue_buffer_upload(const BufferUploadDesc& desc);
        void queue_image_upload(const ImageUploadDesc& desc);

        void enqueue_upload_job(std::function<void()> job);
        void execute_upload_job_blocking(const std::function<void()>& job);
        // True while an upload job is queued or running, including the copies it streams to the GPU. Thread-safe.
        bool has_pending_uploads();
        bool is_upload_thread() const { return std::this_thread::get_id() == m_upload_thread_id; }

        void process_stream_uploads();
        void flush_stream_uploads_blocking();

        struct RetiredTextureResources {
            VkSampler      sampler = VK_NULL_HANDLE;
            VkImageView    image_view = VK_NULL_HANDLE;
            VkImage        image = VK_NULL_HANDLE;
            VkDeviceMemory memory = VK_NULL_HANDLE;
            VkDescriptorSet imgui_descriptor_set = VK_NULL_HANDLE;
            uint32_t       bindless_index = UINT32_MAX;
            // Non-texture persistent descriptor-heap blocks (e.g. meshlet SSBO blocks) piggyback on
            // this same frame-fenced retirement queue; size == 0 means "none". See free_persistent_block.
            VulkanDescriptorHeap::Allocation persistent_block{};

            bool empty() const {
                return sampler == VK_NULL_HANDLE &&
                       image_view == VK_NULL_HANDLE &&
                       image == VK_NULL_HANDLE &&
                       memory == VK_NULL_HANDLE &&
                       imgui_descriptor_set == VK_NULL_HANDLE &&
                       bindless_index == UINT32_MAX &&
                       persistent_block.size == 0;
            }
        };

        void defer_destroy_texture_resources(const RetiredTextureResources& resources);

        // Generic frame-fenced retirement: `destroy` runs once k_deferred_destroy_frame_lag frames
        // have retired on the GPU (or at shutdown via flush_deferred_destroys), so callers can free
        // handles that in-flight command buffers may still reference without stalling the device.
        // Runs immediately if the backend is not initialized. `destroy` must not call back into the
        // deferred-destroy API (it runs under m_deferred_destroy_mutex).
        void defer_destroy(std::function<void(VkDevice)> destroy);

        void notify_frame_completed();

        VkSemaphore get_stream_timeline_semaphore() const { return m_stream_timeline_semaphore; }
        uint64_t get_stream_timeline_value() const { return m_stream_timeline_value.load(std::memory_order_acquire); }
        bool has_stream_timeline_sync() const { return m_stream_timeline_semaphore != VK_NULL_HANDLE; }

        bool debug_is_buffer_in_stream_jobs(VkBuffer buffer) const;

        bool is_rt_supported() const { return m_ray_tracing_supported; }

        OneShotComputePass& get_or_create_one_shot_compute_pass(
            const std::filesystem::path& shader_path,
            const std::vector<VkDescriptorSetLayoutBinding>& bindings,
            uint32_t push_constant_size = 0);

        enum class RenderTier { full, lite };
        RenderTier get_render_tier() const { return m_render_tier; }
        bool supports_full_renderer() const { return m_render_tier == RenderTier::full; }

    private:
        struct QueueFamilyInfo {
            uint32_t graphics_family = UINT32_MAX;
            uint32_t compute_family = UINT32_MAX;
            uint32_t present_family = UINT32_MAX;
            bool sameFamily() const { return graphics_family == present_family; }
            bool hasDedicatedCompute() const {
                return compute_family != UINT32_MAX && compute_family != graphics_family;
            }
        };

        void create_instance();
        void setup_debug_messenger();
        void destroy_debug_messenger();

        void pick_physical_device();
        QueueFamilyInfo find_queue_families(VkPhysicalDevice device, VkSurfaceKHR surface);

        void create_logical_device(const QueueFamilyInfo& families, uint32_t desiredQueuesPerFamily);

        VkQueue get_device_queue(uint32_t family, uint32_t queueIndex);

        // queue pools
        void init_queue_pools(uint32_t graphicsQueueCount, uint32_t presentQueueCount);

        // Upload context (created after device exists)
        void init_upload_context();
        void shutdown_upload_context();

        void init_immediate_context();
        void shutdown_immediate_context();

        void init_imgui_resources();
        void shutdown_imgui_resources();

        void init_stream_uploader();
        void shutdown_stream_uploader();
        void start_upload_thread();
        void stop_upload_thread();
        void upload_thread_main();
        void flush_deferred_destroys();
        void collect_deferred_destroys_locked(uint64_t completedFrame);

        bool stream_staging_allocate(VkDeviceSize size, VkDeviceSize alignment, VkDeviceSize& outOffset);

        inline void assert_render_thread() const {
#if defined(BUILD_DEBUG)
            HN_CORE_ASSERT(std::this_thread::get_id() == m_render_thread_id, "VulkanBackend method must be called from the render thread");
#endif
        }
    private:
        bool m_initialized = false;
        bool m_validation_enabled = false;
        RenderTier m_render_tier = RenderTier::full;

        VkInstance m_instance = VK_NULL_HANDLE;
        VkDebugUtilsMessengerEXT m_debug_messenger = VK_NULL_HANDLE;

        VkPhysicalDevice m_physical_device = VK_NULL_HANDLE;
        VkDevice m_device = VK_NULL_HANDLE;

        Scope<VulkanDescriptorHeap> m_descriptor_heap;
        VulkanPipelineCacheBlob m_pipeline_cache{};

        // Chosen families (based on the first created surface; must remain compatible with all later surfaces)
        QueueFamilyInfo m_families{};

        // Queues we requested/created
        std::vector<VkQueue> m_graphics_queues;
        std::vector<VkQueue> m_compute_queues;
        std::vector<VkQueue> m_present_queues;

        // Free lists for leasing (indices into vectors)
        std::vector<uint32_t> m_free_graphics_indices;
        std::vector<uint32_t> m_free_compute_indices;
        std::vector<uint32_t> m_free_present_indices;

        std::mutex m_pool_mutex{};
        std::mutex m_shared_graphics_mutex{};
        std::mutex m_shared_compute_mutex{};
        std::mutex m_shared_present_mutex{};

        bool m_timeline_semaphore_supported = false;
        bool m_mesh_shader_supported = false;
        bool m_ray_tracing_supported = false;
        bool m_descriptor_heap_supported = false;
        bool m_has_dedicated_compute_queue = false;

        // Streaming upload context (ring buffer, primarily used by the dedicated upload thread)
        std::mutex m_upload_mutex{};
        VkCommandPool m_upload_command_pool = VK_NULL_HANDLE;
        VkFence m_upload_fence = VK_NULL_HANDLE;
        VkQueue m_upload_queue = VK_NULL_HANDLE;
        std::mutex m_upload_job_mutex{};
        std::condition_variable m_upload_job_cv{};
        std::deque<std::function<void()>> m_upload_jobs;
        bool m_upload_job_running = false; // guarded by m_upload_job_mutex, like the queue
        std::thread m_upload_thread{};
        std::thread::id m_upload_thread_id{};
        bool m_upload_thread_stop = false;

        // Immediate submit context - can be used from any thread
        std::mutex    m_immediate_mutex{};
        VkCommandPool m_immediate_command_pool = VK_NULL_HANDLE;
        VkFence       m_immediate_fence        = VK_NULL_HANDLE;
        VkQueue       m_immediate_queue        = VK_NULL_HANDLE;

        VkDescriptorPool m_imgui_descriptor_pool = VK_NULL_HANDLE;
        VkSampler m_imgui_sampler = VK_NULL_HANDLE;

        // Placeholder image counts for ImGui. If you already know your swapchain
        // image counts elsewhere, you can wire them in here.
        uint32_t m_min_image_count = 2;
        uint32_t m_image_count = 2;

        float m_max_anisotropy = 1.0f;

        VkSampler m_sampler_nearest = VK_NULL_HANDLE;
        VkSampler m_sampler_linear = VK_NULL_HANDLE;
        VkSampler m_sampler_aniso = VK_NULL_HANDLE;

        // Keyed by shader path string. See get_or_create_one_shot_compute_pass().
        std::unordered_map<std::string, Scope<OneShotComputePass>> m_one_shot_compute_passes;

        static constexpr uint32_t k_desired_queues_per_family = 4;

        bool m_imgui_initialized = false;   // backend-owned ImGui pool + sampler exist
        bool m_imgui_renderer_live = false; // ImGui's Vulkan renderer is initialized

        VkBuffer       m_stream_staging_buffer  = VK_NULL_HANDLE;
        VkDeviceMemory m_stream_staging_memory  = VK_NULL_HANDLE;
        void*          m_stream_staging_mapped  = nullptr;
        VkDeviceSize   m_stream_staging_size    = 0;
        VkDeviceSize   m_stream_staging_head    = 0;

        struct StreamUploadJob {
            enum class Type : uint8_t { Buffer, Image } type = Type::Buffer;

            // Common staging suballocation
            VkDeviceSize staging_offset = 0;
            VkDeviceSize size         = 0;

            BufferUploadDesc buf{};
            ImageUploadDesc  img{};
        };

        std::vector<StreamUploadJob> m_stream_jobs;
        std::vector<StreamUploadJob> m_stream_inflight_jobs;
        VkFence                      m_stream_fence = VK_NULL_HANDLE;
        VkSemaphore                  m_stream_timeline_semaphore = VK_NULL_HANDLE;
        std::atomic<uint64_t>        m_stream_timeline_value{0};
        bool                         m_stream_submit_in_flight = false;
        VkCommandBuffer              m_stream_inflight_cmd = VK_NULL_HANDLE;

        struct DeferredDestroyItem {
            uint64_t retire_frame = 0;
            RetiredTextureResources resources{};
            std::function<void(VkDevice)> destroy{}; // generic retirement (defer_destroy)
        };

        std::mutex m_deferred_destroy_mutex{};
        std::vector<DeferredDestroyItem> m_deferred_destroy_items;
        uint64_t m_completed_frame_counter = 0;
        static constexpr uint64_t k_deferred_destroy_frame_lag = 4;

        std::thread::id m_render_thread_id{};

        struct FeatureChain {
            void* head = nullptr;

            template <typename T>
            T& add(T& feature) {
                feature.pNext = head;
                head = &feature;
                return feature;
            }
        };

    };

} // namespace Honey
