#pragma once
#include "platform/vulkan/vk_backend.h"

#include <imgui.h>

namespace Honey {

	enum class FramebufferTextureFormat {
		None = 0,

		//color
		RGBA8,
	    RGBA16F,
	    RED_INTEGER,

		//depth/stencil
		DEPTH24STENCIL8,
		D32_SFLOAT,

		//defaults
		Depth = DEPTH24STENCIL8
	};

	struct FramebufferTextureSpecification {
		FramebufferTextureSpecification() = default;
		FramebufferTextureSpecification(FramebufferTextureFormat format)
			: texture_format(format) {}

		FramebufferTextureFormat texture_format = FramebufferTextureFormat::None;
		//TODO: filtering/wrap
	};

    struct FramebufferAttachmentSpecification {
        FramebufferAttachmentSpecification() = default;
        FramebufferAttachmentSpecification(std::initializer_list<FramebufferTextureSpecification> attachments)
            : attachments(attachments) {}

        std::vector<FramebufferTextureSpecification> attachments;
    };

	struct FramebufferSpecification {
		uint32_t width, height;
	    FramebufferAttachmentSpecification attachments;
		uint32_t samples = 1;

		bool swap_chain_target = false;
		bool depth_samplable   = false;

		uint32_t layers = 1;
		bool cube_compatible = false;
		bool depth_compare   = false;

	};

	class Framebuffer {
	public:

	    virtual ~Framebuffer() = default;

		virtual void bind() = 0;
		virtual void unbind() = 0;

	    virtual void resize(uint32_t width, uint32_t height) = 0;
	    virtual int read_pixel(uint32_t attachment_index, int x, int y) = 0;
	    // Reads a whole RGBA8 colour attachment, tightly packed, top row first. Waits for the GPU to go idle,
	    // so it's for screenshots and tests, not per-frame use. Call it between frames, not while one is being
	    // recorded. False if the format or the backend doesn't support it.
	    virtual bool read_color_rgba8(uint32_t /*attachment_index*/, std::vector<uint8_t>& /*out*/) { return false; }
	    virtual void clear_attachment(uint32_t attachment_index, const void* value) = 0;

		virtual void clear_attachment_i32(uint32_t idx, int32_t v) = 0;
		virtual void clear_attachment_u32(uint32_t idx, uint32_t v) = 0;
		virtual void clear_attachment_f32(uint32_t idx, float v) = 0;


		virtual uint32_t get_color_attachment_renderer_id(uint32_t index = 0) const = 0;
		virtual ImTextureID get_imgui_color_texture_id(uint32_t index = 0) const = 0;

		//virtual FramebufferSpecification& get_specification() = 0;
		virtual const FramebufferSpecification& get_specification() const = 0;
		static Ref<Framebuffer> create(const FramebufferSpecification& spec);

	};
}
