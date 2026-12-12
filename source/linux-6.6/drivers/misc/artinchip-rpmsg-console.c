// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 * Authors:  yiguan.xu <yiguan.xu@artinchip.com>
 */

/*
 * Console bridge to the rtss core over the "rpmsg-console" channel.
 *
 * The production board exposes a single serial port, wired to the AP. The
 * rtss has no port of its own, so its console is forwarded here and
 * re-emitted through printk, which puts both cores on the same ttyS2.
 * Ordering then falls out of printk's own console_lock: while the AP is
 * printing, rtss lines queue behind it rather than interleaving into it.
 *
 * The reverse direction carries keystrokes *into* the rtss shell without
 * taking over ttyS2 -- /dev/rsh is driven by the rsh tool, which the AP's
 * own login shell spawns like any other program. The AP console is never
 * hijacked.
 *
 * Protocol: a bare byte stream in both directions, matching what the
 * upstream rpmsg_tty convention would use.
 */

#include <linux/fs.h>
#include <linux/ioctl.h>
#include <linux/jiffies.h>
#include <linux/kfifo.h>
#include <linux/kthread.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/printk.h>
#include <linux/rpmsg.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <linux/wait.h>

#define AIC_RSH_DRV_NAME	"aic_rpmsg_console"
#define AIC_RSH_SERVICE		"rpmsg-console"
#define AIC_RSH_DEVICE		"rsh"

/*
 * Must stay identical to RSH_HELLO_MAGIC in the rtss rsh_service.h.
 *
 * The rtss needs a destination endpoint address before it can send anything,
 * and the AP only allocates one when it creates its half of the channel --
 * which happens after the rtss announced, so the rtss cannot know it in
 * advance. Sending this from probe() is what hands it over: the marker is
 * stripped on the rtss side and anything else would be taken for a
 * keystroke and fed to the shell.
 */
static const char aic_rsh_hello[] = "\x00rsh\x01";

/*
 * Inbound queue. Holds a burst while the printk thread is busy.
 *
 * Sized against the drain rate, not the message rate: printk is bounded by
 * the serial port (~11.5KB/s at 115200), while the rtss produces output at
 * memory speed. An 8KB queue holds well under a second of that, so any
 * burst longer than a screenful overflowed and was dropped -- measured 9434
 * bytes lost on a 2000-line run that the 1000-line run survived. 128KB
 * absorbs ~11 seconds of serial output, which covers anything short of a
 * deliberate flood.
 *
 * Allocation falls back to smaller sizes (see aic_rsh_fifo_alloc): this is
 * an order-5 contiguous allocation and can fail on a fragmented system,
 * where a smaller queue is much better than no console at all.
 */
#define AIC_RSH_FIFO_SIZE	(128 * 1024)
#define AIC_RSH_FIFO_MIN	8192

/* Interactive passthrough queue: only live keystrokes and replies. */
#define AIC_RSH_RAW_FIFO_SIZE	(32 * 1024)

/*
 * Longest line held across reads. RT_CONSOLEBUF_SIZE on the rtss is 128, so
 * a whole log line always arrives in one rpmsg message; this only has to
 * cope with a message that got split by the queue.
 */
#define AIC_RSH_LINE_SIZE	640

/*
 * Rate limiting, with a burst allowance.
 *
 * A flat minimum interval between lines reads like the right shape but
 * drops most of a command's reply: the rtss shell emits a whole response
 * in microseconds (canstat is nine lines), so at one line per interval only
 * the first survives -- measured 796 of 986 bytes lost that way. A token
 * bucket instead lets a burst through and throttles only a sustained
 * flood, which is the case that actually threatens the AP console.
 *
 * The bucket is sized so that a whole command's output always fits: the
 * rtss prints a reply in one burst, and dropping part of it is exactly the
 * failure this is supposed to prevent (measured: with a 256-token bucket,
 * a three-phase stress run lost 5474 bytes). 4096 lines covers any reply
 * anyone would run interactively.
 *
 * The refill rate only has to catch a runaway flood, so it sits below what
 * the serial port can carry -- at 115200 a 60-byte line takes ~5ms, i.e.
 * ~190 lines/s, and 2ms/line (~500/s) is looser than that on purpose. A
 * sustained flood is therefore bounded by the port and by the receive
 * queue filling up (rx_dropped), not by this bucket.
 */
#define AIC_RSH_BURST_TOKENS	4096
#define AIC_RSH_REFILL_MS	2

/* Cap on a single /dev/rsh write; the payload limit is 496. */
#define AIC_RSH_TX_MAX		496

/*
 * /dev/rsh ioctls. RSH_IOC_SET_RAW must match the definition in the rsh
 * tool (source/artinchip/rpmsg_rsh/rsh.c); the numeric value is part of the
 * kernel/userspace contract and cannot be changed by recompiling one side.
 */
#define RSH_IOC_MAGIC		'r'
#define RSH_IOC_SET_RAW		_IOW(RSH_IOC_MAGIC, 1, int)

/* Upper bound on one /dev/rsh read. */
#define AIC_RSH_RX_MAX		512

struct aic_rsh {
	struct rpmsg_device	*rpdev;
	struct miscdevice	misc;
	struct task_struct	*thread;
	struct wait_queue_head	wait;
	struct mutex		tx_lock;	/* one write() at a time */
	struct kfifo		fifo;

	bool			stop;
	bool			enabled;	/* forward to printk */

	/*
	 * Passthrough mode, used while an interactive rsh session is open.
	 *
	 * Console output normally goes through printk, which is what makes
	 * both cores share one terminal -- but printk stamps a timestamp at
	 * the start of every line and buffers anything that does not end in
	 * '\n'. A live shell prompt does exactly that, so in log mode the
	 * prompt sits in the kernel buffer until the next line pushes it
	 * out, and each fragment arrives wearing a "[  471.474736] " tag.
	 * Typing then produces a stream no cursor can follow.
	 *
	 * In raw mode the bytes go to a second queue that /dev/rsh readers
	 * drain verbatim, so a terminal gets the stream the rtss actually
	 * wrote. Logs still reach printk when nobody is in a session.
	 */
	bool			raw;
	struct kfifo		raw_fifo;
	struct wait_queue_head	raw_wait;
	unsigned int		fifo_size;	/* bytes actually allocated */
	unsigned int		raw_fifo_size;

	char			line[AIC_RSH_LINE_SIZE];
	size_t			linelen;

	int			tokens;
	unsigned long		last_refill;

	/*
	 * counts are only ever bumped from the rpmsg callback (one thread)
	 * and from write(), so plain u32 is enough; readers may tear.
	 */
	u32			rx_bytes;
	u32			rx_dropped;
	u32			rx_ratelimited;
	u32			raw_bytes;
	u32			tx_bytes;
	u32			tx_failed;
};

static struct aic_rsh *g_rsh;

/*
 * Allocate the largest queue that fits, halving until one succeeds. Large
 * kfifo allocations want contiguous pages and can fail on a fragmented
 * system; losing capacity is acceptable, losing the console is not.
 * Returns the size actually allocated, or 0 on failure.
 */
static unsigned int aic_rsh_fifo_alloc(struct kfifo *f, unsigned int want)
{
	unsigned int sz;

	for (sz = want; sz >= AIC_RSH_FIFO_MIN; sz >>= 1) {
		if (!kfifo_alloc(f, sz, GFP_KERNEL))
			return sz;
	}

	return 0;
}

/* ---------------- printk side ---------------- */

/*
 * Token bucket: refill one token per interval, up to the burst ceiling.
 * Returns true when the line may be printed.
 */
static bool aic_rsh_allow(struct aic_rsh *st)
{
	unsigned long now = jiffies;
	unsigned long elapsed = now - st->last_refill;
	unsigned long ticks = msecs_to_jiffies(AIC_RSH_REFILL_MS);

	if (ticks && elapsed >= ticks) {
		unsigned long add = elapsed / ticks;

		st->last_refill = now;
		st->tokens = min_t(int, AIC_RSH_BURST_TOKENS,
				   st->tokens + (int)add);
	}

	if (st->tokens <= 0)
		return false;

	st->tokens--;
	return true;
}

static void aic_rsh_emit(struct aic_rsh *st, const char *s, size_t len)
{
	if (!st->enabled) {
		st->rx_ratelimited += len;
		return;
	}

	if (!aic_rsh_allow(st)) {
		st->rx_ratelimited += len;
		return;
	}

	/*
	 * "%.*s" and not "%s": rpmsg payloads are not NUL-terminated
	 * (rpmsg_lite only guarantees size <= 496), and the buffer holds
	 * whatever the rtss logged -- passing it as a format string would
	 * turn a stray '%' in a log line into a kernel format-string bug.
	 */
	pr_info("%.*s", (int)len, s);
}

static int aic_rsh_thread(void *arg)
{
	struct aic_rsh *st = arg;

	while (!kthread_should_stop()) {
		unsigned int n, space;
		char *nl;

		wait_event_interruptible(st->wait,
					 st->stop ||
					 !kfifo_is_empty(&st->fifo));

		if (st->stop || kthread_should_stop())
			break;

		/*
		 * Passthrough drains straight into the reader's queue: no line
		 * assembly and no printk prefix. A terminal needs the byte
		 * stream the rtss actually wrote, prompt fragments and all.
		 */
		if (st->raw) {
			char tmp[AIC_RSH_RX_MAX];
			unsigned int got;

			while ((got = kfifo_out(&st->fifo, tmp, sizeof(tmp)))) {
				kfifo_in(&st->raw_fifo, tmp, got);
				st->raw_bytes += got;
			}
			st->linelen = 0;
			wake_up_interruptible(&st->raw_wait);
			continue;
		}

		space = sizeof(st->line) - st->linelen - 1;
		if (space) {
			n = kfifo_out(&st->fifo, st->line + st->linelen, space);
			st->linelen += n;
		}
		st->line[st->linelen] = '\0';

		/*
		 * Emit whole lines only. The kernel prints its timestamp
		 * prefix at the start of a line (it tracks whether the last
		 * thing written ended in '\n'), so handing it partial lines
		 * would push a prefix into the middle of the rtss's output.
		 */
		while ((nl = memchr(st->line, '\n', st->linelen))) {
			size_t len = nl - st->line + 1;

			aic_rsh_emit(st, st->line, len);
			st->linelen -= len;
			memmove(st->line, nl + 1, st->linelen);
			st->line[st->linelen] = '\0';
		}

		/*
		 * A line longer than the buffer cannot be lined up; flush it
		 * rather than stalling the queue behind it.
		 */
		if (st->linelen == sizeof(st->line) - 1) {
			aic_rsh_emit(st, st->line, st->linelen);
			st->linelen = 0;
			st->line[0] = '\0';
		}
	}

	return 0;
}

/* ---------------- rpmsg side ---------------- */

static int aic_rsh_cb(struct rpmsg_device *rpdev, void *data, int len,
		      void *priv, u32 src)
{
	struct aic_rsh *st = priv;
	unsigned int n;

	if (!st || len <= 0)
		return 0;

	/*
	 * HARD INTERRUPT CONTEXT -- do not printk here.
	 *
	 * The chain is aic_mbox_isr (a plain devm_request_irq handler, not
	 * threaded) -> mbox_chan_received_data -> rproc_vq_interrupt ->
	 * vring_interrupt -> rpmsg_recv_done -> this callback. printk()
	 * from an interrupt calls console_trylock_spinning() and flushes the
	 * line to ttyS2 synchronously: a full 496-byte chunk is ~43ms at
	 * 115200, all of it with the vring starved, which costs messages.
	 * Queue and wake; the thread does the printing.
	 */
	n = kfifo_in(&st->fifo, data, len);
	st->rx_bytes += n;
	if (n < (unsigned int)len) {
		/*
		 * Queue full: drop the tail rather than stall the vring --
		 * the buffer has to go back to the rtss promptly.
		 */
		st->rx_dropped += len - n;
	}

	wake_up_interruptible(&st->wait);

	return 0;
}

/* ---------------- /dev/rsh ---------------- */

static int aic_rsh_open(struct inode *inode, struct file *filp)
{
	filp->private_data = g_rsh;
	return 0;
}

/*
 * Closing the descriptor ends the session, whatever ended it -- an explicit
 * exit, Ctrl-C, or the process being killed. Without this, a session that
 * died without calling the ioctl would leave the console in raw mode and
 * the rtss log would silently stop reaching printk.
 *
 * /dev/rsh is a single-session device by design; a second process closing
 * its (log-mode) descriptor would also end an interactive session. That is
 * deliberate: mixing a live session with one-shot commands has no sane
 * interleaving anyway.
 */
static int aic_rsh_release(struct inode *inode, struct file *filp)
{
	struct aic_rsh *st = filp->private_data;

	if (st && st->raw) {
		st->raw = false;
		wake_up_interruptible(&st->raw_wait);
		wake_up_interruptible(&st->wait);
	}

	return 0;
}

static ssize_t aic_rsh_write(struct file *filp, const char __user *ubuf,
			     size_t len, loff_t *off)
{
	struct aic_rsh *st = filp->private_data;
	char *kbuf;
	int ret;

	if (!st || !st->rpdev)
		return -ENODEV;
	if (!len)
		return 0;
	if (len > AIC_RSH_TX_MAX)
		len = AIC_RSH_TX_MAX;

	kbuf = kmalloc(len, GFP_KERNEL);
	if (!kbuf)
		return -ENOMEM;
	if (copy_from_user(kbuf, ubuf, len)) {
		kfree(kbuf);
		return -EFAULT;
	}

	/*
	 * trysend, never send. rpmsg_send() waits up to 15 seconds for a
	 * transmit buffer (wait_event_interruptible_timeout(..., 15000) in
	 * rpmsg_send_offchannel_raw) when the rtss has not returned one;
	 * for a command-line tool, returning -EAGAIN so the caller can
	 * retry beats hanging the shell for 15s.
	 *
	 * Serialised so two rsh instances cannot interleave halves of a
	 * line into the rtss's input.
	 */
	mutex_lock(&st->tx_lock);
	ret = rpmsg_trysend(st->rpdev->ept, kbuf, len);
	mutex_unlock(&st->tx_lock);
	kfree(kbuf);

	if (ret) {
		st->tx_failed++;
		return ret == -ENOMEM ? -EAGAIN : ret;
	}

	st->tx_bytes += len;

	return len;
}

/*
 * Read side of an interactive session. Only useful in raw mode; in log mode
 * the rtss output goes to printk and this returns 0 immediately, so a
 * stray reader cannot steal console output from the log.
 */
static ssize_t aic_rsh_read(struct file *filp, char __user *ubuf,
			    size_t len, loff_t *off)
{
	struct aic_rsh *st = filp->private_data;
	char *kbuf;
	unsigned int n;

	if (!st || !st->rpdev)
		return -ENODEV;
	if (!len)
		return 0;
	if (len > AIC_RSH_RX_MAX)
		len = AIC_RSH_RX_MAX;

	kbuf = kmalloc(len, GFP_KERNEL);
	if (!kbuf)
		return -ENOMEM;

	/*
	 * Block rather than spin: an interactive reader sits here between
	 * keystrokes, and there is nothing to poll for.
	 */
	while (kfifo_is_empty(&st->raw_fifo)) {
		if (!st->raw) {
			/* Session was closed underneath us. */
			kfree(kbuf);
			return 0;
		}
		if (filp->f_flags & O_NONBLOCK) {
			kfree(kbuf);
			return -EAGAIN;
		}
		if (wait_event_interruptible(st->raw_wait,
					     !kfifo_is_empty(&st->raw_fifo) ||
					     !st->raw)) {
			kfree(kbuf);
			return -ERESTARTSYS;
		}
	}

	n = kfifo_out(&st->raw_fifo, kbuf, len);
	if (copy_to_user(ubuf, kbuf, n)) {
		kfree(kbuf);
		return -EFAULT;
	}
	kfree(kbuf);

	return n;
}

/*
 * Without this, vfs_poll() falls back to DEFAULT_POLLMASK -- "always
 * readable" -- for any file whose f_op has no .poll. An interactive reader
 * that polls this descriptor would then take the readable branch every
 * time, call read(), and block there forever with the terminal unattended.
 * That is exactly how a session became impossible to leave.
 */
static __poll_t aic_rsh_poll(struct file *filp, poll_table *wait)
{
	struct aic_rsh *st = filp->private_data;
	__poll_t mask = 0;

	if (!st)
		return EPOLLERR;

	poll_wait(filp, &st->raw_wait, wait);

	if (!kfifo_is_empty(&st->raw_fifo))
		mask |= EPOLLIN | EPOLLRDNORM;

	/*
	 * A reader blocked in raw mode has to come back if the session ends
	 * underneath it, or it waits for output that will never arrive.
	 */
	if (!st->raw)
		mask |= EPOLLHUP;

	return mask;
}

static long aic_rsh_ioctl(struct file *filp, unsigned int cmd,
			  unsigned long arg)
{
	struct aic_rsh *st = filp->private_data;
	int v;

	if (!st)
		return -ENODEV;

	switch (cmd) {
	case RSH_IOC_SET_RAW:
		if (get_user(v, (int __user *)arg))
			return -EFAULT;

		st->raw = !!v;

		if (st->raw) {
			/*
			 * Opening a session: whatever the log pipeline had
			 * half-assembled would surface as a stray fragment
			 * in the middle of the interactive stream.
			 */
			st->linelen = 0;
			kfifo_reset(&st->raw_fifo);
		}

		/* Either direction can be blocked on a state change. */
		wake_up_interruptible(&st->raw_wait);
		wake_up_interruptible(&st->wait);
		return 0;
	}

	return -ENOTTY;
}

static const struct file_operations aic_rsh_fops = {
	.owner		= THIS_MODULE,
	.open		= aic_rsh_open,
	.release	= aic_rsh_release,
	.poll		= aic_rsh_poll,
	.read		= aic_rsh_read,
	.write		= aic_rsh_write,
	.unlocked_ioctl	= aic_rsh_ioctl,
	.llseek		= no_llseek,
};

/* ---------------- sysfs ---------------- */

static ssize_t enabled_show(struct device *dev, struct device_attribute *attr,
			    char *buf)
{
	struct aic_rsh *st = g_rsh;

	return sysfs_emit(buf, "%d\n", st ? (int)st->enabled : 0);
}

static ssize_t enabled_store(struct device *dev, struct device_attribute *attr,
			     const char *buf, size_t count)
{
	struct aic_rsh *st = g_rsh;
	bool v;

	if (!st)
		return -ENODEV;
	if (kstrtobool(buf, &v))
		return -EINVAL;

	st->enabled = v;

	return count;
}
static DEVICE_ATTR_RW(enabled);

static ssize_t stats_show(struct device *dev, struct device_attribute *attr,
			  char *buf)
{
	struct aic_rsh *st = g_rsh;

	if (!st)
		return -ENODEV;

	return sysfs_emit(buf,
			  "rx_bytes=%u rx_dropped=%u rx_ratelimited=%u raw_bytes=%u\n"
			  "tx_bytes=%u tx_failed=%u pending=%u mode=%s\n"
			  "rxq_size=%u rxq_len=%u\n",
			  st->rx_bytes, st->rx_dropped, st->rx_ratelimited,
			  st->raw_bytes, st->tx_bytes, st->tx_failed,
			  kfifo_len(&st->fifo),
			  st->raw ? "raw" : "log",
			  st->fifo_size, kfifo_len(&st->fifo));
}
static DEVICE_ATTR_RO(stats);

static struct attribute *aic_rsh_attrs[] = {
	&dev_attr_enabled.attr,
	&dev_attr_stats.attr,
	NULL,
};
ATTRIBUTE_GROUPS(aic_rsh);

/* ---------------- rpmsg driver ---------------- */

static int aic_rsh_probe(struct rpmsg_device *rpdev)
{
	struct aic_rsh *st;
	int ret;

	st = kzalloc(sizeof(*st), GFP_KERNEL);
	if (!st)
		return -ENOMEM;

	st->rpdev = rpdev;
	st->enabled = true;
	st->tokens = AIC_RSH_BURST_TOKENS;
	st->last_refill = jiffies;
	init_waitqueue_head(&st->wait);
	init_waitqueue_head(&st->raw_wait);
	mutex_init(&st->tx_lock);

	st->fifo_size = aic_rsh_fifo_alloc(&st->fifo, AIC_RSH_FIFO_SIZE);
	if (!st->fifo_size) {
		ret = -ENOMEM;
		goto err_free;
	}

	st->raw_fifo_size = aic_rsh_fifo_alloc(&st->raw_fifo,
					       AIC_RSH_RAW_FIFO_SIZE);
	if (!st->raw_fifo_size) {
		ret = -ENOMEM;
		goto err_fifo;	/* kfifo_free() tolerates the NULL one */
	}

	st->thread = kthread_run(aic_rsh_thread, st, "aic_rsh");
	if (IS_ERR(st->thread)) {
		ret = PTR_ERR(st->thread);
		goto err_fifo;
	}

	st->misc.minor = MISC_DYNAMIC_MINOR;
	st->misc.name = AIC_RSH_DEVICE;
	st->misc.fops = &aic_rsh_fops;
	/*
	 * 0600: /dev/rsh is a channel to the rtss shell, and that shell can
	 * reboot the core and write flash. Opening it is equivalent to
	 * sitting at the rtss console.
	 */
	st->misc.mode = 0600;
	st->misc.parent = &rpdev->dev;

	rpdev->ept->priv = st;
	g_rsh = st;

	ret = misc_register(&st->misc);
	if (ret) {
		dev_err(&rpdev->dev, "misc_register failed: %d\n", ret);
		goto err_thread;
	}

	if (sysfs_create_groups(&st->misc.this_device->kobj, aic_rsh_groups))
		dev_warn(&rpdev->dev, "cannot create sysfs attributes\n");

	/*
	 * Hand the rtss the endpoint address it needs before it can send
	 * anything. Until this lands it holds its console queue back.
	 */
	ret = rpmsg_send(rpdev->ept, (void *)aic_rsh_hello,
			 sizeof(aic_rsh_hello) - 1);
	if (ret)
		dev_warn(&rpdev->dev, "hello not delivered: %d\n", ret);

	dev_info(&rpdev->dev, "%s: /dev/%s ready (rx queue %uKB)\n",
		 AIC_RSH_DRV_NAME, AIC_RSH_DEVICE, st->fifo_size / 1024);

	return 0;

err_thread:
	g_rsh = NULL;
	rpdev->ept->priv = NULL;
	kthread_stop(st->thread);
err_fifo:
	kfifo_free(&st->raw_fifo);
	kfifo_free(&st->fifo);
err_free:
	kfree(st);
	return ret;
}

static void aic_rsh_remove(struct rpmsg_device *rpdev)
{
	struct aic_rsh *st = rpdev->ept->priv;

	if (!st)
		return;

	rpdev->ept->priv = NULL;
	g_rsh = NULL;

	sysfs_remove_groups(&st->misc.this_device->kobj, aic_rsh_groups);
	misc_deregister(&st->misc);

	st->stop = true;
	wake_up_interruptible(&st->wait);
	kthread_stop(st->thread);

	kfifo_free(&st->raw_fifo);
	kfifo_free(&st->fifo);
	kfree(st);
}

static const struct rpmsg_device_id aic_rsh_id_table[] = {
	{ .name = AIC_RSH_SERVICE },
	{ },
};

static struct rpmsg_driver aic_rsh_driver = {
	.drv = {
		.name = AIC_RSH_DRV_NAME,
	},
	.id_table = aic_rsh_id_table,
	.probe = aic_rsh_probe,
	.remove = aic_rsh_remove,
	.callback = aic_rsh_cb,
};

module_rpmsg_driver(aic_rsh_driver);

MODULE_AUTHOR("ArtInChip <linux@artinchip.com>");
MODULE_DESCRIPTION("ArtInChip rpmsg-console bridge and /dev/rsh");
MODULE_LICENSE("GPL");
