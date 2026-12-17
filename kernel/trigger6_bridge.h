/* SPDX-License-Identifier: GPL-2.0-only */
/* Optional userspace SIMD conversion. The USB protocol remains in the kernel. */
#define T6_BRIDGE_MAGIC 0x314e3654u /* T6N1 */
struct t6_bridge_packet {
	__le32 magic, width, height, stride, sequence, format, length, reserved;
} __packed;
/*
 * Per open file. User memory must never stall the driver: under tx_lock or
 * io_lock and inside drm_dev_enter() a frame is copied with page faults
 * disabled (copy_*_user_nofault), which fails at once instead of waiting
 * when a page is not present. The pages are then faulted in with no lock
 * held and the copy is retried, so a helper whose memory faults slowly (or
 * never, on a stalled FUSE mapping) blocks only its own file, not commits,
 * audio, mode sets or unplug. The helper reuses its buffers, so normally
 * the first try works and costs no more than a plain copy. Only when the
 * pages keep going away does a frame go through this file's bounce buffer
 * (one extra copy). rlock/wlock only serialise threads sharing the file.
 */
struct t6_bridge_file {
	struct t6_head *head;
	int seen;
	struct mutex rlock, wlock;
	u8 *rbuf, *wbuf;	/* bounce buffers, allocated on first need */
	size_t rbuf_size, wbuf_size;
};

/* Copies with page faults disabled before the bounce buffer is used */
#define T6_BRIDGE_NOFAULT_TRIES	3
/* A no-fault copy found a page that was not present (internal) */
#define T6_BRIDGE_FAULTED	1

static struct t6_bridge_file *t6_bridge_file_alloc(struct t6_head *head)
{
	struct t6_bridge_file *ctx = kzalloc(sizeof(*ctx), GFP_KERNEL);

	if (!ctx)
		return ERR_PTR(-ENOMEM);
	mutex_init(&ctx->rlock);
	mutex_init(&ctx->wlock);
	ctx->head = head;
	return ctx;
}

static void t6_bridge_file_free(struct t6_bridge_file *ctx)
{
	kvfree(ctx->rbuf);
	kvfree(ctx->wbuf);
	mutex_destroy(&ctx->rlock);
	mutex_destroy(&ctx->wlock);
	kfree(ctx);
}

/* A bounce buffer of at least @need bytes; call with no driver lock held */
static u8 *t6_bridge_bounce(u8 **buf, size_t *size, size_t need)
{
	u8 *b;

	if (*size >= need)	/* *size is 0 while there is no buffer */
		return *buf;
	b = kvmalloc(need, GFP_KERNEL);
	if (!b)
		return NULL;
	kvfree(*buf);
	*buf = b;
	*size = need;
	return b;
}

static int t6_bridge_open(struct inode *inode, struct file *file)
{
	struct miscdevice *misc = file->private_data;
	struct t6_head *head = container_of(misc, struct t6_head, jpeg_miscdev);
	struct t6_bridge_file *ctx;

	if (atomic_cmpxchg(&head->bridge_open, 0, 1))
		return -EBUSY;
	ctx = t6_bridge_file_alloc(head);
	if (IS_ERR(ctx)) {
		atomic_set(&head->bridge_open, 0);
		return PTR_ERR(ctx);
	}
	drm_dev_get(&head->t6->drm);
	file->private_data = ctx;
	WRITE_ONCE(head->bridge_heartbeat, jiffies);
	return 0;
}

static int t6_bridge_release(struct inode *inode, struct file *file)
{
	struct t6_bridge_file *ctx = file->private_data;
	struct t6_head *head = ctx->head;

	mutex_lock(&head->t6->tx_lock);
	head->last_sent_valid = false;
	WRITE_ONCE(head->bridge_waiting, false);
	atomic_set(&head->bridge_open, 0);
	mutex_unlock(&head->t6->tx_lock);
	drm_dev_put(&head->t6->drm);
	t6_bridge_file_free(ctx);
	return 0;
}

static ssize_t t6_bridge_read(struct file *file, char __user *buf,
			      size_t len, loff_t *ppos)
{
	struct t6_bridge_file *ctx = file->private_data;
	struct t6_head *head = ctx->head;
	struct t6_device *t6 = head->t6;
	struct t6_bridge_packet packet;
	unsigned int attempt;
	u8 *bounce = NULL;
	int ret, idx, sequence = 0;
	size_t bytes = 0;
	/* A helper blocked here is idle, not dead: see t6_bridge_export(). */
	WRITE_ONCE(head->bridge_waiting, true);
	ret = wait_event_interruptible(head->fb_export_wq,
		atomic_read(&head->fb_export_seq) != ctx->seen ||
		drm_dev_is_unplugged(&t6->drm));
	WRITE_ONCE(head->bridge_waiting, false);
	if (ret)
		return ret;
	if (mutex_lock_interruptible(&ctx->rlock))
		return -ERESTARTSYS;
	for (attempt = 0; ; attempt++) {
		if (attempt == T6_BRIDGE_NOFAULT_TRIES) {
			bounce = t6_bridge_bounce(&ctx->rbuf, &ctx->rbuf_size,
						  head->tx_buf_size);
			if (!bounce) {
				ret = -ENOMEM;
				break;
			}
		}
		if (!drm_dev_enter(&t6->drm, &idx)) {
			ret = -ENODEV;
			break;
		}
		mutex_lock(&t6->tx_lock);
		sequence = atomic_read(&head->fb_export_seq);
		bytes = head->fb_export_len;
		if (!head->fb_export_buf || !bytes) {
			ret = -EAGAIN;
		} else if (len < sizeof(packet) + bytes) {
			ret = -EMSGSIZE;
		} else if (bounce && bytes > ctx->rbuf_size) {
			ret = -EINVAL;
		} else {
			memset(&packet, 0, sizeof(packet));
			packet.magic = cpu_to_le32(T6_BRIDGE_MAGIC);
			packet.width = cpu_to_le32(head->fb_export_width);
			packet.height = cpu_to_le32(head->fb_export_height);
			packet.stride = cpu_to_le32(head->fb_export_width * 4);
			packet.sequence = cpu_to_le32(sequence);
			packet.format = cpu_to_le32(T6_FMT_RGB32);
			packet.length = cpu_to_le32(bytes);
			/* The producer holds tx_lock too: no reused buffer. */
			ret = 0;
			if (bounce)
				memcpy(bounce, head->fb_export_buf, bytes);
			else if (copy_to_user_nofault(buf, &packet, sizeof(packet)) ||
				 copy_to_user_nofault(buf + sizeof(packet),
						      head->fb_export_buf, bytes))
				ret = T6_BRIDGE_FAULTED;
		}
		mutex_unlock(&t6->tx_lock);
		drm_dev_exit(idx);
		if (ret != T6_BRIDGE_FAULTED)
			break;
		/* A page was not present: fault it in with no lock held, retry */
		atomic64_inc(&head->metrics.bridge_faults);
		if (fault_in_writeable(buf, sizeof(packet) + bytes)) {
			ret = -EFAULT;
			break;
		}
	}
	/* The last resort: user memory only after the locks */
	if (!ret && bounce &&
	    (copy_to_user(buf, &packet, sizeof(packet)) ||
	     copy_to_user(buf + sizeof(packet), bounce, bytes)))
		ret = -EFAULT;
	if (!ret) {
		ctx->seen = sequence;
		WRITE_ONCE(head->bridge_heartbeat, jiffies);
		ret = sizeof(packet) + bytes;
	}
	mutex_unlock(&ctx->rlock);
	return ret;
}

/*
 * With io_lock held: the checks, the frame into the staging buffer (from
 * @bounce, or straight from user memory with page faults disabled) and the
 * send. T6_BRIDGE_FAULTED if a page was not present.
 */
static int t6_bridge_send_locked(struct t6_device *t6, struct t6_head *head,
				 const struct t6_bridge_packet *packet,
				 const char __user *src, const u8 *bounce,
				 u32 bytes)
{
	u8 *dst;
	int ret, idx;

	if (!drm_dev_enter(&t6->drm, &idx))
		return -ENODEV;
	if (le32_to_cpu(packet->width) != head->width ||
	    le32_to_cpu(packet->height) != head->height) {
		ret = -ESTALE;
		goto out;
	}
	if (!t6_head_runtime_connected(head)) {
		ret = -ENODEV;
		goto out;
	}
	/* Output switched off after this frame was exported: drop it. */
	if (!head->crtc_active) {
		ret = -ESTALE;
		goto out;
	}
	/*
	 * The kernel already showed a newer picture itself while the helper
	 * was too slow (t6_bridge_export): this older frame must not replace
	 * it. The helper copies the sequence of the frame it read.
	 */
	if ((s32)(le32_to_cpu(packet->sequence) -
		  (u32)atomic_read(&head->bridge_min_seq)) < 0) {
		atomic64_inc(&head->metrics.bridge_overtaken);
		ret = -ESTALE;
		goto out;
	}
	if (bytes + sizeof(struct t6_flip_header) + T6_JPEG_PADDING_SIZE >
	    head->jpeg_staging_size) {
		ret = -EINVAL;
		goto out;
	}
	/*
	 * Every send rewrites the staging buffer whole and swaps it with the
	 * stored last frame, so a copy that stops halfway leaves nothing that
	 * is sent or resent.
	 */
	dst = head->jpeg_staging + sizeof(struct t6_flip_header);
	if (bounce) {
		memcpy(dst, bounce, bytes);
	} else if (copy_from_user_nofault(dst, src, bytes)) {
		ret = T6_BRIDGE_FAULTED;
		goto out;
	}
	memset(dst + bytes, 0, T6_JPEG_PADDING_SIZE);
	ret = t6_send_prepared_nv12(t6, head, bytes);
	if (!ret) {
		WRITE_ONCE(head->bridge_heartbeat, jiffies);
		mutex_lock(&t6->tx_lock);
		head->last_sent_valid = false;
		mutex_unlock(&t6->tx_lock);
	}
out:
	drm_dev_exit(idx);
	return ret;
}

static ssize_t t6_bridge_write(struct file *file, const char __user *buf,
			       size_t len, loff_t *ppos)
{
	struct t6_bridge_file *ctx = file->private_data;
	struct t6_head *head = ctx->head;
	struct t6_device *t6 = head->t6;
	struct t6_bridge_packet packet;
	u32 width, height, pitch, bytes;
	unsigned int attempt;
	u8 *bounce = NULL;
	int ret;

	if (len < sizeof(packet) || len > sizeof(packet) + head->tx_buf_size)
		return -EINVAL;
	if (copy_from_user(&packet, buf, sizeof(packet)))
		return -EFAULT;
	width = le32_to_cpu(packet.width);
	height = le32_to_cpu(packet.height);
	pitch = ALIGN(width, 16);
	if (le32_to_cpu(packet.magic) != T6_BRIDGE_MAGIC ||
	    le32_to_cpu(packet.format) != T6_FMT_NV12 ||
	    !width || !height || width > t6_head_max_width(head) ||
	    height > t6_head_max_height(head) ||
	    (width & 1) || (height & 1) || le32_to_cpu(packet.stride) != pitch)
		return -EINVAL;
	bytes = pitch * height * 3 / 2;
	if (le32_to_cpu(packet.length) != bytes || len != sizeof(packet) + bytes)
		return -EINVAL;
	if (mutex_lock_interruptible(&ctx->wlock))
		return -ERESTARTSYS;
	for (attempt = 0; ; attempt++) {
		if (attempt == T6_BRIDGE_NOFAULT_TRIES) {
			/* The last resort: user memory before the locks */
			bounce = t6_bridge_bounce(&ctx->wbuf, &ctx->wbuf_size,
						  bytes);
			if (!bounce) {
				ret = -ENOMEM;
				break;
			}
			if (copy_from_user(bounce, buf + sizeof(packet), bytes)) {
				ret = -EFAULT;
				break;
			}
		}
		mutex_lock(&t6->io_lock);
		ret = t6_bridge_send_locked(t6, head, &packet,
					    buf + sizeof(packet), bounce, bytes);
		mutex_unlock(&t6->io_lock);
		if (ret != T6_BRIDGE_FAULTED)
			break;
		/* A page was not present: fault it in with no lock held, retry */
		atomic64_inc(&head->metrics.bridge_faults);
		if (fault_in_readable(buf + sizeof(packet), bytes)) {
			ret = -EFAULT;
			break;
		}
	}
	mutex_unlock(&ctx->wlock);
	return ret ? ret : len;
}

static const struct file_operations t6_bridge_fops = {
	.owner = THIS_MODULE,
	.open = t6_bridge_open,
	.release = t6_bridge_release,
	.read = t6_bridge_read,
	.write = t6_bridge_write,
	.llseek = noop_llseek,
};

static int t6_register_nv12_bridge(struct t6_head *head)
{
	int ret;

	snprintf(head->jpeg_dev_name, sizeof(head->jpeg_dev_name),
		 "trigger6-%03u-%03u-out0-nv12", head->t6->udev->bus->busnum,
		 head->t6->udev->devnum);
	head->jpeg_miscdev.minor = MISC_DYNAMIC_MINOR;
	head->jpeg_miscdev.name = head->jpeg_dev_name;
	head->jpeg_miscdev.fops = &t6_bridge_fops;
	head->jpeg_miscdev.mode = 0600;
	ret = misc_register(&head->jpeg_miscdev);
	if (!ret)
		head->jpeg_misc_registered = true;
	return ret;
}

/*
 * Copy the picture for the helper. With damage (picture coordinates) and a
 * buffer that already holds the previous picture, only the changed
 * rectangle is copied: the copy runs inside the commit, and a whole
 * 1920x1080 frame (8 MB) per commit made commits miss a vblank tick.
 * src_w x src_h is the plane's source size (see t6_pack_xrgb8888_tight);
 * the damage is already clipped to it.
 */
static bool t6_bridge_export(struct t6_head *head, const void *pixels, u32 stride,
			     u32 src_w, u32 src_h, const struct drm_rect *damage)
{
	struct t6_device *t6 = head->t6;
	bool alive;
	int ret, idx;

	if (!atomic_read(&head->bridge_open)) {
		/* nobody copies frames in now: the buffer falls behind */
		WRITE_ONCE(head->fb_export_valid, false);
		return false;
	}
	if (!drm_dev_enter(&t6->drm, &idx))
		return true;
	mutex_lock(&t6->tx_lock);
	/* the whole-picture path refuses a picture smaller than the output */
	if (damage && head->fb_export_valid &&
	    head->fb_export_width == head->width &&
	    head->fb_export_height == head->height &&
	    src_w >= (u32)head->width && src_h >= (u32)head->height) {
		u32 row = head->width * 4, x0 = damage->x1 * 4;
		u32 w = (damage->x2 - damage->x1) * 4;
		int y;

		for (y = damage->y1; y < damage->y2; y++)
			memcpy(head->fb_export_buf + (size_t)y * row + x0,
			       (const u8 *)pixels + (size_t)y * stride + x0, w);
		atomic64_inc(&head->metrics.export_partial);
		atomic64_add(drm_rect_width(damage) * drm_rect_height(damage),
			     &head->metrics.export_pixels);
		ret = 0;
	} else {
		ret = t6_pack_xrgb8888_tight(head, pixels, stride,
					     src_w, src_h,
					     head->fb_export_buf,
					     head->tx_buf_size);
	}
	head->fb_export_valid = !ret;
	/*
	 * The helper owns this frame if it is blocked in read() waiting for one,
	 * or was active within 200 ms. Only a helper that is stuck (stopped,
	 * hung in conversion or write) falls back to kernel conversion. Judging
	 * by the last read/write alone sent every first frame after an idle
	 * pause down both paths. Sample before waking it: it clears the flag.
	 */
	alive = READ_ONCE(head->bridge_waiting) ||
		time_before(jiffies, READ_ONCE(head->bridge_heartbeat) +
			    msecs_to_jiffies(200));
	if (!ret) {
		head->fb_export_width = head->width;
		head->fb_export_height = head->height;
		head->fb_export_len = (size_t)head->width * head->height * 4;
		atomic_inc(&head->fb_export_seq);
	}
	/*
	 * The kernel converts this picture itself: a frame the helper still
	 * writes later is older and is dropped (t6_bridge_write). That is the
	 * frames before this one, or with a failed copy also the last one.
	 */
	if (ret || !alive)
		atomic_set(&head->bridge_min_seq,
			   atomic_read(&head->fb_export_seq) + (ret ? 1 : 0));
	mutex_unlock(&t6->tx_lock);
	drm_dev_exit(idx);
	if (!ret)
		wake_up_interruptible(&head->fb_export_wq);
	return !ret && alive;
}
