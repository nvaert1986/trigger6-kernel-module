// SPDX-License-Identifier: GPL-2.0-only
/*
 * KUnit tests for the EDID mode limits in trigger6_connector.c. Included at
 * the end of that file when the module is built with T6_KUNIT=1 (see
 * tests/README.md). The EDID data is invented for the tests.
 */
#include <kunit/test.h>

static void t6_test_limits_edid(u8 *edid)
{
	static const u8 header[8] = { 0x00, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x00 };
	/* 1920x1080@60 CEA-861 detailed timing */
	static const u8 dtd[18] = {
		0x02, 0x3a, 0x80, 0x18, 0x71, 0x38, 0x2d, 0x40, 0x58,
		0x2c, 0x45, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x1e,
	};
	/* Range limits: 56-76 Hz vertical, 30-83 kHz horizontal, 170 MHz */
	static const u8 range[18] = {
		0x00, 0x00, 0x00, 0xfd, 0x00, 0x38, 0x4c, 0x1e, 0x53,
		0x11, 0x00, 0x0a, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20,
	};

	memset(edid, 0, 128);
	memcpy(edid, header, sizeof(header));
	edid[0x12] = 1;
	edid[0x13] = 4;
	edid[0x23] = 0x21;	/* established 640x480@60 and 800x600@60 */
	edid[0x24] = 0x08;	/* established 1024x768@60 */
	memset(edid + 0x26, 0x01, 16);	/* standard timings unused */
	edid[0x26] = 0x81;	/* standard timing 1280x1024@60 (5:4) */
	edid[0x27] = 0x80;
	memcpy(edid + 0x36, dtd, sizeof(dtd));
	memcpy(edid + 0x36 + 18, range, sizeof(range));
}

static void t6_test_mode(struct drm_display_mode *mode, int clock, int w,
			 int htotal, int h, int vtotal)
{
	memset(mode, 0, sizeof(*mode));
	mode->clock = clock;
	mode->hdisplay = w;
	mode->hsync_start = w + 8;
	mode->hsync_end = w + 16;
	mode->htotal = htotal;
	mode->vdisplay = h;
	mode->vsync_start = h + 2;
	mode->vsync_end = h + 4;
	mode->vtotal = vtotal;
}

static void t6_test_parse_edid_limits(struct kunit *test)
{
	struct t6_edid_limits lim;
	bool found_1080 = false, found_1280 = false;
	unsigned int i;
	u8 edid[128];

	t6_test_limits_edid(edid);
	t6_parse_edid_limits(edid, &lim);
	KUNIT_EXPECT_EQ(test, lim.min_vfreq, 56);
	KUNIT_EXPECT_EQ(test, lim.max_vfreq, 76);
	KUNIT_EXPECT_EQ(test, lim.max_clock_khz, 170000);
	for (i = 0; i < lim.count; i++) {
		found_1080 |= lim.w[i] == 1920 && lim.h[i] == 1080;
		found_1280 |= lim.w[i] == 1280 && lim.h[i] == 1024;
	}
	KUNIT_EXPECT_TRUE(test, found_1080);
	KUNIT_EXPECT_TRUE(test, found_1280);
}

static void t6_test_edid_limits_allow(struct kunit *test)
{
	struct t6_edid_limits lim, none = { };
	struct drm_display_mode mode;
	u8 edid[128];

	t6_test_limits_edid(edid);
	t6_parse_edid_limits(edid, &lim);

	t6_test_mode(&mode, 148500, 1920, 2200, 1080, 1125);	/* 60 Hz */
	KUNIT_EXPECT_TRUE(test, t6_edid_limits_allow(&lim, &mode));
	t6_test_mode(&mode, 154000, 1920, 2080, 1200, 1235);	/* larger than listed */
	KUNIT_EXPECT_FALSE(test, t6_edid_limits_allow(&lim, &mode));
	t6_test_mode(&mode, 108000, 1280, 1688, 1024, 1066);	/* listed, 60 Hz */
	KUNIT_EXPECT_TRUE(test, t6_edid_limits_allow(&lim, &mode));
	t6_test_mode(&mode, 157500, 1280, 1728, 1024, 1072);	/* 85 Hz: above the range */
	KUNIT_EXPECT_FALSE(test, t6_edid_limits_allow(&lim, &mode));
	t6_test_mode(&mode, 180000, 1920, 2000, 1080, 1500);	/* clock above 170 MHz */
	KUNIT_EXPECT_FALSE(test, t6_edid_limits_allow(&lim, &mode));
	/* Nothing listed: everything passes */
	KUNIT_EXPECT_TRUE(test, t6_edid_limits_allow(&none, &mode));
}

/* EDID 1.4 rate offsets add 255 Hz to the range limits. */
static void t6_test_edid_limits_rate_offset(struct kunit *test)
{
	struct t6_edid_limits lim;
	u8 edid[128];

	t6_test_limits_edid(edid);
	edid[0x36 + 18 + 4] = 0x02;	/* max vertical rate + 255 */
	t6_parse_edid_limits(edid, &lim);
	KUNIT_EXPECT_EQ(test, lim.min_vfreq, 56);
	KUNIT_EXPECT_EQ(test, lim.max_vfreq, 76 + 255);
	edid[0x13] = 3;			/* not in EDID 1.3 */
	t6_parse_edid_limits(edid, &lim);
	KUNIT_EXPECT_EQ(test, lim.max_vfreq, 76);
}

static void t6_test_blob_clock_khz(struct kunit *test)
{
	static const u8 blob[4] = { 0x14, 0x44, 0x02, 0x00 };

	KUNIT_EXPECT_EQ(test, t6_blob_clock_khz(blob), 148500);
}

static struct kunit_case t6_connector_test_cases[] = {
	KUNIT_CASE(t6_test_parse_edid_limits),
	KUNIT_CASE(t6_test_edid_limits_allow),
	KUNIT_CASE(t6_test_edid_limits_rate_offset),
	KUNIT_CASE(t6_test_blob_clock_khz),
	{}
};

static struct kunit_suite t6_connector_test_suite = {
	.name = "trigger6_connector",
	.test_cases = t6_connector_test_cases,
};

kunit_test_suite(t6_connector_test_suite);
