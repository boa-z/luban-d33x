/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Copyright (C) 2024-2026 ArtInChip Technology Co., Ltd.
 * Authors:  Huahui <huahui.mai@artinchip.com>
 */

#ifndef _ARTINCHIP_CMDQ_HELPER_H_
#define _ARTINCHIP_CMDQ_HELPER_H_

#define CMDQLIST_SIZE		(PAGE_SIZE / 4)
#define CMDQLIST_NUM		64
#define CMDQLIST_POOL_SIZE	(CMDQLIST_SIZE * CMDQLIST_NUM)
#define CMDQLIST_DATA_NUM	(CMDQLIST_SIZE / sizeof(u32) - 4)

#define CMDQ_NODE_MAINTAIN	BIT(0)

struct cmdqlist_node {
	dma_addr_t		dma_addr;
	unsigned int		*data;

	unsigned int		len;
	unsigned int		reg_base;
	unsigned int		enable;
	unsigned int		flags;

	struct list_head	list;
};

struct cmdq_client {
	struct list_head	runqueue;

	struct cmdqlist_node	*head;
	unsigned int		len;
};

struct cmdq_data {
	struct list_head	free_cmdqlist;
	struct list_head	maintain_list;
	dma_addr_t		cmdqlist_pool;
	void			*cmdqlist_pool_virt;
	struct mutex		cmdqlist_mutex;
	struct cmdq_client	*client;
	struct cmdqlist_node    *cmdqlist_node;
};

u32 cmdq_node_read(struct cmdqlist_node *node, u32 reg);

void cmdq_node_write(struct cmdqlist_node *node, u32 reg, u32 value);

u32 cmdq_node_rd_bits(struct cmdqlist_node *node, u32 reg, u32 mask, u32 shift);

u32 cmdq_node_rd_bit(struct cmdqlist_node *node, u32 reg, u32 mask, u32 shift);

void cmdq_node_clr_bits(struct cmdqlist_node *node, u32 reg, u32 clr_mask);

void cmdq_node_clr_bit(struct cmdqlist_node *node, u32 reg, u32 clr_mask);

void cmdq_node_set_bit(struct cmdqlist_node *node, u32 reg, u32 set);

void cmdq_node_set_bits(struct cmdqlist_node *node, u32 reg, u32 clr_mask, u32 set);

int cmdq_init_cmdqlist(struct device *dev, struct cmdq_data **data);
void cmdq_fini_cmdqlist(struct device *dev, struct cmdq_data *cmdq);

struct cmdqlist_node *cmdq_get_freelist(struct cmdq_data *cmdq);
void cmdq_put_freelist(struct cmdqlist_node *node, struct cmdq_data *cmdq);

struct cmdq_client *cmdq_request_client(struct cmdq_data *cmdq);

struct cmdq_client *cmdq_client_create(struct cmdq_data *cmdq);
void cmdq_client_destroy(struct cmdq_data *cmdq, struct cmdq_client *client);

void cmdq_add_node(struct cmdq_client *client, struct cmdqlist_node *node);

#endif /* _ARTINCHIP_CMDQ_HELPER_H_ */

