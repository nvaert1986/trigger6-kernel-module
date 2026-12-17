// SPDX-License-Identifier: GPL-2.0-only
/*
 * trigger6_model.c -- adapter models, quirks and per-output limits
 *
 * The driver works from what the chip reports about itself: outputs, mode
 * tables, audio format, feature level. A model entry only adds what the
 * chip cannot say (a lower limit for an output, a quirk) and a name and
 * test status for the log and t6_modes. An adapter without an entry (an ID
 * added with new_id) gets the generic entry: the chip's own description
 * within the driver's limits. Code checks limits and quirk flags, never
 * the model, as in xpad and usb-storage.
 *
 * Copyright (C) 2026 trigger6 contributors
 */
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/string.h>
#include <linux/usb.h>

#include "trigger6.h"

/*
 * quirks=VID:PID:FLAGS[,VID:PID:FLAGS...], hex IDs, FLAGS from "agf" (see
 * T6_QUIRK_*), empty for none. Replaces the model entry's quirks for that
 * adapter, so a user can try a quirk without a rebuild. Read at probe.
 */
static char t6_quirks_param[128];
module_param_string(quirks, t6_quirks_param, sizeof(t6_quirks_param), 0444);
MODULE_PARM_DESC(quirks,
		 "Quirks per adapter, VID:PID:FLAGS[,...]; flags a = no audio, g = no gamma, f = output 0 only (default: none)");

static const char t6_quirk_letters[] = "agf";	/* bit 0, 1, 2 */

const struct t6_model t6_model_generic = {
	.name = "MCT Trigger 6 adapter without a model entry",
	.status = T6_MODEL_UNTESTED,
};

const struct t6_model t6_model_usb32hdes = {
	.name = "single HDMI (StarTech USB32HDES)",
	.status = T6_MODEL_TESTED,
};

const struct t6_model t6_model_jca365 = {
	.name = "dual HDMI (j5create JCA365)",
	.status = T6_MODEL_REPORTED,
};

/*
 * Same chip, firmware revision (10.10), 58 MB and mode table as the
 * j5create A8640H (0x5601), per mct-linux and jua254-linux-driver (facts
 * only); nothing there needs special handling in what this driver uses.
 */
const struct t6_model t6_model_jua254 = {
	.name = "single HDMI (j5create JUA254)",
	.status = T6_MODEL_UNTESTED,
};

const struct usb_device_id t6_ids[] = {
	{ USB_DEVICE(T6_VID, T6_PID),
	  .driver_info = (kernel_ulong_t)&t6_model_usb32hdes },
	{ USB_DEVICE(T6_VID, T6_PID_DUAL),
	  .driver_info = (kernel_ulong_t)&t6_model_jca365 },
	{ USB_DEVICE(T6_VID, T6_PID_5600),
	  .driver_info = (kernel_ulong_t)&t6_model_jua254 },
	{ }
};
MODULE_DEVICE_TABLE(usb, t6_ids);

const char *t6_model_status_name(enum t6_model_status status)
{
	switch (status) {
	case T6_MODEL_TESTED:
		return "tested";
	case T6_MODEL_REPORTED:
		return "reported by a user";
	default:
		return "untested";
	}
}

/* "agf" letters of @quirks into @buf ("-" for none); returns the length. */
int t6_quirks_print(u32 quirks, char *buf, size_t size)
{
	size_t n = 0;
	unsigned int i;

	if (!size)
		return 0;
	for (i = 0; i < sizeof(t6_quirk_letters) - 1 && n + 1 < size; i++)
		if (quirks & BIT(i))
			buf[n++] = t6_quirk_letters[i];
	if (!n && size > 1)
		buf[n++] = '-';
	buf[n] = '\0';
	return n;
}

static bool t6_quirks_parse_flags(const char *s, u32 *quirks)
{
	u32 q = 0;

	for (; *s; s++) {
		const char *l = strchr(t6_quirk_letters, *s);

		if (!l)
			return false;
		q |= BIT(l - t6_quirk_letters);
	}
	*quirks = q;
	return true;
}

/*
 * The quirks for @vid:@pid from a quirks= list, true if it has a valid
 * entry for that adapter (the first one counts). Invalid entries are
 * skipped with a warning.
 */
bool t6_quirks_lookup(const char *list, u16 vid, u16 pid, u32 *quirks)
{
	const char *p = list;

	while (p && *p) {
		const char *end = strchrnul(p, ',');
		char item[32], *rest, *v, *d;
		size_t n = end - p;
		u16 ivid, ipid;
		u32 q;

		p = *end ? end + 1 : NULL;
		if (!n)
			continue;
		if (n >= sizeof(item))
			goto invalid;
		memcpy(item, end - n, n);
		item[n] = '\0';
		rest = item;
		v = strsep(&rest, ":");
		d = strsep(&rest, ":");
		if (!d || !rest || kstrtou16(v, 16, &ivid) ||
		    kstrtou16(d, 16, &ipid) || !t6_quirks_parse_flags(rest, &q))
			goto invalid;
		if (ivid == vid && ipid == pid) {
			*quirks = q;
			return true;
		}
		continue;
invalid:
		pr_warn("trigger6: quirks: ignoring invalid entry \"%.*s\"\n",
			(int)min_t(size_t, n, 40), end - n);
	}
	return false;
}

/* Model entry and quirks of the adapter, before the device information is read. */
void t6_model_init(struct t6_device *t6, const struct usb_device_id *id)
{
	const struct usb_device_descriptor *desc = &t6->udev->descriptor;
	u16 vid = le16_to_cpu(desc->idVendor);
	u16 pid = le16_to_cpu(desc->idProduct);
	u16 rev = le16_to_cpu(desc->bcdDevice);
	bool param;
	char q[8];
	u32 quirks;

	t6->model = id && id->driver_info ?
		(const struct t6_model *)id->driver_info : &t6_model_generic;
	quirks = t6->model->quirks;
	param = t6_quirks_lookup(t6_quirks_param, vid, pid, &quirks);
	t6->quirks = quirks & T6_QUIRK_ALL;
	t6_quirks_print(t6->quirks, q, sizeof(q));
	dev_info(&t6->intf->dev,
		 "Adapter %04x:%04x rev %x.%02x: %s (%s); quirks %s%s\n",
		 vid, pid, rev >> 8, rev & 0xff, t6->model->name,
		 t6_model_status_name(t6->model->status), q,
		 param ? " (quirks= parameter)" : "");
}

static u16 t6_limit(u16 model, u16 cap)
{
	return model && model < cap ? model : cap;
}

/*
 * The largest mode offered on @head, which also sizes its frame buffers: the
 * widest and the tallest entry of its mode table that the link allows, at
 * least T6_BASE_MAX_* and at most the driver's cap, lowered by the model.
 * On USB 2 nothing wider than 2048 (F2.4). Called with the defaults and again
 * once the table is read.
 */
void t6_head_set_limits(struct t6_head *head)
{
	const struct t6_device *t6 = head->t6;
	const struct t6_model *m = t6 ? t6->model : NULL;
	unsigned int o = head->output_idx;
	u16 w = max_t(u16, head->table_widest, T6_BASE_MAX_WIDTH);
	u16 h = max_t(u16, head->table_tallest, T6_BASE_MAX_HEIGHT);

	w = min_t(u16, w, T6_MAX_WIDTH);
	h = min_t(u16, h, T6_MAX_HEIGHT);
	if (t6 && t6->usb2)
		w = min_t(u16, w, T6_HS_MAX_WIDTH);
	head->max_width = t6_limit(m && o < T6_OUTPUT_COUNT ?
				   m->max_width[o] : 0, w);
	head->max_height = t6_limit(m && o < T6_OUTPUT_COUNT ?
				    m->max_height[o] : 0, h);
}

/* 0 (limits not set yet) counts as the base limit */
u16 t6_head_max_width(const struct t6_head *head)
{
	return head->max_width ?: T6_BASE_MAX_WIDTH;
}

u16 t6_head_max_height(const struct t6_head *head)
{
	return head->max_height ?: T6_BASE_MAX_HEIGHT;
}

/*
 * Device memory (spec 1.3.0-large-modes, F1.1 to F1.8): a JPEG ring at the
 * top (this driver does not use it, but keeps the vendor's layout so the
 * frame slots sit where the firmware expects them), the frame area below
 * it with a 0x400 gap.
 */
#define T6_VRAM_RING		0xA00000	/* ring start: RAM - this */
#define T6_VRAM_GAP		0x400
#define T6_VRAM_SPLIT_A_END	0x2500000	/* fixed split: output 0 */
#define T6_VRAM_SPLIT_B_START	0x2500400	/* fixed split: output 1 ... */
#define T6_VRAM_SPLIT_B_TAIL	0x800400	/* ... up to RAM - this */
/* output 1's slot in a fixed split must hold this: 1920x1080 NV12 + header */
#define T6_VRAM_SPLIT_MIN_SLOT	(0x30 + 1920 * 1080 * 3 / 2)

/* Three slots in [start, end), each rounded up to 32 bytes (F1.5) */
static void t6_vram_region(struct t6_vram_layout *l, unsigned int o,
			   u32 start, u32 end)
{
	u32 d, last;

	if (end <= start)
		return;
	d = (end - start) / T6_VRAM_SLOTS;
	l->slot[o][0] = start;
	l->slot[o][1] = (l->slot[o][0] + d + 31) & ~31u;
	l->slot[o][2] = (l->slot[o][1] + d + 31) & ~31u;
	/* the last slot is the smallest: rounding moved its start up */
	last = l->slot[o][2] < end ? end - l->slot[o][2] : 0;
	l->slot_size[o] = min3(l->slot[o][1] - l->slot[o][0],
			       l->slot[o][2] - l->slot[o][1], last);
	l->region_size[o] = end - start;
}

/*
 * The layout for @ram_mb of memory and @outputs outputs (from the device
 * information block); @wide when either output's table has a mode at least
 * T6_VRAM_WIDE wide (F1.8). Chosen once: a later mode change keeps it.
 */
void t6_vram_layout(u32 ram_mb, unsigned int outputs, bool wide,
		    struct t6_vram_layout *l)
{
	u32 ram = ram_mb << 20;
	u32 end = ram - T6_VRAM_RING - T6_VRAM_GAP;

	memset(l, 0, sizeof(*l));
	if (ram_mb < 20)		/* the vendor refuses this (F1.1) */
		return;
	if (outputs < 2) {
		l->kind = T6_VRAM_ONE;
		t6_vram_region(l, 0, 0, end);
		return;
	}
	/*
	 * The fixed split leaves output 1 almost nothing below about 52 MiB
	 * (F1.8f). Own rule: use it only while output 1's slots still hold a
	 * 1920x1080 NV12 frame, otherwise halves.
	 */
	if (wide && ram > T6_VRAM_SPLIT_B_TAIL &&
	    ram - T6_VRAM_SPLIT_B_TAIL > T6_VRAM_SPLIT_B_START &&
	    (ram - T6_VRAM_SPLIT_B_TAIL - T6_VRAM_SPLIT_B_START) / T6_VRAM_SLOTS >=
	    T6_VRAM_SPLIT_MIN_SLOT) {
		l->kind = T6_VRAM_SPLIT;
		t6_vram_region(l, 0, 0, T6_VRAM_SPLIT_A_END);
		t6_vram_region(l, 1, T6_VRAM_SPLIT_B_START,
			       ram - T6_VRAM_SPLIT_B_TAIL);
		return;
	}
	l->kind = T6_VRAM_HALF;
	t6_vram_region(l, 0, 0, end / 2 - T6_VRAM_GAP);
	t6_vram_region(l, 1, ALIGN(end / 2, 32), end);
}

const char *t6_vram_kind_name(enum t6_vram_kind kind)
{
	switch (kind) {
	case T6_VRAM_SPLIT:
		return "fixed split";
	case T6_VRAM_HALF:
		return "halves";
	default:
		return "one output";
	}
}

/*
 * Whether a @width x @height frame fits this output's memory: an NV12
 * frame (0x30-byte header, then the planes, F1.9) one slot, a raw XRGB8888
 * frame (single buffer) the region. True when the output has no layout
 * share (experimental output 1 transports, unit tests).
 */
bool t6_head_frame_fits(const struct t6_head *head, int width, int height)
{
	u64 need;

	if (head->transport == T6_HEAD_TRANSPORT_RAW) {
		if (!head->region_size)
			return true;
		need = 0x30 + (u64)width * height * 4;
		return need <= head->region_size;
	}
	if (!head->slot_size)
		return true;
	need = 0x30 + (u64)ALIGN(width, 16) * height * 3 / 2;
	return need <= head->slot_size;
}
