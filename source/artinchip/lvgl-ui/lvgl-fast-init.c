// SPDX-License-Identifier: Apache-2.0
/*
 * Minimal init for the LVGL fast-boot demo.
 *
 * The kernel boots with init=/linuxrc, which points at this program.  It
 * replaces the BusyBox init + rcS chain and the shell based fast-init.
 *
 * The program is built freestanding (-nostdlib) and only uses raw system
 * calls: every page of a dynamically linked init (or of a static glibc
 * build) has to be faulted in from squashfs, which costs ~100ms on the
 * fast-boot target.  This binary is only a few KB.
 */

#define _GNU_SOURCE
#include <stddef.h>

typedef unsigned int u32;
typedef unsigned long u64;

#define SYS_mount	40
#define SYS_openat	56
#define SYS_close	57
#define SYS_read	63
#define SYS_readahead	185
#define SYS_write	64
#define SYS_exit	93
#define SYS_clone	220
#define SYS_execve	221
#define SYS_mmap	222

#define AT_FDCWD	(-100)
#define O_RDONLY	0
#define O_WRONLY	1
#define O_CREAT	0x40
#define O_TRUNC	0x200
#define PROT_READ	1
#define MAP_SHARED	1
#define SIGCHLD		17

#define GTC_PHYS	0x09050008UL
#define LIBS_BLOB_PHYS	0x46000000UL
#define LIBS_BLOB_MAP	0x00400000UL
#define LIBS_RAW_MAX	(4UL * 1024 * 1024)
#define LIBS_STAGE_DIR	"/usr/local/lib"
#define LVGL_APP	"/usr/local/bin/test_lvgl"

static long sys1(long n, long a)
{
	register long a0 asm("a0") = a;
	register long a7 asm("a7") = n;

	asm volatile("ecall" : "+r"(a0) : "r"(a7) : "memory");
	return a0;
}

static long sys3(long n, long a, long b, long c)
{
	register long a0 asm("a0") = a;
	register long a1 asm("a1") = b;
	register long a2 asm("a2") = c;
	register long a7 asm("a7") = n;

	asm volatile("ecall" : "+r"(a0) : "r"(a1), "r"(a2), "r"(a7) : "memory");
	return a0;
}

static long sys5(long n, long a, long b, long c, long d, long e)
{
	register long a0 asm("a0") = a;
	register long a1 asm("a1") = b;
	register long a2 asm("a2") = c;
	register long a3 asm("a3") = d;
	register long a4 asm("a4") = e;
	register long a7 asm("a7") = n;

	asm volatile("ecall" : "+r"(a0)
		     : "r"(a1), "r"(a2), "r"(a3), "r"(a4), "r"(a7) : "memory");
	return a0;
}

static long sys6(long n, long a, long b, long c, long d, long e, long f)
{
	register long a0 asm("a0") = a;
	register long a1 asm("a1") = b;
	register long a2 asm("a2") = c;
	register long a3 asm("a3") = d;
	register long a4 asm("a4") = e;
	register long a5 asm("a5") = f;
	register long a7 asm("a7") = n;

	asm volatile("ecall" : "+r"(a0)
		     : "r"(a1), "r"(a2), "r"(a3), "r"(a4), "r"(a5), "r"(a7)
		     : "memory");
	return a0;
}

static u64 str_len(const char *s)
{
	u64 n = 0;

	while (s[n])
		n++;
	return n;
}

static void print(const char *s)
{
	sys3(SYS_write, 1, (long)s, str_len(s));
}

static void print_num(u32 v, int width, char sep)
{
	char buf[12];
	int i = 0, j;

	do {
		buf[i++] = '0' + v % 10;
		v /= 10;
	} while (v);
	for (j = i; j < width; j++)
		buf[j] = '0';
	while (j--)
		sys3(SYS_write, 1, (long)&buf[j], 1);
	if (sep)
		sys3(SYS_write, 1, (long)&sep, 1);
}

/*
 * Read the global timer through /dev/aicgtc.  Mapping the same register via
 * /dev/mem cost ~117ms on the first open()+mmap() here, which is far more
 * than everything else the fast init does.
 */
static u32 gtc_now(void)
{
	long fd = sys3(SYS_openat, AT_FDCWD, (long)"/dev/aicgtc", O_RDONLY);
	u32 v = 0;

	if (fd < 0)
		return 0;
	if (sys3(SYS_read, fd, (long)&v, 4) != 4)
		v = 0;
	sys1(SYS_close, fd);

	return v;
}

static void boot_time(const char *tag)
{
	u32 t = gtc_now();

	if (!t)
		return;

	print("[init] ");
	print(tag);
	print(" at ");
	print_num(t / 4000000, 1, '.');
	print_num((t % 4000000 + 2000) / 4000, 3, 0);
	print(" sec (from Power-On-Reset)\n");
}

/*
 * Read the application and its shared libraries once so that squashfs
 * decompresses every block sequentially instead of once per page fault.
 * The pages stay in the page cache, so the dynamic loader then hits cache
 * for the whole executable and its libraries.
 */
static unsigned char libs_raw[LIBS_RAW_MAX] __attribute__((aligned(64)));
static unsigned char libs_comp[LIBS_BLOB_MAP] __attribute__((aligned(64)));

/* /dev/mem is mapped uncached; copy the compressed stream into cached RAM
 * before decoding so LZ4 does not read every token from the slow mapping. */
static void copy_uncached(unsigned char *dst, const volatile unsigned int *src,
			  unsigned int bytes)
{
	unsigned int words = bytes / 4, i;

	for (i = 0; i < words; i++)
		((unsigned int *)dst)[i] = src[i];
	for (i = words * 4; i < bytes; i++)
		dst[i] = ((const volatile unsigned char *)src)[i];
}

static u32 rd32le(const unsigned char *p)
{
	return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) |
	       ((u32)p[3] << 24);
}

static int lz4_block(const unsigned char *src, unsigned int slen,
		     unsigned char **dst, unsigned char *dend)
{
	const unsigned char *ip = src, *iend = src + slen;
	unsigned char *op = *dst;

	while (ip < iend) {
		unsigned int token = *ip++, lit = token >> 4, mlen, off;
		unsigned char b;

		if (lit == 15) {
			do {
				if (ip >= iend)
					return -1;
				b = *ip++;
				lit += b;
			} while (b == 255);
		}
		if ((unsigned int)(iend - ip) < lit ||
		    (unsigned int)(dend - op) < lit)
			return -1;
		{
			unsigned int n = lit;

			while (n >= 8) {
				*(u64 *)op = *(const u64 *)ip;
				op += 8;
				ip += 8;
				n -= 8;
			}
			while (n--)
				*op++ = *ip++;
		}
		if (ip >= iend)
			break;
		if ((unsigned int)(iend - ip) < 2)
			return -1;
		off = ip[0] | ((unsigned int)ip[1] << 8);
		ip += 2;
		mlen = token & 0xF;
		if (mlen == 15) {
			do {
				if (ip >= iend)
					return -1;
				b = *ip++;
				mlen += b;
			} while (b == 255);
		}
		mlen += 4;
		if (!off || (unsigned int)(op - *dst) < off ||
		    (unsigned int)(dend - op) < mlen)
			return -1;
		{
			const unsigned char *m = op - off;
			unsigned int n = mlen;

			if (off >= 8) {
				while (n >= 8) {
					*(u64 *)op = *(const u64 *)m;
					op += 8;
					m += 8;
					n -= 8;
				}
			}
			while (n--)
				*op++ = *m++;
		}
	}

	*dst = op;
	return 0;
}

static int lz4_legacy_decode(const unsigned char *src, unsigned int clen,
			     unsigned char *dst, unsigned int dlen)
{
	const unsigned char *ip = src, *iend = src + clen;
	unsigned char *op = dst, *oend = dst + dlen;

	if (clen < 4 || rd32le(ip) != 0x184C2102U)
		return -1;
	ip += 4;
	while (ip + 4 <= iend) {
		unsigned int bsz = rd32le(ip);

		ip += 4;
		if (!bsz || ip + bsz > iend)
			return -1;
		if (lz4_block(ip, bsz, &op, oend))
			return -1;
		ip += bsz;
	}

	return op == oend ? 0 : -1;
}

static unsigned int hex8(const unsigned char *p)
{
	unsigned int v = 0;
	int i;

	for (i = 0; i < 8; i++) {
		unsigned int c = p[i];

		v <<= 4;
		if (c >= '0' && c <= '9')
			v |= c - '0';
		else if (c >= 'A' && c <= 'F')
			v |= c - 'A' + 10;
		else if (c >= 'a' && c <= 'f')
			v |= c - 'a' + 10;
	}
	return v;
}

static void write_all(long fd, const unsigned char *p, unsigned int len)
{
	while (len) {
		long n = sys3(SYS_write, fd, (long)p, len);

		if (n <= 0)
			return;
		p += n;
		len -= n;
	}
}

static int cpio_extract(const unsigned char *p, unsigned int len)
{
	const unsigned char *end = p + len;
	static char path[128];

	while (p + 110 <= end) {
		unsigned int namesize, filesize;
		const char *name;
		const unsigned char *data, *next;
		int i = 0;

		if (p[0] != '0' || p[1] != '7' || p[2] != '0' || p[3] != '7' ||
		    p[4] != '0' || p[5] != '1')
			break;

		filesize = hex8(p + 54);
		namesize = hex8(p + 94);
		name = (const char *)(p + 110);
		data = p + 110 + namesize;
		data = (const unsigned char *)(((unsigned long)data + 3) & ~3UL);

		if (name[0] == 'T' && name[1] == 'R')
			break;
		if (name[0]) {
			path[i++] = '/';
			while (name[i - 1] && i < (int)sizeof(path) - 1) {
				path[i] = name[i - 1];
				i++;
			}
			path[i] = 0;

			long fd = sys5(SYS_openat, AT_FDCWD, (long)path,
				       O_WRONLY | O_CREAT | O_TRUNC, 0755, 0);
			if (fd >= 0) {
				write_all(fd, data, filesize);
				sys1(SYS_close, fd);
			}
		}

		next = data + filesize;
		p = (const unsigned char *)(((unsigned long)next + 3) & ~3UL);
	}

	return 0;
}

/*
 * The SPL loads a blob with the application's shared libraries into a
 * reserved RAM region (see kernel.its and the DT reserved-memory node).
 * Unpack it into a tmpfs mounted over /usr/local/lib so the dynamic loader
 * reads the libraries from RAM instead of the flash.
 */
static long read_all(long fd, unsigned char *buf, unsigned int len)
{
	unsigned int done = 0;

	while (done < len) {
		long n = sys3(SYS_read, fd, (long)(buf + done), len - done);

		if (n <= 0)
			break;
		done += n;
	}

	return done;
}

static int load_libs_blob(void)
{
	unsigned char *blob;
	unsigned int clen, rawlen;
	long fd;

	/*
	 * Prefer /dev/aiclibs: it copies the reserved RAM through the kernel
	 * linear map, while a /dev/mem mapping of the same range is uncached
	 * and several times slower.
	 */
	fd = sys3(SYS_openat, AT_FDCWD, (long)"/dev/aiclibs", O_RDONLY);
	if (fd >= 0) {
		if (read_all(fd, libs_comp, 16) != 16) {
			sys1(SYS_close, fd);
			return -1;
		}
		clen = rd32le(libs_comp + 4);
		rawlen = rd32le(libs_comp + 8);
		if (!clen || !rawlen || rawlen > LIBS_RAW_MAX ||
		    clen > LIBS_BLOB_MAP - 16 ||
		    read_all(fd, libs_comp + 16, clen) != clen) {
			sys1(SYS_close, fd);
			return -1;
		}
		sys1(SYS_close, fd);
	} else {
		fd = sys3(SYS_openat, AT_FDCWD, (long)"/dev/mem", O_RDONLY);
		if (fd < 0)
			return -1;
		blob = (unsigned char *)sys6(SYS_mmap, 0, LIBS_BLOB_MAP,
					     PROT_READ, MAP_SHARED, fd,
					     LIBS_BLOB_PHYS);
		sys1(SYS_close, fd);
		if ((long)blob < 0)
			return -1;
		if (blob[0] != 'A' || blob[1] != 'I' || blob[2] != 'C' ||
		    blob[3] != 'L')
			return -1;
		clen = rd32le(blob + 4);
		rawlen = rd32le(blob + 8);
		if (!clen || !rawlen || rawlen > LIBS_RAW_MAX ||
		    clen > LIBS_BLOB_MAP - 16)
			return -1;
		copy_uncached(libs_comp,
			      (const volatile unsigned int *)blob, 16 + clen);
	}

	if (libs_comp[0] != 'A' || libs_comp[1] != 'I' ||
	    libs_comp[2] != 'C' || libs_comp[3] != 'L')
		return -1;

	if (lz4_legacy_decode(libs_comp + 16, clen, libs_raw, rawlen))
		return -1;

	if (sys5(SYS_mount, (long)"tmpfs", (long)LIBS_STAGE_DIR,
		 (long)"tmpfs", 0, (long)"size=8M") < 0)
		return -1;

	return cpio_extract(libs_raw, rawlen);
}

static const char *const preload_list[] = {
	"/usr/local/bin/test_lvgl",
	"/usr/local/lib/liblvgl.so.9",
	"/usr/local/lib/libmpp_base.so",
	"/usr/local/lib/libartvg.so",
	"/usr/local/lib/libmpp_decoder.so",
	"/usr/local/lib/libmpp_disp.so",
	"/lib/libpthread.so.0",
	"/usr/lib/libdrm.so.2",
	"/lib/libm.so.6",
	"/lib/libc.so.6",
	"/lib/ld-linux-riscv64-lp64d.so.1",
	NULL,
};

static char preload_buf[65536];

static void preload_files(void)
{
	const char *const *p;

	for (p = preload_list; *p; p++) {
		long fd = sys3(SYS_openat, AT_FDCWD, (long)*p, O_RDONLY);

		if (fd < 0)
			continue;
		while (sys3(SYS_read, fd, (long)preload_buf,
			    sizeof(preload_buf)) > 0)
			;
		sys1(SYS_close, fd);
	}
}

static const char *const envp[] = {
	"PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin",
	"LD_LIBRARY_PATH=/usr/local/lib",
	"TSLIB_FBDEVICE=/dev/fb0",
	"POINTERCAL_CALIBFILE=/usr/etc/ts-calib.conf",
	"TSLIB_CONSOLEDEVICE=none",
	"TSLIB_TSDEVICE=/dev/input/event0",
	"TSLIB_PLUGINDIR=/usr/lib/ts",
	"TSLIB_CALIBFILE=/etc/pointercal",
	"PS1=[aic@\\W] # ",
	NULL,
};

static void run(const char *path, char *const argv[])
{
	sys3(SYS_execve, (long)path, (long)argv, (long)envp);
	sys1(SYS_exit, 127);
}

void _start(void)
{
	static char *app_argv[] = { "test_lvgl", NULL };
	static char *sh_argv[] = { "sh", NULL };
	long pid;

	boot_time("fast-init start");

	/* devtmpfs is mounted by the kernel; /proc and /sys are not. */
	sys5(SYS_mount, (long)"proc", (long)"/proc", (long)"proc", 0, 0);
	sys5(SYS_mount, (long)"sysfs", (long)"/sys", (long)"sysfs", 0, 0);
	sys5(SYS_mount, (long)"tmpfs", (long)"/tmp", (long)"tmpfs", 0, (long)"size=1M");

	/*
	 * Run the UI as a child and keep a shell as PID 1 so the serial
	 * console stays usable.  The child execs the application as soon
	 * as it is forked, in parallel with the shell startup.
	 */
	/* Libraries loaded by SPL into reserved RAM; fall back to reading
	 * them from the root filesystem when the blob is not present. */
	if (load_libs_blob())
		preload_files();

	boot_time("before exec test_lvgl");

	pid = sys5(SYS_clone, SIGCHLD, 0, 0, 0, 0);
	if (pid == 0)
		run(LVGL_APP, app_argv);

	run("/bin/sh", sh_argv);
}
