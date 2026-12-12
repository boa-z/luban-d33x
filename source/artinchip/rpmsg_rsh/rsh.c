// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 * Authors:  yiguan.xu <yiguan.xu@artinchip.com>
 */

/*
 * rsh -- type into the rtss shell from the AP console.
 *
 * The rtss core has no serial port on the production board. Its console is
 * forwarded to this core's printk (see artinchip-rpmsg-console.c), so rtss
 * output already appears on the terminal you are looking at, interleaved
 * with the AP's own kernel messages. This tool is the way back: it writes
 * keystrokes to /dev/rsh, which the driver forwards over the
 * "rpmsg-console" channel to the rtss msh.
 *
 * Two modes, and they use the channel differently:
 *
 *   rsh <command...>   One line and out. Output comes back through printk
 *                      with the rest of the kernel log; that is the whole
 *                      point of the log bridge, so nothing special is done.
 *
 *   rsh                Interactive. A live shell prompt is not line-oriented
 *                      -- it prints without a trailing newline and expects a
 *                      cursor that follows it -- which printk cannot carry:
 *                      it stamps a timestamp on every line it starts and
 *                      holds back anything not ending in '\n'. So the
 *                      session puts /dev/rsh into raw mode, where the rtss
 *                      byte stream comes straight back through read() and
 *                      the kernel log stays out of the way.
 *
 * Leaving: Ctrl-] is the documented escape. Ctrl-C and a line consisting of
 * "~." also work -- the first because ISIG is deliberately left enabled (a
 * session you cannot leave is worse than one where ^C does not reach the
 * rtss), the second because it needs no control character at all.
 *
 * The AP's own login shell is never touched: rsh is an ordinary child
 * process, and it only borrows the terminal while it runs.
 */

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>

#define RSH_DEV		"/dev/rsh"
#define RSH_ESCAPE	0x1d	/* Ctrl-] */
#define RSH_LINE_MAX	512

/* Must match RSH_IOC_SET_RAW in artinchip-rpmsg-console.c. */
#define RSH_IOC_SET_RAW	_IOW('r', 1, int)

/*
 * rpmsg_trysend() returns -EAGAIN when the rtss has not returned a transmit
 * buffer yet. At typing speed that is transient, so retry briefly rather
 * than dropping the keystroke.
 */
#define RSH_WRITE_RETRIES	20
#define RSH_WRITE_RETRY_US	5000

static int			g_tty_fd = -1;
static int			g_rsh_fd = -1;
static struct termios		g_saved;
static struct termios		g_raw;
static volatile sig_atomic_t	g_restore;
static volatile sig_atomic_t	g_interrupted;

/*
 * tcsetattr is async-signal-safe; ioctl is not, which is why the raw mode
 * is cleared from the main loop and from release() in the driver.
 *
 * g_saved and g_raw are plain structs rather than sig_atomic_t, which
 * POSIX discourages for handlers. Both are filled in before the handlers
 * are installed, so a handler never observes a half-written copy.
 */
static void restore_term(void)
{
	if (g_tty_fd >= 0 && g_restore)
		tcsetattr(g_tty_fd, TCSANOW, &g_saved);
}

static void on_signal(int sig)
{
	(void)sig;
	g_interrupted = 1;
}

/*
 * Ctrl-Z must not leave the terminal raw: give the shell back its settings,
 * then stop for real. The disposition is reset first, so the raise() below
 * actually suspends instead of landing straight back in this handler.
 */
static void on_tstp(int sig)
{
	(void)sig;
	restore_term();
	signal(SIGTSTP, SIG_DFL);
	raise(SIGTSTP);
}

/* Coming back from a stop, the session needs raw mode again. */
static void on_cont(int sig)
{
	(void)sig;

	if (g_tty_fd >= 0 && g_restore)
		tcsetattr(g_tty_fd, TCSANOW, &g_raw);
	signal(SIGCONT, on_cont);
}

static void rsh_set_raw(int on)
{
	int v = on ? 1 : 0;

	if (g_rsh_fd >= 0)
		ioctl(g_rsh_fd, RSH_IOC_SET_RAW, &v);
}

static int write_all(int fd, const void *buf, size_t len)
{
	const char *p = buf;
	size_t left = len;
	int tries = 0;
	int saved_errno = 0;

	while (left) {
		ssize_t n = write(fd, p, left);

		if (n > 0) {
			p += n;
			left -= n;
			tries = 0;
			continue;
		}
		if (n < 0 && (errno == EAGAIN || errno == EINTR) &&
		    tries++ < RSH_WRITE_RETRIES) {
			usleep(RSH_WRITE_RETRY_US);
			continue;
		}
		/* The retry above calls usleep(), which may overwrite errno. */
		saved_errno = (n < 0) ? errno : EIO;
		break;
	}

	if (saved_errno) {
		errno = saved_errno;
		return -1;
	}

	return 0;
}

static int send_one_command(int fd, int argc, char **argv)
{
	char line[RSH_LINE_MAX];
	size_t n = 0;
	int i;

	for (i = 1; i < argc; i++) {
		size_t l = strlen(argv[i]);

		if (i > 1 && n < sizeof(line) - 2)
			line[n++] = ' ';
		if (n + l > sizeof(line) - 2)
			l = sizeof(line) - 2 - n;
		memcpy(line + n, argv[i], l);
		n += l;
	}
	line[n++] = '\n';

	if (write_all(fd, line, n)) {
		fprintf(stderr, "rsh: write failed: %s\n", strerror(errno));
		return 1;
	}

	return 0;
}

static int interactive(int fd)
{
	unsigned char buf[256];
	int tty;
	int quit = 0, ret = 0;
	int at_line_start = 1, tilde = 0;

	/*
	 * fd 0 is not necessarily the terminal -- in a pipeline it is the
	 * pipe -- so ask for the terminal explicitly.
	 */
	tty = open("/dev/tty", O_RDWR);
	if (tty < 0) {
		fprintf(stderr, "rsh: no terminal: %s\n", strerror(errno));
		return 1;
	}

	if (tcgetattr(tty, &g_saved) < 0) {
		fprintf(stderr, "rsh: %s is not a terminal: %s\n",
			"/dev/tty", strerror(errno));
		close(tty);
		return 1;
	}

	g_tty_fd = tty;

	g_raw = g_saved;
	/*
	 * ICANON off -- otherwise read() would not return until Enter, and
	 * neither Ctrl-] nor Ctrl-C could be seen while a line is being
	 * typed.
	 *
	 * ECHO off -- the rtss msh echoes what it receives, and in raw mode
	 * that echo comes back through the kernel with no timestamp or
	 * buffering in the way. Leaving local echo on would print every
	 * character twice, out of step.
	 *
	 * ISIG deliberately LEFT ON. Turning it off is what a fully
	 * transparent terminal would do, so that ^C reaches the rtss -- but
	 * it also removes the last way out of a session whose escape key
	 * does not arrive. Ctrl-C closing rsh is the safer default.
	 *
	 * IEXTEN off -- the extended editing characters are not useful here
	 * and would be swallowed locally instead of reaching the rtss.
	 */
	g_raw.c_lflag &= ~(ICANON | ECHO | IEXTEN);
	g_raw.c_iflag &= ~(IXON | ICRNL | BRKINT | INPCK | ISTRIP);
	g_raw.c_oflag &= ~OPOST;
	g_raw.c_cc[VMIN] = 1;
	g_raw.c_cc[VTIME] = 0;
	g_raw.c_cc[VEOF] = _POSIX_VDISABLE;
	g_raw.c_cc[VEOL] = _POSIX_VDISABLE;
	g_raw.c_cc[VEOL2] = _POSIX_VDISABLE;
	g_raw.c_cc[VSTART] = _POSIX_VDISABLE;
	g_raw.c_cc[VSTOP] = _POSIX_VDISABLE;

	if (tcsetattr(tty, TCSANOW, &g_raw) < 0) {
		fprintf(stderr, "rsh: cannot set raw mode on /dev/tty: %s\n",
			strerror(errno));
		fprintf(stderr, "rsh: refusing to continue -- it would be "
				"impossible to leave the session.\n");
		close(tty);
		g_tty_fd = -1;
		return 1;
	}

	g_restore = 1;
	atexit(restore_term);
	signal(SIGTERM, on_signal);
	signal(SIGHUP, on_signal);
	signal(SIGINT, on_signal);
	signal(SIGTSTP, on_tstp);
	signal(SIGCONT, on_cont);

	/* Console bytes now come back through read() instead of printk. */
	rsh_set_raw(1);

	fprintf(stderr, "rsh: rtss shell -- Ctrl-] or ~. to return\r\n");

	while (!quit) {
		struct pollfd pfd[2];
		ssize_t n, i;

		/*
		 * Checked here rather than only in poll()'s EINTR branch: a
		 * signal can just as well land while blocked in read(), and
		 * missing it there would leave Ctrl-C unable to end the
		 * session -- the one thing that has to keep working.
		 */
		if (g_interrupted) {
			quit = 1;
			break;
		}

		pfd[0].fd = tty;
		pfd[0].events = POLLIN;
		pfd[1].fd = fd;
		pfd[1].events = POLLIN;

		if (poll(pfd, 2, -1) < 0) {
			if (errno == EINTR) {
				if (g_interrupted) {
					quit = 1;
					break;
				}
				continue;
			}
			fprintf(stderr, "\nrsh: poll: %s\n", strerror(errno));
			ret = 1;
			break;
		}

		/* rtss -> terminal */
		if (pfd[1].revents & (POLLHUP | POLLERR | POLLNVAL)) {
			fprintf(stderr, "\nrsh: %s closed\n", RSH_DEV);
			ret = 1;
			break;
		}

		if (pfd[1].revents & POLLIN) {
			n = read(fd, buf, sizeof(buf));
			if (n < 0) {
				if (errno == EINTR)
					continue;	/* g_interrupted, next loop */
				fprintf(stderr, "\nrsh: read: %s\n",
					strerror(errno));
				ret = 1;
				break;
			} else if (n > 0) {
				/* write(), not stdio: output must not be
				 * buffered behind the prompt. */
				if (write_all(STDOUT_FILENO, buf, n)) {
					fprintf(stderr, "\nrsh: stdout: %s\n",
						strerror(errno));
					ret = 1;
					break;
				}
			} else {
				/* EOF: the channel is gone, do not spin on it. */
				fprintf(stderr, "\nrsh: %s closed\n", RSH_DEV);
				ret = 1;
				break;
			}
		}

		/* terminal -> rtss */
		if (pfd[0].revents & POLLIN) {
			unsigned char out[sizeof(buf) + 1];
			ssize_t m = 0;

			n = read(tty, buf, sizeof(buf));
			if (n < 0) {
				if (errno == EINTR)
					continue;
				fprintf(stderr, "\nrsh: read: %s\n",
					strerror(errno));
				ret = 1;
				break;
			}
			if (n == 0)
				break;	/* terminal went away */

			for (i = 0; i < n; i++) {
				unsigned char c = buf[i];

				/*
				 * "~." at the start of a line: an escape that
				 * works even when the terminal cannot send
				 * Ctrl-]. Only recognised there, so a tilde
				 * in the middle of a command is passed
				 * through untouched.
				 */
				if (tilde) {
					tilde = 0;
					if (c == '.') {
						quit = 1;
						break;
					}
					out[m++] = '~';
					at_line_start = 0;
				}

				if (c == RSH_ESCAPE) {
					quit = 1;
					break;
				}

				if (at_line_start && c == '~') {
					tilde = 1;
					continue;
				}

				if (c == '\r') {
					c = '\n';
					at_line_start = 1;
				} else if (c == '\n') {
					at_line_start = 1;
				} else {
					at_line_start = 0;
				}

				out[m++] = c;
			}

			if (m && !quit && write_all(fd, out, m)) {
				fprintf(stderr, "\nrsh: write: %s\n",
					strerror(errno));
				ret = 1;
				break;
			}
		}
	}

	/* Order matters: stop the passthrough first so the rtss log goes
	 * back to printk, then give the terminal back. */
	rsh_set_raw(0);
	restore_term();
	g_restore = 0;

	close(tty);
	g_tty_fd = -1;

	fprintf(stderr, "\nrsh: back to the AP shell\n");

	return ret;
}

int main(int argc, char **argv)
{
	int fd, ret;

	/*
	 * Read-write: writes carry keystrokes, reads carry the rtss console
	 * in raw mode. In one-shot mode nothing is ever read.
	 */
	fd = open(RSH_DEV, O_RDWR);
	if (fd < 0) {
		fprintf(stderr, "rsh: cannot open %s: %s\n",
			RSH_DEV, strerror(errno));
		return 1;
	}

	g_rsh_fd = fd;

	if (argc > 1) {
		ret = send_one_command(fd, argc, argv);
		close(fd);
		return ret;
	}

	ret = interactive(fd);

	close(fd);	/* release() clears raw mode in the driver */
	g_rsh_fd = -1;

	return ret;
}
