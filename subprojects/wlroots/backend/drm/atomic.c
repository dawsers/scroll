#include <assert.h>
#include <drm_fourcc.h>
#include <stdlib.h>
#include <stdio.h>
#include <unistd.h>
#include <wlr/render/drm_syncobj.h>
#include <wlr/util/box.h>
#include <wlr/util/log.h>
#include <xf86drmMode.h>
#include "backend/drm/drm.h"
#include "backend/drm/fb.h"
#include "backend/drm/iface.h"
#include "backend/drm/util.h"
#include "render/color.h"

static char *atomic_commit_flags_str(uint32_t flags) {
	const char *const l[] = {
		(flags & DRM_MODE_PAGE_FLIP_EVENT) ? "PAGE_FLIP_EVENT" : NULL,
		(flags & DRM_MODE_PAGE_FLIP_ASYNC) ? "PAGE_FLIP_ASYNC" : NULL,
		(flags & DRM_MODE_ATOMIC_TEST_ONLY) ? "ATOMIC_TEST_ONLY" : NULL,
		(flags & DRM_MODE_ATOMIC_NONBLOCK) ? "ATOMIC_NONBLOCK" : NULL,
		(flags & DRM_MODE_ATOMIC_ALLOW_MODESET) ? "ATOMIC_ALLOW_MODESET" : NULL,
	};

	char *buf = NULL;
	size_t size = 0;
	FILE *f = open_memstream(&buf, &size);
	if (f == NULL) {
		return NULL;
	}

	for (size_t i = 0; i < sizeof(l) / sizeof(l[0]); i++) {
		if (l[i] == NULL) {
			continue;
		}
		if (ftell(f) > 0) {
			fprintf(f, " | ");
		}
		fprintf(f, "%s", l[i]);
	}

	if (ftell(f) == 0) {
		fprintf(f, "none");
	}

	fclose(f);

	return buf;
}

static bool atomic_commit(drmModeAtomicReq *req, struct wlr_drm_backend *drm,
		const struct wlr_drm_device_state *state,
		struct wlr_drm_page_flip *page_flip, uint32_t flags) {
	int ret = drmModeAtomicCommit(drm->fd, req, flags, page_flip);
	if (ret != 0) {
		enum wlr_log_importance log_level = WLR_ERROR;
		if (flags & DRM_MODE_ATOMIC_TEST_ONLY) {
			log_level = WLR_DEBUG;
		}

		if (state->connectors_len == 1) {
			struct wlr_drm_connector *conn = state->connectors[0].connector;
			wlr_drm_conn_log_errno(conn, log_level, "Atomic commit failed");
		} else {
			wlr_log_errno(log_level, "Atomic commit failed");
		}
		char *flags_str = atomic_commit_flags_str(flags);
		wlr_log(WLR_DEBUG, "(Atomic commit flags: %s)",
			flags_str ? flags_str : "<error>");
		free(flags_str);
		return false;
	}

	return true;
}

static bool atomic_add(drmModeAtomicReq *req, uint32_t id, uint32_t prop, uint64_t val) {
	if (drmModeAtomicAddProperty(req, id, prop, val) < 0) {
		wlr_log_errno(WLR_ERROR, "Failed to add atomic DRM property");
		return false;
	}
	return true;
}

static bool create_mode_blob(struct wlr_drm_connector *conn,
		const struct wlr_drm_connector_state *state, uint32_t *blob_id) {
	if (!state->active) {
		*blob_id = 0;
		return true;
	}

	if (drmModeCreatePropertyBlob(conn->backend->fd, &state->mode,
			sizeof(drmModeModeInfo), blob_id)) {
		wlr_log_errno(WLR_ERROR, "Unable to create mode property blob");
		return false;
	}

	return true;
}

static bool create_gamma_lut_blob(struct wlr_drm_backend *drm,
		size_t size, const uint16_t *lut, uint32_t *blob_id) {
	if (size == 0) {
		*blob_id = 0;
		return true;
	}

	struct drm_color_lut *gamma = malloc(size * sizeof(*gamma));
	if (gamma == NULL) {
		wlr_log(WLR_ERROR, "Failed to allocate gamma table");
		return false;
	}

	const uint16_t *r = lut;
	const uint16_t *g = lut + size;
	const uint16_t *b = lut + 2 * size;
	for (size_t i = 0; i < size; i++) {
		gamma[i].red = r[i];
		gamma[i].green = g[i];
		gamma[i].blue = b[i];
	}

	if (drmModeCreatePropertyBlob(drm->fd, gamma,
			size * sizeof(*gamma), blob_id) != 0) {
		wlr_log_errno(WLR_ERROR, "Unable to create gamma LUT property blob");
		free(gamma);
		return false;
	}
	free(gamma);

	return true;
}

bool create_fb_damage_clips_blob(struct wlr_drm_backend *drm,
		int width, int height, const pixman_region32_t *damage, uint32_t *blob_id) {
	pixman_region32_t clipped;
	pixman_region32_init(&clipped);
	pixman_region32_intersect_rect(&clipped, damage, 0, 0, width, height);

	int rects_len;
	const pixman_box32_t *rects = pixman_region32_rectangles(&clipped, &rects_len);

	int ret;
	if (rects_len > 0) {
		ret = drmModeCreatePropertyBlob(drm->fd, rects, sizeof(*rects) * rects_len, blob_id);
	} else {
		ret = 0;
		*blob_id = 0;
	}
	pixman_region32_fini(&clipped);
	if (ret != 0) {
		wlr_log_errno(WLR_ERROR, "Failed to create FB_DAMAGE_CLIPS property blob");
		return false;
	}

	return true;
}

static uint8_t convert_cta861_eotf(enum wlr_color_transfer_function tf) {
	switch (tf) {
	case WLR_COLOR_TRANSFER_FUNCTION_SRGB:
		abort(); // unsupported
	case WLR_COLOR_TRANSFER_FUNCTION_ST2084_PQ:
		return 2;
	case WLR_COLOR_TRANSFER_FUNCTION_EXT_LINEAR:
		abort(); // unsupported
	case WLR_COLOR_TRANSFER_FUNCTION_GAMMA22:
		abort(); // unsupported
	case WLR_COLOR_TRANSFER_FUNCTION_BT1886:
		abort(); // unsupported
	}
	abort(); // unreachable
}

static uint16_t convert_cta861_color_coord(double v) {
	if (v < 0) {
		v = 0;
	}
	if (v > 1) {
		v = 1;
	}
	return (uint16_t)round(v * 50000);
}

static bool create_hdr_output_metadata_blob(struct wlr_drm_backend *drm,
		const struct wlr_output_image_description *img_desc, uint32_t *blob_id) {
	if (img_desc == NULL) {
		*blob_id = 0;
		return true;
	}

	struct hdr_output_metadata metadata = {
		.metadata_type = 0,
		.hdmi_metadata_type1 = {
			.eotf = convert_cta861_eotf(img_desc->transfer_function),
			.metadata_type = 0,
			.display_primaries = {
				{
					.x = convert_cta861_color_coord(img_desc->mastering_display_primaries.red.x),
					.y = convert_cta861_color_coord(img_desc->mastering_display_primaries.red.y),
				},
				{
					.x = convert_cta861_color_coord(img_desc->mastering_display_primaries.green.x),
					.y = convert_cta861_color_coord(img_desc->mastering_display_primaries.green.y),
				},
				{
					.x = convert_cta861_color_coord(img_desc->mastering_display_primaries.blue.x),
					.y = convert_cta861_color_coord(img_desc->mastering_display_primaries.blue.y),
				},
			},
			.white_point = {
				.x = convert_cta861_color_coord(img_desc->mastering_display_primaries.white.x),
				.y = convert_cta861_color_coord(img_desc->mastering_display_primaries.white.y),
			},
			.max_display_mastering_luminance = img_desc->mastering_luminance.max,
			.min_display_mastering_luminance = img_desc->mastering_luminance.min * 10000,
			.max_cll = img_desc->max_cll,
			.max_fall = img_desc->max_fall,
		},
	};
	if (drmModeCreatePropertyBlob(drm->fd, &metadata, sizeof(metadata), blob_id) != 0) {
		wlr_log_errno(WLR_ERROR, "Failed to create HDR_OUTPUT_METADATA property");
		return false;
	}
	return true;
}

static uint64_t convert_primaries_to_colorspace(uint32_t primaries) {
	switch (primaries) {
	case 0:
		return 0; // Default
	case WLR_COLOR_NAMED_PRIMARIES_BT2020:
		return 9; // BT2020_RGB
	}
	abort(); // unreachable
}

static bool convert_color_encoding(enum wlr_color_encoding encoding, uint32_t *out) {
	switch (encoding) {
	case WLR_COLOR_ENCODING_NONE:
	case WLR_COLOR_ENCODING_BT601:
		*out = WLR_DRM_COLOR_YCBCR_BT601;
		break;
	case WLR_COLOR_ENCODING_BT709:
		*out = WLR_DRM_COLOR_YCBCR_BT709;
		break;
	case WLR_COLOR_ENCODING_BT2020:
		*out = WLR_DRM_COLOR_YCBCR_BT2020;
		break;
	default:
		wlr_log(WLR_DEBUG, "Unsupported color encoding %d", encoding);
		return false;
	}
	return true;
}

static uint32_t convert_color_range(enum wlr_color_range range) {
	switch (range) {
	case WLR_COLOR_RANGE_NONE:
	case WLR_COLOR_RANGE_LIMITED:
		return WLR_DRM_COLOR_YCBCR_LIMITED_RANGE;
	case WLR_COLOR_RANGE_FULL:
		return WLR_DRM_COLOR_YCBCR_FULL_RANGE;
	}
	abort(); // unreachable
}

static uint64_t max_bpc_for_format(uint32_t format) {
	switch (format) {
	case DRM_FORMAT_XRGB2101010:
	case DRM_FORMAT_ARGB2101010:
	case DRM_FORMAT_XBGR2101010:
	case DRM_FORMAT_ABGR2101010:
		return 10;
	case DRM_FORMAT_XBGR16161616F:
	case DRM_FORMAT_ABGR16161616F:
	case DRM_FORMAT_XBGR16161616:
	case DRM_FORMAT_ABGR16161616:
		return 16;
	default:
		return 8;
	}
}

static uint64_t pick_max_bpc(struct wlr_drm_connector *conn, struct wlr_drm_fb *fb) {
	uint32_t format = DRM_FORMAT_INVALID;
	struct wlr_dmabuf_attributes attribs = {0};
	if (wlr_buffer_get_dmabuf(fb->wlr_buf, &attribs)) {
		format = attribs.format;
	}

	uint64_t target_bpc = max_bpc_for_format(format);
	if (target_bpc < conn->max_bpc_bounds[0]) {
		target_bpc = conn->max_bpc_bounds[0];
	}
	if (target_bpc > conn->max_bpc_bounds[1]) {
		target_bpc = conn->max_bpc_bounds[1];
	}
	return target_bpc;
}

static void destroy_blob(struct wlr_drm_backend *drm, uint32_t id) {
	if (id == 0) {
		return;
	}
	if (drmModeDestroyPropertyBlob(drm->fd, id) != 0) {
		wlr_log_errno(WLR_ERROR, "Failed to destroy blob");
	}
}

static void commit_blob(struct wlr_drm_backend *drm,
		uint32_t *current, uint32_t next) {
	if (*current == next) {
		return;
	}
	destroy_blob(drm, *current);
	*current = next;
}

static void rollback_blob(struct wlr_drm_backend *drm,
		uint32_t *current, uint32_t next) {
	if (*current == next) {
		return;
	}
	destroy_blob(drm, next);
}

bool drm_atomic_connector_prepare(struct wlr_drm_connector_state *state, bool modeset) {
	struct wlr_drm_connector *conn = state->connector;
	struct wlr_drm_backend *drm = conn->backend;
	struct wlr_output *output = &conn->output;
	struct wlr_drm_crtc *crtc = conn->crtc;

	uint32_t mode_id = crtc->mode_id;
	if (modeset) {
		if (!create_mode_blob(conn, state, &mode_id)) {
			return false;
		}
	}

	uint32_t gamma_lut = crtc->gamma_lut;
	if (state->base->committed & WLR_OUTPUT_STATE_COLOR_TRANSFORM) {
		size_t dim = 0;
		uint16_t *lut = NULL;
		if (state->base->color_transform != NULL) {
			struct wlr_color_transform_lut_3x1d *tr =
				wlr_color_transform_lut_3x1d_from_base(state->base->color_transform);
			dim = tr->dim;
			lut = tr->lut_3x1d;
		}

		if (crtc->props.gamma_lut != 0) {
			if (!create_gamma_lut_blob(drm, dim, lut, &gamma_lut)) {
				return false;
			}
		} else if (crtc->legacy_gamma_size != 0) {
			// Fallback to legacy gamma interface when gamma properties are not
			// available (can happen on older Intel GPUs that support gamma but not
			// degamma).
			if (!drm_legacy_crtc_set_gamma(drm, crtc, dim, lut)) {
				return false;
			}
		} else if (lut != NULL) {
			wlr_drm_conn_log(conn, WLR_DEBUG,
				"Color transform not supported: CRTC has no gamma LUT");
			return false;
		}
		// Resetting the gamma LUT of a CRTC without one is a no-op
	}

	uint32_t fb_damage_clips = 0;
	if ((state->base->committed & WLR_OUTPUT_STATE_DAMAGE) &&
			crtc->primary->props.fb_damage_clips != 0) {
		create_fb_damage_clips_blob(drm, state->primary_fb->wlr_buf->width,
			state->primary_fb->wlr_buf->height, &state->base->damage, &fb_damage_clips);
	}

	int in_fence_fd = -1;
	if (state->wait_timeline != NULL) {
		in_fence_fd = wlr_drm_syncobj_timeline_export_sync_file(state->wait_timeline,
			state->wait_point);
		if (in_fence_fd < 0) {
			return false;
		}
	}

	bool prev_vrr_enabled =
		output->adaptive_sync_status == WLR_OUTPUT_ADAPTIVE_SYNC_ENABLED;
	bool vrr_enabled = prev_vrr_enabled;
	if ((state->base->committed & WLR_OUTPUT_STATE_ADAPTIVE_SYNC_ENABLED)) {
		if (state->base->adaptive_sync_enabled && !output->adaptive_sync_supported) {
			return false;
		}
		vrr_enabled = state->base->adaptive_sync_enabled;
	}

	uint32_t colorspace = conn->colorspace;
	if (state->base->committed & WLR_OUTPUT_STATE_IMAGE_DESCRIPTION) {
		colorspace = convert_primaries_to_colorspace(
			state->base->image_description ? state->base->image_description->primaries : 0);
	}

	uint32_t hdr_output_metadata = conn->hdr_output_metadata;
	if ((state->base->committed & WLR_OUTPUT_STATE_IMAGE_DESCRIPTION) &&
			!create_hdr_output_metadata_blob(drm, state->base->image_description, &hdr_output_metadata)) {
		return false;
	}

	if ((state->base->committed & WLR_OUTPUT_STATE_COLOR_REPRESENTATION)) {
		if (crtc->primary->props.color_encoding == 0) {
			wlr_log(WLR_DEBUG, "Plane %"PRIu32" is missing the COLOR_ENCODING property",
				crtc->primary->id);
			return false;
		}
		if (crtc->primary->props.color_range == 0) {
			wlr_log(WLR_DEBUG, "Plane %"PRIu32" is missing the COLOR_RANGE property",
				crtc->primary->id);
			return false;
		}
	}

	uint32_t color_encoding;
	if (!convert_color_encoding(state->base->color_encoding, &color_encoding)) {
		return false;
	}
	uint32_t color_range = convert_color_range(state->base->color_range);

	state->mode_id = mode_id;
	state->gamma_lut = gamma_lut;
	state->fb_damage_clips = fb_damage_clips;
	state->primary_in_fence_fd = in_fence_fd;
	state->primary_color_encoding = color_encoding;
	state->primary_color_range = color_range;
	state->vrr_enabled = vrr_enabled;
	state->colorspace = colorspace;
	state->hdr_output_metadata = hdr_output_metadata;
	return true;
}

void drm_atomic_connector_apply_commit(struct wlr_drm_connector_state *state) {
	struct wlr_drm_connector *conn = state->connector;
	struct wlr_drm_crtc *crtc = conn->crtc;
	struct wlr_drm_backend *drm = conn->backend;

	if (!crtc->own_mode_id) {
		crtc->mode_id = 0; // don't try to delete previous master's blobs
	}
	crtc->own_mode_id = true;
	commit_blob(drm, &crtc->mode_id, state->mode_id);
	commit_blob(drm, &crtc->gamma_lut, state->gamma_lut);
	commit_blob(drm, &conn->hdr_output_metadata, state->hdr_output_metadata);

	conn->output.adaptive_sync_status = state->vrr_enabled ?
		WLR_OUTPUT_ADAPTIVE_SYNC_ENABLED : WLR_OUTPUT_ADAPTIVE_SYNC_DISABLED;

	destroy_blob(drm, state->fb_damage_clips);
	if (state->primary_in_fence_fd >= 0) {
		close(state->primary_in_fence_fd);
	}

	conn->colorspace = state->colorspace;
}

void drm_atomic_connector_rollback_commit(struct wlr_drm_connector_state *state) {
	struct wlr_drm_connector *conn = state->connector;
	struct wlr_drm_crtc *crtc = conn->crtc;
	struct wlr_drm_backend *drm = conn->backend;

	rollback_blob(drm, &crtc->mode_id, state->mode_id);
	rollback_blob(drm, &crtc->gamma_lut, state->gamma_lut);
	rollback_blob(drm, &conn->hdr_output_metadata, state->hdr_output_metadata);

	destroy_blob(drm, state->fb_damage_clips);
	if (state->primary_in_fence_fd >= 0) {
		close(state->primary_in_fence_fd);
	}
}

static bool plane_disable(drmModeAtomicReq *req, struct wlr_drm_plane *plane) {
	uint32_t id = plane->id;
	const struct wlr_drm_plane_props *props = &plane->props;
	return atomic_add(req, id, props->fb_id, 0) &&
		atomic_add(req, id, props->crtc_id, 0);
}

/** Convert to 16.16 fixed point for SRC_* plane properties */
uint64_t to_fp16(double v) {
	return (uint64_t)round(v * (1 << 16));
}

static bool set_plane_props(drmModeAtomicReq *req, struct wlr_drm_backend *drm,
		struct wlr_drm_plane *plane, struct wlr_drm_fb *fb, uint32_t crtc_id,
		const struct wlr_box *dst_box, const struct wlr_fbox *src_box) {
	uint32_t id = plane->id;
	const struct wlr_drm_plane_props *props = &plane->props;

	if (fb == NULL) {
		wlr_log(WLR_ERROR, "Failed to acquire FB for plane %"PRIu32, plane->id);
		return false;
	}

	return atomic_add(req, id, props->src_x, to_fp16(src_box->x)) &&
		atomic_add(req, id, props->src_y, to_fp16(src_box->y)) &&
		atomic_add(req, id, props->src_w, to_fp16(src_box->width)) &&
		atomic_add(req, id, props->src_h, to_fp16(src_box->height)) &&
		atomic_add(req, id, props->fb_id, fb->id) &&
		atomic_add(req, id, props->crtc_id, crtc_id) &&
		atomic_add(req, id, props->crtc_x, dst_box->x) &&
		atomic_add(req, id, props->crtc_y, dst_box->y) &&
		atomic_add(req, id, props->crtc_w, dst_box->width) &&
		atomic_add(req, id, props->crtc_h, dst_box->height);
}

bool drm_atomic_connector_set_props(drmModeAtomicReq *req,
		const struct wlr_drm_connector_state *state, bool modeset) {
	struct wlr_drm_connector *conn = state->connector;
	bool ok = true;

	ok = ok && atomic_add(req, conn->id, conn->props.crtc_id,
		state->active ? conn->crtc->id : 0);
	if (!state->active) {
		return ok;
	}

	if (modeset && conn->props.link_status != 0) {
		ok = ok && atomic_add(req, conn->id, conn->props.link_status,
			DRM_MODE_LINK_STATUS_GOOD);
	}
	if (conn->props.content_type != 0) {
		ok = ok && atomic_add(req, conn->id, conn->props.content_type,
			DRM_MODE_CONTENT_TYPE_GRAPHICS);
	}
	if (modeset && conn->props.max_bpc != 0 && conn->max_bpc_bounds[1] != 0) {
		ok = ok && atomic_add(req, conn->id, conn->props.max_bpc, pick_max_bpc(conn, state->primary_fb));
	}
	if (conn->props.colorspace != 0) {
		ok = ok && atomic_add(req, conn->id, conn->props.colorspace, state->colorspace);
	}
	if (conn->props.hdr_output_metadata != 0) {
		ok = ok && atomic_add(req, conn->id, conn->props.hdr_output_metadata, state->hdr_output_metadata);
	}

	return ok;
}

bool drm_atomic_crtc_set_props(drmModeAtomicReq *req,
		const struct wlr_drm_connector_state *state) {
	struct wlr_drm_crtc *crtc = state->connector->crtc;
	bool ok = true;

	ok = ok && atomic_add(req, crtc->id, crtc->props.mode_id, state->mode_id);
	ok = ok && atomic_add(req, crtc->id, crtc->props.active, state->active);
	if (!state->active) {
		return ok;
	}

	if (crtc->props.gamma_lut != 0) {
		ok = ok && atomic_add(req, crtc->id, crtc->props.gamma_lut, state->gamma_lut);
	}
	if (crtc->props.vrr_enabled != 0) {
		ok = ok && atomic_add(req, crtc->id, crtc->props.vrr_enabled, state->vrr_enabled);
	}

	return ok;
}

static bool set_plane_in_fence_fd(drmModeAtomicReq *req,
		struct wlr_drm_plane *plane, int sync_file_fd) {
	if (!plane->props.in_fence_fd) {
		wlr_log(WLR_ERROR, "Plane %"PRIu32 " is missing the IN_FENCE_FD property",
			plane->id);
		return false;
	}

	return atomic_add(req, plane->id, plane->props.in_fence_fd, sync_file_fd);
}

static bool set_primary_plane_props(drmModeAtomicReq *req,
		struct wlr_drm_connector_state *state) {
	struct wlr_drm_connector *conn = state->connector;
	struct wlr_drm_crtc *crtc = conn->crtc;
	struct wlr_drm_plane *plane = crtc->primary;
	bool ok = true;

	ok = ok && set_plane_props(req, conn->backend, plane, state->primary_fb, crtc->id,
		&state->primary_viewport.dst_box, &state->primary_viewport.src_box);
	if (plane->props.color_encoding != 0) {
		ok = ok && atomic_add(req, plane->id,
			plane->props.color_encoding, state->primary_color_encoding);
	}
	if (plane->props.color_range != 0) {
		ok = ok && atomic_add(req, plane->id,
			plane->props.color_range, state->primary_color_range);
	}
	if (plane->props.fb_damage_clips != 0) {
		ok = ok && atomic_add(req, plane->id,
			plane->props.fb_damage_clips, state->fb_damage_clips);
	}
	if (state->primary_in_fence_fd >= 0) {
		ok = ok && set_plane_in_fence_fd(req, plane, state->primary_in_fence_fd);
	}

	return ok;
}

static bool set_cursor_plane_props(drmModeAtomicReq *req,
		struct wlr_drm_connector_state *state) {
	struct wlr_drm_connector *conn = state->connector;
	struct wlr_drm_crtc *crtc = conn->crtc;
	struct wlr_drm_plane *plane = crtc->cursor;

	if (!drm_connector_is_cursor_visible(conn)) {
		return plane_disable(req, plane);
	}

	bool ok = true;

	struct wlr_fbox cursor_src = {
		.width = state->cursor_fb->wlr_buf->width,
		.height = state->cursor_fb->wlr_buf->height,
	};
	struct wlr_box cursor_dst = {
		.x = conn->cursor_x,
		.y = conn->cursor_y,
		.width = state->cursor_fb->wlr_buf->width,
		.height = state->cursor_fb->wlr_buf->height,
	};
	ok = ok && set_plane_props(req, conn->backend, plane, state->cursor_fb,
		crtc->id, &cursor_dst, &cursor_src);
	if (conn->backend->has_cursor_plane_hotspot) {
		ok = ok && atomic_add(req, plane->id,
			plane->props.hotspot_x, conn->cursor_hotspot_x);
		ok = ok && atomic_add(req, plane->id,
			plane->props.hotspot_y, conn->cursor_hotspot_y);
	}

	return ok;
}

static bool atomic_connector_add(drmModeAtomicReq *req,
		struct wlr_drm_connector_state *state, bool modeset) {
	struct wlr_drm_connector *conn = state->connector;
	struct wlr_drm_crtc *crtc = conn->crtc;
	bool active = state->active;
	bool ok = true;

	ok = ok && drm_atomic_connector_set_props(req, state, modeset);
	ok = ok && drm_atomic_crtc_set_props(req, state);
	if (active) {
		ok = ok && set_primary_plane_props(req, state);
		if (crtc->cursor) {
			ok = ok && set_cursor_plane_props(req, state);
		}
	} else {
		ok = ok && plane_disable(req, crtc->primary);
		if (crtc->cursor) {
			ok = ok && plane_disable(req, crtc->cursor);
		}
	}

	return ok;
}

static bool atomic_device_commit(struct wlr_drm_backend *drm,
		const struct wlr_drm_device_state *state,
		struct wlr_drm_page_flip *page_flip, uint32_t flags, bool test_only) {
	bool ok = false;
	drmModeAtomicReq *req = NULL;

	for (size_t i = 0; i < state->connectors_len; i++) {
		if (!drm_atomic_connector_prepare(&state->connectors[i], state->modeset)) {
			goto out;
		}
	}

	req = drmModeAtomicAlloc();
	if (!req) {
		wlr_log_errno(WLR_ERROR, "Allocation failed");
		goto out;
	}

	for (size_t i = 0; i < state->connectors_len; i++) {
		if (!atomic_connector_add(req, &state->connectors[i], state->modeset)) {
			goto out;
		}
	}

	if (test_only) {
		flags |= DRM_MODE_ATOMIC_TEST_ONLY;
	}
	if (state->modeset) {
		flags |= DRM_MODE_ATOMIC_ALLOW_MODESET;
	}
	if (state->nonblock) {
		flags |= DRM_MODE_ATOMIC_NONBLOCK;
	}

	ok = atomic_commit(req, drm, state, page_flip, flags);

out:
	drmModeAtomicFree(req);

	for (size_t i = 0; i < state->connectors_len; i++) {
		struct wlr_drm_connector_state *conn_state = &state->connectors[i];
		if (ok && !test_only) {
			drm_atomic_connector_apply_commit(conn_state);
		} else {
			drm_atomic_connector_rollback_commit(conn_state);
		}
	}

	return ok;
}

const struct wlr_drm_interface atomic_iface = {
	.commit = atomic_device_commit,
};
