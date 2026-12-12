/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 *  author: qi.xu@artinchip.com
 *  Desc: mpp frame allocator - unified management layer
 */

#define LOG_TAG "mpp_frame_allocator"

#include <string.h>
#include <pthread.h>
#include <stdlib.h>
#include <stdbool.h>

#include "mpp_mem.h"
#include "mpp_list.h"
#include "mpp_log.h"
#include "mpp_frame_allocator.h"
#include "dma_allocator.h"

#define MPP_FRAME_TOMBSTONE_NUM	(64)
#define MPP_FRAME_HASH_NUM	(32)

struct frame_ref_entry {
	enum mpp_buf_type buf_type;	/* MPP_PHY_ADDR / MPP_DMA_BUF_FD */
	unsigned int key;		/* table key: phy_addr[0] or fd[0] */
	int refcount;
	void (*release_cb)(struct mpp_frame *frame); /* import scenario */
	bool is_imported;
	struct mpp_list node;
#ifdef MPP_FRAME_DEBUG
	const char *file;		/* alloc call site */
	int line;
	const char *ref_file;		/* last ref call site */
	int ref_line;
	const char *free_file;		/* last free call site */
	int free_line;
#endif
};

struct tombstone_entry {
	enum mpp_buf_type buf_type;
	unsigned int key;
};

struct frame_ref_table {
	struct mpp_list buckets[MPP_FRAME_HASH_NUM];
	struct tombstone_entry tombstone[MPP_FRAME_TOMBSTONE_NUM];
	int tombstone_next;
	int dma_fd;			/* dma-heap device fd of default backend */
	pthread_mutex_t lock;
	bool inited;
};

static struct frame_ref_table g_table = {
	.lock = PTHREAD_MUTEX_INITIALIZER,
	.dma_fd = -1,
};

#ifdef MPP_FRAME_DEBUG
void mpp_frame_debug_dump_leak(void);
#endif

/* must be called with lock held */
static void table_ensure_init(void)
{
	int i;

	if (g_table.inited)
		return;

	for (i = 0; i < MPP_FRAME_HASH_NUM; i++)
		mpp_list_init(&g_table.buckets[i]);

	g_table.inited = true;
#ifdef MPP_FRAME_DEBUG
	atexit(mpp_frame_debug_dump_leak);
#endif
}

static inline int bucket_of(unsigned int key)
{
	return key % MPP_FRAME_HASH_NUM;
}

/* must be called with lock held */
static struct frame_ref_entry *table_lookup(unsigned int key)
{
	struct frame_ref_entry *entry;
	struct mpp_list *bucket = &g_table.buckets[bucket_of(key)];

	mpp_list_for_each_entry(entry, bucket, node) {
		if (entry->key == key)
			return entry;
	}

	return NULL;
}

/* must be called with lock held */
static void tombstone_add(enum mpp_buf_type type, unsigned int key)
{
	g_table.tombstone[g_table.tombstone_next].buf_type = type;
	g_table.tombstone[g_table.tombstone_next].key = key;
	g_table.tombstone_next = (g_table.tombstone_next + 1) % MPP_FRAME_TOMBSTONE_NUM;
}

/* must be called with lock held */
static bool tombstone_hit(enum mpp_buf_type type, unsigned int key)
{
	int i;

	for (i = 0; i < MPP_FRAME_TOMBSTONE_NUM; i++) {
		if (g_table.tombstone[i].buf_type == type &&
		    g_table.tombstone[i].key == key)
			return true;
	}

	return false;
}

/*
 * Extract the table key from a frame according to its buf_type:
 * MPP_PHY_ADDR -> buf.phy_addr[0], MPP_DMA_BUF_FD -> buf.fd[0].
 * Return 0 on success, -1 if the frame has no valid key.
 */
static int frame_key(struct mpp_frame *frame, enum mpp_buf_type *type,
		     unsigned int *key)
{
	switch (frame->buf.buf_type) {
	case MPP_PHY_ADDR:
		if (!frame->buf.phy_addr[0])
			return -1;
		*type = MPP_PHY_ADDR;
		*key = frame->buf.phy_addr[0];
		break;
	case MPP_DMA_BUF_FD:
		if (frame->buf.fd[0] < 0)
			return -1;
		*type = MPP_DMA_BUF_FD;
		*key = (unsigned int)frame->buf.fd[0];
		break;
	default:
		return -1;
	}

	return 0;
}

/* must be called with lock held */
static void warn_unregistered(struct mpp_frame *frame, const char *op)
{
	enum mpp_buf_type type;
	unsigned int key;

	if (frame_key(frame, &type, &key) < 0) {
		logw("%s invalid frame: id %d, buf_type %d",
			op, frame->id, frame->buf.buf_type);
		return;
	}

	if (tombstone_hit(type, key))
		logw("%s a freed frame (double-free / use-after-free): id %d, %s 0x%x",
			op, frame->id,
			type == MPP_PHY_ADDR ? "phy addr" : "fd", key);
	else
		logw("%s unregistered frame: id %d, %s 0x%x",
			op, frame->id,
			type == MPP_PHY_ADDR ? "phy addr" : "fd", key);
}

static int do_alloc(struct mpp_frame *frame, int width, int height,
		    enum mpp_pixel_format format, const char *file, int line)
{
	struct frame_ref_entry *entry;
	enum mpp_buf_type entry_type;
	unsigned int key;
	int ret;

	if (!frame || width <= 0 || height <= 0)
		return -1;

	memset(frame, 0, sizeof(struct mpp_frame));
	frame->buf.size.width = width;
	frame->buf.size.height = height;
	frame->buf.stride[0] = width;
	frame->buf.format = format;

	pthread_mutex_lock(&g_table.lock);
	table_ensure_init();

	if (g_table.dma_fd < 0)
		g_table.dma_fd = dmabuf_device_open();
	if (g_table.dma_fd < 0) {
		pthread_mutex_unlock(&g_table.lock);
		return -1;
	}

	ret = mpp_buf_alloc(g_table.dma_fd, &frame->buf);
	if (ret < 0) {
		pthread_mutex_unlock(&g_table.lock);
		return -1;
	}

	if (frame_key(frame, &entry_type, &key) < 0) {
		loge("alloc got no valid key, buf_type %d, format %d, size %dx%d",
			frame->buf.buf_type, frame->buf.format, width, height);
		mpp_buf_free(&frame->buf);
		pthread_mutex_unlock(&g_table.lock);
		return -1;
	}

	if (table_lookup(key)) {
		loge("%s 0x%x already in table!",
			entry_type == MPP_PHY_ADDR ? "phy addr" : "fd", key);
		mpp_buf_free(&frame->buf);
		pthread_mutex_unlock(&g_table.lock);
		return -1;
	}

	entry = (struct frame_ref_entry *)mpp_alloc(sizeof(struct frame_ref_entry));
	if (!entry) {
		mpp_buf_free(&frame->buf);
		pthread_mutex_unlock(&g_table.lock);
		return -1;
	}
	memset(entry, 0, sizeof(struct frame_ref_entry));
	entry->buf_type = entry_type;
	entry->key = key;
	entry->refcount = 1;
	mpp_list_add_tail(&entry->node, &g_table.buckets[bucket_of(entry->key)]);
#ifdef MPP_FRAME_DEBUG
	entry->file = file;
	entry->line = line;
	printf("[%s, %d], alloc refcnt:%d\n", file, line, entry->refcount);
#endif

	pthread_mutex_unlock(&g_table.lock);

	return 0;
}

static void do_free(struct mpp_frame *frame, const char *file, int line)
{
	struct frame_ref_entry *entry;
	enum mpp_buf_type type;
	unsigned int key;

	if (!frame)
		return;

	pthread_mutex_lock(&g_table.lock);
	table_ensure_init();

	if (frame_key(frame, &type, &key) < 0) {
		warn_unregistered(frame, "free");
		pthread_mutex_unlock(&g_table.lock);
		return;
	}

	entry = table_lookup(key);
	if (!entry) {
		warn_unregistered(frame, "free");
		pthread_mutex_unlock(&g_table.lock);
		return;
	}

	entry->refcount--;
#ifdef MPP_FRAME_DEBUG
	entry->free_file = file;
	entry->free_line = line;
	printf("[%s, %d], free, refcnt:%d\n", file, line, entry->refcount);
#endif

	if (entry->refcount == 0) {
		void (*release_cb)(struct mpp_frame *frm);

		mpp_list_del_init(&entry->node);
		tombstone_add(entry->buf_type, entry->key);
		release_cb = entry->release_cb;
		mpp_free(entry);
		pthread_mutex_unlock(&g_table.lock);

		if (release_cb)
			release_cb(frame);
		else
			mpp_buf_free(&frame->buf);
		return;
	}

	pthread_mutex_unlock(&g_table.lock);
}

static int do_ref(struct mpp_frame *frame, const char *file, int line)
{
	struct frame_ref_entry *entry;
	enum mpp_buf_type type;
	unsigned int key;

	if (!frame)
		return -1;

	pthread_mutex_lock(&g_table.lock);
	table_ensure_init();

	if (frame_key(frame, &type, &key) < 0) {
		warn_unregistered(frame, "ref");
		pthread_mutex_unlock(&g_table.lock);
		return -1;
	}

	entry = table_lookup(key);
	if (!entry) {
		warn_unregistered(frame, "ref");
		pthread_mutex_unlock(&g_table.lock);
		return -1;
	}

	entry->refcount++;
#ifdef MPP_FRAME_DEBUG
	entry->ref_file = file;
	entry->ref_line = line;
	printf("[%s, %d], refcnt:%d\n", file, line, entry->refcount);
#endif

	pthread_mutex_unlock(&g_table.lock);

	return 0;
}

#ifdef MPP_FRAME_DEBUG
int mpp_frame_alloc_dbg(struct mpp_frame *frame, int width, int height,
			enum mpp_pixel_format format, const char *file, int line)
{
	return do_alloc(frame, width, height, format, file, line);
}

void mpp_frame_free_dbg(struct mpp_frame *frame, const char *file, int line)
{
	do_free(frame, file, line);
}

int mpp_frame_ref_dbg(struct mpp_frame *frame, const char *file, int line)
{
	return do_ref(frame, file, line);
}

/* undef the header macros so the public symbols below keep their names */
#undef mpp_frame_alloc
#undef mpp_frame_free
#undef mpp_frame_ref
#endif

/*
 * Public symbols always exist (ABI stability): prebuilt callers link
 * against these names regardless of MPP_FRAME_DEBUG. Callers compiled
 * with MPP_FRAME_DEBUG get call-site tracking via the header macros.
 */
int mpp_frame_alloc(struct mpp_frame *frame, int width, int height,
		    enum mpp_pixel_format format)
{
	return do_alloc(frame, width, height, format, NULL, 0);
}

void mpp_frame_free(struct mpp_frame *frame)
{
	do_free(frame, NULL, 0);
}

int mpp_frame_ref(struct mpp_frame *frame)
{
	return do_ref(frame, NULL, 0);
}

int mpp_frame_import(struct mpp_frame *frame,
		     void (*release_cb)(struct mpp_frame *frame))
{
	struct frame_ref_entry *entry;
	enum mpp_buf_type type;
	unsigned int key;

	if (!frame)
		return -1;

	if (frame_key(frame, &type, &key) < 0)
		return -1;

	pthread_mutex_lock(&g_table.lock);
	table_ensure_init();

	if (table_lookup(key)) {
		loge("import conflict: %s 0x%x already in table!",
			type == MPP_PHY_ADDR ? "phy addr" : "fd", key);
		pthread_mutex_unlock(&g_table.lock);
		return -1;
	}

	entry = (struct frame_ref_entry *)mpp_alloc(sizeof(struct frame_ref_entry));
	if (!entry) {
		pthread_mutex_unlock(&g_table.lock);
		return -1;
	}
	memset(entry, 0, sizeof(struct frame_ref_entry));
	entry->buf_type = type;
	entry->key = key;
	entry->refcount = 1;
	entry->is_imported = true;
	entry->release_cb = release_cb;
	mpp_list_add_tail(&entry->node, &g_table.buckets[bucket_of(entry->key)]);

	pthread_mutex_unlock(&g_table.lock);

	return 0;
}

int mpp_frame_sync(struct mpp_frame *frame, enum dma_buf_sync_flag flag)
{
	int i;
	int ret = 0;

	if (!frame)
		return -1;

	for (i = 0; i < 3; i++) {
		if (frame->buf.fd[i] > 0) {
			if (dmabuf_sync(frame->buf.fd[i], flag) < 0)
				ret = -1;
		}
	}

	return ret;
}

#ifdef MPP_FRAME_DEBUG
void mpp_frame_debug_dump_leak(void)
{
	int i;
	struct frame_ref_entry *entry;

	pthread_mutex_lock(&g_table.lock);
	table_ensure_init();
	for (i = 0; i < MPP_FRAME_HASH_NUM; i++) {
		mpp_list_for_each_entry(entry, &g_table.buckets[i], node) {
			if (entry->refcount > 0)
				loge("LEAK: %s 0x%x, refcount %d, "
					"alloc %s:%d, last ref %s:%d, last free %s:%d\n",
					entry->buf_type == MPP_PHY_ADDR ? "phy addr" : "fd",
					entry->key, entry->refcount,
					entry->file ? entry->file : "?", entry->line,
					entry->ref_file ? entry->ref_file : "?", entry->ref_line,
					entry->free_file ? entry->free_file : "?", entry->free_line);
		}
	}

	pthread_mutex_unlock(&g_table.lock);
}
#endif
