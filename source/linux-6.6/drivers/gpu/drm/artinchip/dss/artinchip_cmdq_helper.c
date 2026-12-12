// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2024-2026 ArtInChip Technology Co., Ltd.
 * Authors:  Huahui Mai <huahui.mai@artinchip.com>
 */

#include <linux/dma-mapping.h>
#include <drm/drm_print.h>

#include "artinchip_cmdq_helper.h"
#include "artinchip_de.h"

u32 cmdq_node_read(struct cmdqlist_node *node, u32 reg)
{
	unsigned int *base = node->data;
	u32 offset = (reg + DE_BASE_ADDRESS - node->reg_base) >> 2;

	return *(base + offset);
}

void cmdq_node_write(struct cmdqlist_node *node, u32 reg, u32 value)
{
	unsigned int *base = node->data;
	u32 offset = (reg + DE_BASE_ADDRESS - node->reg_base) >> 2;

	WARN(offset < 0, "Invalid reg addr %#x\n", reg);

	*(base + offset) = value;
}

u32 cmdq_node_rd_bits(struct cmdqlist_node *node, u32 reg, u32 mask, u32 shift)
{
	return (cmdq_node_read(node, reg) & mask) >> shift;
}

u32 cmdq_node_rd_bit(struct cmdqlist_node *node, u32 reg, u32 mask, u32 shift)
{
	return cmdq_node_rd_bits(node, reg, mask, shift);
}

void cmdq_node_clr_bits(struct cmdqlist_node *node, u32 reg, u32 clr_mask)
{
	u32 value = cmdq_node_read(node, reg);

	cmdq_node_write(node, reg, value & (~clr_mask));
}

void cmdq_node_clr_bit(struct cmdqlist_node *node, u32 reg, u32 clr_mask)
{
	cmdq_node_clr_bits(node, reg, clr_mask);
}

void cmdq_node_set_bit(struct cmdqlist_node *node, u32 reg, u32 set)
{
	u32 value = cmdq_node_read(node, reg);

	cmdq_node_write(node, reg, value | set);
}

void cmdq_node_set_bits(struct cmdqlist_node *node, u32 reg, u32 clr_mask, u32 set)
{
	u32 value = cmdq_node_read(node, reg);

	cmdq_node_write(node, reg, (value & (~clr_mask)) | (set & clr_mask));
}

struct cmdq_client *cmdq_client_create(struct cmdq_data *cmdq)
{
	struct cmdq_client *client;

	client = kzalloc(sizeof(*client), GFP_KERNEL);
	if (!client)
		return NULL;

	INIT_LIST_HEAD(&client->runqueue);
	client->head = cmdq_get_freelist(cmdq);
	client->len  = 0;

	cmdq->client = client;

	return client;
}

void cmdq_client_destroy(struct cmdq_data *cmdq, struct cmdq_client *client)
{
	struct cmdqlist_node *head, *node, *n;

	if (WARN_ONCE(!client, "The cmdq client has been destroyed\n"))
		return;

	list_for_each_entry_safe(node, n, &client->runqueue, list) {
		if (node->flags & CMDQ_NODE_MAINTAIN) {
			list_del(&node->list);
			list_add_tail(&node->list, &cmdq->maintain_list);
			continue;
		}

		memset(node->data, 0x00, node->len * sizeof(unsigned int));
		node->reg_base = 0;
		node->enable   = 0;
		node->len      = 0;
	}

	list_splice_init(&client->runqueue, &cmdq->free_cmdqlist);

	head = client->head;
	memset(head->data, 0x00, client->len);

	head->reg_base = 0;
	head->enable   = 0;
	head->len      = 0;
	cmdq_put_freelist(head, cmdq);

	kfree(client);
	cmdq->client = NULL;
}

static void cmdq_update_header(struct cmdq_client *client,
					struct cmdqlist_node *node)
{
	struct cmdqlist_node *head = client->head;

	head->data[head->len++] = node->dma_addr;
	head->data[head->len++] = node->len * 4;
	head->data[head->len++] = node->reg_base;
	head->data[head->len++] = node->enable;

	client->len += 16;
}

void cmdq_add_node(struct cmdq_client *client, struct cmdqlist_node *node)
{
	list_add_tail(&node->list, &client->runqueue);

	cmdq_update_header(client, node);
}

struct cmdq_client *cmdq_request_client(struct cmdq_data *cmdq)
{
	if (cmdq->client)
		return cmdq->client;

	return cmdq_client_create(cmdq);
}

struct cmdqlist_node *cmdq_get_freelist(struct cmdq_data *cmdq)
{
	struct cmdqlist_node *node;

	mutex_lock(&cmdq->cmdqlist_mutex);
	if (list_empty(&cmdq->free_cmdqlist)) {
		DRM_ERROR("There is no free cmdlist\n");
		mutex_unlock(&cmdq->cmdqlist_mutex);
		return NULL;
	}

	node = list_first_entry(&cmdq->free_cmdqlist, struct cmdqlist_node,
				list);
	list_del_init(&node->list);
	mutex_unlock(&cmdq->cmdqlist_mutex);

	return node;
}

void cmdq_put_freelist(struct cmdqlist_node *node, struct cmdq_data *cmdq)
{
	mutex_lock(&cmdq->cmdqlist_mutex);
	list_move_tail(&node->list, &cmdq->free_cmdqlist);
	mutex_unlock(&cmdq->cmdqlist_mutex);
}

int cmdq_init_cmdqlist(struct device *dev, struct cmdq_data **data)
{
	struct cmdq_data *cmdq;
	struct cmdqlist_node *node;
	int nr, ret = 0;

	cmdq = devm_kzalloc(dev, sizeof(*cmdq), GFP_KERNEL);
	if (!cmdq)
		return -ENOMEM;

	INIT_LIST_HEAD(&cmdq->free_cmdqlist);
	INIT_LIST_HEAD(&cmdq->maintain_list);
	mutex_init(&cmdq->cmdqlist_mutex);

	cmdq->cmdqlist_pool_virt = dma_alloc_attrs(dev,
					CMDQLIST_POOL_SIZE,
					&cmdq->cmdqlist_pool, GFP_KERNEL,
					DMA_ATTR_WRITE_COMBINE);
	if (!cmdq->cmdqlist_pool_virt) {
		DRM_DEV_ERROR(dev, "Failed to allocate dma memory\n");
		ret = -ENOMEM;
		goto err_mutex;
	}

	node = kcalloc(CMDQLIST_NUM, sizeof(*node), GFP_KERNEL);
	if (!node) {
		ret = -ENOMEM;
		goto err_dma;
	}
	cmdq->cmdqlist_node = node;

	for (nr = 0; nr < CMDQLIST_NUM; nr++) {

		node[nr].data =
			cmdq->cmdqlist_pool_virt + nr * CMDQLIST_SIZE;
		node[nr].dma_addr =
			cmdq->cmdqlist_pool + nr * CMDQLIST_SIZE;

		list_add_tail(&node[nr].list, &cmdq->free_cmdqlist);
	}

	*data = cmdq;

	return ret;

err_dma:
	dma_free_attrs(dev, CMDQLIST_POOL_SIZE,
			cmdq->cmdqlist_pool_virt,
			cmdq->cmdqlist_pool, DMA_ATTR_WRITE_COMBINE);
err_mutex:
	mutex_destroy(&cmdq->cmdqlist_mutex);
	return ret;
}

void cmdq_fini_cmdqlist(struct device *dev, struct cmdq_data *cmdq)
{
	if (!cmdq)
		return;

	kfree(cmdq->cmdqlist_node);

	if (cmdq->cmdqlist_pool_virt && cmdq->cmdqlist_pool)
		dma_free_attrs(dev, CMDQLIST_POOL_SIZE,
				cmdq->cmdqlist_pool_virt,
				cmdq->cmdqlist_pool, DMA_ATTR_WRITE_COMBINE);

	mutex_destroy(&cmdq->cmdqlist_mutex);
}
