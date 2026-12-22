#include <assert.h>
#include <stdlib.h>
#include <pixman.h>
#include <vulkan/vulkan.h>
#include <wlr/render/pass.h>
#include <wlr/types/wlr_buffer.h>
#include <wlr/util/log.h>
#include <wlr/util/region.h>
#include "render/vulkan.h"
#include "util/rect_union.h"

#include "render/vulkan/shaders/blur.vert.h"
#include "render/vulkan/shaders/blur_down.frag.h"
#include "render/vulkan/shaders/blur_up.frag.h"
#include "render/vulkan/shaders/blur.frag.h"

/*
 * Window blur
 *
 * wlr_render_pass_add_blur().
 *
 * The filter is a dual Kawase blur. The frame being drawn is halved `passes`
 * times into a pyramid of images (the levels), then doubled back up the same
 * levels, and the last doubling is drawn straight into the frame buffer, masked
 * by the rounded box of the blur.
 *
 * The pyramid is anchored to the buffer. Texel (x, y) of level i always covers
 * buffer pixels [x * 2^i, (x + 1) * 2^i] (level 0 being the frame itself).
 * The blurred value of a pixel is then a function of the frame and the
 * pixel, wherever the blur node is. A partial repaint gives exactly the same
 * result of a full one, and the content behind something moving is stable.
 *
 * Only the rendered region, grown by wlr_render_blur_get_distance(), gets
 * computed at each level.
 *
 * The frame can only be read on the two-pass path, contained in the blend
 * image. The render pass stops before the blur pass and starts again after it.
 *
 * The pyramid levels are kept from one blur to the next, and only hold finite
 * values. They are cleared when created, and the downsample shader makes sure
 * values stay finite numbers.
 */

// The frame read by the blur uses the same format as the blend image
#define BLUR_FORMAT VK_FORMAT_R16G16B16A16_SFLOAT

#define LEVEL_LAYOUT VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL

static bool create_shader_module(struct wlr_vk_renderer *renderer,
		const uint32_t *code, size_t size, VkShaderModule *module) {
	VkShaderModuleCreateInfo info = {
		.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
		.codeSize = size,
		.pCode = code,
	};
	VkResult res = vkCreateShaderModule(renderer->dev->dev, &info, NULL, module);
	if (res != VK_SUCCESS) {
		wlr_vk_error("Failed to create blur shader module", res);
		return false;
	}
	return true;
}

// A pipeline with the blur vertex shader, for subpass 0 of a render pass.
// Blending is pre-multiplied alpha, or off to overwrite.
static bool create_pipeline(struct wlr_vk_renderer *renderer,
		VkRenderPass render_pass, VkShaderModule frag_module, bool blend,
		VkPipeline *pipeline) {
	VkPipelineShaderStageCreateInfo stages[] = {
		{
			.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
			.stage = VK_SHADER_STAGE_VERTEX_BIT,
			.module = renderer->blur.vert_module,
			.pName = "main",
		},
		{
			.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
			.stage = VK_SHADER_STAGE_FRAGMENT_BIT,
			.module = frag_module,
			.pName = "main",
		},
	};

	VkPipelineInputAssemblyStateCreateInfo assembly = {
		.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
		.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_FAN,
	};

	VkPipelineRasterizationStateCreateInfo rasterization = {
		.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
		.polygonMode = VK_POLYGON_MODE_FILL,
		.cullMode = VK_CULL_MODE_NONE,
		.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE,
		.lineWidth = 1.f,
	};

	VkPipelineColorBlendAttachmentState blend_attachment = {
		.blendEnable = blend,
		.srcColorBlendFactor = VK_BLEND_FACTOR_ONE,
		.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
		.colorBlendOp = VK_BLEND_OP_ADD,
		.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE,
		.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
		.alphaBlendOp = VK_BLEND_OP_ADD,
		.colorWriteMask =
			VK_COLOR_COMPONENT_R_BIT |
			VK_COLOR_COMPONENT_G_BIT |
			VK_COLOR_COMPONENT_B_BIT |
			VK_COLOR_COMPONENT_A_BIT,
	};

	VkPipelineColorBlendStateCreateInfo blend_state = {
		.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
		.attachmentCount = 1,
		.pAttachments = &blend_attachment,
	};

	VkPipelineMultisampleStateCreateInfo multisample = {
		.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
		.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT,
	};

	VkPipelineViewportStateCreateInfo viewport = {
		.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
		.viewportCount = 1,
		.scissorCount = 1,
	};

	VkDynamicState dyn_states[] = {
		VK_DYNAMIC_STATE_VIEWPORT,
		VK_DYNAMIC_STATE_SCISSOR,
	};
	VkPipelineDynamicStateCreateInfo dynamic = {
		.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
		.pDynamicStates = dyn_states,
		.dynamicStateCount = sizeof(dyn_states) / sizeof(dyn_states[0]),
	};

	VkPipelineVertexInputStateCreateInfo vertex = {
		.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
	};

	VkGraphicsPipelineCreateInfo info = {
		.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
		.layout = renderer->blur.pipe_layout,
		.renderPass = render_pass,
		.subpass = 0,
		.stageCount = sizeof(stages) / sizeof(stages[0]),
		.pStages = stages,
		.pInputAssemblyState = &assembly,
		.pRasterizationState = &rasterization,
		.pColorBlendState = &blend_state,
		.pMultisampleState = &multisample,
		.pViewportState = &viewport,
		.pDynamicState = &dynamic,
		.pVertexInputState = &vertex,
	};

	VkResult res = vkCreateGraphicsPipelines(renderer->dev->dev, VK_NULL_HANDLE,
		1, &info, NULL, pipeline);
	if (res != VK_SUCCESS) {
		wlr_vk_error("Failed to create blur pipeline", res);
		return false;
	}
	return true;
}

bool vulkan_blur_init(struct wlr_vk_renderer *renderer) {
	VkDevice dev = renderer->dev->dev;
	VkResult res;

	wl_list_init(&renderer->blur.pyramids);

	// Extend the edges of the frame with the edge value
	VkSamplerCreateInfo sampler_info = {
		.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
		.magFilter = VK_FILTER_LINEAR,
		.minFilter = VK_FILTER_LINEAR,
		.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST,
		.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
		.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
		.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
		.minLod = 0.f,
		.maxLod = 0.25f,
	};
	res = vkCreateSampler(dev, &sampler_info, NULL, &renderer->blur.sampler);
	if (res != VK_SUCCESS) {
		wlr_vk_error("vkCreateSampler", res);
		return false;
	}

	VkDescriptorSetLayoutBinding ds_binding = {
		.binding = 0,
		.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
		.descriptorCount = 1,
		.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
		.pImmutableSamplers = &renderer->blur.sampler,
	};
	VkDescriptorSetLayoutCreateInfo ds_info = {
		.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
		.bindingCount = 1,
		.pBindings = &ds_binding,
	};
	res = vkCreateDescriptorSetLayout(dev, &ds_info, NULL, &renderer->blur.ds_layout);
	if (res != VK_SUCCESS) {
		wlr_vk_error("vkCreateDescriptorSetLayout", res);
		return false;
	}

	VkPushConstantRange pc_range = {
		.size = sizeof(struct wlr_vk_frag_blur_pcr_data),
		.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
	};
	VkPipelineLayoutCreateInfo pl_info = {
		.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
		.setLayoutCount = 1,
		.pSetLayouts = &renderer->blur.ds_layout,
		.pushConstantRangeCount = 1,
		.pPushConstantRanges = &pc_range,
	};
	res = vkCreatePipelineLayout(dev, &pl_info, NULL, &renderer->blur.pipe_layout);
	if (res != VK_SUCCESS) {
		wlr_vk_error("vkCreatePipelineLayout", res);
		return false;
	}

	if (!create_shader_module(renderer, blur_vert_data, sizeof(blur_vert_data),
			&renderer->blur.vert_module) ||
			!create_shader_module(renderer, blur_down_frag_data,
				sizeof(blur_down_frag_data), &renderer->blur.down_module) ||
			!create_shader_module(renderer, blur_up_frag_data,
				sizeof(blur_up_frag_data), &renderer->blur.up_module) ||
			!create_shader_module(renderer, blur_frag_data, sizeof(blur_frag_data),
				&renderer->blur.frag_module)) {
		return false;
	}

	// Load, don't discard levels
	VkAttachmentDescription attachment = {
		.format = BLUR_FORMAT,
		.samples = VK_SAMPLE_COUNT_1_BIT,
		.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD,
		.storeOp = VK_ATTACHMENT_STORE_OP_STORE,
		.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
		.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
		.initialLayout = LEVEL_LAYOUT,
		.finalLayout = LEVEL_LAYOUT,
	};
	VkAttachmentReference color_ref = {
		.attachment = 0,
		.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
	};
	VkSubpassDescription subpass = {
		.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS,
		.colorAttachmentCount = 1,
		.pColorAttachments = &color_ref,
	};
	VkSubpassDependency deps[] = {
		{
			// The level being read was written by an earlier pass, and the
			// level being written was read by one (or by the last step of
			// an earlier blur, in the render pass of a frame)
			.srcSubpass = VK_SUBPASS_EXTERNAL,
			.srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT |
				VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
			.srcAccessMask = VK_ACCESS_SHADER_READ_BIT |
				VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
			.dstSubpass = 0,
			.dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT |
				VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
			.dstAccessMask = VK_ACCESS_SHADER_READ_BIT |
				VK_ACCESS_COLOR_ATTACHMENT_READ_BIT |
				VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
		},
		{
			.srcSubpass = 0,
			.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
			.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
			.dstSubpass = VK_SUBPASS_EXTERNAL,
			.dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
			.dstAccessMask = VK_ACCESS_SHADER_READ_BIT,
		},
	};
	VkRenderPassCreateInfo rp_info = {
		.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
		.attachmentCount = 1,
		.pAttachments = &attachment,
		.subpassCount = 1,
		.pSubpasses = &subpass,
		.dependencyCount = sizeof(deps) / sizeof(deps[0]),
		.pDependencies = deps,
	};
	res = vkCreateRenderPass(dev, &rp_info, NULL, &renderer->blur.render_pass);
	if (res != VK_SUCCESS) {
		wlr_vk_error("Failed to create blur render pass", res);
		return false;
	}

	return create_pipeline(renderer, renderer->blur.render_pass,
			renderer->blur.down_module, false, &renderer->blur.down_pipe) &&
		create_pipeline(renderer, renderer->blur.render_pass,
			renderer->blur.up_module, false, &renderer->blur.up_pipe);
}

static void pyramid_remove_level(struct wlr_vk_renderer *renderer,
		struct wlr_vk_blur_pyramid *pyramid) {
	VkDevice dev = renderer->dev->dev;
	struct wlr_vk_blur_level *level = &pyramid->levels[--pyramid->levels_len];
	if (level->ds_pool != NULL) {
		vulkan_free_ds(renderer, level->ds_pool, level->ds);
	}
	vkDestroyFramebuffer(dev, level->framebuffer, NULL);
	vkDestroyImageView(dev, level->view, NULL);
	vkDestroyImage(dev, level->image, NULL);
	vkFreeMemory(dev, level->memory, NULL);
}

static void pyramid_destroy(struct wlr_vk_renderer *renderer,
		struct wlr_vk_blur_pyramid *pyramid) {
	while (pyramid->levels_len > 0) {
		pyramid_remove_level(renderer, pyramid);
	}
	wl_list_remove(&pyramid->link);
	free(pyramid);
}

void vulkan_blur_finish(struct wlr_vk_renderer *renderer) {
	VkDevice dev = renderer->dev->dev;

	if (renderer->blur.pyramids.next != NULL) {
		struct wlr_vk_blur_pyramid *pyramid, *tmp;
		wl_list_for_each_safe(pyramid, tmp, &renderer->blur.pyramids, link) {
			pyramid_destroy(renderer, pyramid);
		}
	}

	vkDestroyPipeline(dev, renderer->blur.down_pipe, NULL);
	vkDestroyPipeline(dev, renderer->blur.up_pipe, NULL);
	vkDestroyRenderPass(dev, renderer->blur.render_pass, NULL);
	vkDestroyShaderModule(dev, renderer->blur.vert_module, NULL);
	vkDestroyShaderModule(dev, renderer->blur.down_module, NULL);
	vkDestroyShaderModule(dev, renderer->blur.up_module, NULL);
	vkDestroyShaderModule(dev, renderer->blur.frag_module, NULL);
	vkDestroyPipelineLayout(dev, renderer->blur.pipe_layout, NULL);
	vkDestroyDescriptorSetLayout(dev, renderer->blur.ds_layout, NULL);
	vkDestroySampler(dev, renderer->blur.sampler, NULL);
}

// Makes a descriptor set to sample an image with the blur shaders. Returns
// the pool it comes from, or NULL.
static struct wlr_vk_descriptor_pool *create_sample_ds(
		struct wlr_vk_renderer *renderer, VkImageView view, VkDescriptorSet *ds) {
	struct wlr_vk_descriptor_pool *pool =
		vulkan_alloc_texture_ds(renderer, renderer->blur.ds_layout, ds);
	if (pool == NULL) {
		wlr_log(WLR_ERROR, "Failed to allocate a blur descriptor set");
		return NULL;
	}

	VkDescriptorImageInfo image_info = {
		.imageView = view,
		.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
	};
	VkWriteDescriptorSet write = {
		.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
		.descriptorCount = 1,
		.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
		.dstSet = *ds,
		.pImageInfo = &image_info,
	};
	vkUpdateDescriptorSets(renderer->dev->dev, 1, &write, 0, NULL);
	return pool;
}

// Adds the next level to a pyramid, half the size of the last one. It is
// initialized by the first blur that uses it, see init_level().
static bool pyramid_add_level(struct wlr_vk_renderer *renderer,
		struct wlr_vk_blur_pyramid *pyramid) {
	VkDevice dev = renderer->dev->dev;
	VkResult res;

	int shift = pyramid->levels_len + 1;
	struct wlr_vk_blur_level *level = &pyramid->levels[pyramid->levels_len++];
	*level = (struct wlr_vk_blur_level){
		// Rounded up so an odd size covers the last pixel
		.width = ((pyramid->width - 1) >> shift) + 1,
		.height = ((pyramid->height - 1) >> shift) + 1,
	};

	VkImageCreateInfo image_info = {
		.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
		.imageType = VK_IMAGE_TYPE_2D,
		.format = BLUR_FORMAT,
		.mipLevels = 1,
		.arrayLayers = 1,
		.samples = VK_SAMPLE_COUNT_1_BIT,
		.sharingMode = VK_SHARING_MODE_EXCLUSIVE,
		.tiling = VK_IMAGE_TILING_OPTIMAL,
		.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
		.extent = (VkExtent3D){ level->width, level->height, 1 },
		.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
			VK_IMAGE_USAGE_TRANSFER_DST_BIT,
	};
	res = vkCreateImage(dev, &image_info, NULL, &level->image);
	if (res != VK_SUCCESS) {
		wlr_vk_error("vkCreateImage", res);
		return false;
	}

	VkMemoryRequirements mem_reqs;
	vkGetImageMemoryRequirements(dev, level->image, &mem_reqs);
	int mem_type_index = vulkan_find_mem_type(renderer->dev,
		VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, mem_reqs.memoryTypeBits);
	if (mem_type_index == -1) {
		wlr_log(WLR_ERROR, "Failed to find suitable vulkan memory type");
		return false;
	}
	VkMemoryAllocateInfo mem_info = {
		.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
		.allocationSize = mem_reqs.size,
		.memoryTypeIndex = mem_type_index,
	};
	res = vkAllocateMemory(dev, &mem_info, NULL, &level->memory);
	if (res != VK_SUCCESS) {
		wlr_vk_error("vkAllocateMemory", res);
		return false;
	}
	res = vkBindImageMemory(dev, level->image, level->memory, 0);
	if (res != VK_SUCCESS) {
		wlr_vk_error("vkBindImageMemory", res);
		return false;
	}

	VkImageViewCreateInfo view_info = {
		.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
		.image = level->image,
		.viewType = VK_IMAGE_VIEW_TYPE_2D,
		.format = BLUR_FORMAT,
		.components.r = VK_COMPONENT_SWIZZLE_IDENTITY,
		.components.g = VK_COMPONENT_SWIZZLE_IDENTITY,
		.components.b = VK_COMPONENT_SWIZZLE_IDENTITY,
		.components.a = VK_COMPONENT_SWIZZLE_IDENTITY,
		.subresourceRange = (VkImageSubresourceRange){
			.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
			.baseMipLevel = 0,
			.levelCount = 1,
			.baseArrayLayer = 0,
			.layerCount = 1,
		},
	};
	res = vkCreateImageView(dev, &view_info, NULL, &level->view);
	if (res != VK_SUCCESS) {
		wlr_vk_error("vkCreateImageView", res);
		return false;
	}

	VkFramebufferCreateInfo fb_info = {
		.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
		.attachmentCount = 1,
		.pAttachments = &level->view,
		.width = level->width,
		.height = level->height,
		.layers = 1,
		.renderPass = renderer->blur.render_pass,
	};
	res = vkCreateFramebuffer(dev, &fb_info, NULL, &level->framebuffer);
	if (res != VK_SUCCESS) {
		wlr_vk_error("vkCreateFramebuffer", res);
		return false;
	}

	level->ds_pool = create_sample_ds(renderer, level->view, &level->ds);
	return level->ds_pool != NULL;
}

static void pyramids_collect(struct wlr_vk_renderer *renderer) {
	bool idle = false;
	struct wlr_vk_blur_pyramid *pyramid, *tmp;
	wl_list_for_each_safe(pyramid, tmp, &renderer->blur.pyramids, link) {
		bool used = false;
		struct wlr_vk_render_buffer *buffer;
		wl_list_for_each(buffer, &renderer->render_buffers, link) {
			if ((uint32_t)buffer->wlr_buffer->width == pyramid->width &&
					(uint32_t)buffer->wlr_buffer->height == pyramid->height) {
				used = true;
				break;
			}
		}
		if (used) {
			continue;
		}

		// Command buffers that use it may still be running, wait
		if (!idle) {
			VkResult res = vkQueueWaitIdle(renderer->dev->queue);
			if (res != VK_SUCCESS) {
				wlr_vk_error("vkQueueWaitIdle", res);
			}
			idle = true;
		}
		pyramid_destroy(renderer, pyramid);
	}
}

// Gets the pyramid for a buffer size, with at least `passes` levels.
static struct wlr_vk_blur_pyramid *get_pyramid(struct wlr_vk_renderer *renderer,
		uint32_t width, uint32_t height, int passes) {
	struct wlr_vk_blur_pyramid *pyramid = NULL, *iter;
	wl_list_for_each(iter, &renderer->blur.pyramids, link) {
		if (iter->width == width && iter->height == height) {
			pyramid = iter;
			break;
		}
	}

	if (pyramid == NULL) {
		pyramids_collect(renderer);

		pyramid = calloc(1, sizeof(*pyramid));
		if (pyramid == NULL) {
			wlr_log_errno(WLR_ERROR, "Allocation failed");
			return NULL;
		}
		pyramid->width = width;
		pyramid->height = height;
		wl_list_insert(&renderer->blur.pyramids, &pyramid->link);
	}

	while (pyramid->levels_len < passes) {
		if (!pyramid_add_level(renderer, pyramid)) {
			pyramid_remove_level(renderer, pyramid);
			return NULL;
		}
	}
	return pyramid;
}

// The pipeline that draws into the frame. It has to be compatible with the
// render pass of the frame, so there is one per format.
static VkPipeline get_frame_pipeline(struct wlr_vk_renderer *renderer,
		struct wlr_vk_render_format_setup *setup) {
	if (setup->blur_pipe == VK_NULL_HANDLE) {
		create_pipeline(renderer, setup->render_pass, renderer->blur.frag_module,
			true, &setup->blur_pipe);
	}
	return setup->blur_pipe;
}

// Clears a new level and puts it in LEVEL_LAYOUT. Outside of a render pass.
static void init_level(VkCommandBuffer cb, struct wlr_vk_blur_level *level) {
	// The stages are for a level that is cleared again after a failed frame
	vulkan_change_layout(cb, level->image,
		VK_IMAGE_LAYOUT_UNDEFINED,
		VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
		VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
		VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_TRANSFER_BIT,
		VK_ACCESS_TRANSFER_WRITE_BIT);
	VkClearColorValue black = {0};
	VkImageSubresourceRange range = {
		.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
		.levelCount = 1,
		.layerCount = 1,
	};
	vkCmdClearColorImage(cb, level->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
		&black, 1, &range);
	vulkan_change_layout(cb, level->image,
		VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_TRANSFER_BIT,
		VK_ACCESS_TRANSFER_WRITE_BIT,
		LEVEL_LAYOUT,
		VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
		VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_READ_BIT |
			VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
	level->initialized = true;
}

static void memory_barrier(VkCommandBuffer cb,
		VkPipelineStageFlags src_stage, VkAccessFlags src_access,
		VkPipelineStageFlags dst_stage, VkAccessFlags dst_access) {
	VkMemoryBarrier barrier = {
		.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
		.srcAccessMask = src_access,
		.dstAccessMask = dst_access,
	};
	vkCmdPipelineBarrier(cb, src_stage, dst_stage, 0, 1, &barrier, 0, NULL, 0, NULL);
}

// Draws the quad that covers the viewport once per rectangle of a region,
// clipped to it
static void draw_rects(VkCommandBuffer cb, const pixman_region32_t *region) {
	int rects_len;
	const pixman_box32_t *rects = pixman_region32_rectangles(region, &rects_len);
	for (int i = 0; i < rects_len; i++) {
		VkRect2D rect = {
			.offset = { .x = rects[i].x1, .y = rects[i].y1 },
			.extent = {
				.width = rects[i].x2 - rects[i].x1,
				.height = rects[i].y2 - rects[i].y1,
			},
		};
		vkCmdSetScissor(cb, 0, 1, &rect);
		vkCmdDraw(cb, 4, 1, 0, 0);
	}
}

/**
 * Writes the texels of a level of the pyramid that cover `need`, a region of
 * the buffer, from another image: the level above it (pipeline down_pipe) or
 * the level below it (up_pipe). `shift` is the number of the level: its
 * texels are 2^shift buffer pixels wide.
 */
static void write_level(struct wlr_vk_renderer *renderer, VkCommandBuffer cb,
		VkPipeline pipeline, const struct wlr_vk_blur_level *level, int shift,
		const pixman_region32_t *need, VkDescriptorSet src_ds,
		uint32_t src_width, uint32_t src_height, float size) {
	// Every texel that covers part of the region (wlr_region_scale() rounds
	// outward)
	pixman_region32_t region;
	pixman_region32_init(&region);
	wlr_region_scale(&region, need, 1.0f / (1 << shift));
	pixman_region32_intersect_rect(&region, &region, 0, 0, level->width, level->height);
	if (pixman_region32_empty(&region)) {
		pixman_region32_fini(&region);
		return;
	}

	const pixman_box32_t *extents = pixman_region32_extents(&region);
	VkRenderPassBeginInfo rp_info = {
		.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
		.renderPass = renderer->blur.render_pass,
		.framebuffer = level->framebuffer,
		.renderArea = {
			.offset = { .x = extents->x1, .y = extents->y1 },
			.extent = {
				.width = extents->x2 - extents->x1,
				.height = extents->y2 - extents->y1,
			},
		},
	};
	vkCmdBeginRenderPass(cb, &rp_info, VK_SUBPASS_CONTENTS_INLINE);

	vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
	vkCmdSetViewport(cb, 0, 1, &(VkViewport){
		.width = level->width,
		.height = level->height,
		.maxDepth = 1,
	});
	vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS,
		renderer->blur.pipe_layout, 0, 1, &src_ds, 0, NULL);

	struct wlr_vk_frag_blur_pcr_data pcr_data = {
		.src_size = { src_width, src_height },
		.size = size,
	};
	vkCmdPushConstants(cb, renderer->blur.pipe_layout,
		VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pcr_data), &pcr_data);

	draw_rects(cb, &region);

	vkCmdEndRenderPass(cb);
	pixman_region32_fini(&region);
}

void vulkan_render_pass_add_blur(struct wlr_vk_render_pass *pass,
		const struct wlr_render_blur_options *options) {
	struct wlr_vk_renderer *renderer = pass->renderer;
	struct wlr_vk_render_buffer *buffer = pass->render_buffer;
	VkCommandBuffer cb = pass->command_buffer->vk;
	uint32_t width = buffer->wlr_buffer->width;
	uint32_t height = buffer->wlr_buffer->height;

	if (pass->failed || !renderer->wlr_renderer.features.blur) {
		return;
	}
	if (!pass->has_commit_region) {
		wlr_log(WLR_ERROR, "Cannot blur in a render pass without a commit region");
		return;
	}
	assert(pass->two_pass);

	const struct wlr_box *box = &options->box;
	pixman_region32_t clip;
	if (options->clip != NULL) {
		pixman_region32_init(&clip);
		pixman_region32_intersect_rect(&clip, options->clip, box->x, box->y, box->width, box->height);
	} else {
		pixman_region32_init_rect(&clip, box->x, box->y, box->width, box->height);
	}
	pixman_region32_intersect_rect(&clip, &clip, 0, 0, width, height);
	if (pixman_region32_empty(&clip)) {
		pixman_region32_fini(&clip);
		return;
	}

	int passes = options->passes;
	struct wlr_vk_blur_pyramid *pyramid = get_pyramid(renderer, width, height, passes);
	VkPipeline frame_pipeline = get_frame_pipeline(renderer, pass->render_setup);
	if (buffer->two_pass.blend_sample_pool == NULL) {
		buffer->two_pass.blend_sample_pool = create_sample_ds(renderer,
			buffer->two_pass.blend_image_view, &buffer->two_pass.blend_sample_ds);
	}
	if (pyramid == NULL || frame_pipeline == VK_NULL_HANDLE ||
			buffer->two_pass.blend_sample_pool == NULL) {
		// Not being able to blur is no reason to lose the frame
		pixman_region32_fini(&clip);
		return;
	}

	// Compute what blur reads at every level
	pixman_region32_t need;
	pixman_region32_init(&need);
	wlr_region_expand(&need, &clip, wlr_render_blur_get_distance(passes, options->size));
	pixman_region32_intersect_rect(&need, &need, 0, 0, width, height);

	// The frame cannot be read while rendering, so end the render pass
	vkCmdNextSubpass(cb, VK_SUBPASS_CONTENTS_INLINE);
	vkCmdEndRenderPass(cb);
	memory_barrier(cb,
		VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
		VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);

	pass->blur_pyramid = pyramid;
	for (int i = 0; i < passes; i++) {
		if (!pyramid->levels[i].initialized) {
			init_level(cb, &pyramid->levels[i]);
		}
	}

	// Halve the frame `passes` times
	VkDescriptorSet src_ds = buffer->two_pass.blend_sample_ds;
	uint32_t src_width = width, src_height = height;
	for (int i = 0; i < passes; i++) {
		const struct wlr_vk_blur_level *level = &pyramid->levels[i];
		write_level(renderer, cb, renderer->blur.down_pipe, level, i + 1, &need,
			src_ds, src_width, src_height, options->size);
		src_ds = level->ds;
		src_width = level->width;
		src_height = level->height;
	}
	// and double it back, up to the first level
	for (int i = passes - 2; i >= 0; i--) {
		const struct wlr_vk_blur_level *src = &pyramid->levels[i + 1];
		write_level(renderer, cb, renderer->blur.up_pipe, &pyramid->levels[i],
			i + 1, &need, src->ds, src->width, src->height, options->size);
	}
	pixman_region32_fini(&need);

	// Back to the frame
	memory_barrier(cb,
		VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT,
		VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
		VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
	VkRenderPassBeginInfo rp_info = {
		.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
		.renderArea = { .extent = { width, height } },
		.renderPass = pass->render_setup->render_pass,
		.framebuffer = pass->render_buffer_out->framebuffer,
	};
	vkCmdBeginRenderPass(cb, &rp_info, VK_SUBPASS_CONTENTS_INLINE);
	vkCmdSetViewport(cb, 0, 1, &(VkViewport){
		.width = width,
		.height = height,
		.maxDepth = 1,
	});

	// Level 0 is what goes into the frame
	const struct wlr_vk_blur_level *first = &pyramid->levels[0];
	vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, frame_pipeline);
	pass->bound_pipeline = frame_pipeline;
	vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS,
		renderer->blur.pipe_layout, 0, 1, &first->ds, 0, NULL);

	struct wlr_vk_frag_blur_pcr_data pcr_data = {
		.box = { box->x, box->y, box->width, box->height },
		.src_size = { first->width, first->height },
		.size = options->size,
		.alpha = options->alpha,
		.radius_top = options->radius_top,
		.radius_bottom = options->radius_bottom,
		.swap_xy = options->swap_xy,
		.flip_x = options->flip_x,
		.flip_y = options->flip_y,
	};
	vkCmdPushConstants(cb, renderer->blur.pipe_layout,
		VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pcr_data), &pcr_data);

	draw_rects(cb, &clip);

	int rects_len;
	const pixman_box32_t *rects = pixman_region32_rectangles(&clip, &rects_len);
	for (int i = 0; i < rects_len; i++) {
		rect_union_add(&pass->updated_region, &rects[i]);
	}

	pixman_region32_fini(&clip);
}
