/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 *  author: <che.jiang@artinchip.com>
 *  Desc:  recorder command tool — sends IPC commands to recorder_demo
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <getopt.h>
#include <sys/msg.h>
#include <errno.h>

#define RECORDER_MSG_KEY  0x5245434D  /* "RECM" */
#define MSG_MAX           64

struct recorder_msg {
	long mtype;
	char mtext[MSG_MAX];
};

static void print_help(const char *prog)
{
	printf("Usage: %s -c <command> [-v <value>]\n\n", prog);
	printf("Commands:\n");
	printf("  s     Snapshot (capture a still picture)\n");
	printf("  o     Toggle OSD overlay\n");
	printf("  i     Show debug info\n");
	printf("  r     Search/list recorded files\n");
	printf("  p     Search/list captured pictures\n");
	printf("  l     Switch record mode (lock/unlock)\n");
	printf("  d     Switch recording duration  [-v <seconds>]\n");
	printf("  e     Exit recorder_demo\n");
	printf("  h     Show this help\n");
}

static const char *cmd_desc(char cmd)
{
	switch (cmd) {
	case 's': return "snapshot";
	case 'o': return "toggle OSD";
	case 'i': return "show debug info";
	case 'r': return "search records";
	case 'p': return "search pictures";
	case 'l': return "switch record mode";
	case 'd': return "switch duration";
	case 'e': return "exit";
	default:  return "unknown";
	}
}

int main(int argc, char *argv[])
{
	struct recorder_msg msg;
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

	msqid = msgget(RECORDER_MSG_KEY, 0);
	if (msqid < 0) {
		fprintf(stderr, "Error: cannot open message queue (key=0x%08x). "
			"Is recorder_demo running?\n", RECORDER_MSG_KEY);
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
		printf("Sent command '%c' (%s, value=%s) to recorder_demo\n",
		       cmd_str[0], desc, value);
	else
		printf("Sent command '%c' (%s) to recorder_demo\n",
		       cmd_str[0], desc);

	return 0;
}
