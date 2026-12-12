// SPDX-License-Identifier: Apache-2.0
/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SAI loopback test with bit-shift recovery.
 */
#include <alsa/asoundlib.h>
#include <errno.h>
#include <getopt.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define DEFAULT_PB_DEV      "hw:0,0"
#define DEFAULT_CAP_DEV     "hw:0,0"
#define DEFAULT_RATE        48000
#define DEFAULT_CHANNELS    2
#define DEFAULT_LOOP_CH     0
#define TX_REAL_FRAMES      512
#define TX_FLUSH_FRAMES     256
#define TX_TOTAL_FRAMES     (TX_REAL_FRAMES + TX_FLUSH_FRAMES)
#define PERIOD_SIZE         128
#define PERIODS             8
#define RX_BUF_SAMPLES      16384
#define RX_TIMEOUT_MS       3000
#define MAX_MISMATCH_PRINT  8

#define FLUSH_PATTERN       0xF1051234U

struct loopback_ctx {
	snd_pcm_t       *cap_pcm;
	uint32_t        *rx_buf;
	uint32_t        rx_capacity;
	uint32_t        rx_total;
	unsigned int    channels;
	pthread_t       cap_thread;
	volatile sig_atomic_t cap_running;
	int             cap_armed;
	int             thread_created;
	pthread_mutex_t lock;
	pthread_cond_t  data_cond;
	int             result;
};

static int s_verbose;

/* kcontrol helpers */

/* Set "Loopback N" ctl for SAI instance */
static int loopback_set(const char *ctl_dev, int sai_id, int enable)
{
	snd_ctl_t              *ctl = NULL;
	snd_ctl_elem_list_t    *list = NULL;
	snd_ctl_elem_id_t      *id = NULL;
	snd_ctl_elem_value_t   *val = NULL;
	unsigned int           count = 0, i = 0;
	char                   target_name[32];
	int                    ret = -1;

	snprintf(target_name, sizeof(target_name), "Loopback %d", sai_id);

	if (snd_ctl_open(&ctl, ctl_dev, 0) < 0) {
		fprintf(stderr, "  Cannot open control %s\n", ctl_dev);
		return -1;
	}

	if (snd_ctl_elem_list_malloc(&list) < 0)
		goto out;

	snd_ctl_elem_list_alloc_space(list, 64);
	snd_ctl_elem_list(ctl, list);
	count = snd_ctl_elem_list_get_used(list);

	if (s_verbose)
		printf("  ctl_dev=%s total controls=%u\n", ctl_dev, count);

	for (i = 0; i < count; i++) {
		const char *name = NULL;

		snd_ctl_elem_list_set_offset(list, i);
		snd_ctl_elem_list(ctl, list);
		name = snd_ctl_elem_list_get_name(list, 0);

		if (s_verbose)
			printf("  [%u] name='%s'\n", i, name ? name : "(null)");

		if (name && !strncmp(name, target_name, sizeof(target_name))) {
			if (snd_ctl_elem_id_malloc(&id) < 0)
				goto out;
			snd_ctl_elem_list_get_id(list, 0, id);
			if (s_verbose)
				printf("  Found '%s' at index %u\n", target_name, i);
			break;
		}
	}

	if (i == count) {
		fprintf(stderr,
			"  [WARN] '%s' control not found among %u controls\n",
			target_name, count);
		goto out;
	}

	snd_ctl_elem_value_alloca(&val);
	snd_ctl_elem_value_set_id(val, id);
	snd_ctl_elem_value_set_enumerated(val, 0, enable ? 1 : 0);
	if (snd_ctl_elem_write(ctl, val) < 0) {
		fprintf(stderr, "  Failed to set %s to %d\n", target_name, enable);
		goto out;
	}

	printf("  %s set to %s\n", target_name, enable ? "DOUT->DIN" : "Disabled");
	ret = 0;

out:
	if (id)
		snd_ctl_elem_id_free(id);
	if (list)
		snd_ctl_elem_list_free(list);
	if (ctl)
		snd_ctl_close(ctl);
	return ret;
}

/* Rebuild shifted word */

static inline uint32_t rebuild_shifted(const uint32_t *buf, uint32_t idx, int s)
{
	if (s == 0) return buf[idx];
	return (buf[idx - 1] << (32 - s)) | (buf[idx] >> s);
}

/* Verify with cross-word bit shift */

static void dump_32_words(const uint32_t *rx_buf, uint32_t start_idx, uint32_t rx_samples)
{
	uint32_t i = 0;
	printf("  Dumping 32 raw words from index %u:\n   ", start_idx);
	for (i = 0; i < 32 && (start_idx + i) < rx_samples; i++) {
		printf(" %08X", rx_buf[start_idx + i]);
		if ((i + 1) % 8 == 0)
			printf("\n   ");
	}
	printf("\n");
}

/* Search data pattern built with any bit-shift */
static int find_shifted_pattern(const uint32_t *rx_buf, uint32_t rx_samples,
				uint32_t start_idx, uint32_t *data_idx,
				int *shift_found)
{
	uint32_t i = 0, s = 0, k = 0;
	uint32_t v[5] = { 0 };
	int ok = 0;

	for (i = start_idx; i + 4 < rx_samples; i++) {
		for (k = 0; k < 5; k++) {
			if (rx_buf[i + k] == 0)
				break;
		}
		if (k < 5)
			continue;

		for (s = 0; s < 32; s++) {
			v[0] = rebuild_shifted(rx_buf, i, s);
			v[1] = rebuild_shifted(rx_buf, i + 1, s);
			v[2] = rebuild_shifted(rx_buf, i + 2, s);
			v[3] = rebuild_shifted(rx_buf, i + 3, s);
			v[4] = rebuild_shifted(rx_buf, i + 4, s);

			ok = (v[0] > 0);
			for (k = 1; k < 5; k++) {
				if (v[k] != v[0] + k) {
					ok = 0;
					break;
				}
			}
			if (ok) {
				*data_idx = i;
				*shift_found = s;
				return 0;
			}
		}
	}

	return -1;
}

/* Find first run of 6 continuous non-zero samples */
static uint32_t find_first_valid(const uint32_t *rx_buf, uint32_t rx_samples)
{
	uint32_t i = 0;

	for (i = 5; i < rx_samples; i++) {
		if (rx_buf[i] != 0 && rx_buf[i - 1] != 0 &&
		    rx_buf[i - 2] != 0 && rx_buf[i - 3] != 0 &&
		    rx_buf[i - 4] != 0 && rx_buf[i - 5] != 0)
			return i - 5;
	}
	return rx_samples;
}

static int verify_loopback_with_shift(const uint32_t *rx_buf, uint32_t rx_samples,
				      const uint32_t *tx_buf, uint32_t tx_count)
{
	uint32_t lead_zeros = 0;
	uint32_t i = 0;
	uint32_t data_idx = 0;
	uint32_t start_idx = 0;
	uint32_t first_valid = 0;
	uint32_t first_rx_val = 0;
	uint32_t tx_ptr = 0;
	uint32_t mismatch = 0;
	uint32_t validated_count = 0;
	uint32_t val = 0;
	int shift_found = -1;

	while (lead_zeros < rx_samples && rx_buf[lead_zeros] == 0)
		lead_zeros++;
	printf("  Leading zero samples: %u / %u (%.1f%%)\n",
	       lead_zeros, rx_samples,
	       rx_samples ? 100.0 * lead_zeros / rx_samples : 0);

	start_idx = (lead_zeros > 0) ? lead_zeros : 1;

	if (find_shifted_pattern(rx_buf, rx_samples, start_idx, &data_idx,
				 &shift_found) < 0) {
		printf("  [FAIL] Could not find valid data pattern with any bit-shift (0-31)\n");
		printf("  Scanning for first continuous non-zero data in RX buffer...\n");

		first_valid = find_first_valid(rx_buf, rx_samples);
		if (first_valid < rx_samples) {
			dump_32_words(rx_buf, first_valid, rx_samples);
		} else {
			printf("  No continuous non-zero data found. RX may contain only noise/zeros.\n");
		}
		return -1;
	}

	printf("  Valid data pattern found at index %u with left-shift = %d bits\n",
	       data_idx, shift_found);
	dump_32_words(rx_buf, data_idx, rx_samples);

	first_rx_val = rebuild_shifted(rx_buf, data_idx, shift_found);
	tx_ptr = first_rx_val - 1; /* TX buffer is 1, 2, 3... so index is val-1 */

	if (tx_ptr >= tx_count) {
		printf("  [FAIL] First RX value %u out of TX bounds (max %u)\n",
		       first_rx_val, tx_count);
		return -1;
	}

	printf("  Matched first RX value %u at TX index %u\n", first_rx_val, tx_ptr);

	for (i = data_idx; i < rx_samples && tx_ptr < tx_count; i++, tx_ptr++) {
		val = rebuild_shifted(rx_buf, i, shift_found);

		if (val != tx_buf[tx_ptr]) {
			if (mismatch < MAX_MISMATCH_PRINT)
				printf("    [MISMATCH] rx_idx=%u rebuilt=%u expected=%u\n",
				       i, val, tx_buf[tx_ptr]);
			mismatch++;
			break;
		}
		validated_count++;
	}

	if (mismatch == 0 && validated_count > 0) {
		printf("  [PASS] Data path verified with %d-bit shift! (%u samples validated)\n",
		       shift_found, validated_count);
		return 0;
	}

	printf("  [FAIL] %u mismatch(es), %u samples validated\n", mismatch,
	       validated_count);
	return -1;
}

/* Capture thread */

static void *capture_thread(void *arg)
{
	struct loopback_ctx   *ctx = arg;
	snd_pcm_sframes_t     frames = 0;
	uint32_t              remaining = 0, to_read = 0;
	struct sched_param    param = { .sched_priority = 80 };

	pthread_setschedparam(pthread_self(), SCHED_RR, &param);

	pthread_mutex_lock(&ctx->lock);
	ctx->cap_armed = 1;
	pthread_cond_signal(&ctx->data_cond);
	pthread_mutex_unlock(&ctx->lock);

	while (ctx->cap_running && ctx->rx_total < ctx->rx_capacity) {
		remaining = ctx->rx_capacity - ctx->rx_total;
		if (remaining == 0)
			break;

		to_read = (remaining > PERIOD_SIZE) ? PERIOD_SIZE : remaining;

		frames = snd_pcm_readi(ctx->cap_pcm,
			       ctx->rx_buf + ctx->rx_total * ctx->channels,
			       to_read);
		if (frames < 0) {
			frames = snd_pcm_recover(ctx->cap_pcm, frames, 1);
			if (frames < 0)
				break;
			continue;
		}
		if (frames > 0)
			ctx->rx_total += frames;
	}

	return NULL;
}

/* PCM configuration */

static int pcm_configure(snd_pcm_t *pcm, snd_pcm_format_t fmt,
			 unsigned int rate, unsigned int ch)
{
	snd_pcm_hw_params_t *hw = NULL;
	int ret = 0;

	snd_pcm_hw_params_alloca(&hw);
	snd_pcm_hw_params_any(pcm, hw);

	ret = snd_pcm_hw_params_set_access(pcm, hw, SND_PCM_ACCESS_RW_INTERLEAVED);
	if (ret < 0) {
		fprintf(stderr, "  set_access: %s\n", snd_strerror(ret));
		return ret;
	}

	ret = snd_pcm_hw_params_set_format(pcm, hw, fmt);
	if (ret < 0) {
		fprintf(stderr, "  set_format: %s\n", snd_strerror(ret));
		return ret;
	}

	ret = snd_pcm_hw_params_set_rate(pcm, hw, rate, 0);
	if (ret < 0) {
		fprintf(stderr, "  set_rate: %s\n", snd_strerror(ret));
		return ret;
	}

	ret = snd_pcm_hw_params_set_channels(pcm, hw, ch);
	if (ret < 0) {
		fprintf(stderr, "  set_channels: %s\n", snd_strerror(ret));
		return ret;
	}

	ret = snd_pcm_hw_params_set_period_size(pcm, hw, PERIOD_SIZE, 0);
	if (ret < 0) {
		fprintf(stderr, "  set_period_size: %s\n", snd_strerror(ret));
		return ret;
	}

	ret = snd_pcm_hw_params_set_periods(pcm, hw, PERIODS, 0);
	if (ret < 0) {
		fprintf(stderr, "  set_periods: %s\n", snd_strerror(ret));
		return ret;
	}

	ret = snd_pcm_hw_params(pcm, hw);
	if (ret < 0) {
		fprintf(stderr, "  hw_params: %s\n", snd_strerror(ret));
		return ret;
	}

	return 0;
}

/* TX pattern builder */

static void build_tx_buffer(uint32_t *buf, uint32_t real_frames,
			    uint32_t flush_frames, unsigned int channels)
{
	uint32_t real_samples  = real_frames  * channels;
	uint32_t flush_samples = flush_frames * channels;
	uint32_t i;

	/* Fill with simple incrementing values: 1, 2, 3, 4... */
	for (i = 0; i < real_samples; i++)
		buf[i] = i + 1;

	for (i = 0; i < flush_samples; i++)
		buf[real_samples + i] = FLUSH_PATTERN;
}

/* Main test sequence */

static int run_loopback_test(const char *pb_dev, const char *cap_dev,
			     unsigned int rate, unsigned int channels,
			     int loop_ch)
{
	struct loopback_ctx   ctx;
	snd_pcm_t            *pb_pcm  = NULL;
	snd_pcm_t            *cap_pcm = NULL;
	snd_pcm_sframes_t     frames = 0;
	uint32_t              tx_buf[TX_TOTAL_FRAMES * 2];
	uint32_t              written = 0, chunk = 0;
	const char           *comma = NULL;
	char                  ctl_dev[32] = { 0 };
	int                   len = 0, ret = 0;

	if (channels < 1 || channels > 2) {
		fprintf(stderr, "[FAIL] Invalid channels: %u\n", channels);
		return -1;
	}

	memset(&ctx, 0, sizeof(ctx));
	ctx.result = -1;
	if (pthread_mutex_init(&ctx.lock, NULL) != 0) {
		fprintf(stderr, "[FAIL] mutex init failed\n");
		return -1;
	}
	if (pthread_cond_init(&ctx.data_cond, NULL) != 0) {
		fprintf(stderr, "[FAIL] cond init failed\n");
		return -1;
	}

	comma = strchr(pb_dev, ',');
	len = comma ? (int)(comma - pb_dev) : (int)strlen(pb_dev);
	if (len >= (int)sizeof(ctl_dev))
		len = (int)sizeof(ctl_dev) - 1;
	memcpy(ctl_dev, pb_dev, len);
	ctl_dev[len] = '\0';

	printf("\n========== SAI Loopback Test ==========\n");
	printf("PB device: %s  CAP device: %s\n", pb_dev, cap_dev);
	printf("Format: S32_LE  Rate: %u  Channels: %u  SAI instance: %d\n",
	       rate, channels, loop_ch);

	ret = snd_pcm_open(&pb_pcm, pb_dev, SND_PCM_STREAM_PLAYBACK, 0);
	if (ret < 0) {
		fprintf(stderr, "[FAIL] Cannot open PB device: %s\n", snd_strerror(ret));
		goto cleanup;
	}

	ret = snd_pcm_open(&cap_pcm, cap_dev, SND_PCM_STREAM_CAPTURE, 0);
	if (ret < 0) {
		fprintf(stderr, "[FAIL] Cannot open CAP device: %s\n", snd_strerror(ret));
		goto cleanup;
	}

	if (pcm_configure(pb_pcm, SND_PCM_FORMAT_S32_LE, rate, channels) < 0) {
		fprintf(stderr, "[FAIL] PB configure failed\n");
		goto cleanup;
	}
	if (pcm_configure(cap_pcm, SND_PCM_FORMAT_S32_LE, rate, channels) < 0) {
		fprintf(stderr, "[FAIL] CAP configure failed\n");
		goto cleanup;
	}

	if (loopback_set(ctl_dev, loop_ch, 1) < 0)
		printf("[WARN] Failed to enable Loopback %d\n", loop_ch);

	usleep(50000);

	build_tx_buffer(tx_buf, TX_REAL_FRAMES, TX_FLUSH_FRAMES, channels);

	ctx.cap_pcm     = cap_pcm;
	ctx.rx_buf      = calloc(RX_BUF_SAMPLES, sizeof(uint32_t));
	ctx.rx_capacity = RX_BUF_SAMPLES / channels;
	ctx.rx_total    = 0;
	ctx.channels    = channels;
	ctx.cap_running = 1;

	if (!ctx.rx_buf) {
		fprintf(stderr, "[FAIL] RX buffer alloc failed\n");
		goto cleanup;
	}

	ret = pthread_create(&ctx.cap_thread, NULL, capture_thread, &ctx);
	if (ret) {
		fprintf(stderr, "[FAIL] Cannot create capture thread: %s\n", strerror(ret));
		goto cleanup_buf;
	}
	ctx.thread_created = 1;

	usleep(10000);

	written = 0;
	while (written < TX_TOTAL_FRAMES) {
		chunk = TX_TOTAL_FRAMES - written;
		if (chunk > PERIOD_SIZE)
			chunk = PERIOD_SIZE;

		frames = snd_pcm_writei(pb_pcm, tx_buf + written * channels, chunk);
		if (frames < 0) {
			frames = snd_pcm_recover(pb_pcm, frames, 1);
			if (frames < 0) {
				fprintf(stderr, "[FAIL] PB write failed: %s\n", snd_strerror(frames));
				ctx.cap_running = 0;
				pthread_join(ctx.cap_thread, NULL);
				goto cleanup_buf;
			}
			continue;
		}
		written += frames;
	}

	ret = snd_pcm_drain(pb_pcm);
	if (ret < 0)
		fprintf(stderr, "[WARN] drain failed: %s\n", snd_strerror(ret));

	usleep(RX_TIMEOUT_MS * 1000);
	ctx.cap_running = 0;
	snd_pcm_drop(cap_pcm);
	pthread_join(ctx.cap_thread, NULL);

	printf("  RX captured: %u frames (%u samples, %lu bytes)\n",
	       ctx.rx_total, ctx.rx_total * channels,
	       (unsigned long)(ctx.rx_total * channels * sizeof(uint32_t)));

	if (ctx.rx_total == 0) {
		printf("  [FAIL] No data captured\n");
	} else {
		ctx.result = verify_loopback_with_shift(ctx.rx_buf,
							ctx.rx_total * channels,
							tx_buf,
							TX_REAL_FRAMES * channels);
	}

cleanup_buf:
	free(ctx.rx_buf);

cleanup:
	pthread_mutex_destroy(&ctx.lock);
	pthread_cond_destroy(&ctx.data_cond);
	if (pb_pcm) {
		snd_pcm_drop(pb_pcm);
		snd_pcm_close(pb_pcm);
	}
	if (cap_pcm) {
		snd_pcm_drop(cap_pcm);
		snd_pcm_close(cap_pcm);
	}

	loopback_set(ctl_dev, loop_ch, 0);

	printf("========== Test %s ==========\n\n",
	       ctx.result == 0 ? "PASSED" : "FAILED");
	return ctx.result;
}

static void usage(const char *prog)
{
	printf("Usage: %s [options]\n", prog);
	printf("  -p <dev>   Playback PCM device   (default: %s)\n", DEFAULT_PB_DEV);
	printf("  -c <dev>   Capture PCM device    (default: %s)\n", DEFAULT_CAP_DEV);
	printf("  -r <rate>  Sample rate           (default: %u)\n", DEFAULT_RATE);
	printf("  -n <ch>    Channels              (default: %u)\n", DEFAULT_CHANNELS);
	printf("  -l <ch>    SAI instance ID 0-3 (default: %d)\n", DEFAULT_LOOP_CH);
	printf("  -v         Verbose output\n");
	printf("  -h         Help\n");
}

int main(int argc, char *argv[])
{
	const char    *pb_dev   = DEFAULT_PB_DEV;
	const char    *cap_dev  = DEFAULT_CAP_DEV;
	unsigned int   rate     = DEFAULT_RATE;
	unsigned int   channels = DEFAULT_CHANNELS;
	int            loop_ch  = DEFAULT_LOOP_CH;
	int            opt = 0;

	while ((opt = getopt(argc, argv, "p:c:r:n:l:vh")) != -1) {
		switch (opt) {
		case 'p': pb_dev   = optarg;       break;
		case 'c': cap_dev  = optarg;       break;
		case 'r': rate     = atoi(optarg); break;
		case 'n': channels = atoi(optarg); break;
		case 'l': loop_ch  = atoi(optarg); break;
		case 'v': s_verbose = 1;           break;
		case 'h': usage(argv[0]); return 0;
		default:  usage(argv[0]); return 1;
		}
	}

	if (loop_ch < 0 || loop_ch > 3) {
		fprintf(stderr, "Invalid SAI instance ID: %d\n", loop_ch);
		return 1;
	}

	return run_loopback_test(pb_dev, cap_dev, rate, channels, loop_ch);
}
