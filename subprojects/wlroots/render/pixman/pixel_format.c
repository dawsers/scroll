#include <drm_fourcc.h>
#include <wlr/util/log.h>

#include "render/pixman.h"

uint32_t get_pixman_format_from_drm(uint32_t fmt) {
	for (size_t i = 0; i < pixman_pixel_formats_len; ++i) {
		struct wlr_pixman_pixel_format entry = pixman_pixel_formats[i];
		if (entry.pixman_format != 0 && entry.drm_format == fmt) {
			return entry.pixman_format;
		}
	}

	wlr_log(WLR_ERROR, "DRM format 0x%"PRIX32" has no pixman equivalent", fmt);
	return 0;
}

uint32_t get_drm_format_from_pixman(pixman_format_code_t fmt) {
	for (size_t i = 0; i < pixman_pixel_formats_len; ++i) {
		struct wlr_pixman_pixel_format entry = pixman_pixel_formats[i];
		if (entry.pixman_format != 0 && entry.pixman_format == fmt) {
			return entry.drm_format;
		}
	}

	wlr_log(WLR_ERROR, "pixman format 0x%"PRIX32" has no drm equivalent", fmt);
	return DRM_FORMAT_INVALID;
}
