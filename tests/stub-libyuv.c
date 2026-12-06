// SPDX-License-Identifier: GPL-2.0-only
/* Stand-in libyuv.so.0 for tests/helper-tests.sh: only the symbol trigger6-fast looks up. */
#include <stdint.h>

int ARGBToNV12(const uint8_t *src, int src_stride, uint8_t *y, int y_stride,
	       uint8_t *uv, int uv_stride, int width, int height);

int ARGBToNV12(const uint8_t *src, int src_stride, uint8_t *y, int y_stride,
	       uint8_t *uv, int uv_stride, int width, int height)
{
	(void)src; (void)src_stride; (void)y; (void)y_stride;
	(void)uv; (void)uv_stride; (void)width; (void)height;
	return 0;
}
