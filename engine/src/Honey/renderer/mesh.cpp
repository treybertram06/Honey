#include "hnpch.h"
#include "mesh.h"

#include "renderer_api.h"
#include "platform/vulkan/vk_renderer_api.h"

namespace Honey {

    Mesh::Mesh(std::string name)
        : m_name(std::move(name)) {
    }

    Mesh::~Mesh() {
        if (meshlet_buffers && RendererAPI::get_api() == RendererAPI::API::vulkan)
            VulkanRendererAPI::free_meshlet_heap_blocks(*meshlet_buffers);
    }

    Ref<Mesh> Mesh::create(std::string name) {
        return CreateRef<Mesh>(std::move(name));
    }

    void Mesh::add_submesh(Submesh submesh) {
        m_submeshes.push_back(std::move(submesh));
    }

} // namespace Honey