/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 *  author: <xiaodong.zhao@artinchip.com>
 *  Desc: aic_http_stream
 */

/*why the macro definition is placed here:
after the header file ,the complier error*/

#define _LARGEFILE64_SOURCE

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>
#include <curl/curl.h>
#include <pthread.h>
#include <inttypes.h>

#include "aic_http_stream.h"
#include "aic_stream.h"
#include "mpp_log.h"
#include "mpp_mem.h"
#include "mpp_time.h"

// #define HTTP_STREAM_DEBUG
#define HTTP_STREAM_INFINITE_RETRY   (200)
#define HTTP_STREAM_BUFFER_HALF_SIZE (1024 * 1024)
#define HTTP_STREAM_BUFFER_SIZE (HTTP_STREAM_BUFFER_HALF_SIZE * 2)
#define HTTP_STREAM_DNS_CACHE_TIMEOUT_SEC 300L
#define HTTP_STREAM_INIT_MAX_RETRIES      2
#define HTTP_STREAM_RETRY_BASE_MS         200
#define HTTP_STREAM_INIT_RETRY_MAX_MS     800
#define HTTP_STREAM_VOD_RETRY_MAX_MS      2000
#define HTTP_STREAM_INIT_TIMEOUT_MS       20000LL
#define HTTP_STREAM_CONNECT_TIMEOUT_SEC   8L
#define HTTP_STREAM_LOW_SPEED_TIME_SEC    60L

static CURLSH *g_http_dns_share;
static pthread_once_t g_http_dns_share_once = PTHREAD_ONCE_INIT;
static pthread_mutex_t g_http_dns_share_mutex = PTHREAD_MUTEX_INITIALIZER;

/**
 * @brief Lock the shared curl DNS cache.
 * @param handle Curl easy handle requesting the lock.
 * @param data Curl data type being locked.
 * @param access Requested lock access mode.
 * @param userptr Curl share user data.
 */
static void http_dns_share_lock(CURL *handle, curl_lock_data data, curl_lock_access access, void *userptr)
{
    (void)handle;
    (void)data;
    (void)access;
    (void)userptr;
    pthread_mutex_lock(&g_http_dns_share_mutex);
}

/**
 * @brief Unlock the shared curl DNS cache.
 * @param handle Curl easy handle releasing the lock.
 * @param data Curl data type being unlocked.
 * @param userptr Curl share user data.
 */
static void http_dns_share_unlock(CURL *handle, curl_lock_data data, void *userptr)
{
    (void)handle;
    (void)data;
    (void)userptr;
    pthread_mutex_unlock(&g_http_dns_share_mutex);
}

/**
 * @brief Initialize the process-wide curl DNS cache.
 */
static void http_dns_share_init(void)
{
    CURLSHcode ret;

    g_http_dns_share = curl_share_init();
    if (!g_http_dns_share) {
        logw("curl DNS share init failed, use per-stream DNS cache");
        return;
    }

    ret = curl_share_setopt(g_http_dns_share, CURLSHOPT_LOCKFUNC, http_dns_share_lock);
    if (ret != CURLSHE_OK)
        goto err_cleanup;
    ret = curl_share_setopt(g_http_dns_share, CURLSHOPT_UNLOCKFUNC, http_dns_share_unlock);
    if (ret != CURLSHE_OK)
        goto err_cleanup;
    ret = curl_share_setopt(g_http_dns_share, CURLSHOPT_SHARE, CURL_LOCK_DATA_DNS);
    if (ret != CURLSHE_OK)
        goto err_cleanup;

    return;

err_cleanup:
    logw("curl DNS share setup failed: %s", curl_share_strerror(ret));
    curl_share_cleanup(g_http_dns_share);
    g_http_dns_share = NULL;
}

struct aic_http_stream {
    struct aic_stream base;

    CURLM *multi_handle;
    CURL *easy;
    char *url;

    s64 file_size;
    s64 file_pos;

    unsigned char *buf;
    s64 buf_size;
    s64 rd;
    s64 wt;

    pthread_t tid;
    int eos;
    int stop_flag;
    int write_flag;
    int init_flag;
    int live_stream;
    int retry_count;
    int last_http_code;
    int transfer_done;
    char curl_error[CURL_ERROR_SIZE];

    pthread_mutex_t mutex;

    time_t last_progress_time;
    curl_off_t last_dlnow;
};

static int curl_easy_opt_init(struct aic_http_stream *stream, s64 resume_from);

static inline unsigned long buf_readable(const struct aic_http_stream *stream)
{
    return stream->wt - stream->rd;
}

static inline unsigned long buf_writable(const struct aic_http_stream *stream)
{
    unsigned long ret = 0;
    s64 buf_writeable = stream->buf_size - buf_readable(stream);

    if (buf_writeable >= HTTP_STREAM_BUFFER_HALF_SIZE) {
        ret = buf_writeable - HTTP_STREAM_BUFFER_HALF_SIZE;
    }

    return ret;
}

/**
 * @brief Reset the stream state before a transfer restart.
 * @param stream HTTP stream to reset.
 * @param reset_stop_flag Non-zero to clear the stop request as well. The retry path
 *        passes zero: a concurrent close() may set stop_flag right after the caller
 *        tested it, and clearing it would hang the thread waiting in pthread_join().
 *        The seek path passes non-zero, its download thread is already joined, and
 *        clearing every field under one lock keeps readers from seeing a half reset.
 * @return Always 0.
 */
static int reset_http_stream(struct aic_http_stream *stream, int reset_stop_flag)
{
    pthread_mutex_lock(&stream->mutex);
    stream->rd = 0;
    stream->wt = 0;
    stream->eos = 0;
    if (reset_stop_flag)
        stream->stop_flag = 0;
    stream->last_http_code = 0;
    stream->transfer_done = 0;
    pthread_mutex_unlock(&stream->mutex);

    return 0;
}

static size_t write_callback(void *ptr, size_t sz, size_t nmemb, void *userdata)
{
    struct aic_http_stream *stream = (struct aic_http_stream *)userdata;
    const char *data = (const char *)ptr;
    unsigned long wt, first, avail;
    size_t size = sz * nmemb;

    if (NULL == stream) {
        loge("invalid parameter!");
        return 0;
    }

    if (size > HTTP_STREAM_BUFFER_HALF_SIZE) {
        loge("buffer too small, need:%ld actual:%d", size, HTTP_STREAM_BUFFER_HALF_SIZE);
    }

    // wait buffer
    while (1) {
        avail = buf_writable(stream);
        if (size <= avail) {
            break;
        }

        if (stream->stop_flag) {
            return 0;
        }

        usleep(100);
    }

    pthread_mutex_lock(&stream->mutex);
    wt = stream->wt % stream->buf_size;
    first = stream->buf_size - wt;
    if (first > size) {
        first = size;
    }
    memcpy(stream->buf + wt, data, first);

    if (size > first) {
        data += first;
        memcpy(stream->buf, data, size - first);
    }
    stream->wt += size;
    pthread_mutex_unlock(&stream->mutex);

    return size;
}

static size_t header_callback(void *ptr, size_t size, size_t nmemb, void *userdata)
{
    struct aic_http_stream *stream = (struct aic_http_stream *)userdata;
    size_t total_size = size * nmemb;
    char *header = (char *)ptr;

    if (NULL == stream) {
        loge("invalid parameter!");
        return -1;
    }

    logd("header callback: %s", header);

    if (strstr(header, "HTTP/") == header) {
        int code = 0;
        char *ip = NULL;
        char *end;
        char *status_start;
        char *status_end;
        long parsed_code;

        status_start = strchr(header, ' ');
        if (status_start) {
            while (*status_start == ' ')
                status_start++;
            parsed_code = strtol(status_start, &status_end, 10);
            if (status_end != status_start && parsed_code >= 100 && parsed_code <= 999)
                code = (int)parsed_code;
        }
        if (code != 0) {
            pthread_mutex_lock(&stream->mutex);
            stream->last_http_code = code;
            pthread_mutex_unlock(&stream->mutex);
        }
        if (stream->easy)
            curl_easy_getinfo(stream->easy, CURLINFO_PRIMARY_IP, &ip);
        /* strip trailing \r\n before print, or \r in header would overwrite output */
        end = (char *)header + strlen(header) - 1;
        while (end >= header && (*end == '\r' || *end == '\n')) end--;
        *(end + 1) = '\0';
        logd("[HTTP] %s (server_ip=%s)\n", header, ip ? ip : "unknown");
        if (code == 403) {
            loge("Received 403 Forbidden - Access denied");
        } else if (code == 404) {
            loge("Received 404 Not Found - URL may be expired");
        } else if (code == 503) {
            loge("Received 503 Service Unavailable - Server busy");
        }
    }

    pthread_mutex_lock(&stream->mutex);
    if (0 == stream->init_flag && stream->last_http_code >= 200 && stream->last_http_code < 300) {
        if (0 == strncmp(header, "Content-Length:", 15) ||
            0 == strncmp(header, "content-length:", 15)) {
            char *value = header + 15;
            while (*value == ' ') {
                value++;
            }

            stream->file_size = atoll(value);
            stream->init_flag = 1;

            logd("init_flag:%d file_size:%ld\n", stream->init_flag, stream->file_size);
        } else if ((strncasecmp(header, "Transfer-Encoding:", 18) == 0 && strstr(header, "chunked")) ||
                 (strncasecmp(header, "Accept-Ranges:", 14) == 0 && strstr(header, "none"))) {
            //Live stream detection - no Content-Length but has Transfer-Encoding or Accept-Ranges
            stream->file_size = -1;
            stream->init_flag = 1;
            stream->live_stream = 1;
            logd("Live stream detected (chunked/no ranges), init_flag set");
        } else if (stream->file_size == 0 && strncasecmp(header, "Connection:", 11) == 0 &&
                 strstr(header, "close")) {
            // Live stream with Connection: close and no Content-Length
            stream->file_size = -1;
            stream->init_flag = 1;
            stream->live_stream = 1;
            logd("Live stream detected (Connection: close, no Content-Length), init_flag set");
        }
    }
    pthread_mutex_unlock(&stream->mutex);


    return total_size;
}

static int progress_cb(void *clientp, curl_off_t dltotal, curl_off_t dlnow, curl_off_t ultotal, curl_off_t ulnow)
{
    struct aic_http_stream *stream = (struct aic_http_stream *)clientp;
    time_t now = time(NULL);

    // Reset timeout if making progress
    if (dlnow > stream->last_dlnow) {
        stream->last_progress_time = now;
        stream->last_dlnow = dlnow;
    }

    if (dltotal > 0) {
        logi("\r[%5.1f%%]  %lld / %lld  bytes\n", 100.0 * dlnow / dltotal,
                (long long)dlnow, (long long)dltotal);
    }
    // Check for stall (no progress for 30s)
    if ((now - stream->last_progress_time) > 30 && dlnow < dltotal) {
        logi("Download stalled, no progress for 30s");
        // Return non-zero to abort? Or let low-speed timeout handle it
    }
    return stream->stop_flag;
}

/**
 * @brief Log one compact error after a failed HTTP transfer.
 * @param stream HTTP stream containing the retry and error context.
 * @param easy Curl easy handle associated with the transfer.
 * @param result Curl transfer result.
 * @param initialized Whether response headers initialized the stream.
 * @param file_pos Current consumed stream offset.
 */
static void log_http_transfer_summary(struct aic_http_stream *stream, CURL *easy, CURLcode result,
                                      int initialized, s64 file_pos)
{
    char *ip = NULL;
    char *local_ip = NULL;
    char *effective_url = NULL;
    char *effective_host = NULL;
    const char *error_detail;
    const char *stage = "transfer";
    CURLU *url_handle = NULL;
    CURLUcode url_result;
    long http_code = 0;
    long redirect_count = 0;
    long os_errno = 0;
    long primary_port = 0;
    long local_port = 0;
    long num_connects = 0;
#ifdef HTTP_STREAM_DEBUG
    double dns_time = 0;
    double total_time = 0;
    curl_off_t download_size = 0;
    curl_off_t download_speed = 0;
#endif
    double connect_time = 0;
    double start_time = 0;

    curl_easy_getinfo(easy, CURLINFO_RESPONSE_CODE, &http_code);
    curl_easy_getinfo(easy, CURLINFO_PRIMARY_IP, &ip);
    curl_easy_getinfo(easy, CURLINFO_LOCAL_IP, &local_ip);
    curl_easy_getinfo(easy, CURLINFO_PRIMARY_PORT, &primary_port);
    curl_easy_getinfo(easy, CURLINFO_LOCAL_PORT, &local_port);
    curl_easy_getinfo(easy, CURLINFO_OS_ERRNO, &os_errno);
    curl_easy_getinfo(easy, CURLINFO_NUM_CONNECTS, &num_connects);
    curl_easy_getinfo(easy, CURLINFO_REDIRECT_COUNT, &redirect_count);
    curl_easy_getinfo(easy, CURLINFO_CONNECT_TIME, &connect_time);
    curl_easy_getinfo(easy, CURLINFO_STARTTRANSFER_TIME, &start_time);
#ifdef HTTP_STREAM_DEBUG
    curl_easy_getinfo(easy, CURLINFO_NAMELOOKUP_TIME, &dns_time);
    curl_easy_getinfo(easy, CURLINFO_TOTAL_TIME, &total_time);
    curl_easy_getinfo(easy, CURLINFO_SIZE_DOWNLOAD_T, &download_size);
    curl_easy_getinfo(easy, CURLINFO_SPEED_DOWNLOAD_T, &download_speed);

    if (result == CURLE_OK) {
        printf("[HTTP] result=%d code=%ld ip=%s redirects=%ld dns=%.1fms connect=%.1fms "
               "ttfb=%.1fms total=%.1fms size=%lld speed=%lldkB/s\n", result, http_code,
               ip && ip[0] ? ip : "unknown", redirect_count, dns_time * 1000,
               connect_time * 1000, start_time * 1000, total_time * 1000,
               (long long)download_size, (long long)download_speed / 1024);
    }
#endif

    if (result == CURLE_OK)
        return;

    error_detail = stream->curl_error[0] ? stream->curl_error : curl_easy_strerror(result);
    if (curl_easy_getinfo(easy, CURLINFO_EFFECTIVE_URL, &effective_url) == CURLE_OK &&
        effective_url) {
        url_handle = curl_url();
        if (url_handle) {
            url_result = curl_url_set(url_handle, CURLUPART_URL, effective_url, 0);
            if (url_result == CURLUE_OK &&
                curl_url_get(url_handle, CURLUPART_HOST, &effective_host, 0) != CURLUE_OK)
                effective_host = NULL;
            curl_url_cleanup(url_handle);
        }
    }

    if (result == CURLE_COULDNT_RESOLVE_HOST ||
        (result == CURLE_OPERATION_TIMEDOUT && strstr(error_detail, "Resolving timed out"))) {
        stage = redirect_count > 0 ? "redirect-resolve" : "resolve";
    } else if (http_code >= 400) {
        stage = "http";
    } else if (!ip || !ip[0]) {
        stage = "resolve/connect";
    } else if (connect_time <= 0) {
        stage = "connect";
    } else if (start_time <= 0) {
        stage = "first-byte";
    }

    printf("[HTTP-ERROR] stage=%s detail=\"%s\" redirects=%ld host=%s os_errno=%ld "
           "local=%s:%ld remote=%s:%ld connects=%ld retry=%d initialized=%d offset=%lld\n",
           stage, error_detail, redirect_count, effective_host ? effective_host : "unknown", os_errno,
           local_ip && local_ip[0] ? local_ip : "unknown", local_port,
           ip && ip[0] ? ip : "unknown", primary_port, num_connects, stream->retry_count,
           initialized, (long long)file_pos);
    if (effective_host)
        curl_free(effective_host);
}


/**
 * @brief Compute the exponential backoff delay of one retry.
 * @param retry_count 1-based retry index, zero or below means no delay.
 * @param max_delay_ms Upper bound of the returned delay.
 * @return Delay in milliseconds.
 */
static int get_retry_delay_ms(int retry_count, int max_delay_ms)
{
    int delay_ms;

    if (retry_count <= 0)
        return 0;

    /* Clamp the shift, the base delay left shifted by 16 already exceeds any cap */
    if (retry_count > 16)
        retry_count = 16;
    delay_ms = HTTP_STREAM_RETRY_BASE_MS << (retry_count - 1);

    return (delay_ms > max_delay_ms) ? max_delay_ms : delay_ms;
}

static int check_transfer_errors(struct aic_http_stream *stream, int *need_resume,
                                 int *retry_delay_ms)
{
    int transfer_error = 0;
    int recoverable;
    int max_retries;
    int initialized;
    int live_stream;
    long http_code;
    s64 file_pos;
    CURLcode result;
    CURLMsg *msg;
    int msgs_left;

    *need_resume = 0;
    *retry_delay_ms = 0;

    pthread_mutex_lock(&stream->mutex);
    live_stream = stream->live_stream;
    pthread_mutex_unlock(&stream->mutex);
    if (live_stream)
        return 0;

    while ((msg = curl_multi_info_read(stream->multi_handle, &msgs_left))) {
        if (msg->msg != CURLMSG_DONE)
            continue;

        result = msg->data.result;
        http_code = 0;
        curl_easy_getinfo(msg->easy_handle, CURLINFO_RESPONSE_CODE, &http_code);
        pthread_mutex_lock(&stream->mutex);
        stream->last_http_code = (int)http_code;
        file_pos = stream->file_pos;
        initialized = stream->init_flag;
        pthread_mutex_unlock(&stream->mutex);
        log_http_transfer_summary(stream, msg->easy_handle, result, initialized, file_pos);
        if (result == CURLE_OK) {
            // Transfer completed successfully, reset retry counter
            stream->retry_count = 0;
            continue;
        }

        transfer_error = 1;

        if (result == CURLE_HTTP_RETURNED_ERROR) {
            recoverable = (http_code == 408 || http_code == 429 ||
                           (http_code >= 500 && http_code < 600));
        } else {
            recoverable = (result == CURLE_PARTIAL_FILE ||
                           result == CURLE_RECV_ERROR ||
                           result == CURLE_OPERATION_TIMEDOUT ||
                           result == CURLE_COULDNT_RESOLVE_HOST ||
                           result == CURLE_COULDNT_CONNECT);
        }
        if (!recoverable)
            continue;

        max_retries = initialized ? HTTP_STREAM_INFINITE_RETRY : HTTP_STREAM_INIT_MAX_RETRIES;
        if (stream->retry_count >= max_retries) {
            loge("Max retries (%d) exceeded, giving up", max_retries);
            continue;
        }

        stream->retry_count++;
        *need_resume = 1;
        if (initialized) {
            /* VOD reconnects at once on the first retry, then backs off */
            *retry_delay_ms = get_retry_delay_ms(stream->retry_count - 1,
                                                 HTTP_STREAM_VOD_RETRY_MAX_MS);
            loge("VOD interrupted at %ld bytes, will retry %d/%d in %dms",
                 file_pos, stream->retry_count, max_retries, *retry_delay_ms);
        } else {
            *retry_delay_ms = get_retry_delay_ms(stream->retry_count,
                                                 HTTP_STREAM_INIT_RETRY_MAX_MS);
            logw("HTTP initialization failed, will retry %d/%d in %dms",
                 stream->retry_count, max_retries, *retry_delay_ms);
        }
    }

    return transfer_error;
}

void *http_download_thread(void *arg)
{
    struct aic_http_stream *stream = (struct aic_http_stream *)arg;
    int running = 0, need_resume = 0;
    int retry_delay_ms = 0;
    s64 resume_from = 0;
    CURLMcode mc;
    int has_error = 0;

    do {
        if (need_resume) {
            curl_multi_remove_handle(stream->multi_handle, stream->easy);
            curl_easy_cleanup(stream->easy);
            stream->easy = NULL;
            if (stream->stop_flag)
                break;
            if (retry_delay_ms > 0) {
                mc = curl_multi_poll(stream->multi_handle, NULL, 0,
                                     retry_delay_ms, NULL);
                if (mc != CURLM_OK) {
                    loge("HTTP retry wait failed: %s", curl_multi_strerror(mc));
                    has_error = 1;
                    break;
                }
            }
            if (stream->stop_flag)
                break;
            reset_http_stream(stream, 0);
            pthread_mutex_lock(&stream->mutex);
            resume_from = stream->file_pos;
            pthread_mutex_unlock(&stream->mutex);
            if (curl_easy_opt_init(stream, resume_from) != 0) {
                loge("Failed to re-init for resume.");
                has_error = 1;
                break;
            }
            need_resume = 0;
            retry_delay_ms = 0;
            has_error = 0; /* Reset error flag after successful reconnection */
        }
        mc = curl_multi_perform(stream->multi_handle, &running);

        if (running) {
            /* wait for activity, timeout or "nothing" */
            mc = curl_multi_poll(stream->multi_handle, NULL, 0, 1000, NULL);
        } else {
            logi("\nno more transfers\n");
        }

        if (mc) {
            printf("curl_multi_perform(), code %d\n", mc);
            has_error = 1;
            break;
        }

        //check if transfer closed prematurely
        if (check_transfer_errors(stream, &need_resume, &retry_delay_ms)) {
            has_error = 1;
        }
        if (need_resume)
            running = 1;

        if (stream->stop_flag) {
            logi("\nstop download thread!\n");
            break;
        }
    } while (running);

    /* Cleanup easy handle if not already cleaned by http_stream_open exit path */
    if (stream->easy) {
        curl_multi_remove_handle(stream->multi_handle, stream->easy);
        curl_easy_cleanup(stream->easy);
        stream->easy = NULL;
    }

    pthread_mutex_lock(&stream->mutex);
    if (!stream->stop_flag && !has_error) {
        stream->eos = 1;
        logd("http stream eos");
    }
    stream->transfer_done = 1;
    pthread_mutex_unlock(&stream->mutex);

    logi("http download thread exit!\n");

    return NULL;
}

static int start_http_down_thread(struct aic_http_stream *stream)
{
    return pthread_create(&stream->tid, NULL, http_download_thread, (void *)stream);
}

static int curl_easy_opt_init(struct aic_http_stream *stream, s64 resume_from)
{
    CURLcode ret;

    stream->easy = curl_easy_init();
    if (NULL == stream->easy) {
        loge("curl_easy_init failed!");
        return -1;
    }

    stream->curl_error[0] = '\0';
    ret = curl_easy_setopt(stream->easy, CURLOPT_ERRORBUFFER, stream->curl_error);
    if (ret != CURLE_OK)
        logw("Set curl error buffer failed: %s", curl_easy_strerror(ret));

    pthread_once(&g_http_dns_share_once, http_dns_share_init);
    if (g_http_dns_share) {
        ret = curl_easy_setopt(stream->easy, CURLOPT_SHARE, g_http_dns_share);
        if (ret != CURLE_OK)
            logw("curl DNS share attach failed: %s", curl_easy_strerror(ret));
    }
    curl_easy_setopt(stream->easy, CURLOPT_URL, stream->url);
    curl_easy_setopt(stream->easy, CURLOPT_WRITEDATA, stream);
    curl_easy_setopt(stream->easy, CURLOPT_WRITEFUNCTION, write_callback);
    curl_easy_setopt(stream->easy, CURLOPT_HEADERDATA, stream);
    curl_easy_setopt(stream->easy, CURLOPT_HEADERFUNCTION, header_callback);
    curl_easy_setopt(stream->easy, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(stream->easy, CURLOPT_MAXREDIRS, 10L);
    curl_easy_setopt(stream->easy, CURLOPT_POSTREDIR, CURL_REDIR_POST_ALL);
    curl_easy_setopt(stream->easy, CURLOPT_FAILONERROR, 1L);
    curl_easy_setopt(stream->easy, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(stream->easy, CURLOPT_SSL_VERIFYHOST, 0L);

    // Timeout settings - KEY CHANGES
    curl_easy_setopt(stream->easy, CURLOPT_TIMEOUT, 0L);           // No total timeout
    curl_easy_setopt(stream->easy, CURLOPT_CONNECTTIMEOUT,
                     HTTP_STREAM_CONNECT_TIMEOUT_SEC);
    curl_easy_setopt(stream->easy, CURLOPT_LOW_SPEED_TIME,
                     HTTP_STREAM_LOW_SPEED_TIME_SEC);
    curl_easy_setopt(stream->easy, CURLOPT_LOW_SPEED_LIMIT, 512L); // 512B/s minimum

    // TCP keepalive to prevent middlebox drops
    curl_easy_setopt(stream->easy, CURLOPT_TCP_KEEPALIVE, 1L);
    curl_easy_setopt(stream->easy, CURLOPT_TCP_KEEPIDLE, 120L);
    curl_easy_setopt(stream->easy, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(stream->easy, CURLOPT_XFERINFODATA, stream);
    curl_easy_setopt(stream->easy, CURLOPT_XFERINFOFUNCTION, progress_cb);
    curl_easy_setopt(stream->easy, CURLOPT_USERAGENT, "MPP-HttpStream/1.0");
    curl_easy_setopt(stream->easy, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(stream->easy, CURLOPT_IPRESOLVE, CURL_IPRESOLVE_V4);
    curl_easy_setopt(stream->easy, CURLOPT_DNS_CACHE_TIMEOUT, HTTP_STREAM_DNS_CACHE_TIMEOUT_SEC);
    curl_easy_setopt(stream->easy, CURLOPT_VERBOSE, 0L);
    if (resume_from > 0) {
        ret = curl_easy_setopt(stream->easy, CURLOPT_RESUME_FROM_LARGE,
                               (curl_off_t)resume_from);
        if (ret != CURLE_OK) {
            loge("Set HTTP resume offset failed: %s", curl_easy_strerror(ret));
            curl_easy_cleanup(stream->easy);
            stream->easy = NULL;
            return -1;
        }
        logi("Resume from bytes: %ld.\n", (long)resume_from);
    }
    /* add the individual transfer */
    curl_multi_add_handle(stream->multi_handle, stream->easy);
    curl_multi_setopt(stream->multi_handle, CURLMOPT_PIPELINING, CURLPIPE_MULTIPLEX);

    return 0;
}

static s64 http_stream_read(struct aic_stream *s, void *buf, s64 len)
{
    struct aic_http_stream *stream = (struct aic_http_stream *)s;
    unsigned long rd, avail, first;
    int wait_count = 100000;
    s64 read_len;
    s64 total_read = 0;

    // wait data ready
    while (total_read < len) {
        pthread_mutex_lock(&stream->mutex);
        avail = buf_readable(stream);
        if (avail > 0) {
            read_len = len - total_read;
            if (read_len > avail)
                read_len = avail;

            rd = stream->rd % stream->buf_size;
            first = stream->buf_size - rd;
            if (first > read_len)
                first = read_len;

            memcpy((char *)buf + total_read, stream->buf + rd, first);
            if (read_len > first) {
                memcpy((char *)buf + total_read + first, stream->buf, read_len - first);
            }
            stream->rd += read_len;
            stream->file_pos += read_len;
            total_read += read_len;
            pthread_mutex_unlock(&stream->mutex);

            continue;
        }

        if (stream->eos || stream->stop_flag) {
            pthread_mutex_unlock(&stream->mutex);
            break;
        }
        if (stream->transfer_done) {
            pthread_mutex_unlock(&stream->mutex);
            if (total_read > 0)
                break;
            loge("HTTP transfer failed while waiting for %ld bytes", len);

            return -1;
        }
        pthread_mutex_unlock(&stream->mutex);

        if (--wait_count <= 0) {
            logw("HTTP stream is still waiting for %ld bytes", len - total_read);
            wait_count = 100000;
        }
        usleep(100);
    }

    return total_read;
}

static s64 http_stream_write(struct aic_stream *s, void *buf, s64 len)
{
    struct aic_http_stream *stream = (struct aic_http_stream *)s;

    if (!stream->write_flag) {
        loge("not support write");
        return -1;
    }

    return 0;
}

static s64 http_stream_tell(struct aic_stream *s)
{
    struct aic_http_stream *stream = (struct aic_http_stream *)s;
    s64 pos = 0;

    pthread_mutex_lock(&stream->mutex);
    pos = (stream->write_flag) ? (stream->file_pos + buf_readable(stream)) : (stream->file_pos);
    pthread_mutex_unlock(&stream->mutex);

    return pos;
}

static s32 http_stream_close(struct aic_stream *s)
{
    struct aic_http_stream *stream = (struct aic_http_stream *)s;
    if (NULL == stream) {
        loge("invalid parameter!");
        return -1;
    }

    logd("file_stream_close");
    stream->stop_flag = 1;
    if (stream->multi_handle)
        curl_multi_wakeup(stream->multi_handle);

    pthread_join(stream->tid, NULL);
    if (stream->multi_handle) {
        curl_multi_cleanup(stream->multi_handle);
        stream->multi_handle = NULL;
    }

    pthread_mutex_destroy(&stream->mutex);

    if (stream->url) {
        free(stream->url);
        stream->url = NULL;
    }

    mpp_free(stream->buf);
    mpp_free(stream);

    return 0;
}

static s64 http_stream_seek(struct aic_stream *s, s64 offset, s32 whence)
{
    struct aic_http_stream *stream = (struct aic_http_stream *)s;
    s64 left_data, buf_start, buf_end, new_pos, file_pos;

    pthread_mutex_lock(&stream->mutex);
    file_pos = stream->file_pos;
    switch (whence) {
        case SEEK_SET:
            new_pos = offset;
            break;
        case SEEK_CUR:
            new_pos = file_pos + offset;
            break;
        case SEEK_END:
            if (stream->file_size > 0) {
                new_pos = stream->file_size + offset;
            } else {
                loge("cannot seek from end: unknown file size");
                pthread_mutex_unlock(&stream->mutex);
                return -1;
            }
            break;
        default:
            pthread_mutex_unlock(&stream->mutex);
            return -1;
    }

    // Boundary Check
    if (new_pos < 0) {
        new_pos = 0;
    }
    if (stream->file_size > 0 && new_pos > stream->file_size) {
        new_pos = stream->file_size;
    }

    // Check if it is within the buffer
    left_data = stream->buf_size - buf_readable(stream);
    if (left_data > file_pos) {
        left_data = file_pos;
    }
    buf_start = file_pos - left_data;
    buf_end = file_pos + buf_readable(stream);

    if (new_pos >= buf_start && new_pos <= buf_end) {
        s64 new_rd = stream->rd + (new_pos - file_pos);
        if (new_rd >= 0) {
            stream->rd = new_rd;
            stream->file_pos = new_pos;
            pthread_mutex_unlock(&stream->mutex);
            return new_pos;
        }
    }

    stream->file_pos = new_pos;
    pthread_mutex_unlock(&stream->mutex);

    logi("stop download thread!\n");
    stream->stop_flag = 1;

    if (stream->multi_handle) {
        curl_multi_wakeup(stream->multi_handle);
    }

    pthread_join(stream->tid, NULL);
    logd("download thread finish!\n");
    reset_http_stream(stream, 1);

    curl_easy_opt_init(stream, stream->file_pos);
    start_http_down_thread(stream);

    return new_pos;
}

static s64 http_stream_size(struct aic_stream *s)
{
    struct aic_http_stream *stream = (struct aic_http_stream *)s;

    return stream->file_size;
}


static s32 http_stream_control(struct aic_stream *s, enum stream_command cmd, void *params)
{
    struct aic_http_stream *stream = (struct aic_http_stream *)s;

    switch (cmd) {
        case STREAM_GET_LIVE_STATE:
            if (!params)
                return -1;
            pthread_mutex_lock(&stream->mutex);
            *(int *)params = stream->live_stream;
            pthread_mutex_unlock(&stream->mutex);
            break;
        case STREAM_GET_LAST_HTTP_ERROR:
            if (!params)
                return -1;
            pthread_mutex_lock(&stream->mutex);
            *(int *)params = stream->last_http_code;
            pthread_mutex_unlock(&stream->mutex);
            break;
        case STREAM_GET_MEASURED_BANDWIDTH:
            if (!params)
                return -1;
            *(int *)params = 0;
            break;

        default:
            return -1;
    }

    return 0;
}

s32 http_stream_open(const char *uri, struct aic_stream **s, int flags)
{
    struct aic_http_stream *stream = NULL;
    s64 init_start_ms = 0;
    s64 init_elapsed_ms = 0;
    s32 thread_started = 0;
    s32 init_flag = 0;
    s32 transfer_done = 0;
    s32 last_http_code = 0;
    s32 ret = 0;

    stream = (struct aic_http_stream *)mpp_alloc(sizeof(struct aic_http_stream));
    if (stream == NULL) {
        loge("mpp_alloc aic_stream ailed!!!!!\n");
        ret = -1;
        goto exit;
    }

    memset(stream, 0, sizeof(struct aic_http_stream));
    stream->url = strdup(uri);
    stream->buf_size = HTTP_STREAM_BUFFER_SIZE;
    pthread_mutex_init(&stream->mutex, NULL);

    stream->buf = (unsigned char *)mpp_alloc(stream->buf_size);
    if (stream->buf == NULL) {
        loge("alloc buf failed");
        ret = -2;
        goto exit;
    }

    stream->multi_handle = curl_multi_init();
    curl_easy_opt_init(stream, 0);

    if (start_http_down_thread(stream) != 0) {
        loge("create http_download_thread failed!");
        ret = -4;
        goto exit;
    }
    thread_started = 1;

    init_start_ms = mpp_get_time_ms();

    stream->base.read = http_stream_read;
    stream->base.write = http_stream_write;
    stream->base.close = http_stream_close;
    stream->base.seek = http_stream_seek;
    stream->base.size = http_stream_size;
    stream->base.tell = http_stream_tell;
    stream->base.control = http_stream_control;
    *s = &stream->base;

    while (1) {
        pthread_mutex_lock(&stream->mutex);
        init_flag = stream->init_flag;
        transfer_done = stream->transfer_done;
        last_http_code = stream->last_http_code;
        pthread_mutex_unlock(&stream->mutex);

        if (init_flag) {
            break;
        }

        if (transfer_done) {
            loge("HTTP transfer ended before stream initialization, status:%d", last_http_code);
            ret = -5;
            goto exit;
        }

        init_elapsed_ms = mpp_get_time_ms() - init_start_ms;
        if (init_elapsed_ms >= HTTP_STREAM_INIT_TIMEOUT_MS) {
            loge("wait for init timeout after %lldms", (long long)init_elapsed_ms);
            ret = -5;
            goto exit;
        }
        usleep(1000);
    }

    return ret;

exit:
    if (stream) {
        /* Ensure download thread is stopped and joined before cleanup */
        if (thread_started) {
            stream->stop_flag = 1;
            if (stream->multi_handle)
                curl_multi_wakeup(stream->multi_handle);
            pthread_join(stream->tid, NULL);
        }

        /* Cleanup curl handles only if thread hasn't already cleared them */
        if (stream->easy) {
            curl_multi_remove_handle(stream->multi_handle, stream->easy);
            curl_easy_cleanup(stream->easy);
            stream->easy = NULL;
        }
        if (stream->multi_handle) {
            curl_multi_cleanup(stream->multi_handle);
            stream->multi_handle = NULL;
        }
        if (stream->url) {
            free(stream->url);
        }
        if (stream->buf) {
            mpp_free(stream->buf);
        }
        pthread_mutex_destroy(&stream->mutex);
        mpp_free(stream);
    }

    *s = NULL;
    return ret;
}
