// SPDX-License-Identifier: GPL-2.0 WITH Linux-syscall-note
/*
 * Definitions for the ArtinChip Graphic Engine driver
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * Authors:  zequan liang <zequan.liang@artinchip.com>
 */

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/list.h>
#include <linux/platform_device.h>
#include <linux/sched.h>
#include <linux/errno.h>
#include <linux/string.h>
#include <linux/delay.h>
#include <linux/interrupt.h>
#include <linux/init.h>
#include <linux/clk.h>
#include <linux/reset.h>
#include <linux/mutex.h>
#include <linux/of_device.h>
#include <linux/miscdevice.h>
#include <linux/bits.h>
#include <linux/io.h>
#include <linux/types.h>
#include <linux/kfifo.h>
#include <linux/atomic.h>
#include <linux/dma-buf.h>
#include <video/artinchip_artvg.h>

#define AIC_ARTVG_COMPATIBLE "artinchip,aic-artvg-v1.0" // artinchip,aic-artvg-v1.0
#define AIC_ARTVG_RESET_NAME "artvg"
#define AIC_ARTVG_CLOCK_NAME "artvg"
#define AIC_ARTVG_NAME "artvg"

#define VG_INT_CTRL (0x000)
#define VG_STATUS (0x004)
#define VG_START (0x008)
#define VG_VER_ID (0xFFC)

#define CMD_BUF_START_LOW_ADDR (0x130)
#define CMD_BUF_SIZE_ADDR (0x134)
#define CMD_BUF_OFFSET (0x138)
#define CMD_BUF_VALID_LENGTH (0x13C)

#define EDGE_LIST_LOW_ADDR (0x098)
#define EDGE_LIST_SIZE (0x09C)

#define ARTVG_EDGE_ALLOC_RETRY 10

#define DITHER_LINE_BUF_LOW_ADDR (0x120)
#define DITHER_LINE_BUF_HIGH_ADDR (0x124)

#define HW_REQ_MEM_IRQ_EN    BIT(2)
#define HW_ERR_IRQ_EN        BIT(1)
#define HW_FINISH_IRQ_EN     BIT(0)
#define HW_REQ_MEM_STATUS    BIT(2)
#define HW_ERR_IRQ_STATUS    BIT(1)
#define HW_FINISH_IRQ_STATUS BIT(0)

#define VG_START_EN BIT(0)

#define CMD_BUF_HIGH_ADDR_SET(high_addr) (((high_addr) & 0xFF) << 24)
#define CMD_BUF_SIZE_SET(size) ((size) & 0xFFFFFF)             /* 24-bit size in bytes */
#define CMD_BUF_OFFSET_SET(offset) ((offset) & 0xFFFFFF)       /* 24-bit offset in bytes */
#define CMD_BUF_VALID_LENGTH_SET(length) ((length) & 0xFFFFFF) /* 24-bit length in bytes */

#define EDGE_LIST_SIZE_SET(size) ((size) & 0xFFFFFF)          /* 24-bit size in bytes */
#define EDGE_LIST_HIGH_ADDR_SET(high_addr) (((high_addr) & 0xFF) << 24) /* 8-bit high address */

#define DITHER_LINE_BUF_LOW_ADDR_SET(addr) ((addr) & 0xFFFFFFFF)
#define DITHER_LINE_BUF_HIGH_ADDR_SET(high_addr) (((high_addr) & 0xFF) << 24)

#define VG_QOS_OUT    (0x140)
#define VG_QOS_DST_IN (0x144)
#define VG_QOS_SRC_IN (0x148)
#define VG_QOS_OUTSTANDING_SET(val) (((val) & 0xF) << 28)
#define VG_QOS_2_SET(val) (((val) & 0xF) << 24)
#define VG_QOS_1_SET(val) (((val) & 0xF) << 20)
#define VG_QOS_0_SET(val) (((val) & 0xF) << 16)
#define VG_QOS_M1_SET(val) (((val) & 0xFF) << 8)
#define VG_QOS_M0_SET(val) ((val) & 0xFF)

#define IMAGE_FILTER_LINE_BUF_LOW_ADDR  (0x18C)
#define IMAGE_FILTER_LINE_BUF_HIGH_ADDR (0x190)
#define IMAGE_FILTER_LINE_BUF_LOW_ADDR_SET(addr) ((addr) & 0xFFFFFFFF)
#define IMAGE_FILTER_LINE_BUF_HIGH_ADDR_SET(high_addr) (((high_addr) & 0xFF) << 24)

#define ARTVG_TIMEOUT(x) msecs_to_jiffies((x) * 1000)
#define CMD_BUF_SIZE (64 * 1024)
#define CMD_SCRATCH_SIZE (8 * 1024)

#define ARTVG_HEADER_MAGIC      0x4152545648545241ULL  /* "ARTHARTV" */
#define ARTVG_VERSION_1_1       0x101
#define DITHER_BUF_SIZE_VER_100 (32 * 1024)
#define DITHER_BUF_SIZE_VER_101 (16 * 1024)
#define FILTER_BUF_SIZE         (96 * 1024)
#define END_ADDR(start, size) ((start) + (size) - 1)
#define ALIGN_8B(x) (((x) + (7)) & ~(7))
#define ALIGN_128B(x) (((x) + (127)) & ~(127))

enum artvg_hw_state {
	ARTVG_HW_IDLE = 0,
	ARTVG_HW_REQ_MEM,
	ARTVG_HW_FINISH,
};

enum artvg_buf_mode {
	BUF_MODE_PREALLOC = 0,
	BUF_MODE_RECLAIM,
};

struct artvg_edge_buf {
	struct list_head list;
	void *virt_addr;
	dma_addr_t dma_addr;
	size_t size;
	u32 batch_id;
};

struct artvg_mpp_buf {
	struct list_head list;
	struct mpp_buf buf;
	struct dma_buf *dmabuf[3];
	struct dma_buf_attachment *attach[3];
	struct sg_table *sgt[3];
};

struct artvg_client {
	atomic_t hw_error;
	atomic_t batch_num;
	struct artvg_edge_buf *edge_buf;
	volatile bool edge_buffer_need_update;
	struct list_head mpp_buf_list;
};

/*
 * Batch ID Ring Counter - Sequential ID for FIFO Command Queue
 *
 *      Completed      |    In-Flight     |     Free
 *      (reusable)     |   (dispatched)   |   (next alloc)
 *  <------------------|------------------|------------------>
 *  0 (RESERVED)       |                  |                  |
 *                     ^                  ^                  ^
 *               next_complete      batch_id=X          next_alloc
 *
 * batch_completed(id):  (s32)(next_complete - id) >= 0    done, reusable
 * batch_outstanding(id): (s32)(next_complete - id) < 0    not done (current + queued)
 * batch_current(id):   (s32)(next_complete - id) == -1    executing on HW
 *
 * Wraparound: 0xFFFFFFFF -> 1 (0 is always reserved/invalid)
 */

struct artvg_batch_id {
	atomic_t next_alloc;        /* Next ID to allocate, skips 0 */
	atomic_t next_complete;    /* Min pending ID; all IDs < this are completed */
};

struct artvg_batch_header {
	u64 client_ptr;
	u64 magic;
	u32 len;
	u32 batch_id;
	u32 invalid;
	u32 data_offset;
	u32 batch_size;
	u64 edge_buffer_phy;
	u32 edge_buf_size;
	u64 dither_buffer_phy;
	u64 filter_buffer_phy;
};

struct artvg_data {
	/* platform resources */
	struct reset_control *reset;
	struct device *dev;
	void __iomem *regs;
	struct clk *mclk;
	ulong mclk_rate;
	int irq;

	/* synchronization */
	atomic_t hw_running;
	wait_queue_head_t wait;
	spinlock_t hw_lock;
	struct mutex lock;
	int refs;

	/* chip version */
	u32 chip_version;

	/* cmd queue ring buffer */
	struct kfifo cmdq_fifo;
	dma_addr_t base_phys;
	dma_addr_t cmd_phys;
	size_t alloc_size;
	u8 *base_buf_virt;
	u8 *cmd_buf_virt;
	u8 *cmd_scratch;
	u32 total_size;

	/* batch & edge buffer management */
	struct artvg_batch_id batch_ids;

	/* edge buffer management */
	struct list_head edge_buf_list;
	struct work_struct edge_work;
	u32 current_edge_list_addr;
	atomic_t edge_alloc_cnt;
	u32 current_batch_id;
	u32 edge_buf_size;
	atomic_t hw_state;

	/* dither buffer */
	enum artvg_buf_mode dither_mode;
	dma_addr_t dither_base_phys;
	atomic_t dither_refcount;
	dma_addr_t dither_phys;
	u8 *dither_buf_virt;

	/* filter buffer */
	enum artvg_buf_mode filter_mode;
	atomic_t filter_refcount;
	dma_addr_t filter_phys;
	void *filter_buf_virt;

	unsigned long last_err_dump;
};

static struct artvg_data *artvg_global;

static bool artvg_need_edge_work(struct artvg_data *data);
static void artvg_reset(struct artvg_data *data);
static void artvg_qos_init(struct artvg_data *data);
static void artvg_hw_start(struct artvg_data *data);
static void artvg_skip_current_batch(struct artvg_data *data);
static void artvg_reclaim_batch_done(struct artvg_data *data,
					 u64 dither_phy, u64 filter_phy);
static int artvg_submit_batch(struct artvg_client *client,
				  const char __user *user_buf,
				  size_t count, u32 flags,
				  u32 edge_buf_size,
				  u32 *batch_id);

static inline u64 artvg_client_to_u64(const struct artvg_client *client)
{
	return (u64)(uintptr_t)client;
}

static inline struct artvg_client *artvg_client_from_u64(u64 ptr_val)
{
	return (struct artvg_client *)(uintptr_t)ptr_val;
}

static inline bool artvg_header_valid(const struct artvg_data *data,
					   struct artvg_batch_header *header)
{
	if (unlikely(header->magic != ARTVG_HEADER_MAGIC))
		return false;
	if (unlikely(header->client_ptr == 0))
		return false;
	if (unlikely(header->batch_size == 0 ||
			 header->batch_size > data->total_size))
		return false;
	return true;
}

static void dump_regs(struct artvg_data *data)
{
	int i = 0;

	dev_err(data->dev, "Dumping ARTVG registers:\n");
	for (i = 0; i < 256; i += 4) {
		dev_err(data->dev, "0x%04x: 0x%08x 0x%08x 0x%08x 0x%08x\n", 4 * i,
			readl(data->regs + 4 * i), readl(data->regs + 4 * i + 4),
			readl(data->regs + 4 * i + 8), readl(data->regs + 4 * i + 12));
	}

	dev_err(data->dev, "Debug ARTVG registers:\n");
	for (i = 1; i <= 19; i++) {
		unsigned int cur_status = 0;
		writel((u32)i, data->regs + 0xc08);
		cur_status = readl(data->regs + 0xc0c);
		dev_err(data->dev, "0x18b00c0c(%02x):%08x\n", i, cur_status);
	}
}

static void artvg_batch_id_release(struct artvg_data *data)
{
	struct artvg_batch_id *ids = &data->batch_ids;
	u32 id;

	id = (u32)atomic_inc_return(&ids->next_complete);
	/* Wrap around skips 0 to match next_alloc behavior */
	if (id == 0)
		atomic_set(&ids->next_complete, 1);
}

/* Allocate batch ID (never returns 0; wraps from 0xFFFFFFFF to 1).
 * 0 is reserved to indicate "no batch" / invalid.
 */
static u32 artvg_batch_id_acquire(struct artvg_data *data)
{
	struct artvg_batch_id *ids = &data->batch_ids;
	u32 id;

	do {
		id = (u32)atomic_inc_return(&ids->next_alloc);
	} while (id == 0);

	return id;
}

static inline bool artvg_batch_outstanding(const struct artvg_batch_id *ids, u32 batch_id)
{
	return (s32)(atomic_read(&ids->next_complete) - batch_id) < 0;
}

static inline bool artvg_batch_completed(const struct artvg_batch_id *ids, u32 batch_id)
{
	return (s32)(atomic_read(&ids->next_complete) - batch_id) >= 0;
}

static inline bool artvg_batch_current(const struct artvg_batch_id *ids, u32 batch_id)
{
	return (s32)(atomic_read(&ids->next_complete) - batch_id) == -1;
}

static void artvg_recover_try(struct artvg_data *data)
{
	unsigned long flags;

	if (!atomic_read(&data->hw_running))
		return;

	dev_warn(data->dev, "%s: current batch may never end, skip it and reset hardware\n", __func__);
	artvg_reset(data);

	spin_lock_irqsave(&data->hw_lock, flags);
	if (atomic_read(&data->hw_running)) {
		atomic_set(&data->hw_running, false);
		artvg_skip_current_batch(data);
		if (artvg_need_edge_work(data)) {
			atomic_set(&data->hw_state, ARTVG_HW_FINISH);
			schedule_work(&data->edge_work);
		}
		if (!kfifo_is_empty(&data->cmdq_fifo)) {
			atomic_set(&data->hw_running, true);
			artvg_hw_start(data);
		}
	}
	spin_unlock_irqrestore(&data->hw_lock, flags);
	wake_up_all(&data->wait);
}

static int artvg_client_sync_batch(struct artvg_data *data,
				   struct artvg_client *client,
				   u32 batch_id)
{
	struct artvg_batch_id *ids = &data->batch_ids;
	int ret = 0;

	dev_dbg(data->dev, "%s(): batch_id=%u\n", __func__, batch_id);

	if (atomic_read(&client->hw_error)) {
		dev_err(data->dev, "%s: HW error on batch id %u, aborting sync\n",
			__func__, batch_id);
		return -EIO;
	}

	while (artvg_batch_outstanding(ids, batch_id)) {
		if (atomic_read(&client->hw_error)) {
			dev_err(data->dev, "%s: HW error on batch id %u, aborting sync\n",
				__func__, batch_id);
			return -EIO;
		}

		ret = wait_event_interruptible_timeout(data->wait,
			artvg_batch_completed(ids, batch_id),
			ARTVG_TIMEOUT(4));

		if (ret < 0)
			return ret;
		if (ret == 0) {
			dev_warn(data->dev, "%s: timeout waiting for batch id %u, curent batch id = %u, irq status = 0x%x\n", __func__, batch_id, atomic_read(&ids->next_complete), readl(data->regs + VG_STATUS));
			artvg_recover_try(data);
			return -ETIME;
		}
	}

	if (atomic_read(&client->hw_error)) {
		dev_err(data->dev, "%s: HW error on batch id %u, aborting sync\n",
			__func__, batch_id);
		return -EIO;
	}

	dev_dbg(data->dev, "%s(): batch id %u completed\n", __func__, batch_id);
	return 0;
}

static inline void __kfifo_skip(struct kfifo *fifo, unsigned int len)
{
	struct kfifo *kf = (struct kfifo *)fifo;
	unsigned int to_skip = min(len, kfifo_len(kf));
	kf->kfifo.out += to_skip;
}

static inline struct artvg_client *artvg_file_get_client(struct file *file)
{
	return (struct artvg_client *)file->private_data;
}

static int artvg_clk_enable(struct artvg_data *data)
{
	int ret;

	ret = clk_set_rate(data->mclk, data->mclk_rate);
	if (ret)
		dev_err(data->dev, "Failed to set CLK_DE %ld\n", data->mclk_rate);

	ret = reset_control_deassert(data->reset);
	if (ret) {
		dev_err(data->dev, "%s() - Couldn't deassert\n", __func__);
		return ret;
	}

	ret = clk_prepare_enable(data->mclk);
	if (ret) {
		dev_err(data->dev, "%s() - Couldn't enable mclk\n", __func__);
		return ret;
	}

	dev_dbg(data->dev, "artvg clk rate: %ld\n", clk_get_rate(data->mclk));

	artvg_qos_init(data);

	return 0;
}

static int artvg_clk_disable(struct artvg_data *data)
{
	clk_disable_unprepare(data->mclk);
	reset_control_assert(data->reset);
	return 0;
}

/*
 * AXI QoS: dynamic per-outstanding-range priority.
 * Queue depth < m0 -> QOS_0, m0..m1 -> QOS_1, > m1 -> QOS_2.
 * Reset clears these registers, so re-apply on every power-on.
 */
static void artvg_qos_init(struct artvg_data *data)
{
	u32 qos = VG_QOS_OUTSTANDING_SET(3) |
		  VG_QOS_2_SET(6) | VG_QOS_1_SET(4) | VG_QOS_0_SET(2) |
		  VG_QOS_M1_SET(48) | VG_QOS_M0_SET(16);

	writel(qos, data->regs + VG_QOS_OUT);
	writel(qos, data->regs + VG_QOS_DST_IN);
	writel(qos, data->regs + VG_QOS_SRC_IN);
}

#ifndef CONFIG_CTRL_ARTVG_CLK_IN_FRAME
static void artvg_power_on(struct artvg_data *data)
{
	mutex_lock(&data->lock);
	if (data->refs == 0)
		artvg_clk_enable(data);

	data->refs++;
	mutex_unlock(&data->lock);
}

static void artvg_power_off(struct artvg_data *data)
{
	mutex_lock(&data->lock);
	if (data->refs == 1)
		artvg_clk_disable(data);

	data->refs--;
	mutex_unlock(&data->lock);
}
#endif

static struct artvg_edge_buf *artvg_edge_buffer_alloc(struct device *dev, size_t size,
						u32 batch_id)
{
	struct artvg_edge_buf *buf = kzalloc(sizeof(*buf), GFP_KERNEL);

	if (!buf) {
		dev_err(dev, "Failed to alloc edge_buf struct for batch %u\n", batch_id);
		return NULL;
	}

	buf->virt_addr = dma_alloc_coherent(dev, size, &buf->dma_addr, GFP_KERNEL);
	if (!buf->virt_addr) {
		dev_err(dev, "Failed to alloc %zu bytes DMA buffer for batch %u\n",
			size, batch_id);
		kfree(buf);
		return NULL;
	}

	buf->size = size;
	buf->batch_id = batch_id;
	return buf;
}

static void artvg_edge_buffer_free(struct device *dev, struct artvg_edge_buf *buf)
{
	if (!buf)
		return;

	if (buf->virt_addr)
		dma_free_coherent(dev, buf->size, buf->virt_addr, buf->dma_addr);

	kfree(buf);
}

static void artvg_edge_buffer_init(struct artvg_data *data)
{
	atomic_set(&data->hw_state, ARTVG_HW_IDLE);
	atomic_set(&data->edge_alloc_cnt, 0);
	INIT_LIST_HEAD(&data->edge_buf_list);
}

static void artvg_edge_buffer_cleanup(struct artvg_data *data)
{
	struct artvg_edge_buf *buf = NULL;
	struct artvg_edge_buf *tmp = NULL;
	struct device *dev = data->dev;

	mutex_lock(&data->lock);
	list_for_each_entry_safe(buf, tmp, &data->edge_buf_list, list) {
		list_del(&buf->list);
		mutex_unlock(&data->lock);
		artvg_edge_buffer_free(dev, buf);
		mutex_lock(&data->lock);
	}
	atomic_set(&data->edge_alloc_cnt, 0);
	mutex_unlock(&data->lock);
}

static struct artvg_edge_buf *artvg_edge_buffer_acquire(struct artvg_data *data)
{
	struct artvg_edge_buf *buf, *tmp, *best = NULL;

	list_for_each_entry_safe(buf, tmp, &data->edge_buf_list, list) {
		if (!best || buf->size > best->size)
			best = buf;
	}

	return best;
}

static struct artvg_edge_buf *artvg_edge_buffer_prepare(struct artvg_data *data,
							 size_t edge_buf_size,
							 struct artvg_client *client)
{
	struct artvg_edge_buf *edge_buf = NULL;

	if (!client->edge_buffer_need_update &&
		client->edge_buf && client->edge_buf->size >= edge_buf_size)
		edge_buf = client->edge_buf;

	if (!edge_buf) {
		struct artvg_edge_buf *pool_buf = artvg_edge_buffer_acquire(data);

		if (pool_buf && pool_buf->size >= edge_buf_size)
			edge_buf = pool_buf;
	}

	if (!edge_buf) {
		edge_buf = artvg_edge_buffer_alloc(data->dev, edge_buf_size, 0);
		if (edge_buf) {
			atomic_inc(&data->edge_alloc_cnt);
			list_add_tail(&edge_buf->list, &data->edge_buf_list);
		}
	}

	return edge_buf;
}

static void artvg_edge_buffer_cancel(struct artvg_data *data,
					  struct artvg_edge_buf *edge_buf)
{
	/* Only cancel buffers newly allocated in this prepare call.
	 * Reused or client-owned buffers (batch_id != 0) are not ours to free.
	 */
	if (edge_buf && edge_buf->batch_id == 0) {
		list_del(&edge_buf->list);
		atomic_dec(&data->edge_alloc_cnt);
		artvg_edge_buffer_free(data->dev, edge_buf);
	}
}

static void artvg_edge_buffer_free_done(struct artvg_data *data)
{
	struct artvg_edge_buf *buf, *tmp;

	lockdep_assert_held(&data->lock);

	list_for_each_entry_safe(buf, tmp, &data->edge_buf_list, list) {
		if (artvg_batch_completed(&data->batch_ids, buf->batch_id)) {
			list_del(&buf->list);
			artvg_edge_buffer_free(data->dev, buf);
			atomic_dec(&data->edge_alloc_cnt);
		}
	}
}

static struct artvg_edge_buf *artvg_edge_buffer_reuse(struct artvg_data *data,
							u32 batch_id,
							u32 curr_addr)
{
	struct artvg_edge_buf *buf, *tmp;

	list_for_each_entry_safe(buf, tmp, &data->edge_buf_list, list) {
		if (!artvg_batch_current(&data->batch_ids, buf->batch_id)) {
			if (data->chip_version < ARTVG_VERSION_1_1 &&
				(u32)buf->dma_addr <= curr_addr)
				continue;
			buf->batch_id = batch_id;
			return buf;
		}
	}
	return NULL;
}

static struct artvg_edge_buf *artvg_edge_buffer_alloc_and_add(struct artvg_data *data,
								u32 batch_id, u32 curr_addr)
{
	struct artvg_edge_buf *buf;

	if (data->chip_version < ARTVG_VERSION_1_1) {
		int retry = ARTVG_EDGE_ALLOC_RETRY;

		do {
			buf = artvg_edge_buffer_alloc(data->dev, data->edge_buf_size, batch_id);
			if (!buf)
				break;
			atomic_inc(&data->edge_alloc_cnt);
			list_add_tail(&buf->list, &data->edge_buf_list);
			if ((u32)buf->dma_addr > curr_addr)
				return buf;
			buf = NULL;
		} while (--retry > 0);
	} else {
		buf = artvg_edge_buffer_alloc(data->dev, data->edge_buf_size, batch_id);
		if (buf) {
			atomic_inc(&data->edge_alloc_cnt);
			list_add_tail(&buf->list, &data->edge_buf_list);
			return buf;
		}
	}
	dev_err(data->dev, "alloc edge buf failed\n");
	return NULL;
}

static void artvg_reset(struct artvg_data *data)
{
	reset_control_assert(data->reset);
	reset_control_deassert(data->reset);
	artvg_qos_init(data);
}

static void artvg_hw_abort(struct artvg_data *data)
{
	writel(0, data->regs + VG_INT_CTRL);
	writel(0, data->regs + VG_START);
	writel(0, data->regs + CMD_BUF_VALID_LENGTH);
	writel(readl(data->regs + VG_STATUS), data->regs + VG_STATUS);

	artvg_reset(data);

	writel(0, data->regs + VG_INT_CTRL);
	writel(readl(data->regs + VG_STATUS), data->regs + VG_STATUS);
}

static bool artvg_need_edge_work(struct artvg_data *data)
{
	return atomic_read(&data->edge_alloc_cnt) > 0 ||
		(data->dither_mode == BUF_MODE_RECLAIM &&
		 data->dither_buf_virt &&
		 atomic_read(&data->dither_refcount) <= 0) ||
		(data->filter_mode == BUF_MODE_RECLAIM &&
		 data->filter_buf_virt &&
		 atomic_read(&data->filter_refcount) <= 0);
}

static void artvg_fifo_mark_invalid(struct kfifo *fifo)
{
	struct __kfifo *kf = &fifo->kfifo;
	unsigned int pos = (kf->out + offsetof(struct artvg_batch_header, invalid)) &
			   kf->mask;

	((u8 *)kf->data)[pos] = 1;
}

static void artvg_retire_headers(struct artvg_data *data,
				 struct artvg_client *target)
{
	struct kfifo *fifo = &data->cmdq_fifo;
	bool protect_head = target && atomic_read(&data->hw_running);
	unsigned int saved_out = fifo->kfifo.out;
	struct artvg_batch_header header;
	struct artvg_client *owner;
	bool first = true;

	while (kfifo_out_peek(fifo, &header, sizeof(header)) == sizeof(header)) {
		if (!header.batch_size || header.batch_size > kfifo_len(fifo) ||
		    !artvg_header_valid(data, &header)) {
			dev_err(data->dev, "Corrupt header at fifo out %u, stop walking\n",
				fifo->kfifo.out);
			break;
		}

		if (header.invalid)
			goto next;
		if (target) {
			if (header.client_ptr != artvg_client_to_u64(target))
				goto next;
			if (protect_head && first)	/* executing on the hardware */
				goto next;
		}

		owner = target ?: artvg_client_from_u64(header.client_ptr);
		artvg_reclaim_batch_done(data, header.dither_buffer_phy,
					 header.filter_buffer_phy);
		atomic_dec(&owner->batch_num);
		artvg_fifo_mark_invalid(fifo);
next:
		__kfifo_skip(fifo, header.batch_size);
		first = false;
	}

	fifo->kfifo.out = saved_out;
	wake_up_all(&data->wait);
}

static void artvg_fifo_drop_all(struct artvg_data *data)
{
	artvg_retire_headers(data, NULL);

	kfifo_reset(&data->cmdq_fifo);
	atomic_set(&data->batch_ids.next_complete,
		   atomic_read(&data->batch_ids.next_alloc));

	if (artvg_need_edge_work(data))
		schedule_work(&data->edge_work);

	wake_up_all(&data->wait);
}

static void artvg_skip_current_batch(struct artvg_data *data)
{
	struct artvg_batch_header header = {0};
	struct artvg_client *client = NULL;
	u32 fifo_len;

	if (kfifo_out_peek(&data->cmdq_fifo, (u8 *)&header, sizeof(struct artvg_batch_header)) != sizeof (struct artvg_batch_header)) {
		dev_err(data->dev, "Cmd queue read header failed\n");
		return;
	}

	/* Validate batch_size to prevent infinite loop or FIFO corruption */
	fifo_len = kfifo_len(&data->cmdq_fifo);
	if (header.batch_size == 0 || header.batch_size > fifo_len) {
		dev_err(data->dev, "Invalid batch_size, resetting FIFO\n");
		artvg_fifo_drop_all(data);
		return;
	}

	if (!artvg_header_valid(data, &header)) {
		dev_err(data->dev, "Invalid batch header, skip batch\n");
		artvg_batch_id_release(data);
		__kfifo_skip(&data->cmdq_fifo, header.batch_size);
		return;
	}

	if (header.invalid) {
		artvg_batch_id_release(data);
		__kfifo_skip(&data->cmdq_fifo, header.batch_size);
		return;
	}

	client = artvg_client_from_u64(header.client_ptr);
	atomic_dec(&client->batch_num);

	artvg_reclaim_batch_done(data, header.dither_buffer_phy,
				   header.filter_buffer_phy);

	artvg_batch_id_release(data);

	__kfifo_skip(&data->cmdq_fifo, header.batch_size);
}

static inline unsigned int artvg_fifo_avail(struct artvg_data *data)
{
	unsigned int in = READ_ONCE(data->cmdq_fifo.kfifo.in);
	unsigned int out = READ_ONCE(data->cmdq_fifo.kfifo.out);

	return data->cmdq_fifo.kfifo.mask + 1 - (in - out);
}

static int artvg_buf_wait_empty_locked(struct artvg_data *data,
				       unsigned int req_size)
{
	int ret = 0;

	dev_dbg(data->dev, "%s: req_size=%u\n", __func__, req_size);

	lockdep_assert_held(&data->lock);

	while (artvg_fifo_avail(data) < req_size) {
		mutex_unlock(&data->lock);
		ret = wait_event_interruptible_timeout(data->wait,
				artvg_fifo_avail(data) >= req_size,
				ARTVG_TIMEOUT(4));
		mutex_lock(&data->lock);

		if (ret < 0)
			return ret;

		if (ret == 0) {
			dev_warn(data->dev, "%s: timeout waiting for condition, reset artvg\n", __func__);
			artvg_recover_try(data);
			if (artvg_fifo_avail(data) < req_size) {
				dev_err(data->dev, "%s: still no space after skip (%u < %u), return error\n",
					__func__, artvg_fifo_avail(data), req_size);
				return -ETIME;
			}
		}
	}

	dev_dbg(data->dev, "%s: ret=%d, available=%u\n", __func__, ret,
			artvg_fifo_avail(data));
	return ret;
}

static int artvg_wait_idle(struct artvg_data *data)
{
	int ret = 0;

	dev_dbg(data->dev, "%s()\n", __func__);

	while (atomic_read(&data->hw_running)) {
		ret = wait_event_interruptible_timeout(data->wait,
				!atomic_read(&data->hw_running),
				ARTVG_TIMEOUT(4));

		if (ret == 0) {
			dev_warn(data->dev, "%s: timeout waiting for condition, reset artvg\n", __func__);
			artvg_recover_try(data);
			return -ETIME;
		}
	}

	dev_dbg(data->dev, "%s()\n", __func__);

	return 0;
}

static int artvg_client_wait_done(struct artvg_data *data,
				  struct artvg_client *client)
{
	int retries = 8;

	while (atomic_read(&client->batch_num) > 0 && retries-- > 0) {
		wait_event_timeout(data->wait,
			atomic_read(&client->batch_num) == 0,
			msecs_to_jiffies(500));
		if (atomic_read(&client->batch_num) > 0)
			artvg_recover_try(data);
	}

	return atomic_read(&client->batch_num) == 0 ? 0 : -ETIMEDOUT;
}

static void artvg_dither_buffer_cancel(struct artvg_data *data,
					struct artvg_client *client)
{
	if (data->dither_mode == BUF_MODE_RECLAIM)
		atomic_dec(&data->dither_refcount);
}

static void artvg_reclaim_batch_done(struct artvg_data *data,
					  u64 dither_phy, u64 filter_phy)
{
	if (data->dither_mode == BUF_MODE_RECLAIM && dither_phy)
		atomic_dec(&data->dither_refcount);
	if (data->filter_mode == BUF_MODE_RECLAIM && filter_phy)
		atomic_dec(&data->filter_refcount);
}

static u64 artvg_dither_buffer_prepare(struct artvg_data *data,
					struct artvg_client *client)
{
	struct device *dev = data->dev;
	size_t size;

	if (data->dither_mode == BUF_MODE_PREALLOC)
		return data->dither_phys;

	size = (data->chip_version >= ARTVG_VERSION_1_1)
		? DITHER_BUF_SIZE_VER_101 : DITHER_BUF_SIZE_VER_100;

	lockdep_assert_held(&data->lock);

	if (!data->dither_buf_virt) {
		data->dither_buf_virt = dma_alloc_coherent(dev, size,
			&data->dither_phys, GFP_KERNEL);
		if (!data->dither_buf_virt) {
			dev_err(dev, "Failed to alloc dither buffer\n");
			return 0;
		}
	}

	atomic_inc(&data->dither_refcount);

	return data->dither_phys;
}

static u64 artvg_filter_buffer_prepare(struct artvg_data *data,
					struct artvg_client *client)
{
	struct device *dev = data->dev;

	if (data->filter_mode == BUF_MODE_PREALLOC)
		return data->filter_phys;

	lockdep_assert_held(&data->lock);

	if (!data->filter_buf_virt) {
		data->filter_buf_virt = dma_alloc_coherent(dev,
			FILTER_BUF_SIZE, &data->filter_phys, GFP_KERNEL);
		if (!data->filter_buf_virt) {
			dev_err(dev, "Failed to alloc filter buffer\n");
			return 0;
		}
	}

	atomic_inc(&data->filter_refcount);

	return data->filter_phys;
}

static void artvg_skip_invalid_batches(struct artvg_data *data)
{
	struct artvg_batch_header header = {0};
	u32 batch_size = 0;

	while (kfifo_len(&data->cmdq_fifo) >= sizeof(struct artvg_batch_header)) {
		if (kfifo_out_peek(&data->cmdq_fifo, (u8 *)&header,
						  sizeof(struct artvg_batch_header)) != sizeof(struct artvg_batch_header)) {
			break;
		}

		if (!artvg_header_valid(data, &header)) {
			dev_err(data->dev, "Corrupt header in FIFO, resetting\n");
			artvg_fifo_drop_all(data);
			return;
		}

		batch_size = header.batch_size;
		if (header.invalid) {
			__kfifo_skip(&data->cmdq_fifo, batch_size);
			artvg_batch_id_release(data);
		} else {
			break;
		}
	}
}

static void artvg_hw_start(struct artvg_data *data)
{
	struct artvg_batch_header header = {0};
	u64 dither_buffer_phy = 0;
	u64 filter_buffer_phy = 0;
	u32 edge_buf_size = 0;
	u64 edge_buffer_phy = 0;
	u32 batch_offset = 0;
	u32 batch_len = 0;

	dev_dbg(data->dev, "%s()\n", __func__);

	WARN_ON(kfifo_len(&data->cmdq_fifo) == 0);

#ifdef CONFIG_CTRL_ARTVG_CLK_IN_FRAME
	artvg_clk_enable(data);
#endif

	artvg_skip_invalid_batches(data);

	if (kfifo_out_peek(&data->cmdq_fifo, (u8 *)&header, sizeof(struct artvg_batch_header)) != sizeof (struct artvg_batch_header)) {
		dev_err(data->dev, "out peek failed %s()\n", __func__);
		atomic_set(&data->hw_running, false);
		return;
	}

	batch_len = header.len;
	batch_offset = header.data_offset;

	edge_buf_size = header.edge_buf_size;
	edge_buffer_phy = header.edge_buffer_phy;
	dither_buffer_phy = header.dither_buffer_phy;
	filter_buffer_phy = header.filter_buffer_phy;

	/* set edge buf */
	if (edge_buffer_phy) {
		writel(edge_buffer_phy & 0xFFFFFFFF,
			data->regs + EDGE_LIST_LOW_ADDR);
		writel(EDGE_LIST_HIGH_ADDR_SET((edge_buffer_phy >> 32) & 0xFF) |
			EDGE_LIST_SIZE_SET(edge_buf_size),
			data->regs + EDGE_LIST_SIZE);
	}

	/* set dither — always provide valid buffer address */
	if (data->dither_phys) {
		writel(DITHER_LINE_BUF_LOW_ADDR_SET(data->dither_phys), data->regs + DITHER_LINE_BUF_LOW_ADDR);
		writel(DITHER_LINE_BUF_HIGH_ADDR_SET(data->dither_phys >> 24), data->regs + DITHER_LINE_BUF_HIGH_ADDR);
	}

	/* set filter line buffer — V1.01+ always provide valid buffer address */
	if (data->chip_version >= ARTVG_VERSION_1_1 && data->filter_phys) {
		writel(IMAGE_FILTER_LINE_BUF_LOW_ADDR_SET(data->filter_phys), data->regs + IMAGE_FILTER_LINE_BUF_LOW_ADDR);
		writel(IMAGE_FILTER_LINE_BUF_HIGH_ADDR_SET(data->filter_phys >> 24), data->regs + IMAGE_FILTER_LINE_BUF_HIGH_ADDR);
	}

	/* config cmd queue ring buffer & auto enable cmdq mode */
	writel(data->cmd_phys & 0xFFFFFFFF, data->regs + CMD_BUF_START_LOW_ADDR);
	writel(CMD_BUF_HIGH_ADDR_SET(data->cmd_phys >> 32) | CMD_BUF_SIZE_SET(data->total_size),
		   data->regs + CMD_BUF_SIZE_ADDR);
	writel(CMD_BUF_OFFSET_SET(batch_offset), data->regs + CMD_BUF_OFFSET);
	writel(CMD_BUF_VALID_LENGTH_SET(batch_len),
		   data->regs + CMD_BUF_VALID_LENGTH);

	/* enable interrupt*/
	writel(HW_FINISH_IRQ_EN | HW_ERR_IRQ_EN | HW_REQ_MEM_IRQ_EN,
		   data->regs + VG_INT_CTRL);

	/* run cmd queue */
	writel(VG_START_EN, data->regs + VG_START);

	atomic_set(&data->hw_running, true);
}

static void artvg_edge_work_handler(struct work_struct *work)
{
	struct artvg_data *data = container_of(work, struct artvg_data, edge_work);
	struct artvg_edge_buf *buf;
	unsigned long flags;
	int state = 0;

	state = atomic_xchg(&data->hw_state, ARTVG_HW_IDLE);

	if (state == ARTVG_HW_REQ_MEM) {
		mutex_lock(&data->lock);

		if (!atomic_read(&data->hw_running)) {
			mutex_unlock(&data->lock);
			return;
		}

		buf = artvg_edge_buffer_reuse(data, data->current_batch_id,
						  data->current_edge_list_addr);
		if (!buf)
			buf = artvg_edge_buffer_alloc_and_add(data, data->current_batch_id,
								 data->current_edge_list_addr);

		if (!buf) {
			dev_err(data->dev, "no available edge buf\n");
			mutex_unlock(&data->lock);
			artvg_recover_try(data);
			return;
		}

		spin_lock_irqsave(&data->hw_lock, flags);
		if (!atomic_read(&data->hw_running)) {
			spin_unlock_irqrestore(&data->hw_lock, flags);
			mutex_unlock(&data->lock);
			return;
		}
		writel(HW_REQ_MEM_IRQ_EN | HW_ERR_IRQ_EN |
			HW_FINISH_IRQ_EN,
			data->regs + VG_INT_CTRL);
		writel(buf->dma_addr & 0xFFFFFFFF,
			data->regs + EDGE_LIST_LOW_ADDR);
		writel(EDGE_LIST_HIGH_ADDR_SET((buf->dma_addr >> 32) & 0xFF) |
			   EDGE_LIST_SIZE_SET(buf->size),
			   data->regs + EDGE_LIST_SIZE);
		// did not need to set start vg, cause hardware will auto restart after setting edge size
		spin_unlock_irqrestore(&data->hw_lock, flags);
		mutex_unlock(&data->lock);
		return;
	}

	mutex_lock(&data->lock);
	artvg_edge_buffer_free_done(data);

	/* reclaim: free dither buffer if refcount reached 0 */
	if (data->dither_mode == BUF_MODE_RECLAIM && data->dither_buf_virt &&
		atomic_read(&data->dither_refcount) <= 0) {
		size_t size = (data->chip_version >= ARTVG_VERSION_1_1)
			? DITHER_BUF_SIZE_VER_101 : DITHER_BUF_SIZE_VER_100;
		dma_free_coherent(data->dev, size, data->dither_buf_virt, data->dither_phys);
		data->dither_buf_virt = NULL;
		data->dither_phys = 0;
	}

	/* reclaim: free filter buffer if refcount reached 0 */
	if (data->filter_mode == BUF_MODE_RECLAIM && data->filter_buf_virt &&
		atomic_read(&data->filter_refcount) <= 0) {
		dma_free_coherent(data->dev, FILTER_BUF_SIZE,
			data->filter_buf_virt, data->filter_phys);
		data->filter_buf_virt = NULL;
		data->filter_phys = 0;
	}
	mutex_unlock(&data->lock);
}

static irqreturn_t artvg_handler(int irq, void *ctx)
{
	struct artvg_client *client = NULL;
	struct artvg_data *data = (struct artvg_data *)ctx;
	struct artvg_batch_header header = {0};
	unsigned long flags;
	u32 status = 0;

	spin_lock_irqsave(&data->hw_lock, flags);

	if (kfifo_len(&data->cmdq_fifo) < sizeof(struct artvg_batch_header)) {
		dev_err(data->dev, "Cmd queue empty, resetting\n");
		goto err_irq_handler;
	}

	if (kfifo_out_peek(&data->cmdq_fifo, (u8 *)&header, sizeof(struct artvg_batch_header)) != sizeof (struct artvg_batch_header)) {
		dev_err(data->dev, "Cmd queue read header failed\n");
		goto err_irq_handler;
	}

	if (!artvg_header_valid(data, &header)) {
		dev_err(data->dev, "Invalid batch header, magic=%llx, ptr=%llx\n",
			header.magic, header.client_ptr);
		goto err_irq_corrupt_header;
	}

	client = artvg_client_from_u64(header.client_ptr);

	/* read interrupt status */
	status = readl(data->regs + VG_STATUS);

	/* clear interrupt status */
	writel(status, data->regs + VG_STATUS);

	/* disable interrupt*/
	writel(0, data->regs + VG_INT_CTRL);

	if (status & HW_ERR_IRQ_STATUS) {
		dev_err(data->dev, "HW error: status=0x%x batch=%u client=%px len=%u off=%u edge=%u\n",
			status, header.batch_id, client, header.len, header.data_offset,
			header.edge_buf_size);
		writel(0, data->regs + VG_START);
		writel(0, data->regs + CMD_BUF_VALID_LENGTH);
		if (time_after(jiffies, data->last_err_dump + msecs_to_jiffies(2000))) {
			data->last_err_dump = jiffies;
			dump_regs(data);
		}
		goto err_irq_skip_cmdq;
	}

	if (status & HW_REQ_MEM_STATUS) {
		atomic_set(&data->hw_state, ARTVG_HW_REQ_MEM);
		if (data->chip_version < ARTVG_VERSION_1_1)
			data->current_edge_list_addr = readl(data->regs + EDGE_LIST_LOW_ADDR);
		data->current_batch_id = header.batch_id;
		spin_unlock_irqrestore(&data->hw_lock, flags);
		schedule_work(&data->edge_work);
		return IRQ_HANDLED;
	}

	if (status & HW_FINISH_IRQ_STATUS) {
		artvg_batch_id_release(data);
		__kfifo_skip(&data->cmdq_fifo, header.batch_size);
		if (!header.invalid) {
			atomic_dec(&client->batch_num);
			artvg_reclaim_batch_done(data, header.dither_buffer_phy, header.filter_buffer_phy);
			if (artvg_need_edge_work(data))
				atomic_set(&data->hw_state, ARTVG_HW_FINISH);
		}
	}

#ifdef CONFIG_CTRL_ARTVG_CLK_IN_FRAME
	artvg_clk_disable(data);
#endif

	if (!kfifo_is_empty(&data->cmdq_fifo)) {
		artvg_hw_start(data);
	} else {
		atomic_set(&data->hw_running, false);
	}

	wake_up_all(&data->wait);

	spin_unlock_irqrestore(&data->hw_lock, flags);

	if (artvg_need_edge_work(data) &&
		atomic_read(&data->hw_state) == ARTVG_HW_FINISH)
		schedule_work(&data->edge_work);

	return IRQ_HANDLED;

err_irq_corrupt_header:
	artvg_fifo_drop_all(data);
	goto err_irq_handler;

err_irq_skip_cmdq:
	if (client && !header.invalid) {
		atomic_set(&client->hw_error, 1);
		atomic_dec(&client->batch_num);
		artvg_reclaim_batch_done(data, header.dither_buffer_phy,
					 header.filter_buffer_phy);
	}

	artvg_batch_id_release(data);
	__kfifo_skip(&data->cmdq_fifo, header.batch_size);
	atomic_set(&data->hw_running, false);
	artvg_fifo_drop_all(data);

err_irq_handler:
	atomic_set(&data->hw_running, false);
	writel(0, data->regs + VG_INT_CTRL);
	writel(0, data->regs + VG_START);
	writel(0, data->regs + CMD_BUF_VALID_LENGTH);
	writel(readl(data->regs + VG_STATUS), data->regs + VG_STATUS);
	spin_unlock_irqrestore(&data->hw_lock, flags);

	artvg_hw_abort(data);
	wake_up_all(&data->wait);

	if (artvg_need_edge_work(data)) {
		atomic_set(&data->hw_state, ARTVG_HW_FINISH);
		schedule_work(&data->edge_work);
	}
	return IRQ_HANDLED;
}

static int artvg_request_irq(struct device *dev,
							 struct artvg_data *data)
{
	struct platform_device *pdev = to_platform_device(dev);
	int irq, ret;

	irq = platform_get_irq(pdev, 0);
	if (irq < 0) {
		dev_err(dev, "Couldn't get disp engine interrupt\n");
		return irq;
	}

	data->irq = irq;
	ret = devm_request_irq(dev, irq, artvg_handler, 0,
						   dev_name(dev), data);
	if (ret) {
		dev_err(dev, "Couldn't request the IRQ\n");
		return ret;
	}

	return 0;
}

static int artvg_client_alloc_edge_buf(struct artvg_data *data,
					   struct artvg_client *client,
					   u32 edge_buf_size)
{
	int ret = 0;

	mutex_lock(&data->lock);

	if (client->edge_buf && client->edge_buf->size == edge_buf_size)
		goto out;

	if (client->edge_buffer_need_update)
		goto out;

	client->edge_buffer_need_update = true;
	mutex_unlock(&data->lock);

	if (client->edge_buf)
		ret = artvg_client_sync_batch(data, client,
						  client->edge_buf->batch_id);

	mutex_lock(&data->lock);
	if (ret)
		goto out_clear;

	if (client->edge_buf)
		artvg_edge_buffer_free(data->dev, client->edge_buf);
	client->edge_buf = artvg_edge_buffer_alloc(data->dev, edge_buf_size, 0);
	if (!client->edge_buf)
		ret = -ENOMEM;

out_clear:
	client->edge_buffer_need_update = false;
out:
	mutex_unlock(&data->lock);
	return ret;
}

static int artvg_client_free_edge_buf(struct artvg_data *data,
					  struct artvg_client *client)
{
	int ret = 0;

	mutex_lock(&data->lock);

	if (!client->edge_buf || client->edge_buffer_need_update)
		goto out;

	client->edge_buffer_need_update = true;
	mutex_unlock(&data->lock);

	ret = artvg_client_sync_batch(data, client,
					  client->edge_buf->batch_id);

	mutex_lock(&data->lock);
	if (!ret) {
		artvg_edge_buffer_free(data->dev, client->edge_buf);
		client->edge_buf = NULL;
	}
	client->edge_buffer_need_update = false;

out:
	mutex_unlock(&data->lock);
	return ret;
}

static bool artvg_mpp_buf_match(const struct mpp_buf *buf,
				const struct artvg_mpp_buf *entry)
{
	int i;

	for (i = 0; i < ARRAY_SIZE(buf->fd); i++) {
		if (buf->fd[i] > 0 || entry->buf.fd[i] > 0) {
			if (buf->fd[i] != entry->buf.fd[i])
				return false;
		}
	}

	return true;
}

static void artvg_free_mpp_buf(struct artvg_mpp_buf *entry)
{
	int i;

	if (!entry)
		return;

	for (i = 0; i < ARRAY_SIZE(entry->sgt); i++) {
		if (entry->sgt[i])
			dma_buf_unmap_attachment(entry->attach[i], entry->sgt[i],
						 DMA_BIDIRECTIONAL);
		if (entry->attach[i])
			dma_buf_detach(entry->dmabuf[i], entry->attach[i]);
		if (entry->dmabuf[i])
			dma_buf_put(entry->dmabuf[i]);
	}

	kfree(entry);
}

static int artvg_map_mpp_buf(struct artvg_data *data,
			     struct artvg_client *client,
			     struct mpp_buf *buf)
{
	struct artvg_mpp_buf *entry, *pos;
	int i, ret;

	if (!buf || buf->buf_type != MPP_DMA_BUF_FD)
		return -EINVAL;

	mutex_lock(&data->lock);
	list_for_each_entry(pos, &client->mpp_buf_list, list) {
		if (artvg_mpp_buf_match(buf, pos)) {
			*buf = pos->buf;
			mutex_unlock(&data->lock);
			return 0;
		}
	}
	mutex_unlock(&data->lock);

	entry = kzalloc(sizeof(*entry), GFP_KERNEL);
	if (!entry)
		return -ENOMEM;

	entry->buf = *buf;

	for (i = 0; i < ARRAY_SIZE(buf->fd); i++) {
		struct dma_buf *dmabuf;
		struct dma_buf_attachment *attach;
		struct sg_table *sgt;
		dma_addr_t addr;

		if (buf->fd[i] <= 0) {
			entry->buf.phy_addr[i] = 0;
			continue;
		}

		dmabuf = dma_buf_get(buf->fd[i]);
		if (IS_ERR(dmabuf)) {
			ret = PTR_ERR(dmabuf);
			goto err_free;
		}

		attach = dma_buf_attach(dmabuf, data->dev);
		if (IS_ERR(attach)) {
			ret = PTR_ERR(attach);
			dma_buf_put(dmabuf);
			goto err_free;
		}

		sgt = dma_buf_map_attachment(attach, DMA_BIDIRECTIONAL);
		if (IS_ERR(sgt)) {
			ret = PTR_ERR(sgt);
			dma_buf_detach(dmabuf, attach);
			dma_buf_put(dmabuf);
			goto err_free;
		}

		if (sgt->nents != 1) {
			dma_buf_unmap_attachment(attach, sgt, DMA_BIDIRECTIONAL);
			dma_buf_detach(dmabuf, attach);
			dma_buf_put(dmabuf);
			ret = -EOPNOTSUPP;
			goto err_free;
		}

		addr = sg_dma_address(sgt->sgl);
		if (addr > U32_MAX) {
			dma_buf_unmap_attachment(attach, sgt, DMA_BIDIRECTIONAL);
			dma_buf_detach(dmabuf, attach);
			dma_buf_put(dmabuf);
			ret = -ERANGE;
			goto err_free;
		}

		entry->dmabuf[i] = dmabuf;
		entry->attach[i] = attach;
		entry->sgt[i] = sgt;
		entry->buf.phy_addr[i] = (u32)addr;
	}

	mutex_lock(&data->lock);
	list_for_each_entry(pos, &client->mpp_buf_list, list) {
		if (artvg_mpp_buf_match(buf, pos)) {
			*buf = pos->buf;
			mutex_unlock(&data->lock);
			artvg_free_mpp_buf(entry);
			return 0;
		}
	}
	list_add_tail(&entry->list, &client->mpp_buf_list);
	mutex_unlock(&data->lock);

	*buf = entry->buf;
	return 0;

err_free:
	artvg_free_mpp_buf(entry);
	return ret;
}

static int artvg_unmap_mpp_buf(struct artvg_data *data,
			       struct artvg_client *client,
			       struct mpp_buf *buf)
{
	struct artvg_mpp_buf *entry, *tmp;

	if (!buf || buf->buf_type != MPP_DMA_BUF_FD)
		return -EINVAL;

	mutex_lock(&data->lock);
	list_for_each_entry_safe(entry, tmp, &client->mpp_buf_list, list) {
		if (artvg_mpp_buf_match(buf, entry)) {
			list_del(&entry->list);
			mutex_unlock(&data->lock);
			artvg_free_mpp_buf(entry);
			return 0;
		}
	}
	mutex_unlock(&data->lock);

	return 0;
}

static long artvg_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	struct artvg_client *client = artvg_file_get_client(file);
	struct artvg_submit_info submit_info = {0};
	struct mpp_buf mpp_buf = {0};
	struct artvg_data *data = artvg_global;
	unsigned int batch_id = 0;
	unsigned int version = 0;
	int ret = 0;

	switch (cmd) {
	case IOC_VG_VERSION:
		version = readl(data->regs + VG_VER_ID);

		if (copy_to_user((void __user *)arg, &version, sizeof(unsigned int)) != 0)
			ret = -EFAULT;

		break;
	case IOC_VG_SYNC_BATCH:
		if (copy_from_user(&batch_id, (void __user *)arg, sizeof(unsigned int)) != 0) {
			ret = -EFAULT;
			break;
		}
		ret = artvg_client_sync_batch(data, client, batch_id);
		if (ret < 0) {
			dev_err(data->dev, "sync batch failed for batch_id %d\n", batch_id);
		}
		break;
	case IOC_VG_SUBMIT:
		if (copy_from_user(&submit_info, (void __user *)arg,
				   sizeof(submit_info)) != 0) {
			return -EFAULT;
		}

		if (!submit_info.cmd_buf || !submit_info.cmd_len) {
			submit_info.batch_id = 0;
			ret = -EINVAL;
			goto submit_out;
		}

		ret = artvg_submit_batch(client,
					 (const char __user *)submit_info.cmd_buf,
					 submit_info.cmd_len,
					 submit_info.flags,
					 submit_info.edge_buffer_size, &batch_id);

		submit_info.batch_id = (ret < 0) ? 0 : batch_id;

submit_out:
		if (copy_to_user((void __user *)arg, &submit_info, sizeof(submit_info)) != 0)
			return -EFAULT;
		break;
	case IOC_VG_GET_BATCH: {
		u32 completed_id;

		completed_id = (u32)atomic_read(&data->batch_ids.next_complete);

		if (copy_to_user((void __user *)arg, &completed_id, sizeof(u32)) != 0)
			ret = -EFAULT;
		break;
	}
	case IOC_VG_ALLOC_EDGE_BUF: {
		u32 edge_buf_size = 0;

		if (copy_from_user(&edge_buf_size, (void __user *)arg, sizeof(u32)) != 0) {
			ret = -EFAULT;
			break;
		}
		ret = artvg_client_alloc_edge_buf(data, client, edge_buf_size);
		break;
	}
	case IOC_VG_FREE_EDGE_BUF: {
		ret = artvg_client_free_edge_buf(data, client);
		break;
	}
	case IOC_VG_MAP_BUF:
		if (copy_from_user(&mpp_buf, (void __user *)arg,
				   sizeof(mpp_buf)) != 0) {
			ret = -EFAULT;
			break;
		}
		ret = artvg_map_mpp_buf(data, client, &mpp_buf);
		if (ret)
			break;
		if (copy_to_user((void __user *)arg, &mpp_buf,
				 sizeof(mpp_buf)) != 0) {
			artvg_unmap_mpp_buf(data, client, &mpp_buf);
			ret = -EFAULT;
		}
		break;
	case IOC_VG_UNMAP_BUF:
		if (copy_from_user(&mpp_buf, (void __user *)arg,
				   sizeof(mpp_buf)) != 0) {
			ret = -EFAULT;
			break;
		}
		ret = artvg_unmap_mpp_buf(data, client, &mpp_buf);
		break;
	default:
		dev_err(data->dev, "Invalid ioctl: %08x\n", cmd);
		ret = -EINVAL;
		break;
	}

	return ret;
}

static int artvg_submit_batch(struct artvg_client *client,
				  const char __user *user_buf,
				  size_t count, u32 flags,
				  u32 edge_buf_size,
				  u32 *batch_id)
{
	struct artvg_batch_header header = {0};
	struct artvg_data *data = artvg_global;
	struct artvg_edge_buf *edge_buf = NULL;
	size_t batch_available_size = 0;
	bool req_edge_buf = false;
	unsigned long irq_flags = 0;
	u8 *cmd_buf = NULL;
	u32 aligned_offset = 0;
	u32 batch_pad_size = 0;
	u32 after_header = 0;
	unsigned int id = 0;
	u64 dither_phy = 0;
	u64 filter_phy = 0;

	if (count == 0)
		return 0;

	if (edge_buf_size)
		req_edge_buf = true;

	if (unlikely(count > data->total_size - sizeof(struct artvg_batch_header) - 7))
		return -E2BIG;

	batch_available_size = count + sizeof(struct artvg_batch_header) + 7;

	mutex_lock(&data->lock);

	/* wait for enough buffer */
	if (artvg_buf_wait_empty_locked(data, batch_available_size) < 0) {
		mutex_unlock(&data->lock);
		return -EFAULT;
	}

	/* copy user command data before taking hw_lock: the FIFO writes
	 * inside the lock must not sleep, and the failure path must not
	 * run in atomic context */
	if (count > CMD_SCRATCH_SIZE)
		cmd_buf = kmalloc(count, GFP_KERNEL);
	else
		cmd_buf = data->cmd_scratch;
	if (!cmd_buf || copy_from_user(cmd_buf, user_buf, count))
		goto err_unlock;

	if (req_edge_buf) {
		edge_buf = artvg_edge_buffer_prepare(data, edge_buf_size, client);
		if (!edge_buf)
			goto err_unlock;
	}

	if (flags & ARTVG_REQ_DITHER) {
		dither_phy = artvg_dither_buffer_prepare(data, client);
		if (!dither_phy) {
			if (req_edge_buf)
				artvg_edge_buffer_cancel(data, edge_buf);
			goto err_unlock;
		}
	}

	if (flags & ARTVG_REQ_FILTER) {
		filter_phy = artvg_filter_buffer_prepare(data, client);
		if (!filter_phy) {
			if (flags & ARTVG_REQ_DITHER)
				artvg_dither_buffer_cancel(data, client);
			if (req_edge_buf)
				artvg_edge_buffer_cancel(data, edge_buf);
			goto err_unlock;
		}
	}

	spin_lock_irqsave(&data->hw_lock, irq_flags);

	id = artvg_batch_id_acquire(data);

	/*
	 * Memory layout of a batch in FIFO:
	 *
	 *   +------------------+ <-- kfifo.in (current write position)
	 *   | batch_header     | (struct artvg_batch_header)
	 *   +------------------+ <-- after_header
	 *   | padding (0~7B)   | optional padding bytes to ensure 8-byte alignment
	 *   +------------------+ <-- aligned_offset (must be 8-byte aligned for HW DMA)
	 *   | command data     | user command data (variable length)
	 *   +------------------+ <-- next batch starts here
	 *
	 * Hardware DMA requires the command data start address to be 8-byte aligned.
	 * If batch_header size is not a multiple of 8, padding bytes are inserted.
	 */
	after_header = data->cmdq_fifo.kfifo.in + sizeof(struct artvg_batch_header);
	aligned_offset = ALIGN_8B(after_header) & data->cmdq_fifo.kfifo.mask;

	/* Calculate padding bytes needed to reach 8-byte alignment */
	batch_pad_size = (8 - (after_header % 8)) % 8;

	header.len = count;
	header.invalid = 0;
	header.batch_id = id;
	header.client_ptr = artvg_client_to_u64(client);
	header.magic = ARTVG_HEADER_MAGIC;
	header.data_offset = aligned_offset;
	header.batch_size = sizeof(struct artvg_batch_header) + batch_pad_size + count;
	header.edge_buffer_phy = edge_buf ? edge_buf->dma_addr : 0;
	header.edge_buf_size = edge_buf ? edge_buf->size : 0;
	header.dither_buffer_phy = dither_phy;
	header.filter_buffer_phy = filter_phy;
	kfifo_in(&data->cmdq_fifo, (u8 *)&header, sizeof(struct artvg_batch_header));

	/* Write padding bytes to FIFO to ensure following command data is 8-byte aligned for HW DMA */
	if (batch_pad_size) {
		char pad_buf[8] = {0};
		kfifo_in(&data->cmdq_fifo, pad_buf, batch_pad_size);
	}

	kfifo_in(&data->cmdq_fifo, cmd_buf, count);

	if (batch_id)
		*batch_id = id;

	if (req_edge_buf)
		edge_buf->batch_id = id;

	atomic_inc(&client->batch_num);
	atomic_set(&client->hw_error, 0);

	if (!atomic_read(&data->hw_running)) {
		atomic_set(&data->hw_running, true);
		artvg_hw_start(data);
		spin_unlock_irqrestore(&data->hw_lock, irq_flags);
	} else {
		spin_unlock_irqrestore(&data->hw_lock, irq_flags);
	}

	if (cmd_buf != data->cmd_scratch)
		kfree(cmd_buf);

	mutex_unlock(&data->lock);

	return 0;

err_unlock:
	if (cmd_buf != data->cmd_scratch)
		kfree(cmd_buf);
	mutex_unlock(&data->lock);
	return -EFAULT;
}

static int artvg_create(struct inode *inode, struct file *file)
{
	struct artvg_client *client = NULL;
	struct artvg_data *data = artvg_global;

	dev_dbg(data->dev, "%s()\n", __func__);

	client = kzalloc(sizeof(*client), GFP_KERNEL);
	if (!client)
		return -ENOMEM;

	file->private_data = (void *)client;
	client->edge_buffer_need_update = false;
	INIT_LIST_HEAD(&client->mpp_buf_list);

#ifndef CONFIG_CTRL_ARTVG_CLK_IN_FRAME
	artvg_power_on(data);
#endif

	dev_dbg(data->dev, "%s()\n", __func__);
	return nonseekable_open(inode, file);
}

static int artvg_release(struct inode *inode, struct file *file)
{
	struct artvg_client *client = artvg_file_get_client(file);
	struct artvg_data *data = artvg_global;
	unsigned long flags;

	if (!client)
		return 0;

	spin_lock_irqsave(&data->hw_lock, flags);
	artvg_retire_headers(data, client);
	spin_unlock_irqrestore(&data->hw_lock, flags);

	if (artvg_client_wait_done(data, client) < 0) {
		dev_err(data->dev, "release: %d batch(es) stuck, leaking client\n",
			atomic_read(&client->batch_num));
		return 0;
	}

	while (true) {
		struct artvg_mpp_buf *entry;

		mutex_lock(&data->lock);
		if (list_empty(&client->mpp_buf_list)) {
			mutex_unlock(&data->lock);
			break;
		}
		entry = list_first_entry(&client->mpp_buf_list,
					 struct artvg_mpp_buf, list);
		list_del(&entry->list);
		mutex_unlock(&data->lock);
		artvg_free_mpp_buf(entry);
	}

#ifndef CONFIG_CTRL_ARTVG_CLK_IN_FRAME
	artvg_power_off(data);
#endif

	if (client->edge_buf) {
		mutex_lock(&data->lock);
		artvg_edge_buffer_free(data->dev, client->edge_buf);
		mutex_unlock(&data->lock);
	}

	kfree(client);

	return 0;
}

static const struct file_operations artvg_fops = {
	.owner = THIS_MODULE,
	.open = artvg_create,
	.release = artvg_release,
	.unlocked_ioctl = artvg_ioctl,
};

static struct miscdevice artvg_dev = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = AIC_ARTVG_NAME,
	.fops = &artvg_fops,
};

static ssize_t clear_cmdq_store(struct device *dev,
				   struct device_attribute *attr,
				   const char *buf, size_t size)
{
	struct artvg_data *data = artvg_global;
	unsigned long flags;
	bool clear = false;
	int ret;

	ret = kstrtobool(buf, &clear);
	if (ret)
		return ret;

	if (!clear)
		return size;

	dev_info(dev, "Clearing command queue\n");

	spin_lock_irqsave(&data->hw_lock, flags);

	if (atomic_read(&data->hw_running)) {
		spin_unlock_irqrestore(&data->hw_lock, flags);
		dev_err(dev, "engine busy, clear only when idle\n");
		return -EBUSY;
	}

	artvg_fifo_drop_all(data);

	spin_unlock_irqrestore(&data->hw_lock, flags);

	if (atomic_read(&data->edge_alloc_cnt) > 0) {
		struct artvg_edge_buf *ebuf, *tmp;

		mutex_lock(&data->lock);
		list_for_each_entry_safe(ebuf, tmp, &data->edge_buf_list, list) {
			list_del(&ebuf->list);
			artvg_edge_buffer_free(data->dev, ebuf);
			atomic_dec(&data->edge_alloc_cnt);
		}
		mutex_unlock(&data->lock);
	}

	if (artvg_need_edge_work(data))
		schedule_work(&data->edge_work);

	return size;
}
static DEVICE_ATTR_WO(clear_cmdq);

static ssize_t reset_store(struct device *dev,
			   struct device_attribute *attr, const char *buf, size_t size)
{
	struct artvg_data *data = artvg_global;
	bool enable = false;
	int ret = 0;

	ret = kstrtobool(buf, &enable);
	if (ret)
		return ret;

	if (enable) {
		artvg_reset(data);
		dev_info(data->dev, "ARTVG reset\n");
	}

	return size;
}
static DEVICE_ATTR_WO(reset);

static ssize_t debug_show(struct device *dev,
						 struct device_attribute *devattr,
						 char *buf)
{
	struct artvg_data *data = artvg_global;
	ssize_t len;

	len = sprintf(buf, "Ring buffer address: \t\t%#llx/%p\n"
			  "Ring buffer offset: \t\t%d\n"
			  "Ring buffer total_size: \t%d\n"
			  "ARTVG alloc_size: \t\t0x%08lx\n"
			  "FIFO len: \t\t\t%u\n"
			  "FIFO avail: \t\t\t%u\n",
			  (unsigned long long)data->cmd_phys, data->cmd_buf_virt,
			  data->cmdq_fifo.kfifo.out & data->cmdq_fifo.kfifo.mask,
			  data->total_size,
			  data->alloc_size,
			  kfifo_len(&data->cmdq_fifo),
			  kfifo_avail(&data->cmdq_fifo));

	return len;
}
static DEVICE_ATTR_RO(debug);

static struct attribute *artvg_attr[] = {
	&dev_attr_debug.attr,
	&dev_attr_reset.attr,
	&dev_attr_clear_cmdq.attr,
	NULL};

static int artvg_sysfs_create(struct device *dev)
{
	int i;

	for (i = 0; i < ARRAY_SIZE(artvg_attr); i++) {
		if (!artvg_attr[i])
			break;

		if (sysfs_add_file_to_group(&dev->kobj, artvg_attr[i], NULL) < 0) {
			dev_err(dev, "Failed to create ge attr.\n");
			return -1;
		}
	}
	return 0;
}

static int artvg_parse_dt(struct device *dev)
{
	struct artvg_data *data = dev_get_drvdata(dev);
	struct device_node *np = dev->of_node;
	const char *mode_str = NULL;
	u32 edge_buf_size = 0;
	int ret = 0;

	ret = of_property_read_u32(np, "mclk", (u32 *)&data->mclk_rate);
	if (ret) {
		dev_err(dev, "Can't parse CLK_GE rate\n");
		return ret;
	}

	ret = of_property_read_u32(np, "edge-buf-size", &edge_buf_size);
	if (ret) {
		dev_err(dev, "Can't parse edge-buf-size\n");
		edge_buf_size = 1024 * 64;
	}

	data->edge_buf_size = edge_buf_size;

	data->dither_mode = BUF_MODE_PREALLOC;
	if (of_property_read_string(np, "dither-mode", &mode_str) == 0) {
		if (strcmp(mode_str, "reclaim") == 0)
			data->dither_mode = BUF_MODE_RECLAIM;
	}

	data->filter_mode = BUF_MODE_PREALLOC;
	if (of_property_read_string(np, "filter-mode", &mode_str) == 0) {
		if (strcmp(mode_str, "reclaim") == 0)
			data->filter_mode = BUF_MODE_RECLAIM;
	}

	return 0;
}

static int artvg_probe(struct platform_device *pdev)
{
	struct artvg_data *data = NULL;
	struct resource *res = NULL;
	void __iomem *regs = NULL;
	int ret = 0;

	dev_dbg(&pdev->dev, "%s()\n", __func__);

	data = devm_kzalloc(&pdev->dev,
						sizeof(struct artvg_data), GFP_KERNEL);
	if (!data)
		return -ENOMEM;

	data->dev = &pdev->dev;

	dev_set_drvdata(&pdev->dev, data);

	res = platform_get_resource(pdev, IORESOURCE_MEM, 0);
	regs = devm_ioremap_resource(&pdev->dev, res);
	if (IS_ERR(regs)) {
		ret = PTR_ERR(regs);
		return ret;
	}

	data->regs = regs;

	data->mclk = devm_clk_get(&pdev->dev, AIC_ARTVG_CLOCK_NAME);
	if (IS_ERR(data->mclk)) {
		dev_err(&pdev->dev, "Couldn't get %s clock\n",
			AIC_ARTVG_CLOCK_NAME);
		ret = PTR_ERR(data->mclk);
		return ret;
	}

	data->reset = devm_reset_control_get(&pdev->dev, AIC_ARTVG_RESET_NAME);
	if (IS_ERR(data->reset)) {
		dev_err(&pdev->dev, "Couldn't get reset\n");
		ret = PTR_ERR(data->reset);
		return ret;
	}

	ret = artvg_parse_dt(&pdev->dev);
	if (ret)
		return ret;

	artvg_reset(data);

	ret = artvg_clk_enable(data);
	if (ret) {
		dev_err(&pdev->dev, "Failed to enable clock: %d\n", ret);
		return ret;
	}
	data->chip_version = readl(data->regs + VG_VER_ID);
	artvg_clk_disable(data);
	dev_info(&pdev->dev, "ARTVG version: 0x%03x\n", data->chip_version);

	if (data->dither_mode == BUF_MODE_PREALLOC) {
		u32 dither_buf_size = (data->chip_version >= ARTVG_VERSION_1_1)
			? DITHER_BUF_SIZE_VER_101 : DITHER_BUF_SIZE_VER_100;

		data->dither_buf_virt = dma_alloc_coherent(&pdev->dev,
							 dither_buf_size,
							 &data->dither_base_phys, GFP_KERNEL);
		if (!data->dither_buf_virt) {
			ret = -ENOMEM;
			goto err_free_dither;
		}
		data->dither_phys = data->dither_base_phys;
	}

	if (data->chip_version >= ARTVG_VERSION_1_1 &&
		data->filter_mode == BUF_MODE_PREALLOC) {
		data->filter_buf_virt = dma_alloc_coherent(&pdev->dev,
							 FILTER_BUF_SIZE,
							 &data->filter_phys,
							 GFP_KERNEL | __GFP_ZERO);
		if (!data->filter_buf_virt) {
			ret = -ENOMEM;
			goto err_free_dither;
		}
	}

	data->cmd_scratch = kmalloc(CMD_SCRATCH_SIZE, GFP_KERNEL);
	if (!data->cmd_scratch) {
		ret = -ENOMEM;
		goto err_free_dither;
	}

	data->alloc_size = CMD_BUF_SIZE;
	data->base_buf_virt = dma_alloc_coherent(&pdev->dev,
						 data->alloc_size,
						 &data->base_phys, GFP_KERNEL);
	if (!data->base_buf_virt) {
		ret = -ENOMEM;
		goto err_free_filter;
	}

	data->cmd_buf_virt = (uint8_t *)(uintptr_t)data->base_buf_virt;
	data->cmd_phys = data->base_phys;
	data->total_size = CMD_BUF_SIZE;

	init_waitqueue_head(&data->wait);

	mutex_init(&data->lock);

	spin_lock_init(&data->hw_lock);

	kfifo_init(&data->cmdq_fifo, data->cmd_buf_virt, data->total_size);

	INIT_WORK(&data->edge_work, artvg_edge_work_handler);

	atomic_set(&data->batch_ids.next_alloc, 0);
	atomic_set(&data->batch_ids.next_complete, 0);

	atomic_set(&data->dither_refcount, 0);
	atomic_set(&data->filter_refcount, 0);

	artvg_edge_buffer_init(data);

	ret = artvg_request_irq(&pdev->dev, data);
	if (ret) {
		dev_err(&pdev->dev, "Couldn't request graphics engine IRQ\n");
		goto err_free_base;
	}

	ret = artvg_sysfs_create(&pdev->dev);
	if (ret < 0) {
		dev_err(&pdev->dev, "Failed to create sysfs\n");
		goto err_free_base;
	}

	artvg_global = data;

	ret = misc_register(&artvg_dev);
	if (ret < 0) {
		dev_err(&pdev->dev, "misc_register failed:%d\n", ret);
		goto err_free_base;
	}

	dev_info(&pdev->dev, "ARTVG initialized: cmdq size=%u, dither size = %u, filter size = %u, edge buf size = %u\n",
			 data->total_size,
			 (data->chip_version >= ARTVG_VERSION_1_1) ? DITHER_BUF_SIZE_VER_101 : DITHER_BUF_SIZE_VER_100,
			 data->filter_buf_virt ? FILTER_BUF_SIZE : 0, data->edge_buf_size);
	return 0;

err_free_base:
	dma_free_coherent(&pdev->dev, data->alloc_size,
			  data->base_buf_virt, data->base_phys);
err_free_filter:
	kfree(data->cmd_scratch);
	if (data->filter_buf_virt)
		dma_free_coherent(&pdev->dev, FILTER_BUF_SIZE,
				  data->filter_buf_virt, data->filter_phys);
err_free_dither:
	if (data->dither_buf_virt) {
		dma_addr_t dma = data->dither_mode == BUF_MODE_PREALLOC
			? data->dither_base_phys : data->dither_phys;
		dma_free_coherent(&pdev->dev,
			  (data->chip_version >= ARTVG_VERSION_1_1) ? DITHER_BUF_SIZE_VER_101 : DITHER_BUF_SIZE_VER_100,
			  data->dither_buf_virt, dma);
	}
	return ret;
}

static int artvg_remove(struct platform_device *pdev)
{
	struct artvg_data *data = dev_get_drvdata(&pdev->dev);

	dev_dbg(&pdev->dev, "%s()\n", __func__);
	artvg_wait_idle(data);
	cancel_work_sync(&data->edge_work);

	artvg_edge_buffer_cleanup(data);

	kfree(data->cmd_scratch);

	dma_free_coherent(&pdev->dev, data->alloc_size,
			  data->base_buf_virt, data->base_phys);
	if (data->filter_buf_virt) {
		dma_free_coherent(&pdev->dev, FILTER_BUF_SIZE,
				  data->filter_buf_virt, data->filter_phys);
		data->filter_buf_virt = NULL;
		data->filter_phys = 0;
	}
	if (data->dither_buf_virt) {
		dma_addr_t dma = data->dither_mode == BUF_MODE_PREALLOC
			? data->dither_base_phys : data->dither_phys;
		dma_free_coherent(&pdev->dev,
			  (data->chip_version >= ARTVG_VERSION_1_1) ? DITHER_BUF_SIZE_VER_101 : DITHER_BUF_SIZE_VER_100,
			  data->dither_buf_virt, dma);
		data->dither_buf_virt = NULL;
		data->dither_phys = 0;
	}
	misc_deregister(&artvg_dev);
	return 0;
}

static const struct of_device_id artvg_match_table[] = {
	{
		.compatible = AIC_ARTVG_COMPATIBLE,
	},
	{},
};

MODULE_DEVICE_TABLE(of, artvg_match_table);

static struct platform_driver artvg_driver = {
	.probe = artvg_probe,
	.remove = artvg_remove,
	.driver = {
		.name = AIC_ARTVG_NAME,
		.of_match_table = artvg_match_table,
	},
};

module_platform_driver(artvg_driver);

MODULE_AUTHOR("Zequan Liang <zequan.liang@artinchip.com>");
MODULE_DESCRIPTION("Artinchip 2.5D Graphics Engine with CMD Queue Driver");
MODULE_ALIAS("platform:" AIC_ARTVG_NAME);
MODULE_LICENSE("GPL v2");
