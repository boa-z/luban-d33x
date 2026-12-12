// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 * Authors:  yiguan.xu <yiguan.xu@artinchip.com>
 */

/* SocketCAN bridge to the RTSS-owned r_mcan0 over "rpmsg-can". */

#include <linux/can/dev.h>
#include <linux/can/error.h>
#include <linux/io.h>
#include <linux/ktime.h>
#include <linux/module.h>
#include <linux/netdevice.h>
#include <linux/net_tstamp.h>
#include <linux/rpmsg.h>
#include <linux/skbuff.h>
#include <linux/workqueue.h>

#include <linux/aic_rpmsg_can.h>

#define AIC_RPMSG_CAN_NAME	"aic_rpmsg_can"

/* M_CAN TSCV capture counter, 16-bit, wraps ~42ms */
#define AIC_MCAN_TSCV_PHYS	0x012C0024UL
#define AIC_MCAN_TSCV_TICK_NS	641U	/* counter runs at ~1.5625MHz */
#define AIC_RPMSG_E2E_BUCKETS	128
#define AIC_RPMSG_E2E_SHIFT	4	/* 16 ticks (~10us) per bucket */

struct aic_rpmsg_can_lat {
	u32 hist[AIC_RPMSG_E2E_BUCKETS];
	u32 ovf;
	u32 min, max, sum;
	u32 count;
	u32 no_ts;		/* frames that arrived without the TS flag */
};

struct aic_rpmsg_can_priv {
	struct can_priv can;
	struct rpmsg_device *rpdev;
	bool opened;
	u32 seq;
	/* rpmsg_send may sleep; defer to workqueue */
	struct sk_buff_head xmit_queue;
	struct work_struct xmit_work;
	int xmit_qlen_max;
	void __iomem *tscv;		/* M_CAN capture counter, or NULL */
	struct aic_rpmsg_can_lat lat;
};

static void rpmsg_can_e2e_add(struct aic_rpmsg_can_lat *l, u32 d)
{
	u32 b = d >> AIC_RPMSG_E2E_SHIFT;

	if (!l->count || d < l->min)
		l->min = d;
	if (d > l->max)
		l->max = d;
	l->count++;
	l->sum += d;

	if (b >= AIC_RPMSG_E2E_BUCKETS)
		l->ovf++;
	else
		l->hist[b]++;
}

/* frame age in M_CAN ticks */
static u32 rpmsg_can_capture_ticks(struct aic_rpmsg_can_priv *priv, u32 ts)
{
	u32 now = 0;

	if (!priv->tscv)
		return 0;

	now = readl(priv->tscv) & 0xffff;
	return (now - ts) & 0xffff;
}

static inline struct aic_rpmsg_can_priv *
rpmsg_can_priv(struct net_device *dev)
{
	return container_of(netdev_priv(dev), struct aic_rpmsg_can_priv, can);
}

/* validated by CAN core */
static const struct can_bittiming_const rpmsg_can_bt_const = {
	.name = AIC_RPMSG_CAN_NAME,
	.tseg1_min = 1, .tseg1_max = 31,
	.tseg2_min = 1, .tseg2_max = 8,
	.sjw_max = 4,
	.brp_min = 1, .brp_max = 256,
	.brp_inc = 1,
};

static const struct can_bittiming_const rpmsg_can_data_bt_const = {
	.name = AIC_RPMSG_CAN_NAME,
	.tseg1_min = 1, .tseg1_max = 31,
	.tseg2_min = 1, .tseg2_max = 8,
	.sjw_max = 4,
	.brp_min = 1, .brp_max = 32,
	.brp_inc = 1,
};

static void rpmsg_can_send_cfg(struct aic_rpmsg_can_priv *priv)
{
	struct rpmsg_can_cfg cfg = {0};
	u32 fd = priv->can.ctrlmode & CAN_CTRLMODE_FD;
	int ret = 0;

	cfg.type = RPMSG_CAN_MSG_CFG;
	cfg.mode = fd ? 1 : 0;
	cfg.seq = priv->seq++;
	cfg.flags = 0;
	if (priv->can.ctrlmode & CAN_CTRLMODE_LOOPBACK)
		cfg.flags |= RPMSG_CAN_CFG_LOOPBACK;
	if (priv->can.ctrlmode & CAN_CTRLMODE_LISTENONLY)
		cfg.flags |= RPMSG_CAN_CFG_LISTEN;
	if (priv->can.ctrlmode & CAN_CTRLMODE_ONE_SHOT)
		cfg.flags |= RPMSG_CAN_CFG_ONESHOT;
	cfg.channel = RPMSG_CAN_CH_RMCAN0;
	cfg.bitrate = priv->can.bittiming.bitrate / 1000;
	cfg.data_bitrate = fd ? (priv->can.data_bittiming.bitrate / 1000) : 0;
	cfg.can_id = 0;
	cfg.can_mask = 0;
	cfg.mtu = fd ? CANFD_MTU : CAN_MTU;
	cfg.__res = 0;

	ret = rpmsg_send(priv->rpdev->ept, &cfg, sizeof(cfg));
	if (ret)
		dev_warn(&priv->rpdev->dev, "cfg send failed: %d\n", ret);
}

/* RX callback */

static void rpmsg_can_consume_frames(struct net_device *net,
				     struct rpmsg_can_msg *msg, int len)
{
	struct aic_rpmsg_can_priv *priv = rpmsg_can_priv(net);
	int off = sizeof(*msg);
	int i = 0;

	for (i = 0; i < msg->count && off < len; i++) {
		struct rpmsg_can_frame *f;
		struct canfd_frame *cf;
		struct sk_buff *skb;
		u32 fsz = 0;

		f = (struct rpmsg_can_frame *)((u8 *)msg + off);
		if (f->len > 64) {
			netdev_err(net, "bad frame len %u\n", f->len);
			break;
		}
		fsz = RPMSG_CAN_FRAME_SIZE(f->len);
		if (off + fsz > len)
			break;

		skb = alloc_canfd_skb(net, &cf);
		if (!skb)
			break;

		if (f->flags & RPMSG_CAN_FLAG_TS) {
			u32 d = rpmsg_can_capture_ticks(priv, (u32)f->timestamp);

			if (d) {
				u64 age_ns = (u64)d * AIC_MCAN_TSCV_TICK_NS;

				rpmsg_can_e2e_add(&priv->lat, d);
				/* hwtstamp = capture ktime */
				skb_hwtstamps(skb)->hwtstamp =
					ns_to_ktime(ktime_get_ns() - age_ns);
			} else {
				priv->lat.no_ts++;
			}
		} else {
			priv->lat.no_ts++;
		}

		cf->can_id = f->can_id & CAN_EFF_MASK;
		cf->len = f->len;
		cf->flags = 0;
		if (f->flags & RPMSG_CAN_FLAG_EXT)
			cf->can_id |= CAN_EFF_FLAG;
		if (f->flags & RPMSG_CAN_FLAG_RTR)
			cf->can_id |= CAN_RTR_FLAG;
		if (f->flags & RPMSG_CAN_FLAG_FDF) {
			cf->flags |= CANFD_FDF;
			if (f->flags & RPMSG_CAN_FLAG_BRS)
				cf->flags |= CANFD_BRS;
			if (f->flags & RPMSG_CAN_FLAG_ESI)
				cf->flags |= CANFD_ESI;
		}
		memcpy(cf->data, f->data, cf->len);

		netif_rx(skb);
		net->stats.rx_packets++;
		net->stats.rx_bytes += cf->len;
		off += fsz;
	}
}

static int rpmsg_can_rx_cb(struct rpmsg_device *rpdev, void *data, int len,
			   void *priv, u32 src)
{
	struct aic_rpmsg_can_priv *p = priv;
	struct net_device *net;
	struct rpmsg_can_msg *msg = data;

	if (!p || !p->opened)
		return 0;

	net = p->can.dev;
	if (!net)
		return 0;

	if (len < 4)
		return 0;

	switch (msg->type) {
	case RPMSG_CAN_MSG_DATA:
		rpmsg_can_consume_frames(net, msg, len);
		break;
	case RPMSG_CAN_MSG_STATUS:
	case RPMSG_CAN_MSG_ACK: {
		struct rpmsg_can_status *st = (struct rpmsg_can_status *)msg;

		/* TODO: reflect BUS-OFF etc. via can_change_state() */
		netdev_dbg(net, "status/ack seq=%u err_state=%u event=%u\n",
			   st->seq, st->err_state, st->event);
		break;
	}
	default:
		break;
	}

	return 0;
}

/* netdev ops */

static int rpmsg_can_do_set_bittiming(struct net_device *dev)
{
	/* values validated by the CAN core; applied via CFG on open */
	return 0;
}

static int rpmsg_can_do_set_mode(struct net_device *dev, enum can_mode mode)
{
	struct aic_rpmsg_can_priv *priv = rpmsg_can_priv(dev);

	switch (mode) {
	case CAN_MODE_START:
		rpmsg_can_send_cfg(priv);
		break;
	case CAN_MODE_STOP:
		break;
	default:
		return -EOPNOTSUPP;
	}

	return 0;
}

static int rpmsg_can_open(struct net_device *dev)
{
	struct aic_rpmsg_can_priv *priv = rpmsg_can_priv(dev);
	int ret = 0;

	ret = open_candev(dev);
	if (ret)
		return ret;

	rpmsg_can_send_cfg(priv);
	priv->opened = true;
	netif_start_queue(dev);
	can_change_state(dev, NULL, CAN_STATE_ERROR_ACTIVE,
			 CAN_STATE_ERROR_ACTIVE);

	return 0;
}

static int rpmsg_can_close(struct net_device *dev)
{
	struct aic_rpmsg_can_priv *priv = rpmsg_can_priv(dev);

	netif_stop_queue(dev);
	priv->opened = false;
	cancel_work_sync(&priv->xmit_work);
	skb_queue_purge(&priv->xmit_queue);
	close_candev(dev);
	priv->can.state = CAN_STATE_STOPPED;

	return 0;
}

/* Append one queued skb to the batch; 0 if it does not fit. */
static int rpmsg_can_pack_frame(u8 *xbuf, u32 *len, struct sk_buff *skb)
{
	struct canfd_frame *cf = (struct canfd_frame *)skb->data;
	u32 fsz = RPMSG_CAN_FRAME_SIZE(cf->len);
	struct rpmsg_can_frame *f;

	if (*len + fsz > RPMSG_CAN_MSG_MAX)
		return 0;

	f = (struct rpmsg_can_frame *)(xbuf + *len);
	f->can_id = cf->can_id & CAN_EFF_MASK;
	f->len = cf->len;
	f->flags = 0;
	if (cf->can_id & CAN_EFF_FLAG)
		f->flags |= RPMSG_CAN_FLAG_EXT;
	if (cf->can_id & CAN_RTR_FLAG)
		f->flags |= RPMSG_CAN_FLAG_RTR;
	if (cf->flags & CANFD_FDF) {
		f->flags |= RPMSG_CAN_FLAG_FDF;
		if (cf->flags & CANFD_BRS)
			f->flags |= RPMSG_CAN_FLAG_BRS;
		if (cf->flags & CANFD_ESI)
			f->flags |= RPMSG_CAN_FLAG_ESI;
	}
	if (!(cf->can_id & CAN_RTR_FLAG))
		memcpy(f->data, cf->data, cf->len);

	*len += fsz;
	return 1;
}

/* batch TX in workqueue; one doorbell per batch */
static void rpmsg_can_xmit_work(struct work_struct *w)
{
	struct aic_rpmsg_can_priv *priv =
		container_of(w, struct aic_rpmsg_can_priv, xmit_work);
	struct net_device *dev = priv->can.dev;
	struct sk_buff *skb;

	while ((skb = skb_dequeue(&priv->xmit_queue)) != NULL) {
		/* worst case: RPMSG_CAN_MSG_MAX bytes of packed frames */
		u8 xbuf[RPMSG_CAN_MSG_MAX];
		struct rpmsg_can_msg *msg = (struct rpmsg_can_msg *)xbuf;
		u32 len = sizeof(*msg);
		u32 bytes = 0;
		u8 count = 0;
		int ret = 0;

		if (!priv->opened) {
			dev->stats.tx_dropped++;
			dev_kfree_skb_any(skb);
			continue;
		}

		memset(xbuf, 0, sizeof(xbuf));
		msg->type = RPMSG_CAN_MSG_DATA;
		msg->flags = 0;
		msg->channel = RPMSG_CAN_CH_RMCAN0;

		for (;;) {
			struct canfd_frame *cf = (struct canfd_frame *)skb->data;

			if (count >= RPMSG_CAN_MAX_BATCH ||
			    !rpmsg_can_pack_frame(xbuf, &len, skb)) {
				/* does not fit: leave for the next message */
				skb_queue_head(&priv->xmit_queue, skb);
				break;
			}

			bytes += cf->len;
			count++;
			dev_kfree_skb_any(skb);

			skb = skb_dequeue(&priv->xmit_queue);
			if (!skb)
				break;
		}

		if (!count)
			break;	/* head frame alone never exceeds the limit */

		msg->count = count;

		ret = rpmsg_send(priv->rpdev->ept, msg, len);
		if (ret) {
			/* vring full / link down: drop, tally */
			dev->stats.tx_dropped += count;
			dev->stats.tx_errors += count;
		} else {
			dev->stats.tx_packets += count;
			dev->stats.tx_bytes += bytes;
		}
	}

	/* backlog drained: let the stack send again */
	if (netif_queue_stopped(dev))
		netif_wake_queue(dev);
}

static netdev_tx_t rpmsg_can_xmit(struct sk_buff *skb, struct net_device *dev)
{
	struct aic_rpmsg_can_priv *priv = rpmsg_can_priv(dev);

	if (can_dropped_invalid_skb(dev, skb))
		return NETDEV_TX_OK;

	if (!priv->opened) {
		dev->stats.tx_dropped++;
		dev_kfree_skb_any(skb);
		return NETDEV_TX_OK;
	}

	skb_queue_tail(&priv->xmit_queue, skb);
	schedule_work(&priv->xmit_work);

	/* stop queue when backlog full */
	if (skb_queue_len(&priv->xmit_queue) >= priv->xmit_qlen_max)
		netif_stop_queue(dev);

	return NETDEV_TX_OK;
}

static const struct ethtool_ops rpmsg_can_ethtool_ops = {
	.get_ts_info = can_ethtool_op_get_ts_info_hwts,
};

static const struct net_device_ops rpmsg_can_netdev_ops = {
	.ndo_open = rpmsg_can_open,
	.ndo_stop = rpmsg_can_close,
	.ndo_start_xmit = rpmsg_can_xmit,
	.ndo_change_mtu = NULL,
	/* lets userspace read back that RX hardware stamps are available */
	.ndo_eth_ioctl = can_eth_ioctl_hwts,
};

/* e2e latency histogram, ticks */
static ssize_t latency_show(struct device *dev,
			    struct device_attribute *attr, char *buf)
{
	struct net_device *net = to_net_dev(dev);
	struct aic_rpmsg_can_lat *l = &rpmsg_can_priv(net)->lat;
	size_t used = 0;
	u32 acc = 0, p50 = 0, p90 = 0, p99 = 0;
	int i = 0, first = -1, last = -1;
	u32 unit = 1U << AIC_RPMSG_E2E_SHIFT;
	u8 got50 = 0, got90 = 0, got99 = 0;

	if (!l->count) {
		used += scnprintf(buf + used, PAGE_SIZE - used,
				  "e2e: no samples (no_ts=%u)\n", l->no_ts);
		return used;
	}

	used += scnprintf(buf + used, PAGE_SIZE - used,
			  "e2e: n=%u min=%utick avg=%utick max=%utick ovf=%u no_ts=%u\n",
			  l->count, l->min, l->sum / l->count, l->max,
			  l->ovf, l->no_ts);

	for (i = 0; i < AIC_RPMSG_E2E_BUCKETS; i++) {
		if (l->hist[i]) {
			if (first < 0)
				first = i;
			last = i;
		}
	}
	/* bucket upper bound */
	for (i = first; i <= last && used < PAGE_SIZE - 32; i++)
		used += scnprintf(buf + used, PAGE_SIZE - used, "  [%utick] %u\n",
				  ((u32)i + 1) * unit, l->hist[i]);

	/* bucket 0 is valid */
	for (i = 0; i < AIC_RPMSG_E2E_BUCKETS; i++) {
		acc += l->hist[i];
		if (!got50 && acc >= l->count * 50 / 100) {
			p50 = i;
			got50 = 1;
		}
		if (!got90 && acc >= l->count * 90 / 100) {
			p90 = i;
			got90 = 1;
		}
		if (!got99 && acc >= l->count * 99 / 100) {
			p99 = i;
			got99 = 1;
		}
	}
	used += scnprintf(buf + used, PAGE_SIZE - used,
			  "e2e: p50<=%utick p90<=%utick p99<=%utick tick_ns=%u\n",
			  (p50 + 1) * unit, (p90 + 1) * unit, (p99 + 1) * unit,
			  AIC_MCAN_TSCV_TICK_NS);

	return used;
}

static ssize_t latency_store(struct device *dev,
			     struct device_attribute *attr,
			     const char *buf, size_t count)
{
	struct net_device *net = to_net_dev(dev);

	memset(&rpmsg_can_priv(net)->lat, 0, sizeof(struct aic_rpmsg_can_lat));
	return count;
}
static DEVICE_ATTR_RW(latency);

/* snapshot counter and ktime */
static ssize_t tscv_show(struct device *dev,
			 struct device_attribute *attr, char *buf)
{
	struct aic_rpmsg_can_priv *priv = rpmsg_can_priv(to_net_dev(dev));
	u64 t0 = 0, t1 = 0;
	u32 v = 0;

	if (!priv->tscv)
		return scnprintf(buf, PAGE_SIZE, "tscv: unavailable\n");

	t0 = ktime_get_ns();
	v = readl(priv->tscv) & 0xffff;
	t1 = ktime_get_ns();

	return scnprintf(buf, PAGE_SIZE,
			 "tscv: v=%u t0_ns=%llu t1_ns=%llu tick_ns=%u\n",
			 v, t0, t1, AIC_MCAN_TSCV_TICK_NS);
}
static DEVICE_ATTR_RO(tscv);

static struct attribute *rpmsg_can_attrs[] = {
	&dev_attr_latency.attr,
	&dev_attr_tscv.attr,
	NULL,
};

static const struct attribute_group rpmsg_can_attr_group = {
	.attrs = rpmsg_can_attrs,
};

/* ---- rpmsg driver ---- */

static int rpmsg_can_probe(struct rpmsg_device *rpdev)
{
	struct aic_rpmsg_can_priv *priv;
	struct net_device *net;
	int ret = 0;

	net = alloc_candev(sizeof(*priv), 1);
	if (!net)
		return -ENOMEM;

	priv = netdev_priv(net);
	priv->rpdev = rpdev;

	net->netdev_ops = &rpmsg_can_netdev_ops;
	net->flags |= IFF_ECHO;	/* SocketCAN echo handling */
	/* RX frames carry the RTSS hardware capture as hwtstamp */
	net->ethtool_ops = &rpmsg_can_ethtool_ops;

	priv->can.dev = net;
	priv->can.bittiming_const = &rpmsg_can_bt_const;
	priv->can.data_bittiming_const = &rpmsg_can_data_bt_const;
	priv->can.ctrlmode_supported = CAN_CTRLMODE_FD |
				       CAN_CTRLMODE_LOOPBACK |
				       CAN_CTRLMODE_LISTENONLY |
				       CAN_CTRLMODE_ONE_SHOT;
	priv->can.do_set_bittiming = rpmsg_can_do_set_bittiming;
	priv->can.do_set_mode = rpmsg_can_do_set_mode;
	/* CAN core validates bitrate; RTSS applies it */
	priv->can.clock.freq = 400 * 1000 * 1000;
	priv->can.state = CAN_STATE_STOPPED;

	ret = register_candev(net);
	if (ret) {
		netdev_err(net, "failed to register candev: %d\n", ret);
		goto err_free;
	}

	ret = sysfs_create_group(&net->dev.kobj, &rpmsg_can_attr_group);
	if (ret) {
		netdev_warn(net, "cannot create latency attribute: %d\n", ret);
		/* not fatal: the bridge works without the histogram */
	}

	rpdev->ept->priv = priv;

	skb_queue_head_init(&priv->xmit_queue);
	priv->xmit_qlen_max = 32;
	INIT_WORK(&priv->xmit_work, rpmsg_can_xmit_work);

	/* optional TSCV mapping */
	priv->tscv = ioremap(AIC_MCAN_TSCV_PHYS, 4);
	if (!priv->tscv)
		netdev_warn(net, "cannot map M_CAN TSCV, no e2e latency\n");

	/* RX installed by rpmsg callback */
	dev_info(&rpdev->dev, "%s: /dev/vcan can0 ready\n",
		 AIC_RPMSG_CAN_NAME);

	return 0;

err_free:
	free_candev(net);
	return ret;
}

static void rpmsg_can_remove(struct rpmsg_device *rpdev)
{
	struct net_device *net;
	struct aic_rpmsg_can_priv *priv;

	priv = rpdev->ept->priv;
	if (!priv)
		return;
	net = priv->can.dev;

	cancel_work_sync(&priv->xmit_work);
	skb_queue_purge(&priv->xmit_queue);
	if (priv->tscv)
		iounmap(priv->tscv);
	sysfs_remove_group(&net->dev.kobj, &rpmsg_can_attr_group);
	unregister_candev(net);
	free_candev(net);
	rpdev->ept->priv = NULL;
}

static const struct rpmsg_device_id rpmsg_can_id_table[] = {
	{ .name = RPMSG_CAN_NAME },
	{ },
};

static struct rpmsg_driver rpmsg_can_driver = {
	.drv = {
		.name = AIC_RPMSG_CAN_NAME,
	},
	.id_table = rpmsg_can_id_table,
	.probe = rpmsg_can_probe,
	.remove = rpmsg_can_remove,
	.callback = rpmsg_can_rx_cb,
};

module_rpmsg_driver(rpmsg_can_driver);

MODULE_AUTHOR("ArtInChip <linux@artinchip.com>");
MODULE_DESCRIPTION("ArtInChip rpmsg-can SocketCAN bridge");
MODULE_LICENSE("GPL");
