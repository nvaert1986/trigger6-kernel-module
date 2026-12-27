/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * trigger6.h -- MCT Trigger 6 USB Display DRM Driver
 *
 * Shared state and inline helpers for the T6 two-head USB display adapter.
 * Head 0 uses raw XRGB8888 transport with row-level damage tracking and
 * multi-write partial updates.  Head 1 defaults to NV12 transport with
 * zero-damage skip, but can be switched to in-kernel JPEG, userspace JPEG,
 * or experimental raw via module parameters.  Adaptive pacing gates each
 * transport independently.
 *
 * Based on udl (USB DisplayLink) architecture for proven stability.
 * Protocol from mcttrigger/triggerdm + cyrozap reverse engineering.
 *
 * Copyright (C) 2026 Authentra / Ralph Friedman
 */

#ifndef _TRIGGER6_H_
#define _TRIGGER6_H_

#include <linux/bits.h>
#include <linux/usb.h>
#include <linux/mutex.h>
#include <linux/miscdevice.h>
#include <linux/workqueue.h>
#include <linux/timer.h>
#include <linux/atomic.h>
#include <linux/spinlock.h>
#include <linux/wait.h>
#include <drm/drm_connector.h>
#include <drm/drm_device.h>
#include <drm/drm_crtc.h>
#include <drm/drm_plane.h>
#include <drm/drm_encoder.h>
#include <linux/hrtimer.h>

#define T6_JPEG_QUALITY_DEFAULT	40
/*
 * The driver's cap. Each output is limited further to the largest width and
 * height in its own mode table (spec 1.3.0-large-modes F2.3), but never
 * below T6_BASE_MAX_* (built-in modes, monitor timings, adapters without a
 * table).
 */
#define T6_MAX_WIDTH		4096
#define T6_MAX_HEIGHT		2160
#define T6_BASE_MAX_WIDTH	1920
#define T6_BASE_MAX_HEIGHT	1200
#define T6_SCANOUT_WIDTH	1920
#define T6_SCANOUT_HEIGHT	1080
#define T6_SCANOUT_REFRESH_HZ	60

/* Shown for a monitor whose EDID has no name */
#define T6_DEFAULT_MONITOR_NAME	"T6 Display"

/* USB IDs */
#define T6_VID			0x0711
#define T6_PID			0x5601	/* single HDMI, e.g. StarTech USB32HDES */
#define T6_PID_DUAL		0x561a	/* dual HDMI, e.g. j5create JCA365 */
/* single HDMI, e.g. j5create JUA254: same chip and firmware as 0x5601, untested */
#define T6_PID_5600		0x5600

/* USB endpoints */
#define T6_EP_BULK_OUT		0x02
#define T6_EP_INT_IN		0x83	/* 64-byte device event packets */

/*
 * Interrupt event packet (64 bytes), decoded as the vendor driver's read
 * handler does (T6InDisp.dll 0x1800f7d70): events without bit 0x04 in byte 0
 * are dropped, byte 19 holds flags, a flip-done event carries its u32 fence
 * id at byte 12.
 */
#define T6_INT_PACKET_SIZE	64
#define T6_INT_EVT_VALID	0x04	/* byte 0 */
#define T6_INT_FENCE_OFFSET	12
#define T6_INT_FLAGS_OFFSET	19
#define T6_INT_FLAG_STATUS_OUT0	0x01	/* monitor connection changed */
#define T6_INT_FLAG_STATUS_OUT1	0x02
#define T6_INT_FLAG_FLIP_DONE	0x04
#define T6_INT_FLAG_WAKE	0x10	/* resend the current picture */

/* USB control-message timeout (ms) — kept short to speed probe */
#define T6_USB_CTRL_TIMEOUT_MS	1000

/* Consecutive control-message failures before scheduling USB reset */
#define T6_CTRL_ERROR_THRESHOLD	5

/* Vendor requests */
#define T6_REQ_MONITOR_CTRL	0x03	/* wValue=output, wIndex=1 on / 0 off */
#define T6_REQ_SET_RESOLUTION	0x12	/* wValue=output, 32-byte timing blob */
/* 0x23 sets audio node values (node 0 = volume), not colour: 40 bytes */
#define T6_REQ_AUD_NODE_SET	0x23
/*
 * 0x24 is HDMI audio start/stop, not display timing: payload u32 on/off,
 * u32 0, u32 buffer bytes (0x2580), u16 0, u16 channels (2). The vendor
 * driver sends "off" before the first frame and "on" only with audio data.
 */
#define T6_REQ_AUDIO_CTRL	0x24
#define T6_REQ_SET_READY	0x31	/* sent once, all zero, during init */
#define T6_REQ_GET_EDID		0x80
#define T6_REQ_GET_STATUS	0x87
#define T6_REQ_GET_RAM		0x88
#define T6_REQ_GET_RES_TABLE	0x89	/* wValue=output, wIndex=byte offset */
/*
 * Device information block (112 bytes, starts with "DISP"), read by the
 * vendor driver at start-up (T6InDisp.dll 0x1800fb480). u32 per output at
 * byte 88 + 4 * output: low 4 bits = output type (0 = no output), bits
 * 8-15 = number of entries in that output's mode table.
 */
#define T6_REQ_GET_DEVICE_INFO	0xB3
#define T6_DEVICE_INFO_SIZE	112
#define T6_DEVICE_INFO_OUTPUTS	88

/* Device mode table: 32-byte timing entries, read in 512-byte chunks */
#define T6_RES_ENTRY_SIZE	32
#define T6_RES_CHUNK_SIZE	512
#define T6_RES_MAX_ENTRIES	64	/* the tested table has 30 */
#define T6_EDID_TIMINGS		4	/* detailed timings in an EDID base block */
#define T6_EDID_MAX_BLOCKS	4	/* base block + up to 3 extension blocks */

/*
 * 0x1C/0x1D: gamma LUT. 0x1C wValue=(output << 8) | op: op 0 at init,
 * op 2 commits after three 256-byte 0x1D writes (wValue=output << 8,
 * wIndex=0x100/0x200/0x400 per channel).
 */
#define T6_REQ_LUT_CTRL		0x1C
#define T6_REQ_LUT_WRITE	0x1D
#define T6_LUT_OP_RESET		0x00
#define T6_LUT_OP_COMMIT	0x02
/*
 * Gamma table per channel (wIndex of 0x1D), as the vendor driver maps its
 * R, G and B tables: blue 0x100, green 0x200, red 0x400 (TrgIdd.dll and
 * T6InDisp.dll). Only on feature level 8 and up; mct-linux saw the gamma
 * requests stall on a level 6 adapter.
 */
#define T6_LUT_CH_BLUE		0x100
#define T6_LUT_CH_GREEN		0x200
#define T6_LUT_CH_RED		0x400
#define T6_REQ_PLATFORM_INFO	0xB0	/* wIndex 4: feature level, u32 */
#define T6_GAMMA_MIN_LEVEL	8

/*
 * Hardware cursor, per output (vendor USB capture and mct-linux, verified on
 * output 0): image upload into a slot (wValue slot, wIndex byte offset),
 * select-and-show / hide (wValue slot, wIndex 1 / 0) and position of the
 * image's top left (wValue x, wIndex y). Five slots per output, output 1
 * from slot 5 on. Image: 8-byte header {u16 kind 1 = ARGB, width, height,
 * pitch}, then B, G, R, A pixels.
 */
#define T6_REQ_CUR_POS(o)	((o) ? 0x06 : 0x04)
#define T6_REQ_CUR_SHOW(o)	((o) ? 0x07 : 0x05)
#define T6_REQ_CUR_IMG(o)	((o) ? 0x11 : 0x10)
#define T6_CUR_SIZE		64	/* square, as the vendor driver uses it */
#define T6_CUR_BYTES		(8 + T6_CUR_SIZE * T6_CUR_SIZE * 4)
#define T6_CUR_SLOTS		5
#define T6_CUR_CHUNK		512	/* upload piece, as the vendor driver sends it */
#define T6_CUR_MAX_ERRORS	2	/* failed requests in a row before giving up */

/* Video commands */
#define T6_CMD_FLIP_PRIMARY	3
#define T6_CMD_FLIP_SECONDARY	4

#define T6_OUTPUT_COUNT		2

/* Secondary transport format IDs (JPEG and NV12) */
#define T6_FMT_NV12		6
#define T6_FMT_JPEG		13
#define T6_JPEG_PADDING_SIZE	1024
#define T6_JPEG_FB_SLOT_COUNT	3

/* Pixel format */
#define T6_FMT_RGB32		8   /* BGRX 32-bit */

/* JPEG reset flag */
#define T6_FLAG_RESET		0x80

/* Damage tracking for raw heads */
#define T6_MAX_DIRTY_RANGES	32

struct t6_dirty_range {
	u32 y_start;	/* first dirty row */
	u32 y_count;	/* number of dirty rows */
};

struct t6_frame_damage {
	struct t6_dirty_range ranges[T6_MAX_DIRTY_RANGES];
	int num_ranges;
	bool full_frame;
};

/* USB bulk transfer tuning */
#define T6_USB_XFER_CHUNK_SIZE	0xffc00
#define T6_USB_XFER_TIMEOUT_MS	5000

/*
 * Keepalive: resend the last frame after this many idle ms (module parameter
 * keepalive_ms). Off by default; 2000 was the old default.
 */
#define T6_KEEPALIVE_DEFAULT_MS	0
#define T6_BOOT_KEEPALIVE_INTERVAL_MS	1500

/* Auto-recovery: clear io_faulted and reprobe after this delay */
#define T6_FAULT_RECOVERY_DELAY_MS	60000

/* Probe window: retry undetected heads before DRM registration */
#define T6_INITIAL_PROBE_WINDOW_MS	500
#define T6_INITIAL_PROBE_RETRY_MS	50

/* HDMI signal priming: black frames to stabilize output after init */
#define T6_PRIME_FRAME_COUNT		8
#define T6_FRAME_MIN_INTERVAL_MS_DEFAULT	0	/* raw USB submission pacing */
#define T6_SECONDARY_FRAME_MIN_INTERVAL_MS_DEFAULT	250	/* adaptive pacing cap for JPEG/NV12 secondary heads */

/*
 * Bulk command header (32 bytes).
 */
/*
 * Partial updates (mct-linux, verified there on a 0711:5600): a session of
 * type 7 writes a rectangle into adapter memory, 2n rows to the Y address
 * and then n rows to the UV address, each "width" bytes long and "pitch"
 * bytes apart; a flip without image data then shows the buffer. The 32-byte
 * header replaces the usual session header. Each write stays within one
 * fragment, as the vendor driver sends them: 0x19000 bytes, 0x6400 on a USB 2
 * link.
 */
#define T6_SIG_RECT		7
#define T6_RECT_FRAG		0x19000
#define T6_RECT_FRAG_HS		0x6400
#define T6_HS_MAX_WIDTH		2048	/* widest mode on USB 2, as the vendor's */
#define T6_BAND_GAP		8	/* unchanged row pairs still merged */
#define T6_MAX_BANDS		16
/*
 * Rectangle writes in flight: header and data of each are their own URBs,
 * submitted without waiting (mct-linux keeps 16 transfers in flight). One
 * endpoint processes them in order, so only the round trips go away.
 */
#define T6_RECT_SLOTS		8

struct t6_rect_slot {
	struct urb *urb[2];	/* rectangle header, then its data */
	u8 *buf[2];
	struct completion done[2];
	u32 len[2];
	bool busy[2];
};

struct t6_rect_header {
	__le32 signature;	/* T6_SIG_RECT */
	__le32 length;		/* bytes following: 3 * n * width */
	__le32 y_addr;
	__le32 uv_addr;
	__le16 y_pitch;
	__le16 uv_pitch;
	__le16 width;		/* bytes per row */
	__le16 height;		/* Y rows (2n) */
	__le32 reserved[2];
} __packed;

struct t6_bulk_header {
	__le32 signature;
	__le32 payload_length;
	__le32 payload_address;
	__le32 packet_length;
	__le32 bytes_written;
	__le32 output_index;
	__le32 reserved[2];
} __packed;

/*
 * Video flip header (48 bytes).
 */
struct t6_flip_header {
	__le32 command;
	__le32 payload_size;
	__le32 fence_id;
	__le32 target_format;
	__le16 y_pitch;
	__le16 uv_pitch;
	__le32 y_fb_offset;
	__le32 u_offset;
	__le32 v_offset;
	__le32 source_format;
	u8 padding[11];
	u8 flag;
} __packed;

enum t6_head_transport {
	T6_HEAD_TRANSPORT_RAW = 0,
	T6_HEAD_TRANSPORT_JPEG_CMD = 1,
	T6_HEAD_TRANSPORT_USER_JPEG = 2,
	T6_HEAD_TRANSPORT_NV12 = 3,
};

struct t6_head_metrics {
	atomic64_t queue_attempts;
	atomic64_t queued_frames;
	atomic64_t coalesced_overwrites;
	atomic64_t busy_drops;
	atomic64_t skipped_frames;
	atomic64_t sent_frames;
	atomic64_t sent_bytes;
	atomic64_t send_errors;
	atomic64_t keepalive_sent;
	atomic64_t keepalive_errors;
	atomic64_t flips_done;		/* flip-done events from EP 0x83 */
	atomic64_t transport_faults;
	atomic64_t partial_frames;	/* sent as rectangles + empty flip */
	atomic64_t same_frames;		/* identical to the picture on screen */
	atomic64_t rect_writes;
	atomic64_t rect_bytes;
	atomic64_t export_partial;	/* commits that copied only the damage */
	atomic64_t export_pixels;	/* pixels those commits copied */
	atomic64_t bridge_overtaken;	/* helper frames older than the kernel's own */
	atomic64_t bridge_faults;	/* bridge copies retried after a missing page */
	atomic64_t commit_samples;	/* primary plane update in the commit */
	atomic64_t commit_ns_total;
	u64 last_commit_ns;
	u64 max_commit_ns;
	atomic64_t pacing_defers;
	atomic64_t stage_samples;
	atomic64_t stage_ns_total;
	atomic64_t queue_wait_samples;
	atomic64_t queue_wait_ns_total;
	atomic64_t encode_samples;
	atomic64_t encode_ns_total;
	atomic64_t usb_samples;
	atomic64_t usb_ns_total;
	atomic64_t send_samples;
	atomic64_t send_ns_total;
	u64 last_stage_ns;
	u64 max_stage_ns;
	u64 last_queue_wait_ns;
	u64 max_queue_wait_ns;
	u64 last_encode_ns;
	u64 max_encode_ns;
	u64 last_usb_ns;
	u64 max_usb_ns;
	u64 last_send_ns;
	u64 max_send_ns;
	size_t last_payload_bytes;
	int last_error;
	char last_error_source[24];
};

struct t6_device_metrics {
	atomic64_t bulk_calls;
	atomic64_t bulk_chunks;
	atomic64_t bulk_bytes;
	atomic64_t bulk_errors;
	atomic64_t bulk_short_writes;
	atomic64_t tx_work_runs;
	atomic64_t tx_work_empty;
	atomic64_t tx_adapter_defers;
	u64 last_bulk_ns;
	u64 max_bulk_ns;
	size_t last_bulk_bytes;
};

struct t6_head {
	struct t6_device *t6;
	u8 output_idx;
	bool connected;
	bool io_faulted;
	/* Set by atomic_enable/disable under io_lock; gates every frame send. */
	bool crtc_active;
	unsigned long fault_jiffies;
	u8 status;
	u32 fb_addr;
	u32 cmd_addr;
	u32 fb_slots[T6_JPEG_FB_SLOT_COUNT];
	u8 fb_slot_count;
	u8 fb_slot_index;
	/*
	 * Partial updates: what each NV12 frame buffer slot holds (pitch x
	 * height x 3/2 at hw_w x hw_h), valid only after a whole frame went
	 * there. io_lock.
	 */
	u8 *hw_copy[T6_JPEG_FB_SLOT_COUNT];
	bool hw_valid[T6_JPEG_FB_SLOT_COUNT];
	u16 hw_w, hw_h;
	u8 *rect_buf;		/* one rectangle write */
	/* Simulated vblank at the mode's refresh rate (no hardware vblank). */
	struct hrtimer vblank_timer;
	ktime_t vblank_period;
	u32 cmd_base_addr;
	u32 cmd_limit_addr;
	u32 cmd_cursor_addr;
	int width;
	int height;
	int refresh;
	char monitor_name[16];
	/* This output's own mode table (request 0x89), entries as read */
	u8 *mode_table;
	unsigned int mode_count;
	/* Largest mode in that table (by area), for t6_modes; 0 = no table */
	u16 table_max_width, table_max_height;
	/* Largest mode offered on this output (t6_head_set_limits) */
	u16 max_width, max_height;
	/*
	 * Widest and tallest mode in the table that the link allows (USB 2:
	 * nothing wider than 2048, F2.4); taken independently (F2.3). The
	 * widest picks the layout, both set this output's limit.
	 */
	u16 table_widest, table_tallest;
	/*
	 * This output's share of device memory (t6_vram_layout): the bytes
	 * one frame slot and the whole region hold; 0 = not from the layout
	 * (experimental output 1 transports keep their own addresses).
	 */
	u32 slot_size, region_size;
	u32 last_done_fence;	/* from flip-done events */
	u32 frame_seq;
	u8 edid_data[T6_EDID_MAX_BLOCKS * 128];
	int edid_len;
	spinlock_t edid_lock;	/* edid_data/edid_len/edid_timings vs. get_modes */
	/*
	 * Timing blocks built from the monitor's EDID detailed timings, in
	 * EDID order; edid_timing_pref is set when entry 0 is the monitor's
	 * first (preferred) detailed timing.
	 */
	u8 edid_timings[T6_EDID_TIMINGS][T6_RES_ENTRY_SIZE];
	unsigned int edid_timing_count;
	bool edid_timing_pref;
	/* Timing last sent with SET_RESOLUTION (io_lock); chip init restores it. */
	u8 cur_timing[T6_RES_ENTRY_SIZE];
	bool cur_timing_valid;
	/* A different monitor's EDID was read; adopt its timing at the next init. */
	bool edid_new;
	enum t6_head_transport transport;

	struct drm_crtc crtc;
	struct drm_plane primary_plane;
	struct drm_plane cursor_plane;

	/*
	 * Gamma tables (R, G, B) for request 0x1D, identity until the desktop
	 * sets a GAMMA_LUT; chip init uploads them again. io_lock. Unused
	 * below feature level 8 (t6->has_gamma).
	 */
	u8 gamma[3][256];
	atomic64_t gamma_uploads;

	/*
	 * Hardware cursor. The commit stores the image and position under
	 * cur_lock and cur_work sends them; the device side (slots, what is
	 * shown) is cur_work's, under cur_io_lock.
	 */
	struct mutex cur_lock;
	struct work_struct cur_work;
	u8 *cur_img;		/* header + image as committed */
	int cur_x, cur_y;
	bool cur_on;
	bool cur_pending;
	bool cur_lost;		/* chip init or mode set: slots may be gone */
	struct mutex cur_io_lock;
	u8 *cur_send;		/* cur_work's copy of cur_img */
	u8 *cur_cache[T6_CUR_SLOTS];	/* what each slot holds */
	bool cur_cached[T6_CUR_SLOTS];
	u64 cur_used[T6_CUR_SLOTS];	/* LRU tick */
	u64 cur_tick;
	int cur_slot;		/* slot selected on the device */
	bool cur_visible;
	unsigned int cur_errors;	/* failed requests in a row */
	atomic64_t cur_moves;
	atomic64_t cur_uploads;
	atomic64_t cur_hits;
	struct drm_encoder encoder;
	struct drm_connector connector;
	struct work_struct tx_work;
	struct delayed_work tx_defer_work;
	u8 *tx_front;
	u8 *tx_back;
	size_t tx_buf_size;
	size_t tx_len;
	u32 tx_stride;
	bool tx_pending;
	bool keepalive_due;
	u64 tx_queued_ns;
	unsigned long tx_last_jiffies;
	struct miscdevice jpeg_miscdev;
	char jpeg_dev_name[48];
	bool jpeg_misc_registered;
	struct t6_head_metrics metrics;

	/* Pre-allocated staging buffer for raw frame sends (primary head) */
	u8 *video_staging;
	size_t video_staging_size;

	/* Damage tracking: last-sent frame for row-level diffing (raw and NV12 heads) */
	u8 *last_sent_frame;
	bool last_sent_valid;
	/*
	 * Counts restarts of this output's stream (chip init, fault recovery,
	 * mode set). last_sent_frame only counts as "already on the monitor"
	 * when it was sent in the current stream.
	 */
	atomic_t stream_gen;
	int last_sent_gen;
	/* t6_pack_xrgb8888_tight reported a picture smaller than the head (tx_lock) */
	bool fb_small_logged;

	/* Adaptive JPEG quality: 0 = use global param, else per-head */
	unsigned int jpeg_adaptive_quality;

	/* Pre-allocated staging buffer for JPEG and NV12 frame sends */
	u8 *jpeg_staging;
	size_t jpeg_staging_size;

	/* Framebuffer export for hybrid JPEG path (compositor → userspace encode) */
	u8 *fb_export_buf;	/* protected by tx_lock */
	wait_queue_head_t fb_export_wq;
	atomic_t fb_export_seq;
	size_t fb_export_len;
	u32 fb_export_width, fb_export_height;
	/* fb_export_buf holds the whole current picture (tx_lock) */
	bool fb_export_valid;
	atomic_t bridge_open;
	unsigned long bridge_heartbeat;
	bool bridge_waiting;	/* helper is blocked in read(), waiting for a frame */
	/*
	 * Frames older than this sequence were overtaken by a picture the
	 * kernel converted itself (helper too slow): a late write is dropped.
	 */
	atomic_t bridge_min_seq;

	/* Keepalive for monitor stability */
	struct timer_list keepalive_timer;
	struct delayed_work boot_keepalive_work;
	u8 *last_jpeg_data;
	u32 last_frame_addr;	/* VRAM address the cached frame was written to */
	size_t last_jpeg_len;
	/* Mode the cached NV12 frame was made for; 0 = not recorded */
	int last_frame_w, last_frame_h;
	size_t last_jpeg_cap;
	int io_last_error;
};

struct t6_model;

/*
 * Device memory layout as the vendor's Windows driver chooses it (spec
 * 1.3.0-large-modes, section 1): below a JPEG ring at the top of memory,
 * each output gets a region cut into three frame slots. One output: the
 * whole area; two outputs with modes under 2560 wide: halves; otherwise a
 * fixed split that gives output 0 slots for 3840x2160.
 */
#define T6_VRAM_SLOTS		3
#define T6_VRAM_WIDE		2560	/* a table this wide: fixed split */

enum t6_vram_kind {
	T6_VRAM_ONE,
	T6_VRAM_HALF,
	T6_VRAM_SPLIT,
};

struct t6_vram_layout {
	enum t6_vram_kind kind;
	u32 slot[T6_OUTPUT_COUNT][T6_VRAM_SLOTS];
	u32 slot_size[T6_OUTPUT_COUNT];		/* smallest slot of the output */
	u32 region_size[T6_OUTPUT_COUNT];
};

/*
 * Per-device state.
 */
struct t6_device {
	struct drm_device drm;
	struct usb_device *udev;
	struct usb_interface *intf;
	struct device *dmadev;

	/* Shared chip info */
	u32 ram_mb;
	struct t6_head heads[T6_OUTPUT_COUNT];
	/* Outputs the adapter has (request 0xB3); 2 if it does not say. */
	unsigned int output_count;
	int feature_level;	/* request 0xB0 index 4, -1 if unknown */
	bool has_gamma;		/* gamma tables (0x1C/0x1D) supported */
	bool usb2;		/* high-speed link: smaller writes, modes <= 2048 wide */
	bool vblank;		/* DRM vblank from a timer (vblank_timer=1 at probe) */
	/* Mode table entries per output from request 0xB3; 0 = not known. */
	u8 table_entries[T6_OUTPUT_COUNT];
	/* The raw device information block (0xB3), for t6_modes */
	u8 device_info[T6_DEVICE_INFO_SIZE];
	bool device_info_valid;
	/* Model table entry (generic for an ID added with new_id) and quirks */
	const struct t6_model *model;
	u32 quirks;
	/* Frame slots in device memory per output, chosen once at probe */
	struct t6_vram_layout vram;

	/* Interrupt IN endpoint (0x83): flip-done and other device events */
	struct urb *int_urb;
	u8 *int_buf;
	dma_addr_t int_dma;
	unsigned int int_pipe;
	int int_interval;
	bool int_running;
	unsigned int int_consecutive_errors;
	bool probed;			/* probe finished: reprobe may run */
	bool stopping;			/* unplug or suspend: queue no frame work */
	atomic64_t int_events;
	atomic64_t int_hotplug;
	atomic64_t int_wake;
	/* Interrupt flag 0x10: resend the current picture (process context). */
	struct work_struct resend_work;
	atomic64_t int_unknown;
	atomic64_t int_errors;

	/* Heads programmed by the last successful chip init (io_lock). */
	u8 init_mask;

	/* HDMI audio (trigger6_audio.c); NULL without a sound card. */
	struct t6_audio *audio;

	/* Serialize frame staging and USB submission across both heads. */
	struct delayed_work reprobe_work;
	struct mutex tx_lock;
	struct mutex io_lock;
	struct mutex bulk_lock;

	/* Dedicated unbound workqueue for USB I/O — avoids hogging system_wq */
	struct workqueue_struct *wq;
	struct t6_device_metrics metrics;
	u8 tx_next_head;
	unsigned int reprobe_attempt;
	bool manual_only;
	bool io_faulted;
	int io_last_error;
	/* control transfers run under io_lock and under cur_io_lock */
	atomic_t ctrl_error_count;

	/* Pre-allocated USB bulk transfer chunk buffer */
	u8 *bulk_chunk;
	u8 *bulk_chunk2;
	struct urb *bulk_urb[2];
	/* pipelined rectangle writes; without them they go one by one */
	struct t6_rect_slot rect_slots[T6_RECT_SLOTS];
	struct usb_anchor rect_anchor;	/* in flight, for cancelling newest first */
	bool rect_async;
};

static inline struct t6_device *to_t6(struct drm_device *drm)
{
	return container_of(drm, struct t6_device, drm);
}

static inline struct t6_head *t6_get_head(struct t6_device *t6,
					       unsigned int idx)
{
	return &t6->heads[idx];
}

/* What the slots hold is unknown: chip init, a send error, a new size. */
static inline void t6_partial_forget(struct t6_head *head)
{
	memset(head->hw_valid, 0, sizeof(head->hw_valid));
}

static inline struct t6_head *t6_head_from_crtc(struct drm_crtc *crtc)
{
	return container_of(crtc, struct t6_head, crtc);
}

static inline struct t6_head *t6_head_from_plane(struct drm_plane *plane)
{
	return container_of(plane, struct t6_head, primary_plane);
}

static inline struct t6_head *t6_head_from_cursor(struct drm_plane *plane)
{
	return container_of(plane, struct t6_head, cursor_plane);
}

static inline struct t6_head *t6_head_from_connector(struct drm_connector *connector)
{
	return container_of(connector, struct t6_head, connector);
}

/*
 * Returns true if the head has a working transport path to the display.
 * All four transports (raw XRGB, in-kernel JPEG, userspace JPEG, and
 * NV12) support DRM scanout.
 */
static inline bool t6_head_scanout_supported(const struct t6_head *head)
{
	return head->transport == T6_HEAD_TRANSPORT_RAW ||
	       head->transport == T6_HEAD_TRANSPORT_JPEG_CMD ||
	       head->transport == T6_HEAD_TRANSPORT_USER_JPEG ||
	       head->transport == T6_HEAD_TRANSPORT_NV12;
}

static inline bool t6_head_drm_scanout_enabled(const struct t6_head *head)
{
	return t6_head_scanout_supported(head) && !head->t6->manual_only;
}

static inline bool t6_head_runtime_connected(const struct t6_head *head)
{
	return READ_ONCE(head->connected) &&
	       !READ_ONCE(head->io_faulted) &&
	       t6_head_drm_scanout_enabled(head) &&
	       !READ_ONCE(head->t6->io_faulted);
}

/* Built-in display modes */
struct t6_builtin_mode {
	u16 width;
	u16 height;
	u16 refresh;
	const u8 *blob;
};

extern const struct t6_builtin_mode t6_builtin_modes[];
extern const int t6_builtin_mode_count;
const u8 *t6_find_mode_blob(int width, int height, int refresh);
const u8 *t6_head_mode_blob(const struct t6_head *head, int width, int height,
			    int refresh);
void t6_blob_to_mode(const u8 *blob, struct drm_display_mode *mode);
bool t6_timing_matches_mode(const u8 *blob, const struct drm_display_mode *mode);
u32 t6_head_max_clock(const struct t6_head *head);
bool t6_head_find_timing(struct t6_head *head,
			 const struct drm_display_mode *mode, u8 *out);

/*
 * Adapter models (trigger6_model.c). The driver takes what the chip reports
 * (outputs, mode tables, audio, feature level); an entry only adds what the
 * chip cannot say: a lower limit per output or a quirk. Code checks limits
 * and quirk flags, never the model.
 */
enum t6_model_status {
	T6_MODEL_UNTESTED,	/* recognised, never confirmed */
	T6_MODEL_REPORTED,	/* confirmed by a user */
	T6_MODEL_TESTED,	/* run on the adapter by the maintainer */
};

#define T6_QUIRK_NO_AUDIO	BIT(0)	/* 'a': no sound card */
#define T6_QUIRK_NO_GAMMA	BIT(1)	/* 'g': no gamma tables */
#define T6_QUIRK_FIRST_OUTPUT	BIT(2)	/* 'f': drive output 0 only */
#define T6_QUIRK_ALL		(T6_QUIRK_NO_AUDIO | T6_QUIRK_NO_GAMMA | \
				 T6_QUIRK_FIRST_OUTPUT)

struct t6_model {
	const char *name;
	enum t6_model_status status;
	/* Largest mode per output; 0 = the driver's cap */
	u16 max_width[T6_OUTPUT_COUNT];
	u16 max_height[T6_OUTPUT_COUNT];
	u32 quirks;
};

extern const struct t6_model t6_model_generic;
extern const struct t6_model t6_model_usb32hdes;
extern const struct t6_model t6_model_jca365;
extern const struct t6_model t6_model_jua254;
extern const struct usb_device_id t6_ids[];
const char *t6_model_status_name(enum t6_model_status status);
bool t6_quirks_lookup(const char *list, u16 vid, u16 pid, u32 *quirks);
int t6_quirks_print(u32 quirks, char *buf, size_t size);
void t6_model_init(struct t6_device *t6, const struct usb_device_id *id);
void t6_head_set_limits(struct t6_head *head);
u16 t6_head_max_width(const struct t6_head *head);
u16 t6_head_max_height(const struct t6_head *head);
void t6_vram_layout(u32 ram_mb, unsigned int outputs, bool wide,
		    struct t6_vram_layout *l);
const char *t6_vram_kind_name(enum t6_vram_kind kind);
bool t6_head_frame_fits(const struct t6_head *head, int width, int height);

/* connector */
int t6_connector_init(struct t6_device *t6, struct t6_head *head);
enum drm_mode_status t6_head_mode_valid(struct t6_head *head,
					const struct drm_display_mode *mode);

/* USB helpers in trigger6_drv.c, also used by trigger6_audio.c */
int t6_ctrl_out(struct t6_device *t6, u8 req, u16 val, u16 idx,
		const void *data, u16 size);
int t6_ctrl_in(struct t6_device *t6, u8 req, u16 val, u16 idx,
	       void *data, u16 size);
int t6_bulk_write(struct t6_device *t6, const void *src, size_t len);

/* HDMI audio (trigger6_audio.c), only built with ALSA PCM support */
struct t6_audio;
#if IS_ENABLED(CONFIG_SND_PCM)
void t6_audio_init(struct t6_device *t6, struct usb_interface *intf);
void t6_audio_fini(struct t6_device *t6);
void t6_audio_suspend(struct t6_device *t6);
void t6_audio_resume(struct t6_device *t6);
void t6_audio_engine_lost(struct t6_device *t6);
void t6_audio_metrics(struct t6_device *t6, char *buf, size_t size);
void t6_audio_eld(struct t6_device *t6, const struct drm_connector *connector,
		  bool connected);
#else
static inline void t6_audio_init(struct t6_device *t6, struct usb_interface *intf) {}
static inline void t6_audio_fini(struct t6_device *t6) {}
static inline void t6_audio_suspend(struct t6_device *t6) {}
static inline void t6_audio_resume(struct t6_device *t6) {}
static inline void t6_audio_engine_lost(struct t6_device *t6) {}
static inline void t6_audio_metrics(struct t6_device *t6, char *buf, size_t size)
{
	strscpy(buf, "audio=none", size);
}
static inline void t6_audio_eld(struct t6_device *t6,
				const struct drm_connector *connector,
				bool connected) {}
#endif

#endif
