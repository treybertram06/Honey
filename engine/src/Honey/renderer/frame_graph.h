#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>
#include <yaml-cpp/yaml.h>

#include "buffer.h"
#include "framebuffer.h"
#include "texture.h"
#include "Honey/core/base.h"

namespace Honey {

    typedef struct VkCommandBuffer_T* VkCommandBuffer;
    using FGVulkanRecordCommands = std::function<void(VkCommandBuffer)>;

    // Common handles and enums

    using FGResourceHandle = uint32_t;
    using FGPassHandle     = uint32_t;

    static constexpr FGResourceHandle k_invalid_resource = UINT32_MAX;
    static constexpr FGPassHandle     k_invalid_pass     = UINT32_MAX;
    static constexpr uint32_t         k_invalid_physical = UINT32_MAX;
    static constexpr uint32_t         k_invalid_attachment = UINT32_MAX;

    enum class FGResourceType : uint8_t {
        Texture,
        Buffer,
        ImportedTarget,
        ImportedTexture,
    };

    enum class FGQueueDomain : uint8_t {
        Graphics,
        Compute,
        Transfer
    };

    enum class FGResourceUsage : uint8_t {
        Unknown,

        // Generic read-style usages
        Sampled,
        Uniform,
        Indirect,
        VertexBuffer,
        IndexBuffer,
        TransferSrc,

        // Generic write-style usages
        ColorAttachment,
        DepthAttachment,
        StorageWrite,
        TransferDst,

        // Read+write
        StorageRead,
        StorageReadWrite
    };

    enum class FGImportedTargetKind : uint8_t {
        Swapchain,
        ExternalFramebuffer,
    };

    // Which image view of a resource a shader binding samples. Reflection cannot infer this
    // (2D color vs depth-sampler vs cube-array share the same underlying image), so it is
    // declared per read binding in the frame-graph YAML (default Color2D).
    enum class FGViewKind : uint8_t {
        Color2D,        // a color attachment (uses Attachment index)
        DepthSampler,   // depth-only aspect sampler view
        CubeArray,      // cube-array view (e.g. point-light shadow cubemap)
        Depth           // combined depth attachment view
    };

    enum class FGSizeMode : uint8_t {
        Fixed,
        SwapchainRelative,
        MatchResource,
    };

    enum class FGDiagSeverity : uint8_t {
        Info,
        Warning,
        Error
    };

    // -------------------------------------------------------------------------
    // Parsed graph descriptors (loaded from YAML)
    // -------------------------------------------------------------------------

    struct FGTextureDesc {
        FramebufferTextureFormat format = FramebufferTextureFormat::None;

        FGSizeMode size_mode = FGSizeMode::SwapchainRelative;

        // Used when size_mode == Fixed
        uint32_t width = 0;
        uint32_t height = 0;

        // Used when size_mode == SwapchainRelative and MatchResource
        float scale_x = 1.0f;
        float scale_y = 1.0f;

        // Used when size_mode == MatchResource - name of the resource whose resolved
        // dimensions this one copies. Resolved in a deferred pass during compilation
        // (the referenced resource may be declared later in the YAML), never inline.
        std::string match_resource;

        uint32_t samples = 1;

        // Layered / cubemap support
        uint32_t layers          = 1;
        bool cube_compatible     = false;
        bool depth_compare       = false;
    };

    struct FGBufferDesc {
        uint64_t size = 0;
        StorageBufferUsage usage = StorageBufferUsage::Default;
    };

    struct FGResourceBindingDesc {
        std::string resource_name;
        FGResourceUsage usage = FGResourceUsage::Unknown;

        // Heap-mode descriptor automation (optional, defaults give 1:1 name bridging).
        std::string shader_name;                    // explicit shader identifier; empty => "u_" + resource_name
        // Color attachment index (FGViewKind::Color2D only). Defaults to k_invalid_attachment
        // ("unspecified"), NOT 0 — a resource that is itself a single attachment of a multi-Writes:
        // pass (see FGCompiledResource::attachment_index) supplies its own default at resolve time;
        // an explicit 0 here is only needed to pick one attachment out of an inherently
        // multi-attachment container resource (e.g. gBuffer), where there is no other default.
        uint32_t    attachment = k_invalid_attachment;
        FGViewKind  view_kind  = FGViewKind::Color2D;
    };

    struct FGResourceDesc {
        std::string name;
        FGResourceType type = FGResourceType::Texture;

        // Type == Texture
        FGTextureDesc texture{};

        // Type == Buffer
        FGBufferDesc buffer{};

        // Type == ImportedTarget
        FGImportedTargetKind imported_kind = FGImportedTargetKind::Swapchain;
    };

    struct FGPassDesc {
        std::string name;
        std::string executor_id;

        FGQueueDomain queue_domain = FGQueueDomain::Graphics;

        std::vector<std::string> reads;
        std::vector<std::string> writes;
        std::vector<FGResourceBindingDesc> read_bindings;
        std::vector<FGResourceBindingDesc> write_bindings;

        // Optional free-form YAML data available to runtime/executor code.
        YAML::Node clear_node;
        YAML::Node params_node;
    };

    struct FGGraphDesc {
        uint32_t version = 1;
        std::vector<FGResourceDesc> resources;
        std::vector<FGPassDesc> passes;
    };

    // -------------------------------------------------------------------------
    // Diagnostics
    // -------------------------------------------------------------------------

    struct FGDiagnostic {
        FGDiagSeverity severity = FGDiagSeverity::Error;
        std::string message;
        std::string file;
        std::string scope;
    };

    struct FGCompileDiagnostics {
        std::vector<FGDiagnostic> entries;

        bool has_errors() const;
        void add_error(std::string_view message, std::string_view scope = {});
        void add_warning(std::string_view message, std::string_view scope = {});
        void add_info(std::string_view message, std::string_view scope = {});
    };

    struct FGCompileOptions {
        // Resource-name -> externally owned framebuffer binding.
        // Used by ImportedTarget resources with kind ExternalFramebuffer.
        std::unordered_map<std::string, Ref<Framebuffer>> external_framebuffers;
        std::unordered_map<std::string, Ref<Texture2D>> imported_textures;

        // Optional explicit list of output resources to keep alive.
        // If empty, compiler treats all ImportedTarget resources as outputs.
        std::vector<std::string> requested_output_resources;
    };

    struct FGPassExecutionStat {
        std::string pass_name;
        double cpu_time_ms = 0.0;
        bool skipped = false;
    };

    struct FGExecutionStats {
        double total_cpu_time_ms = 0.0;
        std::vector<FGPassExecutionStat> pass_stats;
    };

    struct FGExecutionContext {
        uint32_t frame_index = 0;
        void* user_context = nullptr;

        bool collect_cpu_timings = false;
        bool log_pass_execution = false;
        FGExecutionStats* out_stats = nullptr;
    };

    // -------------------------------------------------------------------------
    // Runtime graph API
    // -------------------------------------------------------------------------

    class FrameGraphPassContext;
    using FGPassExecutor = std::function<void(FrameGraphPassContext&)>;

    // Heap-mode descriptor plan, built lazily on first bind_heap_pipeline and cached per pass.
    // Defined in the internal frame_graph_descriptor_plan.h (Vulkan-typed; kept out of this header).
    struct PassDescriptorPlan;

    struct FGCompiledResource {
        std::string name;
        FGResourceType type = FGResourceType::Texture;

        FGTextureDesc texture{};
        FGBufferDesc buffer{};
        FGImportedTargetKind imported_kind = FGImportedTargetKind::Swapchain;

        uint32_t resolved_width = 0;
        uint32_t resolved_height = 0;

        Ref<Framebuffer> framebuffer;

        // Transient physical framebuffer allocation index for texture resources.
        // Multiple logical resources may alias the same physical allocation.
        uint32_t physical_allocation = k_invalid_physical;
        uint32_t attachment_index = k_invalid_attachment;

        FGPassHandle first_use = k_invalid_pass;
        FGPassHandle last_use  = k_invalid_pass;

        // API-agnostic runtime backing for Buffer resources.
        Ref<StorageBuffer> storage_buffer;

        Ref<Texture2D> imported_texture;
    };

    struct FGCompiledResourceBinding {
        FGResourceHandle handle = k_invalid_resource;
        FGResourceUsage usage = FGResourceUsage::Unknown;

        // Carried through from FGResourceBindingDesc for heap-mode descriptor automation.
        std::string shader_name;
        uint32_t    attachment = k_invalid_attachment; // see FGResourceBindingDesc::attachment
        FGViewKind  view_kind  = FGViewKind::Color2D;
    };

    struct FGCompiledPass {
        std::string name;

        std::string executor_id;
        FGPassExecutor executor;

        FGQueueDomain queue_domain = FGQueueDomain::Graphics;

        std::vector<FGResourceHandle> reads;
        std::vector<FGResourceHandle> writes;
        std::vector<FGCompiledResourceBinding> read_bindings;
        std::vector<FGCompiledResourceBinding> write_bindings;

        YAML::Node clear_node;
        YAML::Node params_node;

        bool targets_swapchain = false;
        Ref<Framebuffer> target_framebuffer;

        // Physical framebuffer allocation used by this pass when writing transient textures.
        uint32_t physical_allocation = k_invalid_physical;

        // Cached heap-mode descriptor plan (null until the first heap-mode bind_heap_pipeline call).
        std::shared_ptr<PassDescriptorPlan> descriptor_plan;
    };

    class FrameGraphCompiled {
    public:
        bool valid() const;
        void execute(const FGExecutionContext& execution_context = {});

        std::string debug_dump() const;
        void log_debug_dump(std::string_view context_label = "FrameGraph") const;

        const std::vector<FGCompiledPass>& passes() const { return m_passes; }
        const std::vector<FGCompiledResource>& resources() const { return m_resources; }

        FGResourceHandle find_resource_handle(const std::string& name) const;

    private:
        friend class FrameGraphCompiler;
        friend class FrameGraphPassContext;

        std::vector<FGCompiledPass> m_passes;
        std::vector<FGCompiledResource> m_resources;
        std::unordered_map<std::string, FGResourceHandle> m_resource_name_to_handle;

        uint32_t m_logical_framebuffer_allocations = 0;
        uint32_t m_physical_framebuffer_allocations = 0;
    };

    class Pipeline;

    class FrameGraphPassContext {
    public:
        // Byte sub-range into the resource heap (mirrors VulkanDescriptorHeap::Allocation, Vulkan-free).
        struct DescriptorAllocation { uint32_t offset = 0; uint32_t size = 0; uint32_t stride = 0; };

        FrameGraphPassContext(FrameGraphCompiled& graph, FGCompiledPass& pass, const FGExecutionContext& execution_context);

        const std::string& pass_name() const;
        uint32_t frame_index() const;
        FGQueueDomain queue_domain() const;

        bool is_graphics_queue() const { return queue_domain() == FGQueueDomain::Graphics; }
        bool is_compute_queue() const { return queue_domain() == FGQueueDomain::Compute; }
        bool is_transfer_queue() const { return queue_domain() == FGQueueDomain::Transfer; }

        const YAML::Node& params() const;
        const YAML::Node& clear() const;

        Ref<Framebuffer> get_input_framebuffer(const std::string& resource_name) const;
        Ref<Framebuffer> get_output_framebuffer(const std::string& resource_name) const;
        Ref<Framebuffer> get_pass_target_framebuffer() const;
        uint32_t get_resource_attachment_index(const std::string& resource_name) const;

        // API-agnostic buffer accessors for frame-graph Buffer resources.
        Ref<StorageBuffer> get_buffer(const std::string& resource_name) const;
        Ref<StorageBuffer> get_input_buffer(const std::string& resource_name) const;
        Ref<StorageBuffer> get_output_buffer(const std::string& resource_name) const;

        // Returns the live VkCommandBuffer for this frame.
        // Valid during execute(). Use this for all direct Vulkan recording.
        VkCommandBuffer cmd() const { return m_cmd; }

        // Heap-mode descriptor automation (VK_EXT_descriptor_heap). Call once, right after binding a
        // heap-mode pipeline: resolves this pass's declared reads against the pipeline's reflection,
        // writes every transient descriptor into the heap, and pushes the block base via
        // vkCmdPushDataEXT. The executor then only needs to draw. No-op for non-heap-mode pipelines.
        // `hand_written_bindings` names shader bindings (reflection names, e.g. an SSBO's block
        // name) that the executor writes itself after this call (see get_pass_binding_block_offset),
        // so they aren't reported as missing .hnfg read bindings. The slot is reserved either way.
        void bind_heap_pipeline(const Pipeline& pipeline,
                                std::initializer_list<std::string_view> hand_written_bindings = {});

        // Escape hatch: the transient block allocated by the last bind_heap_pipeline this frame,
        // for passes that must hand-write an extra descriptor. Default: no executor needs it.
        DescriptorAllocation get_pass_descriptor_allocation() const { return m_last_pass_alloc; }

        // Escape hatch, part two: the byte offset *within* that block reserved for one specific
        // shader-declared (set, binding) — e.g. a binding bind_heap_pipeline couldn't auto-resolve
        // because no .hnfg read binding matches it (an ad-hoc, CPU-built-per-frame SSBO). The slot
        // is always reserved (sized from shader reflection) even when left unwritten by the
        // automatic pass; this just tells the caller where it is so they can hand-write it, the
        // same way get_pass_descriptor_allocation() hands back the whole block. Must be called
        // after bind_heap_pipeline() this pass.
        uint32_t get_pass_binding_block_offset(uint32_t set, uint32_t binding) const;

        // Vulkan-only helpers for compute/transfer/graphics frame-graph passes.
        bool submit_vulkan_compute(const FGVulkanRecordCommands& record) const;
        bool submit_vulkan_transfer(const FGVulkanRecordCommands& record) const;
        // Calls the record callback immediately with the live command buffer.
        bool submit_vulkan_graphics_raw(const FGVulkanRecordCommands& record) const;

        // Vulkan-specific accessors for layered texture resources (e.g. shadow cubemaps).
        // All downcast from the resource's Ref<Framebuffer> to VulkanFramebuffer.
        VkFramebuffer get_resource_layer_framebuffer(const std::string& name, uint32_t layer) const;
        VkRenderPass  get_resource_render_pass(const std::string& name) const;
        VkImageView   get_resource_cube_array_view(const std::string& name) const;
        VkImageView   get_resource_depth_sampler_image_view(const std::string& name) const;
        VkSampler     get_resource_depth_comparison_sampler(const std::string& name) const;
        VkImage       get_resource_vk_image(const std::string& name) const;

        void* user_context() const;

        template<typename T>
        T* user_context_as() const {
            return reinterpret_cast<T*>(user_context());
        }

    private:
        FrameGraphCompiled* m_graph = nullptr;
        FGCompiledPass* m_pass = nullptr;
        uint32_t m_frame_index = 0;
        const FGExecutionContext* m_exec_context = nullptr;
        VkCommandBuffer m_cmd = VK_NULL_HANDLE;
        DescriptorAllocation m_last_pass_alloc{};
    };

    class FrameGraphCompiler {
    public:
        static std::shared_ptr<FrameGraphCompiled>
        compile(const FGGraphDesc& desc,
                FGCompileDiagnostics& out_diagnostics,
                const FGCompileOptions* options = nullptr);
    };


}
