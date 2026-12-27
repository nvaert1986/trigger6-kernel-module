// SPDX-License-Identifier: GPL-2.0-only
/*
 * KUnit tests for the hardware-independent parts of trigger6_drv.c. This
 * file is included at the end of trigger6_drv.c when the module is built
 * with T6_KUNIT=1 (see tests/README.md), so it can reach the static
 * functions. All EDID data here is invented for the tests.
 */
#include <kunit/test.h>

/* EDID base block with a valid header, version 1.4 and a fixed checksum. */
static void t6_test_edid_init(u8 *edid)
{
	static const u8 header[8] = { 0x00, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x00 };

	memset(edid, 0, 128);
	memcpy(edid, header, sizeof(header));
	edid[0x12] = 1;
	edid[0x13] = 4;
}

static void t6_test_edid_checksum(u8 *edid)
{
	u8 sum = 0;
	int i;

	for (i = 0; i < 127; i++)
		sum += edid[i];
	edid[127] = -sum;
}

/* 1920x1080@60 CEA-861 (VIC 16) detailed timing, +hsync +vsync */
static const u8 t6_test_dtd_1080p[18] = {
	0x02, 0x3a, 0x80, 0x18, 0x71, 0x38, 0x2d, 0x40, 0x58,
	0x2c, 0x45, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x1e,
};

/* 1280x720@60 CEA-861 (VIC 4) detailed timing, +hsync +vsync */
static const u8 t6_test_dtd_720p[18] = {
	0x01, 0x1d, 0x00, 0x72, 0x51, 0xd0, 0x1e, 0x20, 0x6e,
	0x28, 0x55, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x1e,
};

/* 2560x1440@60 reduced blanking: wider than the adapter shows */
static const u8 t6_test_dtd_1440p[18] = {
	0x56, 0x5e, 0x00, 0xa0, 0xa0, 0xa0, 0x29, 0x50, 0x30,
	0x20, 0x35, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x1a,
};

static struct t6_head *t6_test_head(struct kunit *test)
{
	struct t6_head *head = kunit_kzalloc(test, sizeof(*head), GFP_KERNEL);
	struct t6_device *t6 = kunit_kzalloc(test, sizeof(*t6), GFP_KERNEL);

	KUNIT_ASSERT_NOT_NULL(test, head);
	KUNIT_ASSERT_NOT_NULL(test, t6);
	t6->udev = kunit_kzalloc(test, sizeof(*t6->udev), GFP_KERNEL);
	KUNIT_ASSERT_NOT_NULL(test, t6->udev);
	head->t6 = t6;
	spin_lock_init(&head->edid_lock);
	return head;
}

static void t6_test_blob_u16(struct kunit *test)
{
	u8 b[4] = { 0 };

	t6_blob_put_u16(b, 1, 0x1234);
	KUNIT_EXPECT_EQ(test, b[1], 0x34);
	KUNIT_EXPECT_EQ(test, b[2], 0x12);
	KUNIT_EXPECT_EQ(test, t6_blob_u16(b, 1), 0x1234);
	KUNIT_EXPECT_EQ(test, b[0], 0);
	KUNIT_EXPECT_EQ(test, b[3], 0);
}

/*
 * Bytes 22-23 (FNUM) of a built timing may be one higher than the vendor's
 * value, which truncates a floating point result; everything else matches.
 */
static void t6_test_expect_timing(struct kunit *test, const u8 *built,
				  const u8 *expected)
{
	int fnum = t6_blob_u16(built, 22), want = t6_blob_u16(expected, 22);

	KUNIT_EXPECT_MEMEQ(test, built, expected, 22);
	KUNIT_EXPECT_MEMEQ(test, built + 24, expected + 24, T6_RES_ENTRY_SIZE - 24);
	KUNIT_EXPECT_LE(test, abs(fnum - want), 1);
	KUNIT_EXPECT_TRUE(test, t6_timing_same(built, expected));
}

static void t6_test_build_timing_builtin(struct kunit *test)
{
	u8 b[T6_RES_ENTRY_SIZE];

	KUNIT_ASSERT_TRUE(test, t6_build_timing(b, 148500, 1920, 1080, 2200, 2008,
						44, 1125, 1084, 5, true, true));
	t6_test_expect_timing(test, b, t6_mode_1080p);
	KUNIT_EXPECT_EQ(test, t6_blob_u16(b, 4), 60);

	KUNIT_ASSERT_TRUE(test, t6_build_timing(b, 74250, 1280, 720, 1650, 1390,
						40, 750, 725, 5, true, true));
	t6_test_expect_timing(test, b, t6_mode_720p);
}

static void t6_test_build_timing_rejects(struct kunit *test)
{
	u8 b[T6_RES_ENTRY_SIZE];

	KUNIT_EXPECT_FALSE(test, t6_build_timing(b, 24999, 640, 480, 800, 656,
						 96, 525, 490, 2, false, false));
	KUNIT_EXPECT_FALSE(test, t6_build_timing(b, 300001, 1920, 1200, 2080,
						 1968, 32, 1235, 1203, 6, true, false));
	KUNIT_EXPECT_FALSE(test, t6_build_timing(b, 148500, 1920, 1080, 0, 2008,
						 44, 1125, 1084, 5, true, true));
	KUNIT_EXPECT_FALSE(test, t6_build_timing(b, 148500, 1920, 1080, 2200, 2008,
						 44, 0, 1084, 5, true, true));
}

static void t6_test_timing_matches_mode(struct kunit *test)
{
	struct drm_display_mode mode = { };

	t6_blob_to_mode(t6_mode_1080p, &mode);
	KUNIT_EXPECT_EQ(test, mode.hdisplay, 1920);
	KUNIT_EXPECT_EQ(test, mode.vdisplay, 1080);
	KUNIT_EXPECT_EQ(test, mode.clock, 148500);
	KUNIT_EXPECT_EQ(test, drm_mode_vrefresh(&mode), 60);
	KUNIT_EXPECT_TRUE(test, t6_timing_matches_mode(t6_mode_1080p, &mode));
	KUNIT_EXPECT_FALSE(test, t6_timing_matches_mode(t6_mode_720p, &mode));
	mode.hsync_start++;
	KUNIT_EXPECT_FALSE(test, t6_timing_matches_mode(t6_mode_1080p, &mode));
}

/* Only progressive, separate-sync timings the adapter can show are kept. */
static void t6_test_edid_timings(struct kunit *test)
{
	struct t6_head *head = t6_test_head(test);
	u8 edid[128], interlaced[18], b[T6_RES_ENTRY_SIZE];

	t6_test_edid_init(edid);
	memcpy(interlaced, t6_test_dtd_1080p, sizeof(interlaced));
	interlaced[17] |= 0x80;
	memcpy(edid + 0x36, t6_test_dtd_1080p, 18);
	memcpy(edid + 0x36 + 18, interlaced, 18);
	memcpy(edid + 0x36 + 36, t6_test_dtd_1440p, 18);
	memcpy(edid + 0x36 + 54, t6_test_dtd_720p, 18);
	t6_test_edid_checksum(edid);

	t6_build_edid_timings(head, edid);
	KUNIT_ASSERT_EQ(test, head->edid_timing_count, 2);
	KUNIT_EXPECT_TRUE(test, head->edid_timing_pref);
	KUNIT_ASSERT_TRUE(test, t6_build_timing(b, 148500, 1920, 1080, 2200, 2008,
						44, 1125, 1084, 5, true, true));
	KUNIT_EXPECT_MEMEQ(test, head->edid_timings[0], b, T6_RES_ENTRY_SIZE);
	KUNIT_EXPECT_TRUE(test, t6_timing_same(head->edid_timings[1], t6_mode_720p));
}

/* Preferred only when the first descriptor is a usable timing. */
static void t6_test_edid_timings_no_pref(struct kunit *test)
{
	struct t6_head *head = t6_test_head(test);
	u8 edid[128];

	t6_test_edid_init(edid);
	memcpy(edid + 0x36, t6_test_dtd_1440p, 18);
	memcpy(edid + 0x36 + 18, t6_test_dtd_1080p, 18);
	t6_test_edid_checksum(edid);

	t6_build_edid_timings(head, edid);
	KUNIT_EXPECT_EQ(test, head->edid_timing_count, 1);
	KUNIT_EXPECT_FALSE(test, head->edid_timing_pref);
}

static void t6_test_edid_base_block_valid(struct kunit *test)
{
	u8 edid[128];

	t6_test_edid_init(edid);
	memcpy(edid + 0x36, t6_test_dtd_1080p, 18);
	t6_test_edid_checksum(edid);
	KUNIT_EXPECT_TRUE(test, t6_edid_base_block_valid(edid));
	edid[0x40] ^= 0x01;
	KUNIT_EXPECT_FALSE(test, t6_edid_base_block_valid(edid));
}

static void t6_test_monitor_name(struct kunit *test)
{
	static const u8 name[18] = {
		0x00, 0x00, 0x00, 0xfc, 0x00, 'E', 'x', 'a', 'm', 'p', 'l', 'e',
		' ', 'M', 'o', 'n', '\n', ' ',
	};
	struct t6_head *head = t6_test_head(test);

	t6_test_edid_init(head->edid_data);
	memcpy(head->edid_data + 0x36, t6_test_dtd_1080p, 18);
	memcpy(head->edid_data + 0x36 + 18, name, 18);
	head->edid_len = 128;
	t6_parse_edid_monitor_name(head);
	KUNIT_EXPECT_STREQ(test, head->monitor_name, "Example Mon");

	/* control characters inside the name do not reach the kernel log */
	head->edid_data[0x36 + 18 + 7] = '\n';
	head->edid_data[0x36 + 18 + 8] = 0x1b;
	t6_parse_edid_monitor_name(head);
	KUNIT_EXPECT_STREQ(test, head->monitor_name, "Ex??ple Mon");
}

/*
 * The mode check the connector's list and, through the CRTC's mode_valid,
 * atomic mode sets use: at most 1920x1200 and 60 Hz, even sizes, and a
 * timing the output can program.
 */
static void t6_test_head_mode_valid(struct kunit *test)
{
	struct t6_head *head = t6_test_head(test);
	struct drm_display_mode mode = { }, m;

	t6_blob_to_mode(t6_mode_1080p, &mode);
	KUNIT_EXPECT_EQ(test, t6_head_mode_valid(head, &mode), MODE_OK);
	t6_blob_to_mode(t6_mode_720p, &m);
	KUNIT_EXPECT_EQ(test, t6_head_mode_valid(head, &m), MODE_OK);

	m = mode;
	m.hdisplay = 2560;		/* wider than the buffers */
	KUNIT_EXPECT_NE(test, t6_head_mode_valid(head, &m), MODE_OK);
	m = mode;
	m.vdisplay = 1440;		/* taller than the buffers */
	KUNIT_EXPECT_NE(test, t6_head_mode_valid(head, &m), MODE_OK);
	m = mode;
	m.clock = mode.clock * 75 / 60;	/* 75 Hz */
	KUNIT_EXPECT_EQ(test, drm_mode_vrefresh(&m), 75);
	KUNIT_EXPECT_NE(test, t6_head_mode_valid(head, &m), MODE_OK);
	m = mode;
	m.hdisplay = 1919;		/* odd width: no NV12 */
	KUNIT_EXPECT_NE(test, t6_head_mode_valid(head, &m), MODE_OK);
	m = mode;
	m.vdisplay = 1079;		/* odd height: no NV12 */
	KUNIT_EXPECT_NE(test, t6_head_mode_valid(head, &m), MODE_OK);
	m = mode;
	m.hdisplay = 1912;		/* no timing for this size */
	KUNIT_EXPECT_NE(test, t6_head_mode_valid(head, &m), MODE_OK);
}

/* quirks=VID:PID:FLAGS[,...]: the first valid entry for the adapter counts */
static void t6_test_quirks_lookup(struct kunit *test)
{
	u32 q = 0x80;

	KUNIT_EXPECT_FALSE(test, t6_quirks_lookup("", 0x0711, 0x561a, &q));
	KUNIT_EXPECT_FALSE(test, t6_quirks_lookup(NULL, 0x0711, 0x561a, &q));
	KUNIT_EXPECT_FALSE(test, t6_quirks_lookup("0711:5601:a", 0x0711, 0x561a, &q));
	KUNIT_EXPECT_EQ(test, q, 0x80u);	/* untouched without a match */

	KUNIT_EXPECT_TRUE(test, t6_quirks_lookup("0711:561a:fg", 0x0711, 0x561a, &q));
	KUNIT_EXPECT_EQ(test, q, (u32)(T6_QUIRK_FIRST_OUTPUT | T6_QUIRK_NO_GAMMA));
	/* empty flags: none, replacing the model's quirks */
	KUNIT_EXPECT_TRUE(test, t6_quirks_lookup("0711:5601:a,0711:561a:", 0x0711, 0x561a, &q));
	KUNIT_EXPECT_EQ(test, q, 0u);
	KUNIT_EXPECT_TRUE(test, t6_quirks_lookup("0711:561A:a,0711:561a:g", 0x0711, 0x561a, &q));
	KUNIT_EXPECT_EQ(test, q, (u32)T6_QUIRK_NO_AUDIO);
	/* invalid entries are skipped: bad ID, unknown flag, missing field, too long */
	KUNIT_EXPECT_TRUE(test, t6_quirks_lookup("zz:561a:a,0711:561a:x,0711:561a,,"
						 "0711:561a:aaaaaaaaaaaaaaaaaaaaaaaaa,0711:561a:g",
						 0x0711, 0x561a, &q));
	KUNIT_EXPECT_EQ(test, q, (u32)T6_QUIRK_NO_GAMMA);
	KUNIT_EXPECT_FALSE(test, t6_quirks_lookup("10711:561a:a", 0x0711, 0x561a, &q));
}

static void t6_test_quirks_print(struct kunit *test)
{
	char b[8];

	KUNIT_EXPECT_EQ(test, t6_quirks_print(0, b, sizeof(b)), 1);
	KUNIT_EXPECT_STREQ(test, b, "-");
	KUNIT_EXPECT_EQ(test, t6_quirks_print(T6_QUIRK_ALL, b, sizeof(b)), 3);
	KUNIT_EXPECT_STREQ(test, b, "agf");
	KUNIT_EXPECT_EQ(test, t6_quirks_print(T6_QUIRK_FIRST_OUTPUT, b, sizeof(b)), 1);
	KUNIT_EXPECT_STREQ(test, b, "f");
	KUNIT_EXPECT_EQ(test, t6_quirks_print(T6_QUIRK_ALL, b, 2), 1);
	KUNIT_EXPECT_STREQ(test, b, "a");
}

/*
 * Per-output limits: the driver's cap, lowered (never raised) by the model
 * entry, and used by the mode check.
 */
static void t6_test_head_limits(struct kunit *test)
{
	static const struct t6_model model = {
		.name = "test",
		.max_width = { 4096, 1280 },
		.max_height = { 2160, 1024 },
	};
	struct t6_head *head = t6_test_head(test);
	struct drm_display_mode mode = { }, m;

	/* not set yet, and no mode table: the base limit */
	KUNIT_EXPECT_EQ(test, t6_head_max_width(head), (u16)T6_BASE_MAX_WIDTH);
	KUNIT_EXPECT_EQ(test, t6_head_max_height(head), (u16)T6_BASE_MAX_HEIGHT);
	t6_head_set_limits(head);
	KUNIT_EXPECT_EQ(test, head->max_width, (u16)T6_BASE_MAX_WIDTH);
	KUNIT_EXPECT_EQ(test, head->max_height, (u16)T6_BASE_MAX_HEIGHT);

	/* the table's widest and tallest entries, taken independently (F2.3) */
	head->table_widest = 3840;
	head->table_tallest = 2160;
	t6_head_set_limits(head);
	KUNIT_EXPECT_EQ(test, head->max_width, 3840);
	KUNIT_EXPECT_EQ(test, head->max_height, 2160);
	/* a table below the base limit does not lower it */
	head->table_widest = 1600;
	head->table_tallest = 1200;
	t6_head_set_limits(head);
	KUNIT_EXPECT_EQ(test, head->max_width, (u16)T6_BASE_MAX_WIDTH);
	KUNIT_EXPECT_EQ(test, head->max_height, (u16)T6_BASE_MAX_HEIGHT);
	/* above the driver's cap: the cap */
	head->table_widest = 5120;
	head->table_tallest = 2880;
	t6_head_set_limits(head);
	KUNIT_EXPECT_EQ(test, head->max_width, (u16)T6_MAX_WIDTH);
	KUNIT_EXPECT_EQ(test, head->max_height, (u16)T6_MAX_HEIGHT);
	/* USB 2: nothing wider than 2048 (F2.4) */
	head->t6->usb2 = true;
	head->table_widest = 2048;	/* the table scan skips wider entries */
	head->table_tallest = 1200;
	t6_head_set_limits(head);
	KUNIT_EXPECT_EQ(test, head->max_width, (u16)T6_HS_MAX_WIDTH);
	KUNIT_EXPECT_EQ(test, head->max_height, 1200);
	head->t6->usb2 = false;

	/* the model lowers the limit, never raises it */
	head->table_widest = 3840;
	head->table_tallest = 2160;
	head->t6->model = &model;
	head->output_idx = 0;
	t6_head_set_limits(head);	/* model above the table: the table */
	KUNIT_EXPECT_EQ(test, head->max_width, 3840);
	KUNIT_EXPECT_EQ(test, head->max_height, 2160);
	head->output_idx = 1;
	t6_head_set_limits(head);
	KUNIT_EXPECT_EQ(test, head->max_width, 1280);
	KUNIT_EXPECT_EQ(test, head->max_height, 1024);

	t6_blob_to_mode(t6_mode_1080p, &mode);
	KUNIT_EXPECT_NE(test, t6_head_mode_valid(head, &mode), MODE_OK);
	t6_blob_to_mode(t6_mode_720p, &m);
	KUNIT_EXPECT_EQ(test, t6_head_mode_valid(head, &m), MODE_OK);
}

/* Every ID has a model entry with a name and only known quirks. */
static void t6_test_model_table(struct kunit *test)
{
	const struct usb_device_id *id;
	unsigned int n = 0;

	for (id = t6_ids; id->idVendor; id++, n++) {
		const struct t6_model *m = (const struct t6_model *)id->driver_info;

		KUNIT_ASSERT_NOT_NULL(test, m);
		KUNIT_EXPECT_NOT_NULL(test, m->name);
		KUNIT_EXPECT_EQ(test, m->quirks & ~T6_QUIRK_ALL, 0u);
		KUNIT_EXPECT_LE(test, (int)m->status, (int)T6_MODEL_TESTED);
	}
	KUNIT_EXPECT_EQ(test, n, 3u);
	KUNIT_EXPECT_PTR_EQ(test, (const struct t6_model *)t6_ids[0].driver_info,
			    &t6_model_usb32hdes);
	KUNIT_EXPECT_EQ(test, t6_ids[1].idProduct, (u16)T6_PID_DUAL);
	KUNIT_EXPECT_PTR_EQ(test, (const struct t6_model *)t6_ids[2].driver_info,
			    &t6_model_jua254);
	KUNIT_EXPECT_EQ(test, t6_model_jua254.status, T6_MODEL_UNTESTED);
	KUNIT_EXPECT_STREQ(test, t6_model_status_name(T6_MODEL_REPORTED),
			   "reported by a user");
}

/* Device memory layout: the vendor's values from spec 1.3.0-large-modes F1.8 */
static void t6_test_vram_layout(struct kunit *test)
{
	struct t6_vram_layout l;

	/* one output: the whole area below the JPEG ring (F1.8a) */
	t6_vram_layout(58, 1, false, &l);
	KUNIT_EXPECT_EQ(test, l.kind, T6_VRAM_ONE);
	KUNIT_EXPECT_EQ(test, l.slot[0][0], 0x0u);
	KUNIT_EXPECT_EQ(test, l.slot[0][1], 0xFFFEC0u);	/* mct-linux's table */
	KUNIT_EXPECT_EQ(test, l.slot[0][2], 0x1FFFD80u);
	KUNIT_EXPECT_EQ(test, l.slot_size[1], 0u);
	t6_vram_layout(48, 1, true, &l);	/* wide does not matter */
	KUNIT_EXPECT_EQ(test, l.slot[0][1], 0xCAA960u);
	KUNIT_EXPECT_EQ(test, l.slot[0][2], 0x19552C0u);
	t6_vram_layout(64, 1, false, &l);
	KUNIT_EXPECT_EQ(test, l.slot[0][1], 0x11FFEC0u);
	KUNIT_EXPECT_EQ(test, l.slot[0][2], 0x23FFD80u);

	/* two outputs, modes under 2560 wide: halves (F1.8b) */
	t6_vram_layout(58, 2, false, &l);
	KUNIT_EXPECT_EQ(test, l.kind, T6_VRAM_HALF);
	KUNIT_EXPECT_EQ(test, l.slot[0][1], 0x7FFE00u);
	KUNIT_EXPECT_EQ(test, l.slot[0][2], 0xFFFC00u);
	KUNIT_EXPECT_EQ(test, l.slot[1][0], 0x17FFE00u);
	KUNIT_EXPECT_EQ(test, l.slot[1][1], 0x1FFFD60u);
	KUNIT_EXPECT_EQ(test, l.slot[1][2], 0x27FFCC0u);

	/* two outputs, a mode 2560 or wider: fixed split (F1.8c) */
	t6_vram_layout(58, 2, true, &l);
	KUNIT_EXPECT_EQ(test, l.kind, T6_VRAM_SPLIT);
	KUNIT_EXPECT_EQ(test, l.slot[0][1], 0xC55560u);
	KUNIT_EXPECT_EQ(test, l.slot[0][2], 0x18AAAC0u);
	KUNIT_EXPECT_EQ(test, l.slot[1][0], 0x2500400u);
	KUNIT_EXPECT_EQ(test, l.slot[1][1], 0x29556C0u);
	KUNIT_EXPECT_EQ(test, l.slot[1][2], 0x2DAA980u);
	KUNIT_EXPECT_EQ(test, l.slot_size[1], 0x455280u);	/* the last, smallest */
	/* too little memory for output 1 in the split: halves (own rule) */
	t6_vram_layout(48, 2, true, &l);
	KUNIT_EXPECT_EQ(test, l.kind, T6_VRAM_HALF);
	/* below 20 MiB: nothing (F1.1) */
	t6_vram_layout(16, 1, false, &l);
	KUNIT_EXPECT_EQ(test, l.slot_size[0], 0u);
}

/* Which frames fit a slot (NV12) or the region (raw output 0) */
static void t6_test_frame_fits(struct kunit *test)
{
	struct t6_head *head = t6_test_head(test);
	struct t6_vram_layout l;

	head->transport = T6_HEAD_TRANSPORT_NV12;
	KUNIT_EXPECT_TRUE(test, t6_head_frame_fits(head, 3840, 2160));	/* no layout */

	t6_vram_layout(58, 2, true, &l);
	head->slot_size = l.slot_size[0];
	KUNIT_EXPECT_TRUE(test, t6_head_frame_fits(head, 3840, 2160));
	head->slot_size = l.slot_size[1];
	KUNIT_EXPECT_TRUE(test, t6_head_frame_fits(head, 2048, 1152));
	KUNIT_EXPECT_FALSE(test, t6_head_frame_fits(head, 2560, 1440));

	t6_vram_layout(58, 2, false, &l);
	head->slot_size = l.slot_size[0];
	KUNIT_EXPECT_TRUE(test, t6_head_frame_fits(head, 2560, 1440));
	KUNIT_EXPECT_FALSE(test, t6_head_frame_fits(head, 3840, 2160));

	head->transport = T6_HEAD_TRANSPORT_RAW;
	head->region_size = l.region_size[0];
	KUNIT_EXPECT_TRUE(test, t6_head_frame_fits(head, 1920, 1200));
	KUNIT_EXPECT_FALSE(test, t6_head_frame_fits(head, 3840, 2160));
}

/*
 * An unchanged picture is skipped, but not after the stream was restarted
 * (issue #1: a reconnected monitor got no new frame), and a frame that was
 * sent before a restart does not count as shown afterwards.
 */
static void t6_test_restart_sends_whole_frame(struct kunit *test)
{
	struct t6_head *head = t6_test_head(test);
	struct t6_frame_damage dmg;
	size_t len = 64 * 4 * 4;
	u8 *cur = kunit_kzalloc(test, len, GFP_KERNEL);
	int gen;

	KUNIT_ASSERT_NOT_NULL(test, cur);
	head->last_sent_frame = kunit_kzalloc(test, len, GFP_KERNEL);
	KUNIT_ASSERT_NOT_NULL(test, head->last_sent_frame);
	head->width = 64;
	head->height = 4;
	head->last_sent_valid = true;
	head->last_sent_gen = atomic_read(&head->stream_gen);

	t6_compute_frame_damage(head, cur, &dmg);
	KUNIT_EXPECT_FALSE(test, dmg.full_frame);
	KUNIT_EXPECT_EQ(test, dmg.num_ranges, 0);
	cur[64 * 4 * 2] = 1;			/* row 2 */
	t6_compute_frame_damage(head, cur, &dmg);
	KUNIT_EXPECT_FALSE(test, dmg.full_frame);
	KUNIT_EXPECT_EQ(test, dmg.num_ranges, 1);
	cur[64 * 4 * 2] = 0;

	/* the same picture again after a restart goes out whole */
	gen = atomic_read(&head->stream_gen);
	t6_reset_head_stream_state(head);
	t6_compute_frame_damage(head, cur, &dmg);
	KUNIT_EXPECT_TRUE(test, dmg.full_frame);

	/* a send that ended after the restart, but belongs to the old stream */
	head->last_sent_gen = gen;
	head->last_sent_valid = true;
	t6_compute_frame_damage(head, cur, &dmg);
	KUNIT_EXPECT_TRUE(test, dmg.full_frame);

	head->last_sent_gen = atomic_read(&head->stream_gen);
	t6_compute_frame_damage(head, cur, &dmg);
	KUNIT_EXPECT_FALSE(test, dmg.full_frame);
}

/* A cached frame is only resent in the mode it was made for. */
static void t6_test_cached_frame_current(struct kunit *test)
{
	struct t6_head *head = t6_test_head(test);

	head->transport = T6_HEAD_TRANSPORT_NV12;
	head->width = 1920;
	head->height = 1200;
	KUNIT_EXPECT_TRUE(test, t6_cached_frame_current(head));	/* not recorded */
	head->last_frame_w = 2560;
	head->last_frame_h = 1440;
	KUNIT_EXPECT_FALSE(test, t6_cached_frame_current(head));
	head->last_frame_w = 1920;
	KUNIT_EXPECT_FALSE(test, t6_cached_frame_current(head));
	head->last_frame_h = 1200;
	KUNIT_EXPECT_TRUE(test, t6_cached_frame_current(head));
}

/* NV12 picture for a w x h head: Y rows, then one UV row per row pair. */
static u8 *t6_test_nv12(struct kunit *test, int w, int h)
{
	u8 *img = kunit_kzalloc(test, (size_t)ALIGN(w, 16) * h * 3 / 2, GFP_KERNEL);

	KUNIT_ASSERT_NOT_NULL(test, img);
	return img;
}

static void t6_test_diff_bands(struct kunit *test)
{
	struct t6_head *head = t6_test_head(test);
	struct t6_band bands[T6_MAX_BANDS];
	int w = 64, h = 32, pitch = 64;
	u8 *img, *old;

	head->width = w;
	head->height = h;
	img = t6_test_nv12(test, w, h);
	old = t6_test_nv12(test, w, h);

	KUNIT_EXPECT_EQ(test, t6_diff_bands(head, img, old, bands), 0);

	/* One Y byte in row 3 (row pair 1), column 20 */
	img[3 * pitch + 20] = 0xff;
	KUNIT_ASSERT_EQ(test, t6_diff_bands(head, img, old, bands), 1);
	KUNIT_EXPECT_EQ(test, bands[0].p0, 1);
	KUNIT_EXPECT_EQ(test, bands[0].p1, 2);
	KUNIT_EXPECT_EQ(test, bands[0].x0, 16);
	KUNIT_EXPECT_EQ(test, bands[0].x1, 32);
	KUNIT_EXPECT_EQ(test, t6_bands_bytes(bands, 1), 3 * 16);

	/* A UV byte of row pair 4, column 50: close enough to merge */
	img[pitch * h + 4 * pitch + 50] = 0x80;
	KUNIT_ASSERT_EQ(test, t6_diff_bands(head, img, old, bands), 1);
	KUNIT_EXPECT_EQ(test, bands[0].p0, 1);
	KUNIT_EXPECT_EQ(test, bands[0].p1, 5);
	KUNIT_EXPECT_EQ(test, bands[0].x0, 16);
	KUNIT_EXPECT_EQ(test, bands[0].x1, 64);
}

static void t6_test_fill_rect(struct kunit *test)
{
	struct t6_head *head = t6_test_head(test);
	struct t6_band band = { .p0 = 1, .p1 = 2, .x0 = 16, .x1 = 32 };
	struct t6_rect_header r;
	int w = 64, h = 8, pitch = 64;
	u8 *img = t6_test_nv12(test, w, h), d[3 * 16];
	u32 base = 0x1000 + sizeof(struct t6_flip_header);

	head->width = w;
	head->height = h;
	img[2 * pitch + 16] = 1;	/* first Y row of row pair 1 */
	img[3 * pitch + 31] = 2;	/* second Y row */
	img[pitch * h + pitch + 16] = 3;	/* its UV row */

	KUNIT_EXPECT_EQ(test, t6_fill_rect(head, 0x1000, img, &band, 1, 1, &r, d),
			3 * 16);
	KUNIT_EXPECT_EQ(test, le32_to_cpu(r.signature), T6_SIG_RECT);
	KUNIT_EXPECT_EQ(test, le32_to_cpu(r.length), 3 * 16);
	KUNIT_EXPECT_EQ(test, le32_to_cpu(r.y_addr), base + 2 * pitch + 16);
	KUNIT_EXPECT_EQ(test, le32_to_cpu(r.uv_addr), base + pitch * h + pitch + 16);
	KUNIT_EXPECT_EQ(test, le16_to_cpu(r.width), 16);
	KUNIT_EXPECT_EQ(test, le16_to_cpu(r.height), 2);
	KUNIT_EXPECT_EQ(test, d[0], 1);
	KUNIT_EXPECT_EQ(test, d[16 + 15], 2);
	KUNIT_EXPECT_EQ(test, d[32], 3);
}

/* Framebuffer of w x h XRGB8888 pixels with the given stride, pixel = index */
static u8 *t6_test_fb(struct kunit *test, int w, int h, u32 stride)
{
	u8 *fb = kunit_kmalloc(test, (size_t)stride * h, GFP_KERNEL);
	int x, y;

	KUNIT_ASSERT_NOT_NULL(test, fb);
	memset(fb, 0xee, (size_t)stride * h);
	for (y = 0; y < h; y++)
		for (x = 0; x < w; x++)
			*(u32 *)(fb + (size_t)y * stride + x * 4) = y << 16 | x;
	return fb;
}

/*
 * Issue #2: a head larger than the framebuffer (a new monitor adopted its
 * own timing, Xorg kept the old mode) must not read past its end. The
 * buffer is allocated to its exact size, so KASAN reports any overrun.
 */
static void t6_test_pack_smaller_fb(struct kunit *test)
{
	struct t6_head *head = t6_test_head(test);
	u8 *fb = t6_test_fb(test, 16, 6, 16 * 4);
	u8 *dst = kunit_kzalloc(test, 16 * 8 * 4, GFP_KERNEL);

	KUNIT_ASSERT_NOT_NULL(test, dst);
	head->width = 16;
	head->height = 8;
	KUNIT_EXPECT_EQ(test, t6_pack_xrgb8888_tight(head, fb, 16 * 4, 16, 6, dst,
						     16 * 8 * 4), -ERANGE);
	KUNIT_EXPECT_TRUE(test, head->fb_small_logged);
	KUNIT_EXPECT_EQ(test, t6_pack_xrgb8888_tight(head, fb, 16 * 4, 12, 8, dst,
						     16 * 8 * 4), -ERANGE);
}

static void t6_test_pack_copies(struct kunit *test)
{
	struct t6_head *head = t6_test_head(test);
	u8 *padded = t6_test_fb(test, 16, 8, 20 * 4);
	u8 *larger = t6_test_fb(test, 32, 10, 32 * 4);
	u8 *dst = kunit_kzalloc(test, 16 * 8 * 4, GFP_KERNEL);
	int x, y;

	KUNIT_ASSERT_NOT_NULL(test, dst);
	head->width = 16;
	head->height = 8;
	head->fb_small_logged = true;

	/* Same size, padded stride: rows are packed tightly */
	KUNIT_ASSERT_EQ(test, t6_pack_xrgb8888_tight(head, padded, 20 * 4, 16, 8,
						     dst, 16 * 8 * 4), 0);
	KUNIT_EXPECT_FALSE(test, head->fb_small_logged);
	for (y = 0; y < 8; y++)
		for (x = 0; x < 16; x++)
			KUNIT_EXPECT_EQ(test, *(u32 *)(dst + (y * 16 + x) * 4),
					(u32)(y << 16 | x));

	/* Larger framebuffer: its top-left corner */
	memset(dst, 0, 16 * 8 * 4);
	KUNIT_ASSERT_EQ(test, t6_pack_xrgb8888_tight(head, larger, 32 * 4, 32, 10,
						     dst, 16 * 8 * 4), 0);
	KUNIT_EXPECT_EQ(test, *(u32 *)(dst + (7 * 16 + 15) * 4), (u32)(7 << 16 | 15));

	/* Destination too small */
	KUNIT_EXPECT_EQ(test, t6_pack_xrgb8888_tight(head, padded, 20 * 4, 16, 8,
						     dst, 16 * 8 * 4 - 1), -E2BIG);
}

static struct kunit_case t6_drv_test_cases[] = {
	KUNIT_CASE(t6_test_blob_u16),
	KUNIT_CASE(t6_test_build_timing_builtin),
	KUNIT_CASE(t6_test_build_timing_rejects),
	KUNIT_CASE(t6_test_timing_matches_mode),
	KUNIT_CASE(t6_test_edid_timings),
	KUNIT_CASE(t6_test_edid_timings_no_pref),
	KUNIT_CASE(t6_test_edid_base_block_valid),
	KUNIT_CASE(t6_test_monitor_name),
	KUNIT_CASE(t6_test_head_mode_valid),
	KUNIT_CASE(t6_test_quirks_lookup),
	KUNIT_CASE(t6_test_quirks_print),
	KUNIT_CASE(t6_test_head_limits),
	KUNIT_CASE(t6_test_model_table),
	KUNIT_CASE(t6_test_vram_layout),
	KUNIT_CASE(t6_test_frame_fits),
	KUNIT_CASE(t6_test_restart_sends_whole_frame),
	KUNIT_CASE(t6_test_cached_frame_current),
	KUNIT_CASE(t6_test_diff_bands),
	KUNIT_CASE(t6_test_fill_rect),
	KUNIT_CASE(t6_test_pack_smaller_fb),
	KUNIT_CASE(t6_test_pack_copies),
	{}
};

static struct kunit_suite t6_drv_test_suite = {
	.name = "trigger6_drv",
	.test_cases = t6_drv_test_cases,
};

kunit_test_suite(t6_drv_test_suite);
