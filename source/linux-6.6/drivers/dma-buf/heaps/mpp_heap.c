// SPDX-License-Identifier: GPL-2.0
/*
 * DMABUF CMA MPP heap exporter
 *
 * Copyright (C) 2025-2026 ArtInChip Technology Co., Ltd.
 * Authors:  Huahui Mai <huahui.mai@artinchip.com>
 *
 * based on cma_heap.c
 */

#include <linux/cma.h>
#include <linux/device.h>
#include <linux/dma-buf.h>
#include <linux/dma-heap.h>
#include <uapi/linux/dma-heap.h>
#include <linux/dma-map-ops.h>
#include <linux/err.h>
#include <linux/errno.h>
#include <linux/highmem.h>
#include <linux/module.h>
#include <linux/slab.h>
#include <linux/scatterlist.h>
#include <linux/sched/signal.h>
#include <linux/genalloc.h>

#include "mpp_heap.h"

#ifdef CONFIG_CMA_MPP_SIZE_MBYTES
#define CMA_MPP_SIZE_MBYTES CONFIG_CMA_MPP_SIZE_MBYTES
#else
#define CMA_MPP_SIZE_MBYTES 0
#endif

struct mpp_heap_buffer {
	struct mpp_heap *heap;
	struct list_head attachments;
	struct mutex lock;
	unsigned long len;
	struct page *mpp_pages;
	struct page **pages;
	pgoff_t pagecount;
	int vmap_cnt;
	void *vaddr;
	bool noncached;
};

struct dma_heap_attachment {
	struct device *dev;
	struct sg_table table;
	struct list_head list;
	bool mapped;
};

#ifdef CONFIG_MPP_DEBUGFS
struct mpp_heap *mpp_debugfs;
#endif

static const size_t pages_count __initconst =
	(size_t)CMA_MPP_SIZE_MBYTES * SZ_1M / PAGE_SIZE;

static int mpp_heap_attach(struct dma_buf *dmabuf,
			   struct dma_buf_attachment *attachment)
{
	struct mpp_heap_buffer *buffer = dmabuf->priv;
	struct dma_heap_attachment *a;
	int ret;

	a = kzalloc(sizeof(*a), GFP_KERNEL);
	if (!a)
		return -ENOMEM;

	ret = sg_alloc_table_from_pages(&a->table, buffer->pages,
					buffer->pagecount, 0,
					buffer->pagecount << PAGE_SHIFT,
					GFP_KERNEL);
	if (ret) {
		kfree(a);
		return ret;
	}

	a->dev = attachment->dev;
	INIT_LIST_HEAD(&a->list);
	a->mapped = false;

	attachment->priv = a;

	mutex_lock(&buffer->lock);
	list_add(&a->list, &buffer->attachments);
	mutex_unlock(&buffer->lock);

	return 0;
}

static void mpp_heap_detach(struct dma_buf *dmabuf,
			    struct dma_buf_attachment *attachment)
{
	struct mpp_heap_buffer *buffer = dmabuf->priv;
	struct dma_heap_attachment *a = attachment->priv;

	mutex_lock(&buffer->lock);
	list_del(&a->list);
	mutex_unlock(&buffer->lock);

	sg_free_table(&a->table);
	kfree(a);
}

static struct sg_table *mpp_heap_map_dma_buf(struct dma_buf_attachment *attachment,
					     enum dma_data_direction direction)
{
	struct dma_heap_attachment *a = attachment->priv;
	struct sg_table *table = &a->table;
	int ret;

	ret = dma_map_sgtable(attachment->dev, table, direction, 0);
	if (ret)
		return ERR_PTR(-ENOMEM);
	a->mapped = true;
	return table;
}

static void mpp_heap_unmap_dma_buf(struct dma_buf_attachment *attachment,
				   struct sg_table *table,
				   enum dma_data_direction direction)
{
	struct dma_heap_attachment *a = attachment->priv;

	a->mapped = false;
	dma_unmap_sgtable(attachment->dev, table, direction, 0);
}

static int mpp_heap_dma_buf_begin_cpu_access(struct dma_buf *dmabuf,
					     enum dma_data_direction direction)
{
	struct mpp_heap_buffer *buffer = dmabuf->priv;
	struct dma_heap_attachment *a;
	bool has_mapped = false;

	if (buffer->noncached)
		return 0;

	mutex_lock(&buffer->lock);

	if (buffer->vmap_cnt)
		invalidate_kernel_vmap_range(buffer->vaddr, buffer->len);

	list_for_each_entry(a, &buffer->attachments, list) {
		if (!a->mapped)
			continue;
		dma_sync_sgtable_for_cpu(a->dev, &a->table, direction);
		has_mapped = true;
	}

	if (!has_mapped)
		arch_sync_dma_for_cpu(page_to_phys(buffer->mpp_pages),
				buffer->len, direction);

	mutex_unlock(&buffer->lock);

	return 0;
}

static int mpp_heap_dma_buf_end_cpu_access(struct dma_buf *dmabuf,
					   enum dma_data_direction direction)
{
	struct mpp_heap_buffer *buffer = dmabuf->priv;
	struct dma_heap_attachment *a;
	bool has_mapped = false;

	if (buffer->noncached)
		return 0;

	mutex_lock(&buffer->lock);

	if (buffer->vmap_cnt)
		flush_kernel_vmap_range(buffer->vaddr, buffer->len);

	list_for_each_entry(a, &buffer->attachments, list) {
		if (!a->mapped)
			continue;
		dma_sync_sgtable_for_device(a->dev, &a->table, direction);
		has_mapped = true;
	}

	if (!has_mapped)
		arch_sync_dma_for_device(page_to_phys(buffer->mpp_pages),
				buffer->len, direction);

	mutex_unlock(&buffer->lock);

	return 0;
}

static vm_fault_t mpp_heap_vm_fault(struct vm_fault *vmf)
{
	struct vm_area_struct *vma = vmf->vma;
	struct mpp_heap_buffer *buffer = vma->vm_private_data;

	if (vmf->pgoff > buffer->pagecount)
		return VM_FAULT_SIGBUS;

	vmf->page = buffer->pages[vmf->pgoff];
	get_page(vmf->page);

	return 0;
}

static const struct vm_operations_struct mpp_heap_vm_ops = {
	.fault = mpp_heap_vm_fault,
};

static int mpp_heap_mmap(struct dma_buf *dmabuf, struct vm_area_struct *vma)
{
	struct mpp_heap_buffer *buffer = dmabuf->priv;

	if ((vma->vm_flags & (VM_SHARED | VM_MAYSHARE)) == 0)
		return -EINVAL;

	if (buffer->noncached) {
		size_t sz = vma->vm_end - vma->vm_start;
		phys_addr_t paddr = page_to_phys(buffer->mpp_pages);
		unsigned long pfn;

		vm_flags_set(vma, VM_IO | VM_PFNMAP | VM_DONTEXPAND | VM_DONTDUMP);

		vma->vm_page_prot = pgprot_writecombine(vm_get_page_prot(vma->vm_flags));
		vma->vm_page_prot = pgprot_decrypted(vma->vm_page_prot);

		pfn = paddr >> PAGE_SHIFT;
		return remap_pfn_range(vma, vma->vm_start, pfn,
				       sz, vma->vm_page_prot);
	}

	vma->vm_ops = &mpp_heap_vm_ops;
	vma->vm_private_data = buffer;
	return 0;
}

static void *mpp_heap_do_vmap(struct mpp_heap_buffer *buffer)
{
	pgprot_t prot;

	prot = buffer->noncached ? pgprot_writecombine(PAGE_KERNEL) : PAGE_KERNEL;
	return vmap(buffer->pages, buffer->pagecount, VM_MAP, prot);
}

static int mpp_heap_vmap(struct dma_buf *dmabuf, struct iosys_map *map)
{
	struct mpp_heap_buffer *buffer = dmabuf->priv;
	void *vaddr;
	int ret = 0;

	mutex_lock(&buffer->lock);
	if (buffer->vmap_cnt) {
		buffer->vmap_cnt++;
		iosys_map_set_vaddr(map, buffer->vaddr);
		goto out;
	}

	vaddr = mpp_heap_do_vmap(buffer);
	if (IS_ERR(vaddr)) {
		ret = PTR_ERR(vaddr);
		goto out;
	}
	buffer->vaddr = vaddr;
	buffer->vmap_cnt++;
	iosys_map_set_vaddr(map, buffer->vaddr);
out:
	mutex_unlock(&buffer->lock);

	return ret;
}

static void mpp_heap_vunmap(struct dma_buf *dmabuf, struct iosys_map *map)
{
	struct mpp_heap_buffer *buffer = dmabuf->priv;

	mutex_lock(&buffer->lock);
	if (!--buffer->vmap_cnt) {
		vunmap(buffer->vaddr);
		buffer->vaddr = NULL;
	}
	mutex_unlock(&buffer->lock);
	iosys_map_clear(map);
}

static void mpp_heap_dma_buf_release(struct dma_buf *dmabuf)
{
	struct mpp_heap_buffer *buffer = dmabuf->priv;
	struct mpp_heap *mpp_heap = buffer->heap;
	struct page *mpp_pages = buffer->mpp_pages;

	if (buffer->vmap_cnt > 0) {
		WARN(1, "%s: buffer still mapped in the kernel\n", __func__);
		vunmap(buffer->vaddr);
		buffer->vaddr = NULL;
	}

	/* free page list */
	kfree(buffer->pages);
	/* release memory to gen pool */
	gen_pool_free(mpp_heap->pool, page_to_phys(mpp_pages), buffer->len);
	kfree(buffer);
}

static int mpp_heap_get_phy_addr(struct dma_buf *dmabuf, unsigned int *phy_addr)
{
	struct mpp_heap_buffer *buffer = dmabuf->priv;
	struct page *mpp_pages = buffer->mpp_pages;

	*phy_addr = page_to_phys(mpp_pages);
	return 0;
}

static const struct dma_buf_ops mpp_heap_buf_ops = {
	.attach = mpp_heap_attach,
	.detach = mpp_heap_detach,
	.map_dma_buf = mpp_heap_map_dma_buf,
	.unmap_dma_buf = mpp_heap_unmap_dma_buf,
	.begin_cpu_access = mpp_heap_dma_buf_begin_cpu_access,
	.end_cpu_access = mpp_heap_dma_buf_end_cpu_access,
	.mmap = mpp_heap_mmap,
	.vmap = mpp_heap_vmap,
	.vunmap = mpp_heap_vunmap,
	.release = mpp_heap_dma_buf_release,
	.get_phy_addr = mpp_heap_get_phy_addr,
};

static struct dma_buf *mpp_heap_allocate(struct dma_heap *heap,
				unsigned long len,
				unsigned long fd_flags,
				unsigned long heap_flags)
{
	struct mpp_heap *mpp_heap = dma_heap_get_drvdata(heap);
	struct mpp_heap_buffer *buffer;
	DEFINE_DMA_BUF_EXPORT_INFO(exp_info);
	size_t size = PAGE_ALIGN(len);
	pgoff_t pagecount = size >> PAGE_SHIFT;
	struct page *mpp_pages;
	struct dma_buf *dmabuf;
	phys_addr_t addr;
	int ret = -ENOMEM;
	pgoff_t pg;

	buffer = kzalloc(sizeof(*buffer), GFP_KERNEL);
	if (!buffer)
		return ERR_PTR(-ENOMEM);

	INIT_LIST_HEAD(&buffer->attachments);
	mutex_init(&buffer->lock);
	buffer->len = size;

	addr = gen_pool_alloc(mpp_heap->pool, size);
	if (!addr)
		goto free_buffer;

	mpp_pages = phys_to_page(addr);

	buffer->pages = kmalloc_array(pagecount, sizeof(*buffer->pages), GFP_KERNEL);
	if (!buffer->pages) {
		ret = -ENOMEM;
		goto free_gen;
	}

	for (pg = 0; pg < pagecount; pg++)
		buffer->pages[pg] = &mpp_pages[pg];

	buffer->mpp_pages = mpp_pages;
	buffer->heap = mpp_heap;
	buffer->pagecount = pagecount;

	if (heap_flags & DMA_HEAP_FLAG_NONCACHED) {
		buffer->noncached = true;
		arch_sync_dma_for_device(page_to_phys(mpp_pages), size,
					 DMA_BIDIRECTIONAL);
	}

	/* create the dmabuf */
	exp_info.exp_name = dma_heap_get_name(heap);
	exp_info.ops = &mpp_heap_buf_ops;
	exp_info.size = buffer->len;
	exp_info.flags = fd_flags;
	exp_info.priv = buffer;
	dmabuf = dma_buf_export(&exp_info);
	if (IS_ERR(dmabuf)) {
		ret = PTR_ERR(dmabuf);
		goto free_pages;
	}
	return dmabuf;

free_pages:
	kfree(buffer->pages);
free_gen:
	gen_pool_free(mpp_heap->pool, addr, len);
free_buffer:
	kfree(buffer);

	return ERR_PTR(ret);
}

static const struct dma_heap_ops mpp_heap_ops = {
	.allocate = mpp_heap_allocate,
};

static int __add_gen_pool(struct mpp_heap *mpp_heap)
{
	size_t count = pages_count;
	struct page *mpp_pages;
	struct gen_pool *pool;
	phys_addr_t addr;

	if (!count)
		return -EINVAL;

	mpp_pages = cma_alloc(mpp_heap->cma, count, 0, false);
	if (!mpp_pages)
		return -ENOMEM;

	addr = page_to_phys(mpp_pages);

	mpp_heap->mpp_pages = mpp_pages;
	mpp_heap->nr_pages = count;

	pool = gen_pool_create(PAGE_SHIFT, -1);
	if (!pool) {
		pr_err("Failed to create MPP gen pool\n");
		return -ENOMEM;
	}
	gen_pool_set_algo(pool, gen_pool_best_fit, NULL);

	if (gen_pool_add(pool, addr, count * PAGE_SIZE, -1)) {
		pr_err("Failed to add MPP chunks\n");
		gen_pool_destroy(pool);
		return -ENOMEM;
	}

	mpp_heap->pool = pool;

	pr_info("MPP: Reserved %d MiB at %#llx\n",
			CMA_MPP_SIZE_MBYTES, addr);

	return 0;
}

static int __add_mpp_heap(struct cma *cma, void *data)
{
	struct mpp_heap *mpp_heap;
	struct dma_heap_export_info exp_info;

	mpp_heap = kzalloc(sizeof(*mpp_heap), GFP_KERNEL);
	if (!mpp_heap)
		return -ENOMEM;
	mpp_heap->cma = cma;

	exp_info.name = "mpp";
	exp_info.ops = &mpp_heap_ops;
	exp_info.priv = mpp_heap;

	mpp_heap->heap = dma_heap_add(&exp_info);
	if (IS_ERR(mpp_heap->heap)) {
		int ret = PTR_ERR(mpp_heap->heap);

		kfree(mpp_heap);
		return ret;
	}

	if (__add_gen_pool(mpp_heap)) {
		kfree(mpp_heap);
		return -ENOMEM;
	}
#ifdef CONFIG_MPP_DEBUGFS
	mpp_debugfs = mpp_heap;
#endif
	return 0;
}

static int mpp_heap_create(void)
{
	struct cma *default_cma = dev_get_cma_area(NULL);
	int ret = 0;

	if (default_cma)
		ret = __add_mpp_heap(default_cma, NULL);

	return ret;
}
module_init(mpp_heap_create);
MODULE_LICENSE("GPL v2");
