#include "hnpch.h"
#include "vk_framebuffer.h"

#include "Honey/renderer/framebuffer.h"
#include "platform/vulkan/vk_backend.h"
#include "platform/vulkan/vk_utils.h"

#define GLFW_INCLUDE_VULKAN
#include <GLFW/glfw3.h>

#include "imgui_impl_vulkan.h"

namespace Honey {
    namespace {

        static const char* vk_result_to_string(VkResult res) {
            switch (res) {
            case VK_SUCCESS: return "VK_SUCCESS";
            case VK_NOT_READY: return "VK_NOT_READY";
            case VK_TIMEOUT: return "VK_TIMEOUT";
            case VK_EVENT_SET: return "VK_EVENT_SET";
            case VK_EVENT_RESET: return "VK_EVENT_RESET";
            case VK_INCOMPLETE: return "VK_INCOMPLETE";
            case VK_ERROR_OUT_OF_HOST_MEMORY: return "VK_ERROR_OUT_OF_HOST_MEMORY";
            case VK_ERROR_OUT_OF_DEVICE_MEMORY: return "VK_ERROR_OUT_OF_DEVICE_MEMORY";
            case VK_ERROR_INITIALIZATION_FAILED: return "VK_ERROR_INITIALIZATION_FAILED";
            case VK_ERROR_DEVICE_LOST: return "VK_ERROR_DEVICE_LOST";
            case VK_ERROR_MEMORY_MAP_FAILED: return "VK_ERROR_MEMORY_MAP_FAILED";
            case VK_ERROR_LAYER_NOT_PRESENT: return "VK_ERROR_LAYER_NOT_PRESENT";
            case VK_ERROR_EXTENSION_NOT_PRESENT: return "VK_ERROR_EXTENSION_NOT_PRESENT";
            case VK_ERROR_FEATURE_NOT_PRESENT: return "VK_ERROR_FEATURE_NOT_PRESENT";
            case VK_ERROR_INCOMPATIBLE_DRIVER: return "VK_ERROR_INCOMPATIBLE_DRIVER";
            case VK_ERROR_TOO_MANY_OBJECTS: return "VK_ERROR_TOO_MANY_OBJECTS";
            case VK_ERROR_FORMAT_NOT_SUPPORTED: return "VK_ERROR_FORMAT_NOT_SUPPORTED";
            case VK_ERROR_FRAGMENTED_POOL: return "VK_ERROR_FRAGMENTED_POOL";
            case VK_ERROR_OUT_OF_DATE_KHR: return "VK_ERROR_OUT_OF_DATE_KHR";
            case VK_SUBOPTIMAL_KHR: return "VK_SUBOPTIMAL_KHR";
            default: return "VK_ERROR_<unknown>";
            }
        }

        static bool is_depth_format(FramebufferTextureFormat fmt) {
            switch (fmt) {
            case FramebufferTextureFormat::Depth:
            case FramebufferTextureFormat::D32_SFLOAT:
                return true;
            default:
                return false;
            }
        }

        static VkFormat find_supported_format(VkPhysicalDevice phys,
                                              const std::vector<VkFormat>& candidates,
                                              VkImageTiling tiling,
                                              VkFormatFeatureFlags features)
        {
            for (VkFormat fmt : candidates) {
                VkFormatProperties props;
                vkGetPhysicalDeviceFormatProperties(phys, fmt, &props);
                VkFormatFeatureFlags available = (tiling == VK_IMAGE_TILING_LINEAR)
                    ? props.linearTilingFeatures
                    : props.optimalTilingFeatures;
                if ((available & features) == features)
                    return fmt;
            }
            return VK_FORMAT_UNDEFINED;
        }

        static VkFormat choose_depth_stencil_format(VkPhysicalDevice phys)
        {
            // D24 is not supported on Apple Silicon / MoltenVK; prefer D32_S8 then D24_S8.
            VkFormat fmt = find_supported_format(
                phys,
                { VK_FORMAT_D32_SFLOAT_S8_UINT, VK_FORMAT_D24_UNORM_S8_UINT },
                VK_IMAGE_TILING_OPTIMAL,
                VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT
            );
            HN_CORE_ASSERT(fmt != VK_FORMAT_UNDEFINED, "VulkanFramebuffer: no supported depth-stencil format");
            return fmt;
        }

        static VkFormat to_vk_format(FramebufferTextureFormat fmt, VkPhysicalDevice phys = VK_NULL_HANDLE) {
            switch (fmt) {
            case FramebufferTextureFormat::RGBA8:         return VK_FORMAT_R8G8B8A8_UNORM;
            case FramebufferTextureFormat::RGBA16F:       return VK_FORMAT_R16G16B16A16_SFLOAT;
            case FramebufferTextureFormat::RED_INTEGER:   return VK_FORMAT_R32_SINT;
            case FramebufferTextureFormat::Depth:         return phys ? choose_depth_stencil_format(phys) : VK_FORMAT_D32_SFLOAT_S8_UINT;
            case FramebufferTextureFormat::D32_SFLOAT:    return VK_FORMAT_D32_SFLOAT;
            default:
                HN_CORE_ASSERT(false, "VulkanFramebuffer: unsupported FramebufferTextureFormat");
                return VK_FORMAT_UNDEFINED;
            }
        }

        static VkImageAspectFlags aspect_from_format(FramebufferTextureFormat fmt) {
            switch (fmt) {
            case FramebufferTextureFormat::DEPTH24STENCIL8: return VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;
            case FramebufferTextureFormat::D32_SFLOAT:      return VK_IMAGE_ASPECT_DEPTH_BIT;
            default:                                        return VK_IMAGE_ASPECT_COLOR_BIT;
            }
        }

        static VkPipelineStageFlags stage_for_layout(VkImageLayout layout) {
            switch (layout) {
            case VK_IMAGE_LAYOUT_UNDEFINED:
                return VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
            case VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL:
            case VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL:
                return VK_PIPELINE_STAGE_TRANSFER_BIT;
            case VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL:
                return VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
            case VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL:
                return VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
            case VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL:
                return VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
            default:
                return VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
            }
        }

        static VkAccessFlags access_for_layout(VkImageLayout layout) {
            switch (layout) {
            case VK_IMAGE_LAYOUT_UNDEFINED:
                return 0;
            case VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL:
                return VK_ACCESS_TRANSFER_WRITE_BIT;
            case VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL:
                return VK_ACCESS_TRANSFER_READ_BIT;
            case VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL:
                return VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            case VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL:
                return VK_ACCESS_SHADER_READ_BIT;
            case VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL:
                return VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                       VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
            default:
                return 0;
            }
        }

    } // anonymous namespace


    VulkanFramebuffer::VulkanFramebuffer(const FramebufferSpecification& spec, VulkanBackend* backend)
        : m_spec(spec)
        , m_backend(backend)
    {
        HN_PROFILE_FUNCTION();
        HN_CORE_ASSERT(m_backend, "VulkanFramebuffer: backend is null");
        m_device         = m_backend->get_device();
        m_physical_device = m_backend->get_physical_device();
        m_samples        = std::max(1u, spec.samples);

        // Split attachment specs into colour + depth, mirroring the OpenGL implementation
        for (auto& ts : m_spec.attachments.attachments) {
            if (is_depth_format(ts.texture_format))
                m_depth_spec = ts;
            else
                m_color_specs.push_back(ts);
        }

        invalidate();
    }

    VulkanFramebuffer::~VulkanFramebuffer() {
        destroy();
    }

    void VulkanFramebuffer::destroy() {
        HN_PROFILE_FUNCTION();
        if (!m_backend || !m_backend->initialized() || !m_device) {
            m_framebuffer = VK_NULL_HANDLE;
            m_render_pass = VK_NULL_HANDLE;
            m_color_attachments.clear();
            m_depth_attachment = {};
            m_depth_sampler_view = VK_NULL_HANDLE;
            m_imgui_texture_sets.clear();
            return;
        }

        HN_CORE_ASSERT(m_device == m_backend->get_device(),
                                   "VulkanFramebuffer::destroy: device mismatch (backend was probably shut down earlier)");

        // Move every handle out of the framebuffer and retire them through the backend's
        // frame-fenced queue: in-flight command buffers (and this frame's ImGui draw data, via
        // the ImGui texture sets) may still reference them, so they can't be freed right now,
        // and stalling the whole device with vkDeviceWaitIdle on every resize is what we avoid.
        struct Retired {
            VkFramebuffer                framebuffer = VK_NULL_HANDLE;
            VkRenderPass                 render_pass = VK_NULL_HANDLE;
            std::vector<ImageAttachment> color_attachments;
            ImageAttachment              depth_attachment{};
            VkImageView                  depth_sampler_view = VK_NULL_HANDLE;
            VkImageView                  cube_array_view = VK_NULL_HANDLE;
            VkSampler                    depth_comparison_sampler = VK_NULL_HANDLE;
            std::vector<VkFramebuffer>   per_layer_framebuffers;
            std::vector<VkImageView>     per_layer_depth_views;
            std::vector<VkDescriptorSet> imgui_texture_sets;
        };

        auto retired = CreateRef<Retired>();
        retired->framebuffer              = std::exchange(m_framebuffer, VK_NULL_HANDLE);
        retired->render_pass              = std::exchange(m_render_pass, VK_NULL_HANDLE);
        retired->color_attachments        = std::exchange(m_color_attachments, {});
        retired->depth_attachment         = std::exchange(m_depth_attachment, {});
        retired->depth_sampler_view       = std::exchange(m_depth_sampler_view, VK_NULL_HANDLE);
        retired->cube_array_view          = std::exchange(m_cube_array_view, VK_NULL_HANDLE);
        retired->depth_comparison_sampler = std::exchange(m_depth_comparison_sampler, VK_NULL_HANDLE);
        retired->per_layer_framebuffers   = std::exchange(m_per_layer_framebuffers, {});
        retired->per_layer_depth_views    = std::exchange(m_per_layer_depth_views, {});
        retired->imgui_texture_sets       = std::exchange(m_imgui_texture_sets, {});

        VulkanBackend* backend = m_backend;
        m_backend->defer_destroy([retired, backend](VkDevice device) {
            if (!device)
                return;
            const Retired& r = *retired;

            if (backend->imgui_renderer_live()) {
                for (VkDescriptorSet set : r.imgui_texture_sets) {
                    if (set) ImGui_ImplVulkan_RemoveTexture(set);
                }
            }

            for (VkFramebuffer fb : r.per_layer_framebuffers) {
                if (fb) vkDestroyFramebuffer(device, fb, nullptr);
            }
            if (r.framebuffer) vkDestroyFramebuffer(device, r.framebuffer, nullptr);
            if (r.render_pass) vkDestroyRenderPass(device, r.render_pass, nullptr);

            for (VkImageView v : r.per_layer_depth_views) {
                if (v) vkDestroyImageView(device, v, nullptr);
            }
            if (r.cube_array_view)          vkDestroyImageView(device, r.cube_array_view, nullptr);
            if (r.depth_sampler_view)       vkDestroyImageView(device, r.depth_sampler_view, nullptr);
            if (r.depth_comparison_sampler) vkDestroySampler(device, r.depth_comparison_sampler, nullptr);

            for (const ImageAttachment& att : r.color_attachments) {
                if (att.view)   vkDestroyImageView(device, att.view, nullptr);
                if (att.image)  vkDestroyImage(device, att.image, nullptr);
                if (att.memory) vkFreeMemory(device, att.memory, nullptr);
            }
            if (r.depth_attachment.view)   vkDestroyImageView(device, r.depth_attachment.view, nullptr);
            if (r.depth_attachment.image)  vkDestroyImage(device, r.depth_attachment.image, nullptr);
            if (r.depth_attachment.memory) vkFreeMemory(device, r.depth_attachment.memory, nullptr);
        });
    }

    void VulkanFramebuffer::invalidate() {
        HN_PROFILE_FUNCTION();

        HN_CORE_ASSERT(m_backend && m_backend->initialized(), "VulkanFramebuffer::invalidate: backend not initialized");
        HN_CORE_ASSERT(m_spec.width > 0 && m_spec.height > 0, "VulkanFramebuffer: width/height must be > 0");

        // No device stall: destroy() retires the old handles through the backend's
        // frame-fenced deferred-destroy queue.
        destroy();
        ++m_resource_generation;

        m_device          = m_backend->get_device();
        m_physical_device = m_backend->get_physical_device();

        // --- Create images ---

        const uint32_t width  = m_spec.width;
        const uint32_t height = m_spec.height;

        // Colour attachments
        m_color_attachments.resize(m_color_specs.size());
        m_imgui_texture_sets.clear();
        m_imgui_texture_sets.resize(m_color_specs.size(), 0);

        for (size_t i = 0; i < m_color_specs.size(); ++i) {
            const auto& spec = m_color_specs[i];
            const VkFormat format = to_vk_format(spec.texture_format);

            VkImageCreateInfo img{};
            img.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
            img.imageType = VK_IMAGE_TYPE_2D;
            img.extent.width  = width;
            img.extent.height = height;
            img.extent.depth  = 1;
            img.mipLevels = 1;
            img.arrayLayers = 1;
            img.format = format;
            img.tiling = VK_IMAGE_TILING_OPTIMAL;
            img.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            img.usage =
                VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                VK_IMAGE_USAGE_SAMPLED_BIT |
                VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                VK_IMAGE_USAGE_TRANSFER_DST_BIT;
            img.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
            img.samples = (VkSampleCountFlagBits)m_samples;

            auto& out = m_color_attachments[i];

            VkResult r = vkCreateImage(m_device, &img, nullptr, &out.image);
            HN_CORE_ASSERT(r == VK_SUCCESS, "VulkanFramebuffer: vkCreateImage (color) failed: {0}", vk_result_to_string(r));

            {
                char name[64];
                std::snprintf(name, sizeof(name), "EditorFB_ColorImage_%zu", i);
                set_debug_name(m_device,
                               VK_OBJECT_TYPE_IMAGE,
                               reinterpret_cast<uint64_t>(out.image),
                               name);
            }

            VkMemoryRequirements req{};
            vkGetImageMemoryRequirements(m_device, out.image, &req);

            VkMemoryAllocateInfo ai{};
            ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
            ai.allocationSize = req.size;
            ai.memoryTypeIndex = VulkanUtils::find_memory_type(
                m_physical_device,
                req.memoryTypeBits,
                VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT
            );

            r = vkAllocateMemory(m_device, &ai, nullptr, &out.memory);
            HN_CORE_ASSERT(r == VK_SUCCESS, "VulkanFramebuffer: vkAllocateMemory (color) failed: {0}", vk_result_to_string(r));

            r = vkBindImageMemory(m_device, out.image, out.memory, 0);
            HN_CORE_ASSERT(r == VK_SUCCESS, "VulkanFramebuffer: vkBindImageMemory (color) failed: {0}", vk_result_to_string(r));

            VkImageViewCreateInfo view{};
            view.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
            view.image = out.image;
            view.viewType = VK_IMAGE_VIEW_TYPE_2D;
            view.format = format;
            view.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            view.subresourceRange.baseMipLevel = 0;
            view.subresourceRange.levelCount = 1;
            view.subresourceRange.baseArrayLayer = 0;
            view.subresourceRange.layerCount = 1;

            r = vkCreateImageView(m_device, &view, nullptr, &out.view);
            HN_CORE_ASSERT(r == VK_SUCCESS, "VulkanFramebuffer: vkCreateImageView (color) failed: {0}", vk_result_to_string(r));
            out.view_ci = view;

            out.layout = VK_IMAGE_LAYOUT_UNDEFINED;

            {
                char name[64];
                std::snprintf(name, sizeof(name), "EditorFB_ColorView_%zu", i);
                set_debug_name(m_device,
                               VK_OBJECT_TYPE_IMAGE_VIEW,
                               reinterpret_cast<uint64_t>(out.view),
                               name);
            }

            // Transition UNDEFINED → SHADER_READ_ONLY_OPTIMAL so ImGui can safely
            // sample the image on the first frame before any render pass writes it.
            m_backend->immediate_submit([&](VkCommandBuffer cmd) {
                VkImageMemoryBarrier barrier{};
                barrier.sType               = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
                barrier.oldLayout           = VK_IMAGE_LAYOUT_UNDEFINED;
                barrier.newLayout           = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
                barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                barrier.image               = out.image;
                barrier.subresourceRange    = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
                barrier.srcAccessMask       = 0;
                barrier.dstAccessMask       = VK_ACCESS_SHADER_READ_BIT;
                vkCmdPipelineBarrier(cmd,
                    VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                    VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                    0, 0, nullptr, 0, nullptr, 1, &barrier);
            });
            out.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

            {
                VkSampler sampler = m_backend->get_imgui_sampler();
                m_imgui_texture_sets[i] = ImGui_ImplVulkan_AddTexture(
                    sampler,
                    out.view,
                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
                );
            }
        }

        // Depth attachment (optional)
        bool has_depth = (m_depth_spec.texture_format != FramebufferTextureFormat::None);
        if (has_depth) {
            const VkFormat format = to_vk_format(m_depth_spec.texture_format, m_physical_device);

            VkImageCreateInfo img{};
            img.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
            img.imageType = VK_IMAGE_TYPE_2D;
            img.extent.width  = width;
            img.extent.height = height;
            img.extent.depth  = 1;
            img.mipLevels = 1;
            img.arrayLayers = m_spec.layers;
            if (m_spec.cube_compatible)
                img.flags |= VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
            img.format = format;
            img.tiling = VK_IMAGE_TILING_OPTIMAL;
            img.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            img.usage =
                VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT |
                VK_IMAGE_USAGE_SAMPLED_BIT;
            img.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
            img.samples = (VkSampleCountFlagBits)m_samples;

            VkResult r = vkCreateImage(m_device, &img, nullptr, &m_depth_attachment.image);
            HN_CORE_ASSERT(r == VK_SUCCESS, "VulkanFramebuffer: vkCreateImage (depth) failed: {0}", vk_result_to_string(r));

            set_debug_name(m_device,
               VK_OBJECT_TYPE_IMAGE,
               reinterpret_cast<uint64_t>(m_depth_attachment.image),
               "EditorFB_DepthImage");

            VkMemoryRequirements req{};
            vkGetImageMemoryRequirements(m_device, m_depth_attachment.image, &req);

            VkMemoryAllocateInfo ai{};
            ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
            ai.allocationSize = req.size;
            ai.memoryTypeIndex = VulkanUtils::find_memory_type(
                m_physical_device,
                req.memoryTypeBits,
                VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT
            );

            r = vkAllocateMemory(m_device, &ai, nullptr, &m_depth_attachment.memory);
            HN_CORE_ASSERT(r == VK_SUCCESS, "VulkanFramebuffer: vkAllocateMemory (depth) failed: {0}", vk_result_to_string(r));

            r = vkBindImageMemory(m_device, m_depth_attachment.image, m_depth_attachment.memory, 0);
            HN_CORE_ASSERT(r == VK_SUCCESS, "VulkanFramebuffer: vkBindImageMemory (depth) failed: {0}", vk_result_to_string(r));

            // Depth view — FB attachment for single-layer, full-array reference for layered
            VkImageViewCreateInfo view{};
            view.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
            view.image = m_depth_attachment.image;
            view.viewType = (m_spec.layers > 1) ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D;
            view.format = format;
            view.subresourceRange.aspectMask = aspect_from_format(m_depth_spec.texture_format);
            view.subresourceRange.baseMipLevel = 0;
            view.subresourceRange.levelCount = 1;
            view.subresourceRange.baseArrayLayer = 0;
            view.subresourceRange.layerCount = m_spec.layers;

            r = vkCreateImageView(m_device, &view, nullptr, &m_depth_attachment.view);
            HN_CORE_ASSERT(r == VK_SUCCESS, "VulkanFramebuffer: vkCreateImageView (depth) failed: {0}", vk_result_to_string(r));
            m_depth_attachment.view_ci = view;

            // Depth-only sampler view — covers all layers (viewType is already 2D_ARRAY when layers > 1)
            if (m_spec.depth_samplable) {
                VkImageViewCreateInfo depth_sampler_view_ci = view;
                depth_sampler_view_ci.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
                r = vkCreateImageView(m_device, &depth_sampler_view_ci, nullptr, &m_depth_sampler_view);
                HN_CORE_ASSERT(r == VK_SUCCESS, "VulkanFramebuffer: vkCreateImageView (depth sampler) failed: {0}", vk_result_to_string(r));
                m_depth_sampler_view_ci = depth_sampler_view_ci;
            }

            // For single-layer FBs, transition to ATTACHMENT_OPTIMAL immediately.
            // For layered (cubemap) FBs, the executor owns the first-frame transition.
            if (m_spec.layers == 1) {
                m_backend->immediate_submit([&](VkCommandBuffer cmd) {
                    VkImageMemoryBarrier barrier{};
                    barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
                    barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
                    barrier.newLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
                    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                    barrier.image = m_depth_attachment.image;
                    barrier.subresourceRange.aspectMask = aspect_from_format(m_depth_spec.texture_format);
                    barrier.subresourceRange.baseMipLevel = 0;
                    barrier.subresourceRange.levelCount = 1;
                    barrier.subresourceRange.baseArrayLayer = 0;
                    barrier.subresourceRange.layerCount = 1;
                    barrier.srcAccessMask = 0;
                    barrier.dstAccessMask =
                        VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                        VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;

                    vkCmdPipelineBarrier(
                        cmd,
                        VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                        VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                        VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                        0,
                        0, nullptr,
                        0, nullptr,
                        1, &barrier
                    );
                });
                m_depth_attachment.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
            }

            // Per-layer resources for layered (cubemap) depth images
            if (m_spec.layers > 1) {
                const VkImageAspectFlags depth_aspect = aspect_from_format(m_depth_spec.texture_format);

                m_per_layer_depth_views.resize(m_spec.layers);
                for (uint32_t i = 0; i < m_spec.layers; ++i) {
                    VkImageViewCreateInfo v{};
                    v.sType    = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
                    v.image    = m_depth_attachment.image;
                    v.viewType = VK_IMAGE_VIEW_TYPE_2D;
                    v.format   = format;
                    v.subresourceRange.aspectMask     = depth_aspect;
                    v.subresourceRange.baseMipLevel   = 0;
                    v.subresourceRange.levelCount     = 1;
                    v.subresourceRange.baseArrayLayer = i;
                    v.subresourceRange.layerCount     = 1;
                    VkResult rv = vkCreateImageView(m_device, &v, nullptr, &m_per_layer_depth_views[i]);
                    HN_CORE_ASSERT(rv == VK_SUCCESS, "VulkanFramebuffer: vkCreateImageView (per-layer depth) failed");
                }

                if (m_spec.cube_compatible) {
                    VkImageViewCreateInfo cv{};
                    cv.sType    = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
                    cv.image    = m_depth_attachment.image;
                    cv.viewType = VK_IMAGE_VIEW_TYPE_CUBE_ARRAY;
                    cv.format   = format;
                    cv.subresourceRange.aspectMask     = depth_aspect;
                    cv.subresourceRange.baseMipLevel   = 0;
                    cv.subresourceRange.levelCount     = 1;
                    cv.subresourceRange.baseArrayLayer = 0;
                    cv.subresourceRange.layerCount     = m_spec.layers;
                    VkResult rv = vkCreateImageView(m_device, &cv, nullptr, &m_cube_array_view);
                    HN_CORE_ASSERT(rv == VK_SUCCESS, "VulkanFramebuffer: vkCreateImageView (cube array) failed");
                    m_cube_array_view_ci = cv;
                }
            }
        }

        if (m_spec.depth_compare) {
            VkSamplerCreateInfo si = VulkanUtils::make_shadow_cmp_sampler_ci();
            VkResult rv = vkCreateSampler(m_device, &si, nullptr, &m_depth_comparison_sampler);
            HN_CORE_ASSERT(rv == VK_SUCCESS, "VulkanFramebuffer: vkCreateSampler (depth compare) failed");
        }

        std::vector<VkAttachmentDescription> attachments;
        attachments.reserve(m_color_specs.size() + (has_depth ? 1 : 0));

        std::vector<VkAttachmentReference> color_refs;
        color_refs.resize(m_color_specs.size());

        for (size_t i = 0; i < m_color_specs.size(); ++i) {
            const auto& spec = m_color_specs[i];
            VkAttachmentDescription ad{};
            ad.format         = to_vk_format(spec.texture_format);
            ad.samples        = (VkSampleCountFlagBits)m_samples;
            ad.loadOp         = VK_ATTACHMENT_LOAD_OP_CLEAR;
            ad.storeOp        = VK_ATTACHMENT_STORE_OP_STORE;
            ad.stencilLoadOp  = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
            ad.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
            ad.initialLayout  = VK_IMAGE_LAYOUT_UNDEFINED;
            ad.finalLayout    = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

            color_refs[i].attachment = static_cast<uint32_t>(attachments.size());
            color_refs[i].layout     = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

            attachments.push_back(ad);
        }

        std::optional<VkAttachmentReference> depth_ref;
        if (has_depth) {
            const bool has_stencil = (m_depth_spec.texture_format == FramebufferTextureFormat::DEPTH24STENCIL8);
            VkAttachmentDescription ad{};
            ad.format = to_vk_format(m_depth_spec.texture_format, m_physical_device);
            ad.samples = (VkSampleCountFlagBits)m_samples;
            ad.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
            ad.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            ad.stencilLoadOp  = has_stencil ? VK_ATTACHMENT_LOAD_OP_CLEAR      : VK_ATTACHMENT_LOAD_OP_DONT_CARE;
            ad.stencilStoreOp = has_stencil ? VK_ATTACHMENT_STORE_OP_DONT_CARE : VK_ATTACHMENT_STORE_OP_DONT_CARE;
            // Layered FBs: executor manages layout transitions explicitly — render pass must not alter them.
            // Single-layer: let the render pass transition from UNDEFINED on every clear.
            ad.initialLayout = (m_spec.layers > 1)
                                   ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL
                                   : VK_IMAGE_LAYOUT_UNDEFINED;
            ad.finalLayout   = (m_spec.layers > 1)
                                   ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL
                                   : (m_spec.depth_samplable
                                          ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL
                                          : VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);

            VkAttachmentReference ref{};
            ref.attachment = static_cast<uint32_t>(attachments.size());
            ref.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

            attachments.push_back(ad);
            depth_ref = ref;
        }

        VkSubpassDescription subpass{};
        subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        subpass.colorAttachmentCount = static_cast<uint32_t>(color_refs.size());
        subpass.pColorAttachments = color_refs.empty() ? nullptr : color_refs.data();
        if (depth_ref.has_value()) {
            subpass.pDepthStencilAttachment = &depth_ref.value();
        }

        VkSubpassDependency deps[2]{};

        deps[0].srcSubpass = VK_SUBPASS_EXTERNAL;
        deps[0].dstSubpass = 0;
        deps[0].srcStageMask =
            VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
            VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
            VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT |
            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        deps[0].srcAccessMask =
            VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
            VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT |
            VK_ACCESS_SHADER_READ_BIT;
        deps[0].dstStageMask =
            VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
            VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
            VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
        deps[0].dstAccessMask =
            VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
            VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
            VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;

        deps[1].srcSubpass = 0;
        deps[1].dstSubpass = VK_SUBPASS_EXTERNAL;
        deps[1].srcStageMask =
            VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
            VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
            VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
        deps[1].srcAccessMask =
            VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
            VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        deps[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        deps[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;

        VkRenderPassCreateInfo rp{};
        rp.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
        rp.attachmentCount = static_cast<uint32_t>(attachments.size());
        rp.pAttachments = attachments.data();
        rp.subpassCount = 1;
        rp.pSubpasses = &subpass;
        rp.dependencyCount = 2;
        rp.pDependencies = deps;

        VkResult r = vkCreateRenderPass(m_device, &rp, nullptr, &m_render_pass);
        HN_CORE_ASSERT(r == VK_SUCCESS, "VulkanFramebuffer: vkCreateRenderPass failed: {0}", vk_result_to_string(r));

        set_debug_name(m_device,
               VK_OBJECT_TYPE_RENDER_PASS,
               reinterpret_cast<uint64_t>(m_render_pass),
               "EditorFB_RenderPass");

        // --- Create framebuffer(s) ---

        if (m_spec.layers == 1) {
            std::vector<VkImageView> views;
            views.reserve(attachments.size());

            for (auto& c : m_color_attachments)
                views.push_back(c.view);
            if (has_depth)
                views.push_back(m_depth_attachment.view);

            VkFramebufferCreateInfo fb{};
            fb.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
            fb.renderPass = m_render_pass;
            fb.attachmentCount = static_cast<uint32_t>(views.size());
            fb.pAttachments = views.data();
            fb.width  = width;
            fb.height = height;
            fb.layers = 1;

            r = vkCreateFramebuffer(m_device, &fb, nullptr, &m_framebuffer);
            HN_CORE_ASSERT(r == VK_SUCCESS, "VulkanFramebuffer: vkCreateFramebuffer failed: {0}", vk_result_to_string(r));

            for (auto& att : m_color_attachments)
                att.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            if (has_depth)
                m_depth_attachment.layout = m_spec.depth_samplable
                                                ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL
                                                : VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        } else {
            // One VkFramebuffer per layer — used by the shadow draw pass
            m_per_layer_framebuffers.resize(m_spec.layers);
            for (uint32_t i = 0; i < m_spec.layers; ++i) {
                VkFramebufferCreateInfo fb{};
                fb.sType           = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
                fb.renderPass      = m_render_pass;
                fb.attachmentCount = 1;
                fb.pAttachments    = &m_per_layer_depth_views[i];
                fb.width           = width;
                fb.height          = height;
                fb.layers          = 1;
                VkResult fr = vkCreateFramebuffer(m_device, &fb, nullptr, &m_per_layer_framebuffers[i]);
                HN_CORE_ASSERT(fr == VK_SUCCESS, "VulkanFramebuffer: vkCreateFramebuffer (per-layer) failed: {0}", vk_result_to_string(fr));
            }
            // Layout managed entirely by the executor
            m_depth_attachment.layout = VK_IMAGE_LAYOUT_UNDEFINED;
        }
    }

    void VulkanFramebuffer::bind() {
        // In Vulkan there is no global FBO binding.
        // Higher-level code should know it is rendering into this FB
        // by using get_render_pass()/get_framebuffer().
    }

    void VulkanFramebuffer::unbind() {
        // No-op for Vulkan.
    }

    void VulkanFramebuffer::resize(uint32_t width, uint32_t height) {
        if (width == 0 || height == 0) {
            HN_CORE_WARN("VulkanFramebuffer::resize({0}, {1}) ignored (zero size)", width, height);
            return;
        }
        if (width == m_spec.width && height == m_spec.height)
            return;

        m_spec.width  = width;
        m_spec.height = height;
        invalidate();
    }

    int VulkanFramebuffer::read_pixel(uint32_t attachment_index, int x, int y) {
        HN_PROFILE_FUNCTION();
        HN_CORE_ASSERT(attachment_index < m_color_attachments.size(),
                       "VulkanFramebuffer::read_pixel: attachment index out of range");
        HN_CORE_ASSERT(m_backend && m_backend->initialized(),
                       "VulkanFramebuffer::read_pixel: backend not initialized");

        const auto& tex_spec = m_color_specs[attachment_index];
        const bool is_integer =
            (tex_spec.texture_format == FramebufferTextureFormat::RED_INTEGER);

        // Clamp / ignore out-of-bounds reads
        if (x < 0 || y < 0 ||
            x >= static_cast<int>(m_spec.width) ||
            y >= static_cast<int>(m_spec.height))
        {
            // For picking, treat OOB as "no entity"
            return is_integer ? -1 : 0;
        }

        const uint32_t px = static_cast<uint32_t>(x);
        const uint32_t py = static_cast<uint32_t>(y);

        const uint32_t py_vk = (m_spec.height - 1u) - py;

        uint32_t raw = 0;
        if (!copy_color_region(attachment_index, { static_cast<int32_t>(px), static_cast<int32_t>(py_vk) }, { 1, 1 },
                               &raw, sizeof(raw)))
            return is_integer ? -1 : 0;

        if (is_integer)
            return static_cast<int32_t>(raw);
        float as_float = 0.0f;
        std::memcpy(&as_float, &raw, sizeof(float));
        return static_cast<int>(as_float);
    }

    bool VulkanFramebuffer::read_color_rgba8(uint32_t attachment_index, std::vector<uint8_t>& out) {
        HN_PROFILE_FUNCTION();
        if (attachment_index >= m_color_attachments.size() || m_samples != 1 ||
            m_color_specs[attachment_index].texture_format != FramebufferTextureFormat::RGBA8)
            return false;

        // The last frame may have been written on another queue than the copy runs on, which no barrier in
        // the copy's command buffer can wait for.
        m_backend->device_wait_idle();

        out.resize(static_cast<size_t>(m_spec.width) * m_spec.height * 4);
        return copy_color_region(attachment_index, { 0, 0 }, { m_spec.width, m_spec.height }, out.data(), out.size());
    }

    bool VulkanFramebuffer::copy_color_region(uint32_t attachment_index, VkOffset2D offset, VkExtent2D extent,
                                              void* dst, VkDeviceSize size) {
        HN_PROFILE_FUNCTION();
        const ImageAttachment& src_attachment = m_color_attachments[attachment_index];
        VkImage src_image = src_attachment.image;
        const VkImageLayout old_layout = src_attachment.layout;

        VkDevice device       = m_backend->get_device();
        VkPhysicalDevice phys = m_backend->get_physical_device();

        // --- Create staging buffer ---
        VkBuffer staging_buffer = VK_NULL_HANDLE;
        VkDeviceMemory staging_memory = VK_NULL_HANDLE;
        auto release_staging = [&]() {
            vkDestroyBuffer(device, staging_buffer, nullptr);
            vkFreeMemory(device, staging_memory, nullptr);
        };

        VkBufferCreateInfo bi{};
        bi.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        bi.size  = size;
        bi.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

        VkResult r = vkCreateBuffer(device, &bi, nullptr, &staging_buffer);
        if (r != VK_SUCCESS) {
            HN_CORE_ERROR("Framebuffer readback: vkCreateBuffer failed: {}", vk_result_to_string(r));
            return false;
        }

        VkMemoryRequirements mem_req{};
        vkGetBufferMemoryRequirements(device, staging_buffer, &mem_req);

        VkPhysicalDeviceMemoryProperties mem_props{};
        vkGetPhysicalDeviceMemoryProperties(phys, &mem_props);

        auto find_memory_type = [&](VkMemoryPropertyFlags wanted) {
            for (uint32_t i = 0; i < mem_props.memoryTypeCount; ++i) {
                if ((mem_req.memoryTypeBits & (1u << i)) && (mem_props.memoryTypes[i].propertyFlags & wanted) == wanted)
                    return i;
            }
            return UINT32_MAX;
        };
        // Cached if there is any: the CPU reads uncached memory very slowly, which shows on a whole image.
        constexpr VkMemoryPropertyFlags coherent = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        uint32_t mem_type_index = find_memory_type(coherent | VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
        if (mem_type_index == UINT32_MAX)
            mem_type_index = find_memory_type(coherent);
        if (mem_type_index == UINT32_MAX) {
            HN_CORE_ERROR("Framebuffer readback: no suitable memory type");
            release_staging();
            return false;
        }

        VkMemoryAllocateInfo mai{};
        mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        mai.allocationSize = mem_req.size;
        mai.memoryTypeIndex = mem_type_index;

        r = vkAllocateMemory(device, &mai, nullptr, &staging_memory);
        if (r == VK_SUCCESS)
            r = vkBindBufferMemory(device, staging_buffer, staging_memory, 0);
        if (r != VK_SUCCESS) {
            HN_CORE_ERROR("Framebuffer readback: staging memory failed: {}", vk_result_to_string(r));
            release_staging();
            return false;
        }

        // --- Record transfer commands via immediate_submit ---
        m_backend->immediate_submit("FramebufferReadback", [&](VkCommandBuffer cmd) {
            VkImageSubresourceRange range{};
            range.aspectMask     = VK_IMAGE_ASPECT_COLOR_BIT;
            range.baseMipLevel   = 0;
            range.levelCount     = 1;
            range.baseArrayLayer = 0;
            range.layerCount     = 1;

            VkImageMemoryBarrier barrier_to_src{};
            barrier_to_src.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            barrier_to_src.oldLayout = old_layout;
            barrier_to_src.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            barrier_to_src.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier_to_src.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier_to_src.image = src_image;
            barrier_to_src.subresourceRange = range;
            barrier_to_src.srcAccessMask = access_for_layout(old_layout);
            barrier_to_src.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;

            vkCmdPipelineBarrier(
                cmd,
                stage_for_layout(old_layout),
                VK_PIPELINE_STAGE_TRANSFER_BIT,
                0,
                0, nullptr,
                0, nullptr,
                1, &barrier_to_src
            );

            VkBufferImageCopy region{};
            region.bufferOffset = 0;
            region.bufferRowLength   = 0;
            region.bufferImageHeight = 0;
            region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            region.imageSubresource.mipLevel = 0;
            region.imageSubresource.baseArrayLayer = 0;
            region.imageSubresource.layerCount = 1;
            region.imageOffset = { offset.x, offset.y, 0 };
            region.imageExtent = { extent.width, extent.height, 1 };

            vkCmdCopyImageToBuffer(
                cmd,
                src_image,
                VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                staging_buffer,
                1,
                &region
            );

            VkImageMemoryBarrier barrier_from_src{};
            barrier_from_src.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            barrier_from_src.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            barrier_from_src.newLayout = old_layout;
            barrier_from_src.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier_from_src.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier_from_src.image = src_image;
            barrier_from_src.subresourceRange = range;
            barrier_from_src.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
            barrier_from_src.dstAccessMask = access_for_layout(old_layout);

            vkCmdPipelineBarrier(
                cmd,
                VK_PIPELINE_STAGE_TRANSFER_BIT,
                stage_for_layout(old_layout),
                0,
                0, nullptr,
                0, nullptr,
                1, &barrier_from_src
            );

            VkBufferMemoryBarrier to_host{};
            to_host.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
            to_host.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            to_host.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
            to_host.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            to_host.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            to_host.buffer = staging_buffer;
            to_host.size = VK_WHOLE_SIZE;
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0,
                                 0, nullptr, 1, &to_host, 0, nullptr);
        });

        // --- Map buffer and read it back ---
        void* mapped = nullptr;
        r = vkMapMemory(device, staging_memory, 0, size, 0, &mapped);
        if (r == VK_SUCCESS) {
            std::memcpy(dst, mapped, size);
            vkUnmapMemory(device, staging_memory);
        } else {
            HN_CORE_ERROR("Framebuffer readback: vkMapMemory failed: {}", vk_result_to_string(r));
        }
        release_staging();
        return r == VK_SUCCESS;
    }

    void VulkanFramebuffer::clear_attachment_i32(uint32_t idx, int32_t v)   { clear_attachment(idx, &v); }
    void VulkanFramebuffer::clear_attachment_u32(uint32_t idx, uint32_t v)  { clear_attachment(idx, &v); }
    void VulkanFramebuffer::clear_attachment_f32(uint32_t idx, float v)     { clear_attachment(idx, &v); }

    void VulkanFramebuffer::clear_attachment(uint32_t attachment_index, const void* value) {
        HN_PROFILE_FUNCTION();
        HN_CORE_ASSERT(attachment_index < m_color_attachments.size(), "VulkanFramebuffer: clear_attachment index out of range");
        HN_CORE_ASSERT(m_backend && m_backend->initialized(), "VulkanFramebuffer::clear_attachment: backend not initialized");

        HN_CORE_ASSERT(attachment_index < m_color_specs.size(),
                       "VulkanFramebuffer: clear_attachment specs/index mismatch");

        const auto fmt = m_color_specs[attachment_index].texture_format;
        auto& attachment = m_color_attachments[attachment_index];
        VkImage image = attachment.image;
        const VkImageLayout old_layout = attachment.layout;

        m_backend->immediate_submit([&](VkCommandBuffer cmd) {
            VkImageSubresourceRange range{};
            range.aspectMask     = VK_IMAGE_ASPECT_COLOR_BIT;
            range.baseMipLevel   = 0;
            range.levelCount     = 1;
            range.baseArrayLayer = 0;
            range.layerCount     = 1;

            VkImageMemoryBarrier to_clear{};
            to_clear.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            to_clear.oldLayout = old_layout;
            to_clear.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            to_clear.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            to_clear.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            to_clear.image = image;
            to_clear.subresourceRange = range;
            to_clear.srcAccessMask = access_for_layout(old_layout);
            to_clear.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;

            vkCmdPipelineBarrier(
                cmd,
                stage_for_layout(old_layout),
                VK_PIPELINE_STAGE_TRANSFER_BIT,
                0,
                0, nullptr,
                0, nullptr,
                1, &to_clear
            );

            VkClearColorValue clear_color{};

            switch (fmt) {
            case FramebufferTextureFormat::RED_INTEGER: {
                if (value)
                    std::memcpy(&clear_color.uint32[0], value, sizeof(uint32_t));
                else
                    clear_color.uint32[0] = 0;
                clear_color.uint32[1] = clear_color.uint32[0];
                clear_color.uint32[2] = clear_color.uint32[0];
                clear_color.uint32[3] = clear_color.uint32[0];
                break;
            }
            case FramebufferTextureFormat::RGBA8:
            default: {
                float v = 0.0f;
                if (value)
                    v = *static_cast<const float*>(value);
                clear_color.float32[0] = v;
                clear_color.float32[1] = v;
                clear_color.float32[2] = v;
                clear_color.float32[3] = 1.0f;
                break;
            }
            }

            vkCmdClearColorImage(
                cmd,
                image,
                VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                &clear_color,
                1,
                &range
            );

            VkImageMemoryBarrier to_sample{};
            to_sample.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            to_sample.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            to_sample.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            to_sample.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            to_sample.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            to_sample.image = image;
            to_sample.subresourceRange = range;
            to_sample.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            to_sample.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;

            vkCmdPipelineBarrier(
            cmd,
            VK_PIPELINE_STAGE_TRANSFER_BIT,
            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
            0,
            0, nullptr,
            0, nullptr,
            1, &to_sample
            );
        });

        attachment.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    }

    uint32_t VulkanFramebuffer::get_color_attachment_renderer_id(uint32_t index) const {
        HN_CORE_ASSERT(index < m_color_attachments.size(),
                       "VulkanFramebuffer: get_color_attachment_renderer_id index out of range");
        // Not used for Vulkan ImGui path
        return 0;
    }

    ImTextureID VulkanFramebuffer::get_imgui_color_texture_id(uint32_t index) const {
        HN_CORE_ASSERT(index < m_imgui_texture_sets.size(),
                       "VulkanFramebuffer: get_imgui_color_texture_id index out of range");
        // ImTextureID is typedef'ed to VkDescriptorSet in ImGui's Vulkan backend
        return (ImTextureID)m_imgui_texture_sets[index];
    }

    VkImageView VulkanFramebuffer::get_color_image_view(uint32_t index) const {
        HN_CORE_ASSERT(index < m_color_attachments.size(), "VulkanFramebuffer: get_color_image_view index out of range");
        return m_color_attachments[index].view;
    }

    VkImage VulkanFramebuffer::get_color_image(uint32_t index) const {
        HN_CORE_ASSERT(index < m_color_attachments.size(), "VulkanFramebuffer: get_color_image index out of range");
        return m_color_attachments[index].image;
    }

    VkImageView VulkanFramebuffer::get_depth_image_view() const {
        HN_CORE_ASSERT(has_depth_attachment(), "VulkanFramebuffer::get_depth_image_view: no depth attachment");
        return m_depth_attachment.view;
    }

    VkFramebuffer VulkanFramebuffer::get_layer_framebuffer(uint32_t layer) const {
        // Single-layer framebuffers store their FB in m_framebuffer, not the per-layer array.
        if (m_per_layer_framebuffers.empty()) {
            HN_CORE_ASSERT(layer == 0, "VulkanFramebuffer::get_layer_framebuffer: layer index out of range");
            return m_framebuffer;
        }
        HN_CORE_ASSERT(layer < m_per_layer_framebuffers.size(),
                       "VulkanFramebuffer::get_layer_framebuffer: layer index out of range");
        return m_per_layer_framebuffers[layer];
    }

    VkImageView VulkanFramebuffer::get_cube_array_view() const {
        HN_CORE_ASSERT(m_cube_array_view != VK_NULL_HANDLE,
                       "VulkanFramebuffer::get_cube_array_view: not created (cube_compatible must be true)");
        return m_cube_array_view;
    }

    VkSampler VulkanFramebuffer::get_depth_comparison_sampler() const {
        HN_CORE_ASSERT(m_depth_comparison_sampler != VK_NULL_HANDLE,
                       "VulkanFramebuffer::get_depth_comparison_sampler: not created (depth_compare must be true)");
        return m_depth_comparison_sampler;
    }

    VkImage VulkanFramebuffer::get_depth_image() const {
        HN_CORE_ASSERT(has_depth_attachment(), "VulkanFramebuffer::get_depth_image: no depth attachment");
        return m_depth_attachment.image;
    }

    VkImageViewCreateInfo VulkanFramebuffer::get_color_view_create_info(uint32_t index) const {
        HN_CORE_ASSERT(index < m_color_attachments.size(),
                       "VulkanFramebuffer::get_color_view_create_info: index out of range");
        return m_color_attachments[index].view_ci;
    }

    VkImageViewCreateInfo VulkanFramebuffer::get_depth_sampler_view_create_info() const {
        HN_CORE_ASSERT(m_depth_sampler_view != VK_NULL_HANDLE,
                       "VulkanFramebuffer::get_depth_sampler_view_create_info: not created (depth_samplable must be true)");
        return m_depth_sampler_view_ci;
    }

    VkImageViewCreateInfo VulkanFramebuffer::get_cube_array_view_create_info() const {
        HN_CORE_ASSERT(m_cube_array_view != VK_NULL_HANDLE,
                       "VulkanFramebuffer::get_cube_array_view_create_info: not created (cube_compatible must be true)");
        return m_cube_array_view_ci;
    }

    VkImageViewCreateInfo VulkanFramebuffer::get_depth_view_create_info() const {
        HN_CORE_ASSERT(has_depth_attachment(), "VulkanFramebuffer::get_depth_view_create_info: no depth attachment");
        return m_depth_attachment.view_ci;
    }
} // namespace Honey
