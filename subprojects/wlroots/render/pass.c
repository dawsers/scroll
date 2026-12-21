#include <assert.h>
#include <math.h>
#include <string.h>
#include <wlr/render/interface.h>

void wlr_render_pass_init(struct wlr_render_pass *render_pass,
		const struct wlr_render_pass_impl *impl) {
	assert(impl->submit && impl->add_texture && impl->add_rect &&
		   impl->add_decoration && impl->add_shadow);
	*render_pass = (struct wlr_render_pass){
		.impl = impl,
	};
}

bool wlr_render_pass_submit(struct wlr_render_pass *render_pass) {
	return render_pass->impl->submit(render_pass);
}

void wlr_render_pass_add_texture(struct wlr_render_pass *render_pass,
		const struct wlr_render_texture_options *options) {
	// make sure the texture source box does not try and sample outside of the
	// texture
	if (!wlr_fbox_empty(&options->src_box)) {
		const struct wlr_fbox *box = &options->src_box;
		assert(box->x >= 0 && box->y >= 0 &&
		(uint32_t)(box->x + box->width) <= options->texture->width &&
		(uint32_t)(box->y + box->height) <= options->texture->height);
	}

	render_pass->impl->add_texture(render_pass, options);
}

void wlr_render_pass_add_rect(struct wlr_render_pass *render_pass,
		const struct wlr_render_rect_options *options) {
	assert(options->box.width >= 0 && options->box.height >= 0);
	render_pass->impl->add_rect(render_pass, options);
}

void wlr_render_pass_add_decoration(struct wlr_render_pass *render_pass,
		const struct wlr_render_decoration_options *options) {
	render_pass->impl->add_decoration(render_pass, options);
}

void wlr_render_pass_add_shadow(struct wlr_render_pass *render_pass,
		const struct wlr_render_shadow_options *options) {
	render_pass->impl->add_shadow(render_pass, options);
}

void wlr_render_pass_add_blur(struct wlr_render_pass *render_pass,
		const struct wlr_render_blur_options *options) {
	if (render_pass->impl->add_blur == NULL) {
		return;
	}
	assert(options->passes >= 1 && options->passes <= WLR_RENDER_BLUR_MAX_PASSES);
	render_pass->impl->add_blur(render_pass, options);
}

int wlr_render_blur_get_distance(int passes, float size) {
	// The blur halves the image `passes` times, then doubles it back.
	//
	// Halving into level i reads level i - 1 up to `size` texels away from
	// the centre, and bilinear filtering takes in less than one more texel.
	// A texel of level i - 1 is 2^(i-1) pixels:
	//     (size + 1) * 2^(i-1) pixels.
	//
	// Doubling into level i reads level i + 1 up to size / 2 texels away,
	// plus less than one texel:
	//     (size / 2 + 1) * 2^(i+1) pixels.
	//
	// Both sums over all the levels are a multiple of 2^passes - 1.
	double distance = ceil((2.0 * size + 3.0) * ((1 << passes) - 1));

	// Avoid overflow by clamping the maximum distance
	const double max = 1 << 20;
	return distance > 0 ? (distance < max ? distance : max) : 0;
}

void wlr_render_texture_options_get_src_box(const struct wlr_render_texture_options *options,
		struct wlr_fbox *box) {
	*box = options->src_box;
	if (wlr_fbox_empty(box)) {
		*box = (struct wlr_fbox){
			.width = options->texture->width,
			.height = options->texture->height,
		};
	}
}

void wlr_render_texture_options_get_dst_box(const struct wlr_render_texture_options *options,
		struct wlr_box *box) {
	*box = options->dst_box;
	if (wlr_box_empty(box)) {
		box->width = options->texture->width;
		box->height = options->texture->height;
	}
}

float wlr_render_texture_options_get_alpha(const struct wlr_render_texture_options *options) {
	if (options->alpha == NULL) {
		return 1;
	}
	return *options->alpha;
}

void wlr_render_rect_options_get_box(const struct wlr_render_rect_options *options,
		const struct wlr_buffer *buffer, struct wlr_box *box) {
	if (wlr_box_empty(&options->box)) {
		*box = (struct wlr_box){
			.width = buffer->width,
			.height = buffer->height,
		};

		return;
	}

	*box = options->box;
}
