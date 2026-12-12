/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 *  author: <che.jiang@artinchip.com>
 *  Desc:  player command tool — sends IPC commands to player_demo
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <getopt.h>
#include <sys/msg.h>
#include <errno.h>

#define PLAYER_MSG_KEY  0x504C4159  /* "PLAY" */
#define MSG_MAX         32

struct player_msg {
	long mtype;
	char mtext[MSG_MAX];
};

static void print_help(const char *prog)
{
	printf("Usage: %s -c <command> [-v <value>]\n\n", prog);
	printf("Commands:\n");
	printf("  p        Pause / Play\n");
	printf("  +        Volume +5\n");
	printf("  -        Volume -5\n");
	printf("  m        Mute toggle\n");
	printf("  c        Capture snapshot\n");
	printf("  f        Fast forward +8s\n");
	printf("  b        Backward -8s\n");
	printf("  z        Seek to 0\n");
	printf("  r        Rotate video\n");
	printf("  i        Toggle debug info\n");
	printf("  u        Previous file\n");
	printf("  d        Next file\n");
	printf("  s        Switch audio track\n");
	printf("  e        Exit player_demo\n");
	printf("  h        Show this help\n");
}

static const char *cmd_desc(char cmd)
{
	switch (cmd) {
	case 'p': return "pause/play";
	case '+': return "volume up";
	case '-': return "volume down";
	case 'm': return "mute toggle";
	case 'c': return "capture";
	case 'f': return "forward +8s";
	case 'b': return "backward -8s";
	case 'z': return "seek to 0";
	case 'r': return "rotate";
	case 'i': return "toggle debug info";
	case 'u': return "previous file";
	case 'd': return "next file";
	case 's': return "switch audio track";
	case 'e': return "exit";
	default:  return "unknown";
	}
}

int main(int argc, char *argv[])
{
	struct player_msg msg;
	const char *cmd_str = NULL;
	const char *value   = NULL;
	const char *desc;
	int msqid;
	int opt;

	if (argc < 2) {
		print_help(argv[0]);
		return 1;
	}

	optind = 0;
	while (1) {
		opt = getopt(argc, argv, "c:v:h");
		if (opt == -1)
			break;
		switch (opt) {
		case 'c':
			cmd_str = optarg;
			break;
		case 'v':
			value = optarg;
			break;
		case 'h':
		default:
			print_help(argv[0]);
			return (opt == 'h') ? 0 : 1;
		}
	}

	if (!cmd_str || cmd_str[0] == '\0') {
		fprintf(stderr, "Error: no command specified\n");
		print_help(argv[0]);
		return 1;
	}

	desc = cmd_desc(cmd_str[0]);

	msqid = msgget(PLAYER_MSG_KEY, 0);
	if (msqid < 0) {
		fprintf(stderr, "Error: cannot open message queue (key=0x%08x). "
			"Is player_demo running?\n", PLAYER_MSG_KEY);
		return 1;
	}

	memset(&msg, 0, sizeof(msg));
	msg.mtype = 1;
	if (value)
		snprintf(msg.mtext, MSG_MAX, "%c %s", cmd_str[0], value);
	else
		snprintf(msg.mtext, MSG_MAX, "%c", cmd_str[0]);

	if (msgsnd(msqid, &msg, strlen(msg.mtext) + 1, 0) < 0) {
		fprintf(stderr, "Error: msgsnd failed: %s\n", strerror(errno));
		return 1;
	}

	if (value)
		printf("Sent command '%c' (%s, value=%s) to player_demo\n",
		       cmd_str[0], desc, value);
	else
		printf("Sent command '%c' (%s) to player_demo\n",
		       cmd_str[0], desc);

	return 0;
}
