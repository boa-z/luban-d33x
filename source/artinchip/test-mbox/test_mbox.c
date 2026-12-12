/*
 * Copyright (C) 2020-2024 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Matteo <duanmt@artinchip.com>
 */

#include <sys/time.h>
#include <pthread.h>
#include <errno.h>
#include <semaphore.h>
#include <linux/rpmsg_aic.h>

#include <artinchip/sample_base.h>

/* Global macro and variables */

#define MSG_CNT_DEFAULT	10
#define MSG_MAX_LEN	512

static const char sopts[] = "d:c:l:i:ah";
static const struct option lopts[] = {
	{"device",	  required_argument, NULL, 'd'},
	{"count",	  required_argument, NULL, 'c'},
	{"length",	  required_argument, NULL, 'l'},
	{"interval",	  required_argument, NULL, 'i'},
	{"ack",			no_argument, NULL, 'a'},
	{"usage",		no_argument, NULL, 'h'},
	{0, 0, 0, 0}
};

static int g_msg_fd = -1;
static char g_dev_name[32] = "";
static char g_send_buf[MSG_MAX_LEN] = "";
static char g_recv_buf[MSG_MAX_LEN] = "";
static sem_t g_session_sem = {0};

/* Functions */

void usage(char *program)
{
	printf("Usage: %s [options]: \n", program);
	printf("\t -d, --device\t\tthe device node of MBox device\n");
	printf("\t -c, --count\t\tthe number of msg, 10 as default\n");
	printf("\t -l, --length\t\tthe length of msg, 28 as default\n");
	printf("\t -i, --interval\t\tthe time interval of msg, 1000 ms as default\n");
	printf("\t -a, --ack\t\twait the ACK msg of slave\n");
	printf("\t -h, --usage \n");
	printf("\n");
	printf("Example: %s -d /dev/rpmsg0 -c 3\n", program);
}

/* Open a device file to be needed. */
int device_open(char *_fname, int _flag)
{
	s32 fd = -1;

	fd = open(_fname, _flag);
	if (fd < 0) {
		ERR("Failed to open %s errno: %d[%s]\n",
		    _fname, errno, strerror(errno));
		exit(0);
	}
	return fd;
}

static void *recv_msg_thread(void *arg)
{
	int cnt = 0, ret = 0, msg_cnt = *(int *)arg;
	struct aic_rpmsg *msg = (struct aic_rpmsg *)g_recv_buf;

	while (cnt < msg_cnt && g_msg_fd > 0) {
		memset(msg, 0, MSG_MAX_LEN);
		ret = read(g_msg_fd, msg, MSG_MAX_LEN);
		if (ret < 0) {
			ERR("Failed to read msg!\n");
			return NULL;
		}
		sem_post(&g_session_sem);
		g_recv_buf[msg->len * 4 + 4] = 0;
		if (cnt && (cnt % 1000 == 0))
			printf("Recv cmd 0x%x, seq %d, data len %d Word, data |%s|. cnt %d\n",
			       msg->cmd, msg->seq, msg->len, (char *)msg->data, cnt);
		cnt++;
	}
	return NULL;
}

int main(int argc, char **argv)
{
	int c, msg_cnt = MSG_CNT_DEFAULT, msg_len = 0;
	int i, ret = 0, interval = 1000, wait_ack = 0;
	struct timeval start, end;
	struct timespec timeout = {0, 0};
	struct aic_rpmsg *msg = (struct aic_rpmsg *)g_send_buf;
	pthread_t thid = 0;

	while ((c = getopt_long(argc, argv, sopts, lopts, NULL)) != -1) {
		switch (c) {
		case 'd':
			strncpy(g_dev_name, optarg, 32);
			break;
		case 'c':
			msg_cnt = str2int(optarg);
			break;
		case 'l':
			msg_len = str2int(optarg);
			for (i = 0; i < msg_len; i++)
				g_send_buf[4 + i] = 0x30 + i % 10;
			break;
		case 'i':
			interval = str2int(optarg);
			break;
		case 'a':
			wait_ack = 1;
			break;
		case 'h':
			usage(argv[0]);
			return 0;
		default:
			break;
		}
	}

	g_msg_fd = device_open(g_dev_name, O_RDWR);
	if (strstr(g_dev_name, "rpmsg"))
		printf("Will send %d msg(%d ms) by RPMsg mode\n", msg_cnt, interval);
	else
		printf("Will send %d msg(%d ms) by Mailbox mode\n", msg_cnt, interval);

	if (wait_ack)
		printf("Need wait the ACK msg of slave\n");

	ret = pthread_create(&thid, NULL, recv_msg_thread, &msg_cnt);
	if (ret < 0) {
		ERR("Failed to create recv_msg thread!\n");
		goto end;
	}

	sem_init(&g_session_sem, 0, 0);
	gettimeofday(&start, NULL);
	for (i = 0; i < msg_cnt; i++) {
		msg->cmd = RPMSG_CMD_DDR_RDY;
		msg->seq = i;

		/* Show log per one second */
		if (msg_len) {
			msg->len = msg_len / 4 - 1;
			if ((interval >= 1000) ||
					(i && (i % (1000 / interval) == 0)))
				printf("\nSend cmd 0x%x, seq %d, data len %d Word. cnt %d\n",
				       msg->cmd, msg->seq, msg->len, i);
		} else {
			msg->len = 6;
			snprintf((char *)msg->data, 32, "Hi! I'm CSYS %d", i);
			if ((interval >= 1000) ||
					(i && (i % (1000 / interval) == 0)))
				printf("\nSend cmd 0x%x, seq %d, data len %d Word, data |%s|. cnt %d\n",
				       msg->cmd, msg->seq, msg->len, (char *)msg->data, i);
		}

		ret = write(g_msg_fd, msg, AIC_RPMSG_REAL_SIZE(msg->len));
		if (ret < 0) {
			ERR("%s: Failed to send msg %d\n", g_dev_name, i);
			break;
		}

		if (wait_ack) {
			clock_gettime(CLOCK_REALTIME, &timeout);
			timeout.tv_sec += 3;
			if (sem_timedwait(&g_session_sem, &timeout)) {
				ERR("Wait the response of msg %d timeout. [%d] %s\n",
				    i, errno, strerror(errno));
				break;
			}
		}

		usleep(interval * 1000);
	}
	gettimeofday(&end, NULL);
	sem_destroy(&g_session_sem);

end:
	if (g_msg_fd > 0)
		close(g_msg_fd);

	if (ret < 0)
		return ret;
	else
		return 0;
}
