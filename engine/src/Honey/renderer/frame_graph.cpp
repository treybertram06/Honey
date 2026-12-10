#include "hnpch.h"
#include "frame_graph.h"

#include "frame_graph_registry.h"
#include "frame_graph_descriptor_plan.h"
#include "renderer.h"
#include "pipeline.h"
#include "gpu_types.h"
#include "Honey/core/engine.h"
#include "platform/vulkan/vk_context.h"
#include "platform/vulkan/vk_framebuffer.h"
#include "platform/vulkan/vk_buffer.h"
#include "platform/vulkan/vk_descriptor_heap.h"
#include "platform/vulkan/vk_descriptor_mapping.h"
#include "platform/vulkan/vk_gpu_profiler.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <glm/glm.hpp>
#include <limits>
#include <queue>
#include <set>
#include <sstream>

#include "platform/vulkan/vk_texture.h"

namespace Honey {
    namespace {
        static std::string_view queue_domain_label(const FGQueueDomain q) {
            switch (q) {
                case FGQueueDomain::Graphics: return "Graphics";
                case FGQueueDomain::Compute:  return "Compute";
                case FGQueueDomain::Transfer: return "Transfer";
            }
            return "Unknown";
        }

        static std::string_view resource_usage_label(const FGResourceUsage usage) {
            switch (usage) {
                case FGResourceUsage::Unknown:         return "Unknown";
                case FGResourceUsage::Sampled:         return "Sampled";
                case FGResourceUsage::Uniform:         return "Uniform";
                case FGResourceUsage::Indirect:        return "Indirect";
                case FGResourceUsage::VertexBuffer:    return "VertexBuffer";
                case FGResourceUsage::IndexBuffer:     return "IndexBuffer";
                case FGResourceUsage::TransferSrc:     return "TransferSrc";
                case FGResourceUsage::ColorAttachment: return "ColorAttachment";
                case FGResourceUsage::DepthAttachment: return "DepthAttachment";
                case FGResourceUsage::StorageWrite:    return "StorageWrite";
                case FGResourceUsage::TransferDst:     return "TransferDst";
                case FGResourceUsage::StorageRead:     return "StorageRead";
                case FGResourceUsage::StorageReadWrite:return "StorageReadWrite";
            }
            return "Unknown";
        }

        static bool is_read_usage(const FGResourceUsage usage) {
            switch (usage) {
                case FGResourceUsage::Sampled:
                case FGResourceUsage::Uniform:
                case FGResourceUsage::Indirect:
                case FGResourceUsage::VertexBuffer:
                case FGResourceUsage::IndexBuffer:
                case FGResourceUsage::TransferSrc:
                case FGResourceUsage::StorageRead:
                case FGResourceUsage::StorageReadWrite:
                    return true;
                default:
                    return false;
            }
        }

        static bool is_write_usage(const FGResourceUsage usage) {
            switch (usage) {
                case FGResourceUsage::ColorAttachment:
                case FGResourceUsage::DepthAttachment:
                case FGResourceUsage::StorageWrite:
                case FGResourceUsage::TransferDst:
                case FGResourceUsage::StorageReadWrite:
                    return true;
                default:
                    return false;
            }
        }

        static bool usage_is_valid_for_resource(const FGResourceType type, const FGResourceUsage usage) {
            if (usage == FGResourceUsage::Unknown)
                return true;

            switch (type) {
                case FGResourceType::Texture:
                case FGResourceType::ImportedTarget:
                case FGResourceType::ImportedTexture:
                    return usage == FGResourceUsage::Sampled ||
                           usage == FGResourceUsage::ColorAttachment ||
                           usage == FGResourceUsage::DepthAttachment ||
                           usage == FGResourceUsage::StorageRead ||
                           usage == FGResourceUsage::StorageWrite ||
                           usage == FGResourceUsage::StorageReadWrite ||
                           usage == FGResourceUsage::TransferSrc ||
                           usage == FGResourceUsage::TransferDst;
                case FGResourceType::Buffer:
                    return usage == FGResourceUsage::Uniform ||
                           usage == FGResourceUsage::Indirect ||
                           usage == FGResourceUsage::VertexBuffer ||
                           usage == FGResourceUsage::IndexBuffer ||
                           usage == FGResourceUsage::StorageRead ||
                           usage == FGResourceUsage::StorageWrite ||
                           usage == FGResourceUsage::StorageReadWrite ||
                           usage == FGResourceUsage::TransferSrc ||
                           usage == FGResourceUsage::TransferDst;
            }
            return false;
        }

        static FGCompiledResourceBinding infer_read_binding(const FGCompiledResource& res, const FGResourceHandle h) {
            FGCompiledResourceBinding b{};
            b.handle = h;
            switch (res.type) {
                case FGResourceType::Texture:
                case FGResourceType::ImportedTarget:
                case FGResourceType::ImportedTexture:
                    b.usage = FGResourceUsage::Sampled;
                    break;
                case FGResourceType::Buffer:
                    b.usage = FGResourceUsage::StorageRead;
                    break;
            }
            return b;
        }

        static FGCompiledResourceBinding infer_write_binding(const FGCompiledResource& res, const FGResourceHandle h) {
            FGCompiledResourceBinding b{};
            b.handle = h;
            switch (res.type) {
                case FGResourceType::Texture:
                case FGResourceType::ImportedTarget:
                    b.usage = FGResourceUsage::ColorAttachment;
                    break;
                case FGResourceType::Buffer:
                    b.usage = FGResourceUsage::StorageWrite;
                    break;
            }
            return b;
        }

        static bool try_resolve_dimensions(const FGTextureDesc& desc,
                                           uint32_t& out_width,
                                           uint32_t& out_height)
        {
            switch (desc.size_mode) {
                case FGSizeMode::Fixed:
                    out_width = desc.width;
                    out_height = desc.height;
                    return out_width > 0 && out_height > 0;
                case FGSizeMode::SwapchainRelative: {
                    auto& window = Application::get().get_window();
                    const uint32_t base_w = window.get_width();
                    const uint32_t base_h = window.get_height();
                    if (base_w == 0 || base_h == 0)
                        return false;

                    const float sx = (desc.scale_x > 0.0f) ? desc.scale_x : 1.0f;
                    const float sy = (desc.scale_y > 0.0f) ? desc.scale_y : 1.0f;

                    out_width = std::max(1u, static_cast<uint32_t>(std::round(static_cast<float>(base_w) * sx)));
                    out_height = std::max(1u, static_cast<uint32_t>(std::round(static_cast<float>(base_h) * sy)));
                    return true;
                }
                case FGSizeMode::MatchResource: {
                    // Unreachable: MatchResource cannot be resolved from a single desc - it needs
                    // every other resource's dimensions, so the caller skips this function entirely
                    // and resolve_matched_dimensions() handles it after the resource loop closes.
                    HN_CORE_ASSERT(false, "try_resolve_dimensions called for a MatchResource texture");
                    return false;
                }
            }

            return false;
        }

        // Second-pass resolver for FGSizeMode::MatchResource. Runs after every resource exists so
        // it does not depend on YAML declaration order, and so imported targets (whose dimensions
        // are only filled in while walking the resource list) are already resolved.
        static void resolve_matched_dimensions(
            std::vector<FGCompiledResource>& resources,
            const std::unordered_map<std::string, FGResourceHandle>& name_to_handle,
            FGCompileDiagnostics& out_diagnostics)
        {
            for (auto& res : resources) {
                if (res.type != FGResourceType::Texture)
                    continue;
                if (res.texture.size_mode != FGSizeMode::MatchResource)
                    continue;

                const auto it = name_to_handle.find(res.texture.match_resource);
                if (it == name_to_handle.end()) {
                    out_diagnostics.add_error(
                        "MatchSize references unknown resource '" + res.texture.match_resource + "'",
                        res.name);
                    continue;
                }

                const auto& src = resources[it->second];

                // Single level only - no chains, so this pass needs no topological sort or cycle
                // detection. Also catches a resource naming itself (which would alias res/src).
                if (src.type == FGResourceType::Texture &&
                    src.texture.size_mode == FGSizeMode::MatchResource) {
                    out_diagnostics.add_error(
                        "MatchSize target '" + res.texture.match_resource + "' is itself MatchSize (chaining is not supported)",
                        res.name);
                    continue;
                }

                if (src.resolved_width == 0 || src.resolved_height == 0) {
                    out_diagnostics.add_error(
                        "MatchSize target '" + res.texture.match_resource + "' has unresolved dimensions",
                        res.name);
                    continue;
                }

                const float sx = (res.texture.scale_x > 0.0f) ? res.texture.scale_x : 1.0f;
                const float sy = (res.texture.scale_y > 0.0f) ? res.texture.scale_y : 1.0f;

                res.resolved_width = std::max(1u,
                    static_cast<uint32_t>(std::round(static_cast<float>(src.resolved_width) * sx)));
                res.resolved_height = std::max(1u,
                    static_cast<uint32_t>(std::round(static_cast<float>(src.resolved_height) * sy)));
            }
        }

        static bool try_parse_clear_color(const YAML::Node& clear_node, glm::vec4& out_color) {
            if (!clear_node || !clear_node.IsMap())
                return false;

            auto parse_rgba = [&](const YAML::Node& n) -> bool {
                if (!n || !n.IsSequence() || n.size() != 4)
                    return false;

                try {
                    out_color = {
                        n[0].as<float>(),
                        n[1].as<float>(),
                        n[2].as<float>(),
                        n[3].as<float>()
                    };
                    return true;
                } catch (const YAML::BadConversion&) {
                    return false;
                }
            };

            // Preferred explicit key.
            if (parse_rgba(clear_node["color"]))
                return true;

            // Fallback: first RGBA-looking sequence under Clear map (e.g., sceneColor: [r,g,b,a]).
            for (const auto& kv : clear_node) {
                if (parse_rgba(kv.second))
                    return true;
            }

            return false;
        }

        static std::string_view storage_buffer_usage_label(const StorageBufferUsage usage) {
            switch (usage) {
            case StorageBufferUsage::Default:   return "Default";
            case StorageBufferUsage::Dynamic:   return "Dynamic";
            case StorageBufferUsage::Immutable: return "Immutable";
            case StorageBufferUsage::Readback:  return "Readback";
            }
            return "Unknown";
        }
    }

    bool FGCompileDiagnostics::has_errors() const {
        return std::ranges::any_of(entries, [](const FGDiagnostic& d) {
            return d.severity == FGDiagSeverity::Error;
        });
    }

    void FGCompileDiagnostics::add_error(std::string_view message, std::string_view scope) {
        FGDiagnostic d{};
        d.severity = FGDiagSeverity::Error;
        d.message = std::string(message);
        d.scope = std::string(scope);
        entries.emplace_back(std::move(d));
    }

    void FGCompileDiagnostics::add_warning(std::string_view message, std::string_view scope) {
        FGDiagnostic d{};
        d.severity = FGDiagSeverity::Warning;
        d.message = std::string(message);
        d.scope = std::string(scope);
        entries.emplace_back(std::move(d));
    }

    void FGCompileDiagnostics::add_info(std::string_view message, std::string_view scope) {
        FGDiagnostic d{};
        d.severity = FGDiagSeverity::Info;
        d.message = std::string(message);
        d.scope = std::string(scope);
        entries.emplace_back(std::move(d));
    }

    bool FrameGraphCompiled::valid() const {
        if (m_passes.empty() || m_resources.empty())
            return false;

        for (const auto& pass : m_passes) {
            if (!pass.executor)
                return false;
        }

        return true;
    }

    void FrameGraphCompiled::execute(const FGExecutionContext& execution_context) {
        HN_PROFILE_FUNCTION();

        if (!valid()) {
            HN_CORE_WARN("FrameGraphCompiled::execute called with invalid graph");
            return;
        }

        VulkanContext* vk_context = nullptr;
        const bool using_vulkan = (Renderer::get_api() == RendererAPI::API::vulkan);
        if (using_vulkan) {
            auto* base = Application::get().get_window().get_context();
            vk_context = dynamic_cast<VulkanContext*>(base);
            HN_CORE_ASSERT(vk_context, "FrameGraphCompiled::execute expected VulkanContext when Vulkan API is active");
        }

        static bool warned_non_graphics_fallback = false;

        const bool collect_timings = execution_context.collect_cpu_timings || execution_context.out_stats;
        FGExecutionStats* stats_out = execution_context.out_stats;

        if (stats_out) {
            stats_out->total_cpu_time_ms = 0.0;
            stats_out->pass_stats.clear();
            stats_out->pass_stats.reserve(m_passes.size());
        }

        const auto total_begin = std::chrono::high_resolution_clock::now();

        for (auto& pass : m_passes) {
            const std::string scope_name = (pass.name.empty() ? "<unnamed>" : pass.name) + " Pass";
            HN_PROFILE_SCOPE(scope_name.c_str());

            FGPassExecutionStat pass_stat{};
            pass_stat.pass_name = pass.name.empty() ? std::string("<unnamed>") : pass.name;

            const bool non_graphics_pass = (pass.queue_domain != FGQueueDomain::Graphics);

            if (non_graphics_pass && !warned_non_graphics_fallback) {
                HN_CORE_WARN("FrameGraph: non-graphics queue domains currently use a fallback execution path. "
                             "Passes still execute serially on the render thread; queue_domain is used for scheduling intent and timeline hooks.");
                warned_non_graphics_fallback = true;
            }

            glm::vec4 clear_color{};
            const bool has_clear_color = try_parse_clear_color(pass.clear_node, clear_color);
            if (has_clear_color) {
                RenderCommand::set_clear_color(clear_color);
            }

            const auto pass_begin = std::chrono::high_resolution_clock::now();

            if (!non_graphics_pass) {
                if (pass.targets_swapchain) {
                    Renderer::set_render_target(nullptr);
                } else {
                    if (!pass.target_framebuffer) {
                        HN_CORE_WARN("FrameGraphCompiled::execute skipping pass '{0}' - no target framebuffer is assigned yet",
                                     pass.name);

                        pass_stat.skipped = true;
                        if (stats_out)
                            stats_out->pass_stats.emplace_back(std::move(pass_stat));
                        continue;
                    }
                    Renderer::set_render_target(pass.target_framebuffer);
                }

                Renderer::begin_pass(pass.name.c_str());

                // For OpenGL this performs the actual attachment clear.
                // For Vulkan clear values are consumed by Begin*Pass commands,
                // and RenderCommand::clear() is currently a no-op.
                if (has_clear_color) {
                    RenderCommand::clear();
                }

                FrameGraphPassContext ctx(*this, pass, execution_context);
                pass.executor(ctx);

                Renderer::end_pass();
            } else {
                FrameGraphPassContext ctx(*this, pass, execution_context);
                pass.executor(ctx);
            }

            if (collect_timings) {
                const auto pass_end = std::chrono::high_resolution_clock::now();
                pass_stat.cpu_time_ms =
                    std::chrono::duration<double, std::milli>(pass_end - pass_begin).count();
            }

            if (execution_context.log_pass_execution) {
                HN_CORE_INFO("[FrameGraph] Pass '{0}' executed in {1:.3f} ms",
                             pass_stat.pass_name,
                             pass_stat.cpu_time_ms);
            }

            if (stats_out)
                stats_out->pass_stats.emplace_back(std::move(pass_stat));
        }

        if (collect_timings) {
            const auto total_end = std::chrono::high_resolution_clock::now();
            const double total_ms =
                std::chrono::duration<double, std::milli>(total_end - total_begin).count();

            if (stats_out)
                stats_out->total_cpu_time_ms = total_ms;

            if (execution_context.log_pass_execution) {
                HN_CORE_INFO("[FrameGraph] Total execution CPU time: {0:.3f} ms", total_ms);
            }
        }
    }

    FGResourceHandle FrameGraphCompiled::find_resource_handle(const std::string& name) const {
        const auto it = m_resource_name_to_handle.find(name);
        if (it == m_resource_name_to_handle.end())
            return k_invalid_resource;
        return it->second;
    }

    std::string FrameGraphCompiled::debug_dump() const {
        std::ostringstream oss;

        oss << "FrameGraphCompiled Dump\n";
        oss << "Framebuffer allocations: logical=" << m_logical_framebuffer_allocations
            << " physical=" << m_physical_framebuffer_allocations;
        if (m_logical_framebuffer_allocations > 0) {
            const double savings =
                100.0 * (1.0 - (static_cast<double>(m_physical_framebuffer_allocations) /
                                 static_cast<double>(m_logical_framebuffer_allocations)));
            oss << " savings=" << savings << "%";
        }
        oss << "\n";

        oss << "Resources (" << m_resources.size() << "):\n";
        for (FGResourceHandle h = 0; h < m_resources.size(); ++h) {
            const auto& r = m_resources[h];
            oss << "  [" << h << "] " << r.name << " | ";

            if (r.type == FGResourceType::Texture) {
                oss << "Texture " << r.resolved_width << "x" << r.resolved_height
                    << " samples=" << r.texture.samples;
            } else if (r.type == FGResourceType::Buffer) {
                oss << "Buffer size=" << r.buffer.size
                    << " usage=" << storage_buffer_usage_label(r.buffer.usage);
            } else {
                oss << "ImportedTarget kind="
                    << (r.imported_kind == FGImportedTargetKind::Swapchain ? "Swapchain" : "ExternalFramebuffer");
            }

            oss << " firstUse=";
            if (r.first_use == k_invalid_pass) oss << "-"; else oss << r.first_use;
            oss << " lastUse=";
            if (r.last_use == k_invalid_pass) oss << "-"; else oss << r.last_use;
            if (r.physical_allocation == k_invalid_physical) {
                oss << " phys=-";
            } else {
                oss << " phys=" << r.physical_allocation;
            }
            oss << " hasFB=" << (r.framebuffer ? "yes" : "no");
            oss << "\n";
        }

        oss << "Passes (" << m_passes.size() << "):\n";
        for (FGPassHandle i = 0; i < m_passes.size(); ++i) {
            const auto& p = m_passes[i];
            oss << "  [" << i << "] " << (p.name.empty() ? "<unnamed>" : p.name)
                << " exec='" << p.executor_id << "'"
                << " queue=" << queue_domain_label(p.queue_domain)
                << " target=" << (p.targets_swapchain ? "Swapchain" : (p.target_framebuffer ? "Framebuffer" : "None"));

            if (p.physical_allocation != k_invalid_physical) {
                oss << " phys=" << p.physical_allocation;
            }

            oss
                << "\n";

            oss << "      Reads: ";
            if (p.reads.empty()) {
                oss << "(none)";
            } else {
                for (size_t j = 0; j < p.reads.size(); ++j) {
                    const auto h = p.reads[j];
                    if (h < m_resources.size())
                        oss << m_resources[h].name;
                    else
                        oss << "<invalid:" << h << ">";
                    if (j + 1 < p.reads.size()) oss << ", ";
                }
            }
            oss << "\n";

            oss << "      Writes: ";
            if (p.writes.empty()) {
                oss << "(none)";
            } else {
                for (size_t j = 0; j < p.writes.size(); ++j) {
                    const auto h = p.writes[j];
                    if (h < m_resources.size())
                        oss << m_resources[h].name;
                    else
                        oss << "<invalid:" << h << ">";
                    if (j + 1 < p.writes.size()) oss << ", ";
                }
            }
            oss << "\n";

            if (!p.read_bindings.empty()) {
                oss << "      ReadBindings: ";
                for (size_t j = 0; j < p.read_bindings.size(); ++j) {
                    const auto& b = p.read_bindings[j];
                    if (b.handle < m_resources.size())
                        oss << m_resources[b.handle].name;
                    else
                        oss << "<invalid:" << b.handle << ">";
                    oss << "(" << resource_usage_label(b.usage) << ")";
                    if (j + 1 < p.read_bindings.size()) oss << ", ";
                }
                oss << "\n";
            }

            if (!p.write_bindings.empty()) {
                oss << "      WriteBindings: ";
                for (size_t j = 0; j < p.write_bindings.size(); ++j) {
                    const auto& b = p.write_bindings[j];
                    if (b.handle < m_resources.size())
                        oss << m_resources[b.handle].name;
                    else
                        oss << "<invalid:" << b.handle << ">";
                    oss << "(" << resource_usage_label(b.usage) << ")";
                    if (j + 1 < p.write_bindings.size()) oss << ", ";
                }
                oss << "\n";
            }
        }

        return oss.str();
    }

    void FrameGraphCompiled::log_debug_dump(std::string_view context_label) const {
        HN_CORE_INFO("[{0}]\n{1}", context_label, debug_dump());
    }

    FrameGraphPassContext::
    FrameGraphPassContext(FrameGraphCompiled& graph, FGCompiledPass& pass, const FGExecutionContext& execution_context) {
        m_graph = &graph;
        m_pass = &pass;
        m_frame_index = execution_context.frame_index;
        m_exec_context = &execution_context;

        // Grab the live command buffer from the Vulkan context (valid during execute()).
        if (Renderer::get_api() == RendererAPI::API::vulkan) {
            auto* base = Application::get().get_window().get_context();
            if (auto* vk = dynamic_cast<VulkanContext*>(base))
                m_cmd = vk->get_recording_cmd();
        }
        HN_CORE_ASSERT(m_cmd != VK_NULL_HANDLE, "FrameGraphPassContext: no live recording cmd — was begin_frame_recording() called?");
    }

    const std::string& FrameGraphPassContext::pass_name() const {
        HN_CORE_ASSERT(m_pass, "FrameGraphPassContext::pass_name: null pass");
        return m_pass->name;
    }

    uint32_t FrameGraphPassContext::frame_index() const {
        return m_frame_index;
    }

    FGQueueDomain FrameGraphPassContext::queue_domain() const {
        HN_CORE_ASSERT(m_pass, "FrameGraphPassContext::queue_domain: null pass");
        return m_pass->queue_domain;
    }

    const YAML::Node& FrameGraphPassContext::params() const {
        HN_CORE_ASSERT(m_pass, "FrameGraphPassContext::params: null pass");
        return m_pass->params_node;
    }

    const YAML::Node& FrameGraphPassContext::clear() const {
        HN_CORE_ASSERT(m_pass, "FrameGraphPassContext::clear: null pass");
        return m_pass->clear_node;
    }

    Ref<Framebuffer> FrameGraphPassContext::get_input_framebuffer(const std::string& resource_name) const {
        HN_CORE_ASSERT(m_graph, "FrameGraphPassContext::get_input_framebuffer: null graph");
        HN_CORE_ASSERT(m_pass, "FrameGraphPassContext::get_input_framebuffer: null pass");

        const FGResourceHandle h = m_graph->find_resource_handle(resource_name);
        if (h == k_invalid_resource || h >= m_graph->m_resources.size())
            return nullptr;

        if (std::find(m_pass->reads.begin(), m_pass->reads.end(), h) == m_pass->reads.end()) {
            HN_CORE_WARN("FrameGraphPassContext::get_input_framebuffer: resource '{0}' is not listed as input for pass '{1}'",
                         resource_name, m_pass->name);
        }

        return m_graph->m_resources[h].framebuffer;
    }

    Ref<Framebuffer> FrameGraphPassContext::get_output_framebuffer(const std::string& resource_name) const {
        HN_CORE_ASSERT(m_graph, "FrameGraphPassContext::get_output_framebuffer: null graph");
        HN_CORE_ASSERT(m_pass, "FrameGraphPassContext::get_output_framebuffer: null pass");

        const FGResourceHandle h = m_graph->find_resource_handle(resource_name);
        if (h == k_invalid_resource || h >= m_graph->m_resources.size())
            return nullptr;

        if (std::find(m_pass->writes.begin(), m_pass->writes.end(), h) == m_pass->writes.end()) {
            HN_CORE_WARN("FrameGraphPassContext::get_output_framebuffer: resource '{0}' is not listed as output for pass '{1}'",
                         resource_name, m_pass->name);
        }

        return m_graph->m_resources[h].framebuffer;
    }

    Ref<Framebuffer> FrameGraphPassContext::get_pass_target_framebuffer() const {
        HN_CORE_ASSERT(m_pass, "FrameGraphPassContext::get_pass_target_framebuffer: null pass");
        return m_pass->target_framebuffer;
    }

    uint32_t FrameGraphPassContext::get_resource_attachment_index(const std::string& resource_name) const {
        HN_CORE_ASSERT(m_graph, "FrameGraphPassContext::get_resource_attachment_index: null graph");

        const FGResourceHandle h = m_graph->find_resource_handle(resource_name);
        if (h == k_invalid_resource || h >= m_graph->m_resources.size())
            return k_invalid_attachment;

        return m_graph->m_resources[h].attachment_index;
    }

    Ref<StorageBuffer> FrameGraphPassContext::get_buffer(const std::string& resource_name) const {
        HN_CORE_ASSERT(m_graph, "FrameGraphPassContext::get_buffer: null graph");
        HN_CORE_ASSERT(m_pass, "FrameGraphPassContext::get_buffer: null pass");

        const FGResourceHandle h = m_graph->find_resource_handle(resource_name);
        if (h == k_invalid_resource || h >= m_graph->m_resources.size())
            return nullptr;

        const auto& res = m_graph->m_resources[h];
        if (res.type != FGResourceType::Buffer) {
            HN_CORE_WARN("FrameGraphPassContext::get_buffer: resource '{0}' is not a Buffer", resource_name);
            return nullptr;
        }

        if (!res.storage_buffer) {
            HN_CORE_WARN("FrameGraphPassContext::get_buffer: buffer resource '{0}' has no runtime allocation", resource_name);
            return nullptr;
        }

        return res.storage_buffer;
    }

    Ref<StorageBuffer> FrameGraphPassContext::get_input_buffer(const std::string& resource_name) const {
        HN_CORE_ASSERT(m_graph, "FrameGraphPassContext::get_input_buffer: null graph");
        HN_CORE_ASSERT(m_pass, "FrameGraphPassContext::get_input_buffer: null pass");

        const FGResourceHandle h = m_graph->find_resource_handle(resource_name);
        if (h == k_invalid_resource || h >= m_graph->m_resources.size())
            return nullptr;

        if (std::find(m_pass->reads.begin(), m_pass->reads.end(), h) == m_pass->reads.end()) {
            HN_CORE_WARN("FrameGraphPassContext::get_input_buffer: resource '{0}' is not listed as input for pass '{1}'",
                         resource_name,
                         m_pass->name);
        }

        return get_buffer(resource_name);
    }

    Ref<StorageBuffer> FrameGraphPassContext::get_output_buffer(const std::string& resource_name) const {
        HN_CORE_ASSERT(m_graph, "FrameGraphPassContext::get_output_buffer: null graph");
        HN_CORE_ASSERT(m_pass, "FrameGraphPassContext::get_output_buffer: null pass");

        const FGResourceHandle h = m_graph->find_resource_handle(resource_name);
        if (h == k_invalid_resource || h >= m_graph->m_resources.size())
            return nullptr;

        if (std::find(m_pass->writes.begin(), m_pass->writes.end(), h) == m_pass->writes.end()) {
            HN_CORE_WARN("FrameGraphPassContext::get_output_buffer: resource '{0}' is not listed as output for pass '{1}'",
                         resource_name,
                         m_pass->name);
        }

        return get_buffer(resource_name);
    }

    bool FrameGraphPassContext::submit_vulkan_compute(const FGVulkanRecordCommands& record) const {
        HN_CORE_ASSERT(m_pass, "FrameGraphPassContext::submit_vulkan_compute: null pass");

        if (!record) {
            HN_CORE_WARN("FrameGraphPassContext::submit_vulkan_compute called with empty record callback (pass '{0}')",
                         m_pass->name);
            return false;
        }

        auto* base = Application::get().get_window().get_context();
        auto* vk_context = dynamic_cast<VulkanContext*>(base);
        if (!vk_context) {
            HN_CORE_WARN("FrameGraphPassContext::submit_vulkan_compute requires VulkanContext (pass '{0}')",
                         m_pass->name);
            return false;
        }

        const std::string label_name = m_pass->name;
        return vk_context->submit_one_time_compute([&](VkCommandBuffer cmd) {
            vk_context->cmd_begin_debug_label(cmd, label_name.c_str(), 0.2f, 1.0f, 0.6f);
            record(cmd);
            vk_context->cmd_end_debug_label(cmd);
        });
    }

    bool FrameGraphPassContext::submit_vulkan_transfer(const FGVulkanRecordCommands& record) const {
        HN_CORE_ASSERT(m_pass, "FrameGraphPassContext::submit_vulkan_transfer: null pass");

        if (!record) {
            HN_CORE_WARN("FrameGraphPassContext::submit_vulkan_transfer called with empty record callback (pass '{0}')",
                         m_pass->name);
            return false;
        }

        auto* base = Application::get().get_window().get_context();
        auto* vk_context = dynamic_cast<VulkanContext*>(base);
        if (!vk_context) {
            HN_CORE_WARN("FrameGraphPassContext::submit_vulkan_transfer requires VulkanContext (pass '{0}')",
                         m_pass->name);
            return false;
        }

        return vk_context->submit_one_time_transfer(record);
    }

    bool FrameGraphPassContext::submit_vulkan_graphics_raw(const FGVulkanRecordCommands& record) const {
        HN_CORE_ASSERT(m_pass, "FrameGraphPassContext::submit_vulkan_graphics_raw: null pass");

        if (!record) {
            HN_CORE_WARN("FrameGraphPassContext::submit_vulkan_graphics_raw called with empty record callback (pass '{0}')",
                         m_pass->name);
            return false;
        }

        auto* base = Application::get().get_window().get_context();
        auto* vk_context = dynamic_cast<VulkanContext*>(base);
        if (!vk_context) {
            HN_CORE_WARN("FrameGraphPassContext::submit_vulkan_graphics_raw requires VulkanContext (pass '{0}')",
                         m_pass->name);
            return false;
        }

        // Record directly into the live command buffer — no separate submit or fence wait.
        HN_CORE_ASSERT(m_cmd != VK_NULL_HANDLE, "submit_vulkan_graphics_raw: no live recording cmd");
        vk_context->cmd_begin_debug_label(m_cmd, m_pass->name.c_str(), 1.0f, 0.6f, 0.1f);
        record(m_cmd);
        vk_context->cmd_end_debug_label(m_cmd);
        return true;
    }

    static VulkanFramebuffer* resolve_vulkan_framebuffer(FrameGraphCompiled* graph, const std::string& name) {
        if (!graph)
            return nullptr;
        const FGResourceHandle h = graph->find_resource_handle(name);
        const auto& resources = graph->resources();
        if (h == k_invalid_resource || h >= resources.size())
            return nullptr;
        const auto& res = resources[h];
        if (!res.framebuffer)
            return nullptr;
        return dynamic_cast<VulkanFramebuffer*>(res.framebuffer.get());
    }

    VkFramebuffer FrameGraphPassContext::get_resource_layer_framebuffer(const std::string& name, uint32_t layer) const {
        auto* vkfb = resolve_vulkan_framebuffer(m_graph, name);
        HN_CORE_ASSERT(vkfb, "FrameGraphPassContext::get_resource_layer_framebuffer: resource not found or not VulkanFramebuffer");
        return vkfb->get_layer_framebuffer(layer);
    }

    VkRenderPass FrameGraphPassContext::get_resource_render_pass(const std::string& name) const {
        auto* vkfb = resolve_vulkan_framebuffer(m_graph, name);
        HN_CORE_ASSERT(vkfb, "FrameGraphPassContext::get_resource_render_pass: resource not found or not VulkanFramebuffer");
        return vkfb->get_render_pass();
    }

    VkImageView FrameGraphPassContext::get_resource_cube_array_view(const std::string& name) const {
        auto* vkfb = resolve_vulkan_framebuffer(m_graph, name);
        HN_CORE_ASSERT(vkfb, "FrameGraphPassContext::get_resource_cube_array_view: resource not found or not VulkanFramebuffer");
        return vkfb->get_cube_array_view();
    }

    VkImageView FrameGraphPassContext::get_resource_depth_sampler_image_view(const std::string& name) const {
        auto* vkfb = resolve_vulkan_framebuffer(m_graph, name);
        HN_CORE_ASSERT(vkfb, "FrameGraphPassContext::get_resource_depth_sampler_image_view: resource not found or not VulkanFramebuffer");
        return vkfb->get_depth_sampler_image_view();
    }

    VkSampler FrameGraphPassContext::get_resource_depth_comparison_sampler(const std::string& name) const {
        auto* vkfb = resolve_vulkan_framebuffer(m_graph, name);
        HN_CORE_ASSERT(vkfb, "FrameGraphPassContext::get_resource_depth_comparison_sampler: resource not found or not VulkanFramebuffer");
        return vkfb->get_depth_comparison_sampler();
    }

    VkImage FrameGraphPassContext::get_resource_vk_image(const std::string& name) const {
        auto* vkfb = resolve_vulkan_framebuffer(m_graph, name);
        HN_CORE_ASSERT(vkfb, "FrameGraphPassContext::get_resource_vk_image: resource not found or not VulkanFramebuffer");
        return vkfb->get_depth_image();
    }

    namespace {
        VkImageLayout layout_for_view_kind(FGViewKind kind) {
            switch (kind) {
                case FGViewKind::Color2D:      return VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
                case FGViewKind::DepthSampler:
                case FGViewKind::CubeArray:
                case FGViewKind::Depth:        return VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
            }
            return VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        }

        VkImageViewCreateInfo view_ci_for(const VulkanFramebuffer& fb, FGViewKind kind, uint32_t attachment) {
            switch (kind) {
                case FGViewKind::Color2D:      return fb.get_color_view_create_info(attachment);
                case FGViewKind::DepthSampler: return fb.get_depth_sampler_view_create_info();
                case FGViewKind::CubeArray:    return fb.get_cube_array_view_create_info();
                case FGViewKind::Depth:        return fb.get_depth_view_create_info();
            }
            return fb.get_color_view_create_info(attachment);
        }
    } // namespace

    void FrameGraphPassContext::bind_heap_pipeline(const Pipeline& pipeline,
                                                   std::initializer_list<std::string_view> hand_written_bindings) {
        HN_PROFILE_FUNCTION();
        HN_CORE_ASSERT(m_graph && m_pass, "bind_heap_pipeline: null graph/pass");

        if (!pipeline.is_heap_mode()) {
            HN_CORE_ERROR("bind_heap_pipeline: pipeline for pass '{0}' is not heap-mode; skipping descriptor automation",
                          m_pass->name);
            return;
        }

        auto* base = Application::get().get_window().get_context();
        auto* vk = dynamic_cast<VulkanContext*>(base);
        HN_CORE_ASSERT(vk, "bind_heap_pipeline: requires VulkanContext");
        VulkanDescriptorHeap* heap = vk->get_backend()->get_descriptor_heap();
        HN_CORE_ASSERT(heap, "bind_heap_pipeline: descriptor heap is null");

        const ReflectedShader& refl = pipeline.get_spec().reflection;

        // --- Build the plan once and cache it on the pass. ---
        if (!m_pass->descriptor_plan)
            m_pass->descriptor_plan = std::make_shared<PassDescriptorPlan>();
        PassDescriptorPlan& plan = *m_pass->descriptor_plan;

        if (!plan.built) {
            const std::vector<uint32_t> offsets = compute_block_offsets(refl, *heap);
            uint32_t block_total = 0;

            for (size_t i = 0; i < refl.bindings.size(); ++i) {
                const ReflectedBinding& b = refl.bindings[i];
                if (b.set == 0) continue;                           // CONSTANT_OFFSET persistent region
                if (b.type == VK_DESCRIPTOR_TYPE_SAMPLER) continue; // baked static sampler, sampler heap

                // Match the shader identifier to a declared read binding by FG resource name.
                const std::string wanted_shader = b.name;
                FGResourceHandle resolved = k_invalid_resource;
                FGViewKind  view_kind = FGViewKind::Color2D;
                uint32_t    attachment = k_invalid_attachment;

                for (const auto& rb : m_pass->read_bindings) {
                    if (rb.handle >= m_graph->m_resources.size())
                        continue;
                    const std::string& res_name = m_graph->m_resources[rb.handle].name;
                    const std::string rb_shader = rb.shader_name.empty()
                        ? ("u_" + res_name) : rb.shader_name;
                    if (rb_shader == wanted_shader) {
                        resolved   = rb.handle;
                        view_kind  = rb.view_kind;
                        attachment = rb.attachment;
                        break;
                    }
                }

                const bool hand_written = std::find(hand_written_bindings.begin(), hand_written_bindings.end(),
                                                    std::string_view(wanted_shader)) != hand_written_bindings.end();
                if (resolved == k_invalid_resource && !hand_written && !plan.diagnostics_emitted) {
                    HN_CORE_ERROR("bind_heap_pipeline: pass '{0}' shader samples '{1}' (set {2}, binding {3}) "
                                  "but no declared read binding matches; descriptor will be undefined",
                                  m_pass->name, b.name, b.set, b.binding);
                }

                // Resolve which attachment a Color2D view actually reads. An explicit
                // `Attachment:` in this pass's ReadBindings always wins; otherwise fall back to
                // the resource's own attachment_index — set once, correctly, when it was compiled
                // as one output of a multi-Writes: pass (e.g. vectorTexture/vectorEntityTexture
                // both come out of VectorDraw's single framebuffer). Silently defaulting to 0 here
                // used to mean "forgot Attachment:" and "meant attachment 0" were indistinguishable
                // — that cost a very long debugging session tracking vector-icon entity-id picking
                // down to vectorEntityTexture's read silently resolving to vectorTexture's own
                // image instead. A resource with no single known attachment (a raw multi-attachment
                // container like gBuffer) and no explicit override is a genuine ambiguity: fail
                // loudly instead of guessing 0.
                //
                // Only Texture/ImportedTarget resources are actually resolved through
                // view_ci_for() below and need an attachment index at all. Buffer reads (e.g.
                // ssaoKernel's uniform binding) leave ReadBindings' ViewKind unset — which
                // defaults to Color2D since buffers have no view kind of their own — and
                // ImportedTexture wraps a single standalone Texture2D with no framebuffer/
                // attachment concept, read via get_vk_image_view_ci() directly. Neither is
                // ambiguous; gating on resource type (rather than excluding each non-attachment
                // type one at a time) keeps this correct as new resource kinds are added.
                const FGResourceType resolved_type = resolved != k_invalid_resource
                    ? m_graph->m_resources[resolved].type : FGResourceType::Buffer;
                const bool is_attachment_backed = resolved_type == FGResourceType::Texture ||
                                                   resolved_type == FGResourceType::ImportedTarget;
                if (resolved != k_invalid_resource && view_kind == FGViewKind::Color2D && is_attachment_backed) {
                    if (attachment == k_invalid_attachment)
                        attachment = m_graph->m_resources[resolved].attachment_index;

                    HN_CORE_ASSERT(attachment != k_invalid_attachment,
                        "bind_heap_pipeline: pass '{0}' shader binding '{1}' reads resource '{2}' via a "
                        "Color2D view, but neither this ReadBindings entry nor the resource itself "
                        "specifies which attachment to use — add 'Attachment: N' to this pass's "
                        "ReadBindings entry for '{2}'",
                        m_pass->name, wanted_shader, m_graph->m_resources[resolved].name);
                }

                PassDescriptorPlanEntry e{};
                e.set          = b.set;
                e.binding      = b.binding;
                e.type         = b.type;
                e.count        = (b.count == 0 ? 1u : b.count);
                e.block_offset = offsets[i];
                e.resource     = resolved;
                e.view_kind    = view_kind;
                e.attachment   = attachment;
                e.is_buffer    = (b.type == VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER ||
                                  b.type == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER);
                plan.entries.push_back(e);

                const uint32_t stride = heap->descriptor_stride(b.type);
                block_total = std::max(block_total, e.block_offset + e.count * stride);
            }

            // Warn for declared reads the shader never samples (first execute only).
            if (!plan.diagnostics_emitted) {
                for (const auto& rb : m_pass->read_bindings) {
                    if (rb.handle >= m_graph->m_resources.size())
                        continue;
                    const std::string& res_name = m_graph->m_resources[rb.handle].name;
                    const std::string rb_shader = rb.shader_name.empty() ? ("u_" + res_name) : rb.shader_name;
                    bool sampled = false;
                    for (const auto& b : refl.bindings) {
                        if (b.set == 0 || b.type == VK_DESCRIPTOR_TYPE_SAMPLER) continue;
                        if (b.name == rb_shader) { sampled = true; break; }
                    }
                    if (!sampled) {
                        HN_CORE_WARN("bind_heap_pipeline: pass '{0}' declares read '{1}' ({2}) the shader never samples",
                                     m_pass->name, res_name, rb_shader);
                    }
                }
            }

            plan.resource_block_total_bytes = block_total;
            plan.diagnostics_emitted = true;
            plan.built = true;
        }

        HN_GPU_SCOPE(m_cmd, "FG: Heap Bind");

        // Re-bind the descriptor heaps for this pass. Per VK_EXT_descriptor_heap, "setting
        // descriptor set or descriptor buffer state will immediately invalidate all descriptor
        // heaps" — and every legacy (layout-mode) pass between frame start and here calls
        // vkCmdBindDescriptorSets, which leaves the once-per-frame heap binding undefined. Without
        // this rebind, heap descriptor reads in this pass resolve against an unbound heap and
        // return zeros.
        heap->bind(m_cmd); // TODO: Properly fix this (eliminate non-heap pipelines)

        // --- Per-frame: allocate the transient block, write descriptors, push the base. ---
        if (plan.entries.empty()) {
            PassPushData pd{};
            heap->push_pass_data(m_cmd, &pd, sizeof(pd));
            m_last_pass_alloc = {};
            return;
        }

        // The block start must satisfy the strictest per-binding alignment so each entry's
        // absolute offset (block.offset + block_offset) stays aligned.
        uint32_t block_align = 1;
        for (const auto& e : plan.entries)
            block_align = std::max(block_align, heap->descriptor_alignment(e.type));

        const VulkanDescriptorHeap::Allocation block =
            heap->allocate_transient_bytes(plan.resource_block_total_bytes, block_align);
        m_last_pass_alloc = { block.offset, block.size, block.stride };

        for (const auto& e : plan.entries) {
            if (e.resource == k_invalid_resource)
                continue; // unmatched — diagnostic already emitted; leave slot undefined

            HN_CORE_ASSERT(e.count == 1,
                           "bind_heap_pipeline: array descriptor bindings not supported yet (pass '{0}', binding {1})",
                           m_pass->name, e.binding);

            const auto& res = m_graph->m_resources[e.resource];
            const uint32_t stride = heap->descriptor_stride(e.type);

            // Write a single descriptor at the exact byte the pipeline mapping expects.
            VulkanDescriptorHeap::Allocation sub{ block.offset + e.block_offset, stride, stride };

            if (e.is_buffer) {
                auto* sb = dynamic_cast<VulkanStorageBuffer*>(res.storage_buffer.get());
                HN_CORE_ASSERT(sb, "bind_heap_pipeline: pass '{0}' buffer resource '{1}' is not a VulkanStorageBuffer",
                               m_pass->name, res.name);
                heap->write_buffer(sub, 0, sb->device_address(), sb->get_size(), e.type, res.name.c_str(),
                                    m_pass->name.c_str());
            } else {
                VkImageViewCreateInfo ci{};
                VkImageLayout layout;
                if (res.imported_texture) {
                    auto* tex = static_cast<VulkanTexture2D*>(res.imported_texture.get());
                    ci = tex->get_vk_image_view_ci();
                    layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
                } else {
                    auto* fb = dynamic_cast<VulkanFramebuffer*>(res.framebuffer.get());
                    HN_CORE_ASSERT(fb, "bind_heap_pipeline: pass '{0}' image resource '{1}' is not a VulkanFramebuffer",
                                   m_pass->name, res.name);
                    ci = view_ci_for(*fb, e.view_kind, e.attachment);
                    layout = layout_for_view_kind(e.view_kind);
                }
                heap->write_image(sub, 0, ci, layout, e.type, res.name.c_str(), m_pass->name.c_str());

            }
        }

#if defined(HN_ENABLE_ASSERTS)
        // Safety net for VK_EXT_descriptor_heap's lack of driver validation: confirm every entry
        // this pass just wrote still holds the type its own reflected mapping expects. Catches two
        // plan.entries computing the same block_offset (a compute_block_offsets bug) — the second
        // write silently clobbers the first, in both GPU memory and this shadow table.
        for (const auto& e : plan.entries) {
            if (e.resource == k_invalid_resource)
                continue; // unmatched — already diagnosed when the plan was built
            heap->debug_verify(block.offset + e.block_offset, e.type, m_pass->name.c_str());
        }
#endif

        PassPushData pd{};
        pd.resource_heap_base = block.offset;
        heap->push_pass_data(m_cmd, &pd, sizeof(pd));
    }

    uint32_t FrameGraphPassContext::get_pass_binding_block_offset(uint32_t set, uint32_t binding) const {
        HN_CORE_ASSERT(m_pass && m_pass->descriptor_plan && m_pass->descriptor_plan->built,
            "get_pass_binding_block_offset: call after bind_heap_pipeline() this pass");
        for (const auto& e : m_pass->descriptor_plan->entries) {
            if (e.set == set && e.binding == binding)
                return e.block_offset;
        }
        HN_CORE_ASSERT(false, "get_pass_binding_block_offset: pass '{0}' has no reflected binding at set={1}, binding={2}",
                       m_pass->name, set, binding);
        return 0;
    }

    void* FrameGraphPassContext::user_context() const {
        return m_exec_context ? m_exec_context->user_context : nullptr;
    }

    std::shared_ptr<FrameGraphCompiled> FrameGraphCompiler::compile(const FGGraphDesc& desc,
        FGCompileDiagnostics& out_diagnostics,
        const FGCompileOptions* options) {
        auto compiled = std::make_shared<FrameGraphCompiled>();

        if (desc.resources.empty()) {
            out_diagnostics.add_error("Frame graph has no resources");
            return nullptr;
        }

        if (desc.passes.empty()) {
            out_diagnostics.add_error("Frame graph has no passes");
            return nullptr;
        }

        compiled->m_resources.reserve(desc.resources.size());
        for (const auto& res_desc : desc.resources) {
            if (res_desc.name.empty()) {
                out_diagnostics.add_error("Encountered resource with empty name");
                continue;
            }

            if (compiled->m_resource_name_to_handle.find(res_desc.name) != compiled->m_resource_name_to_handle.end()) {
                out_diagnostics.add_error("Duplicate resource name", res_desc.name);
                continue;
            }

            FGCompiledResource res{};
            res.name = res_desc.name;
            res.type = res_desc.type;
            res.texture = res_desc.texture;
            res.buffer = res_desc.buffer;
            res.imported_kind = res_desc.imported_kind;

            if (res.type == FGResourceType::Texture) {
                // MatchResource is deliberately skipped here: it needs another resource's resolved
                // dimensions, and that resource may be declared later in the YAML (or be an imported
                // target still being filled in by this very loop). resolve_matched_dimensions()
                // handles it once the loop closes, so sizing never depends on declaration order.
                if (res.texture.size_mode != FGSizeMode::MatchResource) {
                    uint32_t rw = 0, rh = 0;
                    if (!try_resolve_dimensions(res.texture, rw, rh)) {
                        out_diagnostics.add_error("Failed to resolve texture dimensions for resource", res.name);
                    } else {
                        res.resolved_width = rw;
                        res.resolved_height = rh;
                    }
                }
                res.attachment_index = k_invalid_attachment;
            } else if (res.type == FGResourceType::Buffer) {
                if (res.buffer.size == 0) {
                    out_diagnostics.add_error("Buffer resource has zero size", res.name);
                }
            } else if (res.type == FGResourceType::ImportedTarget) {
                if (res.imported_kind == FGImportedTargetKind::ExternalFramebuffer) {
                    if (!options) {
                        out_diagnostics.add_error("External framebuffer resource requires compile options binding map", res.name);
                    } else {
                        const auto it = options->external_framebuffers.find(res.name);
                        if (it == options->external_framebuffers.end() || !it->second) {
                            out_diagnostics.add_error("No external framebuffer binding provided for imported target", res.name);
                        } else {
                            res.framebuffer = it->second;

                            const auto& spec = it->second->get_specification();
                            res.resolved_width = spec.width;
                            res.resolved_height = spec.height;
                        }
                    }
                }
            } else if (res.type == FGResourceType::ImportedTexture) {
                if (!options) {
                    out_diagnostics.add_error("Imported texture resource requires compile options binding map", res.name);
                } else {
                    const auto it = options->imported_textures.find(res.name);
                    if (it == options->imported_textures.end() || !it->second) {
                        out_diagnostics.add_error("No imported texture binding provided for imported target", res.name);
                    } else {
                        res.imported_texture = it->second;
                        res.resolved_width = res.imported_texture->get_width();
                        res.resolved_height = res.imported_texture->get_height();
                    }
                }
            }

            const auto handle = static_cast<FGResourceHandle>(compiled->m_resources.size());
            compiled->m_resource_name_to_handle.emplace(res.name, handle);
            compiled->m_resources.emplace_back(std::move(res));
        }

        // Every resource now exists and every non-MatchResource size is known, so the deferred
        // MatchResource sizes can be filled in.
        resolve_matched_dimensions(compiled->m_resources, compiled->m_resource_name_to_handle, out_diagnostics);

        compiled->m_passes.reserve(desc.passes.size());
        for (const auto& pass_desc : desc.passes) {
            FGCompiledPass pass{};
            pass.name = pass_desc.name;
            pass.executor_id = pass_desc.executor_id;
            pass.queue_domain = pass_desc.queue_domain;
            pass.clear_node = pass_desc.clear_node;
            pass.params_node = pass_desc.params_node;

            if (pass_desc.name.empty()) {
                out_diagnostics.add_error("Encountered pass with empty name");
            }

            if (pass_desc.executor_id.empty()) {
                out_diagnostics.add_error("Pass has empty executor_id", pass_desc.name);
            } else {
                pass.executor = FrameGraphRegistry::get().find_executor(pass_desc.executor_id);
                if (!pass.executor) {
                    out_diagnostics.add_error("No executor is registered for pass executor_id", pass_desc.executor_id);
                }
            }

            for (const auto& input_name : pass_desc.reads) {
                const FGResourceHandle h = compiled->find_resource_handle(input_name);
                if (h == k_invalid_resource) {
                    out_diagnostics.add_error("Pass input resource not found", input_name);
                    continue;
                }
                pass.reads.push_back(h);
            }

            for (const auto& output_name : pass_desc.writes) {
                const FGResourceHandle h = compiled->find_resource_handle(output_name);
                if (h == k_invalid_resource) {
                    out_diagnostics.add_error("Pass output resource not found", output_name);
                    continue;
                }
                pass.writes.push_back(h);
            }

            // Resolve explicit usage bindings when present; otherwise infer from legacy Reads/Writes.
            if (!pass_desc.read_bindings.empty()) {
                for (const auto& b : pass_desc.read_bindings) {
                    const FGResourceHandle h = compiled->find_resource_handle(b.resource_name);
                    if (h == k_invalid_resource) {
                        out_diagnostics.add_error("Pass ReadBindings resource not found", b.resource_name);
                        continue;
                    }

                    if (std::find(pass.reads.begin(), pass.reads.end(), h) == pass.reads.end()) {
                        out_diagnostics.add_error("Pass ReadBindings references resource not declared in Reads", b.resource_name);
                        continue;
                    }

                    FGCompiledResourceBinding cb{ h, b.usage };
                    cb.shader_name = b.shader_name;
                    cb.attachment  = b.attachment;
                    cb.view_kind   = b.view_kind;
                    pass.read_bindings.push_back(std::move(cb));
                }
            } else {
                for (const auto h : pass.reads) {
                    if (h >= compiled->m_resources.size())
                        continue;
                    pass.read_bindings.push_back(infer_read_binding(compiled->m_resources[h], h));
                }
            }

            if (!pass_desc.write_bindings.empty()) {
                for (const auto& b : pass_desc.write_bindings) {
                    const FGResourceHandle h = compiled->find_resource_handle(b.resource_name);
                    if (h == k_invalid_resource) {
                        out_diagnostics.add_error("Pass WriteBindings resource not found", b.resource_name);
                        continue;
                    }

                    if (std::find(pass.writes.begin(), pass.writes.end(), h) == pass.writes.end()) {
                        out_diagnostics.add_error("Pass WriteBindings references resource not declared in Writes", b.resource_name);
                        continue;
                    }

                    pass.write_bindings.push_back({ h, b.usage });
                }
            } else {
                for (const auto h : pass.writes) {
                    if (h >= compiled->m_resources.size())
                        continue;
                    pass.write_bindings.push_back(infer_write_binding(compiled->m_resources[h], h));
                }
            }

            for (const auto& b : pass.read_bindings) {
                if (b.handle >= compiled->m_resources.size())
                    continue;
                const auto& res = compiled->m_resources[b.handle];

                if (!is_read_usage(b.usage)) {
                    out_diagnostics.add_error(
                        "Read binding has non-read usage '" + std::string(resource_usage_label(b.usage)) + "'",
                        pass.name);
                }

                if (!usage_is_valid_for_resource(res.type, b.usage)) {
                    out_diagnostics.add_error(
                        "Read binding usage '" + std::string(resource_usage_label(b.usage)) +
                        "' is invalid for resource type",
                        pass.name);
                }
            }

            for (const auto& b : pass.write_bindings) {
                if (b.handle >= compiled->m_resources.size())
                    continue;
                const auto& res = compiled->m_resources[b.handle];

                if (!is_write_usage(b.usage)) {
                    out_diagnostics.add_error(
                        "Write binding has non-write usage '" + std::string(resource_usage_label(b.usage)) + "'",
                        pass.name);
                }

                if (!usage_is_valid_for_resource(res.type, b.usage)) {
                    out_diagnostics.add_error(
                        "Write binding usage '" + std::string(resource_usage_label(b.usage)) +
                        "' is invalid for resource type",
                        pass.name);
                }
            }

            // Minimal v1 target mapping:
            // - If any written resource is ImportedTarget(Swapchain), treat as swapchain pass.
            pass.targets_swapchain = false;
            for (const auto h : pass.writes) {
                if (h >= compiled->m_resources.size())
                    continue;
                const auto& out_res = compiled->m_resources[h];
                if (out_res.type == FGResourceType::ImportedTarget &&
                    out_res.imported_kind == FGImportedTargetKind::Swapchain)
                {
                    pass.targets_swapchain = true;
                    break;
                }
            }

            if (!pass.targets_swapchain) {
                // Prefer imported external framebuffer outputs when present. A pass may write
                // several separately-named resources that all alias the same externally-owned
                // framebuffer (e.g. gAlbedo/gNormal/gPBRParams/gEntityID/gDepth all aliasing one
                // physical G-buffer target) — assign each its attachment_index from its position in
                // Writes:, mirroring exactly how the transient Texture clustering path below derives
                // attachment_index from Writes:-list order. This is what lets a ReadBindings entry
                // for one of these resources omit Attachment: entirely and still resolve correctly
                // (see bind_heap_pipeline's attachment_index fallback).
                uint32_t external_attachment_counter = 0;
                for (const auto h : pass.writes) {
                    if (h >= compiled->m_resources.size())
                        continue;

                    auto& out_res = compiled->m_resources[h];
                    if (out_res.type == FGResourceType::ImportedTarget &&
                        out_res.imported_kind == FGImportedTargetKind::ExternalFramebuffer)
                    {
                        if (!pass.target_framebuffer)
                            pass.target_framebuffer = out_res.framebuffer;
                        out_res.attachment_index = external_attachment_counter++;
                    }
                }

                // Texture targets are resolved later by transient physical allocation planning.
                if (!pass.target_framebuffer) {
                    bool has_texture_output = false;
                    for (const auto h : pass.writes) {
                        if (h < compiled->m_resources.size() &&
                            (compiled->m_resources[h].type == FGResourceType::Texture ||
                             compiled->m_resources[h].type == FGResourceType::ImportedTarget))
                        {
                            has_texture_output = true;
                            break;
                        }
                    }

                    if (!has_texture_output) {
                        if (pass.queue_domain == FGQueueDomain::Graphics) {
                            out_diagnostics.add_warning(
                                "Pass does not target swapchain and no framebuffer target was resolved",
                                pass.name);
                        }
                    }
                }
            }

            if (pass.queue_domain != FGQueueDomain::Graphics && pass.targets_swapchain) {
                out_diagnostics.add_error(
                    "Non-graphics pass cannot target swapchain output",
                    pass.name);
            }

            compiled->m_passes.emplace_back(std::move(pass));
        }

        // Build dataflow dependencies and validate graph-level invariants.
        {
            const uint32_t pass_count = static_cast<uint32_t>(compiled->m_passes.size());
            const uint32_t resource_count = static_cast<uint32_t>(compiled->m_resources.size());

            std::vector<FGPassHandle> producers(resource_count, k_invalid_pass);
            std::vector<std::vector<FGPassHandle>> adjacency(pass_count);
            std::vector<uint32_t> indegree(pass_count, 0);

            auto add_edge = [&](const FGPassHandle from, const FGPassHandle to) {
                if (from == k_invalid_pass || to == k_invalid_pass || from == to)
                    return;

                auto& out_edges = adjacency[from];
                if (std::find(out_edges.begin(), out_edges.end(), to) == out_edges.end()) {
                    out_edges.push_back(to);
                    indegree[to]++;
                }
            };

            // One producer per resource (v1 policy).
            for (FGPassHandle pass_idx = 0; pass_idx < pass_count; ++pass_idx) {
                const auto& pass = compiled->m_passes[pass_idx];
                const std::string pass_label = pass.name.empty() ? std::string("<unnamed>") : pass.name;

                for (const auto h : pass.writes) {
                    if (h >= resource_count)
                        continue;

                    const auto& res = compiled->m_resources[h];

                    if (producers[h] != k_invalid_pass) {
                        const auto& prev = compiled->m_passes[producers[h]];
                        const std::string prev_label = prev.name.empty() ? std::string("<unnamed>") : prev.name;

                        out_diagnostics.add_error(
                            "Resource has multiple writer passes: '" + res.name +
                            "' written by both '" + prev_label + "' and '" + pass_label + "'",
                            pass_label);
                        continue;
                    }

                    producers[h] = pass_idx;
                }
            }

            // Read dependencies + read-before-write checks.
            for (FGPassHandle pass_idx = 0; pass_idx < pass_count; ++pass_idx) {
                const auto& pass = compiled->m_passes[pass_idx];
                const std::string pass_label = pass.name.empty() ? std::string("<unnamed>") : pass.name;

                for (const auto h : pass.reads) {
                    if (h >= resource_count)
                        continue;

                    const auto& res = compiled->m_resources[h];
                    const FGPassHandle producer = producers[h];

                    if (producer == k_invalid_pass) {
                        // A buffer read with Uniform usage is a host-populated UBO, filled
                        // CPU-side by the pass executor (e.g. the SSAO kernel), so it
                        // legitimately has no in-graph producer. Storage reads, by contrast,
                        // are expected to be produced by an earlier (compute) pass.
                        bool host_filled_uniform = false;
                        if (res.type == FGResourceType::Buffer) {
                            for (const auto& b : pass.read_bindings) {
                                if (b.handle == h && b.usage == FGResourceUsage::Uniform) {
                                    host_filled_uniform = true;
                                    break;
                                }
                            }
                        }

                        if (res.type == FGResourceType::Texture) {
                            out_diagnostics.add_error(
                                "Texture resource is read before any pass writes it: '" + res.name + "'",
                                pass_label);
                        } else if (res.type == FGResourceType::Buffer && !host_filled_uniform) {
                            out_diagnostics.add_error(
                                "Buffer resource is read before any pass writes it: '" + res.name + "'",
                                pass_label);
                        }
                        // Imported resources may be externally produced (swapchain/external framebuffer),
                        // so no hard error for v1.
                        continue;
                    }

                    add_edge(producer, pass_idx);
                }
            }

            // Topological sort.
            std::queue<FGPassHandle> zero_indegree;
            for (FGPassHandle i = 0; i < pass_count; ++i) {
                if (indegree[i] == 0)
                    zero_indegree.push(i);
            }

            std::vector<FGPassHandle> topo_order;
            topo_order.reserve(pass_count);

            while (!zero_indegree.empty()) {
                const FGPassHandle u = zero_indegree.front();
                zero_indegree.pop();

                topo_order.push_back(u);

                for (const FGPassHandle v : adjacency[u]) {
                    HN_CORE_ASSERT(v < indegree.size(), "FrameGraph topo: edge target out of range");
                    if (--indegree[v] == 0)
                        zero_indegree.push(v);
                }
            }

            if (topo_order.size() != pass_count) {
                std::string cycle_nodes;
                for (FGPassHandle i = 0; i < pass_count; ++i) {
                    if (indegree[i] == 0)
                        continue;

                    if (!cycle_nodes.empty())
                        cycle_nodes += ", ";
                    const auto& p = compiled->m_passes[i];
                    cycle_nodes += p.name.empty() ? std::string("<unnamed>") : p.name;
                }

                out_diagnostics.add_error(
                    "Frame graph contains a cyclic dependency between passes" +
                    (cycle_nodes.empty() ? std::string() : std::string(": ") + cycle_nodes));
            } else {
                // Reorder passes to dependency-respecting order.
                std::vector<FGCompiledPass> sorted_passes;
                sorted_passes.reserve(pass_count);
                for (const FGPassHandle i : topo_order) {
                    sorted_passes.emplace_back(std::move(compiled->m_passes[i]));
                }
                compiled->m_passes = std::move(sorted_passes);

                // Dead-pass culling by requested outputs.
                {
                    std::vector<bool> needed_resources(resource_count, false);

                    const bool has_explicit_outputs = options && !options->requested_output_resources.empty();
                    if (has_explicit_outputs) {
                        for (const auto& output_name : options->requested_output_resources) {
                            const FGResourceHandle h = compiled->find_resource_handle(output_name);
                            if (h == k_invalid_resource || h >= resource_count) {
                                out_diagnostics.add_error(
                                    "Requested output resource not found: '" + output_name + "'");
                                continue;
                            }
                            needed_resources[h] = true;
                        }
                    } else {
                        // Default outputs = imported targets.
                        for (FGResourceHandle h = 0; h < resource_count; ++h) {
                            const auto& res = compiled->m_resources[h];
                            if (res.type == FGResourceType::ImportedTarget)
                                needed_resources[h] = true;
                        }
                    }

                    const bool any_needed = std::ranges::any_of(needed_resources, [](const bool b) { return b; });
                    if (!any_needed) {
                        out_diagnostics.add_warning("No requested outputs resolved; skipping dead-pass culling");
                    } else {
                        std::vector<bool> keep_pass(compiled->m_passes.size(), false);

                        for (int32_t i = static_cast<int32_t>(compiled->m_passes.size()) - 1; i >= 0; --i) {
                            const auto& pass = compiled->m_passes[static_cast<size_t>(i)];

                            bool writes_needed = false;
                            for (const auto h : pass.writes) {
                                if (h < resource_count && needed_resources[h]) {
                                    writes_needed = true;
                                    break;
                                }
                            }

                            if (!writes_needed)
                                continue;

                            keep_pass[static_cast<size_t>(i)] = true;
                            for (const auto h : pass.reads) {
                                if (h < resource_count)
                                    needed_resources[h] = true;
                            }
                        }

                        std::vector<FGCompiledPass> culled_passes;
                        culled_passes.reserve(compiled->m_passes.size());
                        for (size_t i = 0; i < compiled->m_passes.size(); ++i) {
                            if (!keep_pass[i]) {
                                const auto& p = compiled->m_passes[i];
                                out_diagnostics.add_info(
                                    "Culled dead pass: '" + (p.name.empty() ? std::string("<unnamed>") : p.name) + "'");
                                continue;
                            }
                            culled_passes.emplace_back(std::move(compiled->m_passes[i]));
                        }
                        compiled->m_passes = std::move(culled_passes);
                    }
                }

                // Update first/last use tracking in execution order.
                for (auto& res : compiled->m_resources) {
                    res.first_use = k_invalid_pass;
                    res.last_use = k_invalid_pass;
                }

                for (FGPassHandle pass_idx = 0; pass_idx < compiled->m_passes.size(); ++pass_idx) {
                    const auto& pass = compiled->m_passes[pass_idx];

                    auto mark_use = [&](const FGResourceHandle h) {
                        if (h >= compiled->m_resources.size())
                            return;
                        auto& res = compiled->m_resources[h];
                        if (res.first_use == k_invalid_pass)
                            res.first_use = pass_idx;
                        res.last_use = pass_idx;
                    };

                    for (const auto h : pass.reads)
                        mark_use(h);
                    for (const auto h : pass.writes)
                        mark_use(h);
                }

                auto estimate_format_bytes_per_pixel = [](const FramebufferTextureFormat fmt) -> uint32_t {
                    switch (fmt) {
                        case FramebufferTextureFormat::RGBA8:          return 4;
                        case FramebufferTextureFormat::RGBA16F:         return 8;
                        case FramebufferTextureFormat::RED_INTEGER:     return 4;
                        case FramebufferTextureFormat::DEPTH24STENCIL8: return 4;
                        case FramebufferTextureFormat::D32_SFLOAT:      return 4;
                        case FramebufferTextureFormat::None:
                        default:                                        return 4;
                    }
                };

                struct TransientPassTargetCandidate {
                    FGPassHandle pass_index = k_invalid_pass;
                    FGPassHandle first_use = k_invalid_pass;
                    FGPassHandle last_use = k_invalid_pass;

                    uint32_t width = 0;
                    uint32_t height = 0;
                    uint32_t samples = 1;
                    uint32_t layers = 1;

                    std::vector<FramebufferTextureSpecification> attachments;
                    std::vector<FGResourceHandle> resources;

                    uint64_t approx_bytes = 0;
                };

                struct PhysicalAllocation {
                    uint32_t width = 0;
                    uint32_t height = 0;
                    uint32_t samples = 1;
                    uint32_t layers = 1;
                    std::vector<FramebufferTextureSpecification> attachments;
                    Ref<Framebuffer> framebuffer;
                    std::vector<size_t> assigned_candidate_indices;

                    bool compatible_with(const TransientPassTargetCandidate& c) const {
                        if (c.width != width || c.height != height)
                            return false;
                        if (c.samples != samples)
                            return false;
                        if (c.layers != layers)
                            return false;
                        if (c.attachments.size() != attachments.size())
                            return false;

                        for (size_t i = 0; i < attachments.size(); ++i) {
                            if (attachments[i].texture_format != c.attachments[i].texture_format)
                                return false;
                        }

                        return true;
                    }
                };

                auto lifetimes_overlap = [&](const FGPassHandle a_first,
                                             const FGPassHandle a_last,
                                             const FGPassHandle b_first,
                                             const FGPassHandle b_last)
                {
                    if (a_first == k_invalid_pass || a_last == k_invalid_pass)
                        return false;
                    if (b_first == k_invalid_pass || b_last == k_invalid_pass)
                        return false;
                    return !(a_last < b_first || b_last < a_first);
                };

                for (auto& r : compiled->m_resources) {
                    if (r.type == FGResourceType::Texture) {
                        r.physical_allocation = k_invalid_physical;
                        r.attachment_index = k_invalid_attachment;
                        r.framebuffer.reset();
                    }
                }

                for (auto& pass : compiled->m_passes) {
                    pass.physical_allocation = k_invalid_physical;
                }

                std::vector<TransientPassTargetCandidate> candidates;
                candidates.reserve(compiled->m_passes.size());

                for (FGPassHandle pass_idx = 0; pass_idx < compiled->m_passes.size(); ++pass_idx) {
                    auto& pass = compiled->m_passes[pass_idx];

                    if (pass.queue_domain != FGQueueDomain::Graphics)
                        continue;

                    if (pass.targets_swapchain)
                        continue;
                    if (pass.target_framebuffer)
                        continue; // imported external target already resolved.

                    TransientPassTargetCandidate candidate{};
                    candidate.pass_index = pass_idx;

                    bool have_dimensions = false;
                    uint32_t bytes_per_pixel_sum = 0;

                    for (const auto h : pass.writes) {
                        if (h >= compiled->m_resources.size())
                            continue;

                        const auto& r = compiled->m_resources[h];
                        if (r.type != FGResourceType::Texture)
                            continue;

                        candidate.resources.push_back(h);
                        candidate.attachments.emplace_back(r.texture.format);
                        bytes_per_pixel_sum += estimate_format_bytes_per_pixel(r.texture.format);

                        if (!have_dimensions) {
                            candidate.width = r.resolved_width;
                            candidate.height = r.resolved_height;
                            candidate.samples = r.texture.samples;
                            candidate.layers = r.texture.layers;
                            have_dimensions = true;
                        } else {
                            if (r.resolved_width != candidate.width || r.resolved_height != candidate.height) {
                                out_diagnostics.add_error(
                                    "Pass writes textures with mismatched resolved sizes",
                                    pass.name);
                            }
                            if (r.texture.samples != candidate.samples) {
                                out_diagnostics.add_error(
                                    "Pass writes textures with mismatched sample counts",
                                    pass.name);
                            }
                        }

                        if (candidate.first_use == k_invalid_pass || r.first_use < candidate.first_use)
                            candidate.first_use = r.first_use;
                        if (candidate.last_use == k_invalid_pass || r.last_use > candidate.last_use)
                            candidate.last_use = r.last_use;
                    }

                    if (candidate.resources.empty()) {
                        // Graphics pass with no texture outputs and no imported target framebuffer.
                        // Warning is already emitted during initial pass target mapping.
                        continue;
                    }

                    if (candidate.width == 0 || candidate.height == 0) {
                        out_diagnostics.add_error(
                            "Cannot allocate pass framebuffer with zero dimensions",
                            pass.name);
                        continue;
                    }

                    if (candidate.first_use == k_invalid_pass)
                        candidate.first_use = pass_idx;
                    if (candidate.last_use == k_invalid_pass)
                        candidate.last_use = pass_idx;

                    candidate.approx_bytes =
                        static_cast<uint64_t>(candidate.width) *
                        static_cast<uint64_t>(candidate.height) *
                        static_cast<uint64_t>(candidate.samples) *
                        static_cast<uint64_t>(std::max(1u, bytes_per_pixel_sum));

                    candidates.emplace_back(std::move(candidate));
                }

                std::vector<PhysicalAllocation> physical_allocations;
                std::vector<uint32_t> candidate_to_physical(candidates.size(), k_invalid_physical);

                std::vector<size_t> candidate_order(candidates.size());
                for (size_t i = 0; i < candidates.size(); ++i)
                    candidate_order[i] = i;

                std::sort(candidate_order.begin(), candidate_order.end(), [&](const size_t lhs, const size_t rhs) {
                    const auto& a = candidates[lhs];
                    const auto& b = candidates[rhs];

                    if (a.approx_bytes != b.approx_bytes)
                        return a.approx_bytes > b.approx_bytes; // large-first packing
                    if (a.first_use != b.first_use)
                        return a.first_use < b.first_use;
                    return a.pass_index < b.pass_index;
                });

                for (const size_t candidate_index : candidate_order) {
                    const auto& c = candidates[candidate_index];

                    uint32_t chosen = k_invalid_physical;
                    for (uint32_t i = 0; i < physical_allocations.size(); ++i) {
                        const auto& alloc = physical_allocations[i];
                        if (!alloc.compatible_with(c))
                            continue;

                        bool overlaps = false;
                        for (const auto other_candidate_index : alloc.assigned_candidate_indices) {
                            if (other_candidate_index >= candidates.size())
                                continue;

                            const auto& other = candidates[other_candidate_index];
                            if (lifetimes_overlap(c.first_use, c.last_use, other.first_use, other.last_use)) {
                                overlaps = true;
                                break;
                            }
                        }

                        if (!overlaps) {
                            chosen = i;
                            break;
                        }
                    }

                    if (chosen == k_invalid_physical) {
                        PhysicalAllocation alloc{};
                        alloc.width = c.width;
                        alloc.height = c.height;
                        alloc.samples = c.samples;
                        alloc.layers = c.layers;
                        alloc.attachments = c.attachments;
                        physical_allocations.emplace_back(std::move(alloc));
                        chosen = static_cast<uint32_t>(physical_allocations.size() - 1);
                    }

                    candidate_to_physical[candidate_index] = chosen;
                    physical_allocations[chosen].assigned_candidate_indices.push_back(candidate_index);
                }

                for (size_t alloc_idx = 0; alloc_idx < physical_allocations.size(); ++alloc_idx) {
                    auto& alloc = physical_allocations[alloc_idx];

                    // Derive layered/cube/compare flags from the first assigned candidate's resources
                    bool any_cube_compatible = false;
                    bool any_depth_compare   = false;
                    for (const size_t ci : alloc.assigned_candidate_indices) {
                        if (ci >= candidates.size()) continue;
                        for (const FGResourceHandle h : candidates[ci].resources) {
                            if (h >= compiled->m_resources.size()) continue;
                            const auto& r = compiled->m_resources[h];
                            any_cube_compatible |= r.texture.cube_compatible;
                            any_depth_compare   |= r.texture.depth_compare;
                        }
                    }

                    FramebufferSpecification fb_spec{};
                    fb_spec.width           = alloc.width;
                    fb_spec.height          = alloc.height;
                    fb_spec.samples         = alloc.samples;
                    fb_spec.attachments.attachments = alloc.attachments;
                    fb_spec.swap_chain_target = false;
                    fb_spec.layers          = alloc.layers;
                    fb_spec.cube_compatible = any_cube_compatible;
                    fb_spec.depth_compare   = any_depth_compare;
                    fb_spec.depth_samplable = (alloc.layers > 1) || any_depth_compare;

                    alloc.framebuffer = Framebuffer::create(fb_spec);
                    if (!alloc.framebuffer) {
                        out_diagnostics.add_error("Failed to allocate transient physical framebuffer");
                    }
                }

                for (size_t candidate_index = 0; candidate_index < candidates.size(); ++candidate_index) {
                    const auto physical_index = candidate_to_physical[candidate_index];
                    if (physical_index == k_invalid_physical || physical_index >= physical_allocations.size())
                        continue;

                    const auto& c = candidates[candidate_index];
                    if (c.pass_index >= compiled->m_passes.size())
                        continue;

                    auto& pass = compiled->m_passes[c.pass_index];
                    pass.physical_allocation = physical_index;
                    pass.target_framebuffer = physical_allocations[physical_index].framebuffer;

                    for (size_t attachment_index = 0; attachment_index < c.resources.size(); ++attachment_index) {
                        const auto h = c.resources[attachment_index];
                        if (h >= compiled->m_resources.size())
                            continue;
                        auto& r = compiled->m_resources[h];
                        r.physical_allocation = physical_index;
                        r.attachment_index = static_cast<uint32_t>(attachment_index);
                        r.framebuffer = physical_allocations[physical_index].framebuffer;
                    }
                }

                compiled->m_physical_framebuffer_allocations = static_cast<uint32_t>(physical_allocations.size());
                compiled->m_logical_framebuffer_allocations = static_cast<uint32_t>(candidates.size());
            }
        }

        // Allocate framebuffers for texture resources written by non-graphics passes.
        // (e.g., a shadow cubemap written by a compute-domain pass that uses submit_vulkan_graphics_raw)
        for (auto& res : compiled->m_resources) {
            if (res.type != FGResourceType::Texture)
                continue;
            if (res.framebuffer)
                continue; // already allocated by the graphics-pass allocator

            FramebufferSpecification fb_spec{};
            fb_spec.width           = res.resolved_width;
            fb_spec.height          = res.resolved_height;
            fb_spec.samples         = res.texture.samples;
            fb_spec.attachments.attachments.emplace_back(res.texture.format);
            fb_spec.swap_chain_target = false;
            fb_spec.layers          = res.texture.layers;
            fb_spec.cube_compatible = res.texture.cube_compatible;
            fb_spec.depth_compare   = res.texture.depth_compare;
            fb_spec.depth_samplable = (res.texture.layers > 1) || res.texture.depth_compare;

            res.framebuffer = Framebuffer::create(fb_spec);
            if (!res.framebuffer) {
                out_diagnostics.add_error("Failed to allocate framebuffer for texture resource", res.name);
            }
        }

        // Allocate runtime storage buffers for logical Buffer resources.
        for (auto& res : compiled->m_resources) {
            if (res.type != FGResourceType::Buffer)
                continue;

            if (res.buffer.size == 0)
                continue;

            if (res.buffer.size > static_cast<uint64_t>(std::numeric_limits<uint32_t>::max())) {
                out_diagnostics.add_error("Buffer resource exceeds max supported size for runtime allocation", res.name);
                continue;
            }

            res.storage_buffer = StorageBuffer::create(
                static_cast<uint32_t>(res.buffer.size),
                res.buffer.usage
            );

            if (!res.storage_buffer) {
                out_diagnostics.add_error("Failed to create runtime storage buffer resource", res.name);
            }
        }

        if (out_diagnostics.has_errors())
            return nullptr;

        return compiled;
    }
}
