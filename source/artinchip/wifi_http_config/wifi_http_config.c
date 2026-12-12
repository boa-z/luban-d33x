/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * HTTP-based WiFi configuration captive portal.
 */

#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/stat.h>
#include <ctype.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <arpa/inet.h>
#include <netinet/tcp.h>
#include <pthread.h>
#include <poll.h>
#include <time.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdint.h>
#include <ifaddrs.h>
#include <netdb.h>
#include <net/if.h>
#include <sys/ioctl.h>
#include <linux/rtc.h>
/* Installed by the wpa_supplicant package (BR2_PACKAGE_WPA_SUPPLICANT_
 * WPA_CLIENT_SO); keeping a local copy would duplicate the upstream file. */
#include <wpa_ctrl.h>
#include "wifi_http_config.h"

#define SERVER_STRING       "Server: artinchiphttpd/0.1.0\r\n"
#define EVENT_BUF_SIZE      512

#define WHC_HTML_DIR        "/etc/wifi/html/"
#define WHC_HOSTAPD_CONF    "/etc/wifi/hostapd.conf"
#define WHC_UDHCPD_CONF     "/etc/wifi/udhcpd.conf"
#define WHC_WPA_CONF        "/etc/wifi/wpa_supplicant.conf"

#define WHC_HOSTAPD_PID_FILE  "/run/wifi_cfg_hostapd.pid"
#define WHC_HOSTAPD_RUN_CONF  "/tmp/wifi_cfg_hostapd.conf"
#define WHC_UDHCPD_PID_FILE   "/run/wifi_cfg_udhcpd.pid"
#define WHC_UDHCPC_PID_FILE   "/run/wifi_cfg_udhcpc.pid"

/* Log levels; the portal is chatty at info level during a connection. */
enum whc_log_level {
    WHC_LOG_ERROR = 0,
    WHC_LOG_WARNING,
    WHC_LOG_INFO,
    WHC_LOG_DEBUG,
};

static int g_log_level = WHC_LOG_INFO;

/**
 * @brief Emit one log line when the level is enabled.
 * @param level Message level, see enum whc_log_level.
 * @param fmt printf-style format string.
 */
#define whc_logl(level, fmt, ...)                                       \
    do {                                                                \
        if ((level) <= g_log_level)                                     \
            fprintf(stderr, "[wifi_cfg] " fmt "\n", ##__VA_ARGS__);     \
    } while (0)

#define whc_loge(fmt, ...) whc_logl(WHC_LOG_ERROR, fmt, ##__VA_ARGS__)
#define whc_logw(fmt, ...) whc_logl(WHC_LOG_WARNING, fmt, ##__VA_ARGS__)
#define whc_logi(fmt, ...) whc_logl(WHC_LOG_INFO, fmt, ##__VA_ARGS__)
#define whc_logd(fmt, ...) whc_logl(WHC_LOG_DEBUG, fmt, ##__VA_ARGS__)

/**
 * @brief Read a whole file into a NUL-terminated buffer.
 * @param content Receives the malloc'ed buffer, owned by the caller.
 * @param path File to read.
 * @return Number of bytes read, or -1 on error.
 */
static int whc_read_file(char **content, const char *path)
{
    FILE *fp;
    long size;
    char *buf;

    if (!content || !path)
        return -1;

    fp = fopen(path, "r");
    if (!fp)
        return -1;

    if (fseek(fp, 0, SEEK_END) != 0) {
        fclose(fp);
        return -1;
    }

    size = ftell(fp);
    if (size <= 0) {
        fclose(fp);
        return -1;
    }
    rewind(fp);

    buf = malloc((size_t)size + 1);
    if (!buf) {
        fclose(fp);
        return -1;
    }

    if (fread(buf, 1, (size_t)size, fp) != (size_t)size) {
        free(buf);
        fclose(fp);
        return -1;
    }

    buf[size] = '\0';
    fclose(fp);
    *content = buf;

    return (int)size;
}

enum monitor_state {
    WAIT_CONNECT,
    WAIT_IP,
    GOT_IP
};

/* ==================== Global state ==================== */

static struct {
    char sta_ifname[32];
    char ap_ifname[32];
    /* Copied, not referenced: in manual mode the AP only comes up when the
     * user asks for setup, long after wifi_cfg_start() returned and the
     * caller's buffers went away. */
    char ap_ip[64];
    char cast_name[64];
    const char *html_dir;
    const char *hostapd_conf;
    const char *udhcpd_conf;
    uint16_t http_port;
} g_cfg;

static volatile int g_running = 0;
static atomic_int g_stop_requested = 0;
static volatile int g_event_thread_running = 0;
static volatile int g_http_ready = 0;
static int g_server_sock = -1;
static pthread_t g_http_thread;
static pthread_t g_event_thread;

/* Event monitor sync — used by handle_post to wait for connect result */
static volatile int g_sta_has_ip = 0;
static volatile int g_connect_done = 1;
static volatile int g_connect_result = -1;
static volatile int g_auth_failed = 0;
static char g_fail_reason[128] = "timeout";
static pthread_mutex_t g_event_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  g_event_cond  = PTHREAD_COND_INITIALIZER;
static pthread_mutex_t g_ctrl_mutex  = PTHREAD_MUTEX_INITIALIZER;

static struct wpa_ctrl *g_sta_ctrl = NULL;
/* Commands go over their own connection: a socket that is not attached
 * receives no events, so a reply cannot be displaced by the event flood
 * that shares the attached one.  Without it SIGNAL_POLL's reply kept
 * getting lost and the UI showed no signal strength at all. */
static struct wpa_ctrl *g_sta_cmd_ctrl = NULL;
static char g_sta_ifname[32];

/* Non-zero while the captive portal is serving on the AP interface. */
static volatile int g_ap_mode = 0;

/* Non-zero when start-up may raise the setup AP on its own. */
static volatile int g_auto_ap = 1;

struct portal_dns {
    int sock;
    pthread_t thread;
    atomic_int stopping;
    struct in_addr addr;
};

static struct portal_dns *g_portal_dns = NULL;
static pthread_mutex_t g_dns_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_dns_cond = PTHREAD_COND_INITIALIZER;
static int g_dns_busy = 0;

/**
 * @brief Answer a single uncompressed DNS question with the AP address.
 * @param packet Query buffer, overwritten with the response.
 * @param len Query length in bytes.
 * @param capacity Buffer capacity in bytes.
 * @param addr AP IPv4 address in network byte order.
 * @return Response length, or zero for an invalid query.
 */
static size_t portal_dns_reply(unsigned char *packet, size_t len, size_t capacity, struct in_addr addr)
{
    size_t pos = 12;
    size_t end;
    unsigned int type, qclass;
    static const unsigned char answer[] = {
        0xc0, 0x0c, 0x00, 0x01, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x04
    };

    if (len < 17 || len > capacity || (packet[2] & 0xfa) || packet[4] || packet[5] != 1)
        return 0;
    while (pos < len && packet[pos]) {
        if (packet[pos] > 63 || pos + 1 + packet[pos] >= len)
            return 0;
        pos += 1 + packet[pos];
    }
    if (pos >= len || pos - 12 + 1 > 255 || pos + 5 > len)
        return 0;

    type = ((unsigned int)packet[pos + 1] << 8) | packet[pos + 2];
    qclass = ((unsigned int)packet[pos + 3] << 8) | packet[pos + 4];
    end = pos + 5;
    if (type == 1 && qclass == 1 && capacity - end < sizeof(answer) + sizeof(addr.s_addr))
        return 0;

    packet[2] = 0x84 | (packet[2] & 0x01);
    packet[3] = qclass == 1 ? 0 : 5;
    memset(packet + 6, 0, 6);
    if (type == 1 && qclass == 1) {
        packet[7] = 1;
        memcpy(packet + end, answer, sizeof(answer));
        end += sizeof(answer);
        memcpy(packet + end, &addr.s_addr, sizeof(addr.s_addr));
        end += sizeof(addr.s_addr);
    }

    return end;
}

/**
 * @brief Serve DNS independently while HTTP scans or connects to WiFi.
 * @param arg DNS service context.
 * @return NULL after stopping or a socket failure.
 */
static void *portal_dns_thread(void *arg)
{
    struct portal_dns *dns = arg;
    struct pollfd pfd = {dns->sock, POLLIN, 0};
    struct sockaddr_in peer;
    socklen_t peer_len;
    unsigned char packet[512];
    ssize_t len;
    size_t reply_len;
    int ret;

    while (!atomic_load(&dns->stopping)) {
        ret = poll(&pfd, 1, 250);
        if (ret < 0) {
            if (errno == EINTR)
                continue;
            whc_loge("[http_config] DNS poll failed: %s", strerror(errno));
            break;
        }
        if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) {
            whc_loge("[http_config] DNS socket failed: events=%d", pfd.revents);
            break;
        }
        if (!(pfd.revents & POLLIN))
            continue;

        peer_len = sizeof(peer);
        len = recvfrom(dns->sock, packet, sizeof(packet), MSG_TRUNC | MSG_DONTWAIT,
                       (struct sockaddr *)&peer, &peer_len);
        if (len < 0) {
            if (errno != EINTR && errno != EAGAIN && errno != EWOULDBLOCK)
                whc_loge("[http_config] DNS receive failed: %s", strerror(errno));
            continue;
        }
        reply_len = portal_dns_reply(packet, (size_t)len, sizeof(packet), dns->addr);
        if (!reply_len)
            continue;
        len = sendto(dns->sock, packet, reply_len, MSG_DONTWAIT,
                     (struct sockaddr *)&peer, peer_len);
        if (len != (ssize_t)reply_len)
            whc_loge("[http_config] DNS send failed: %s", strerror(errno));
    }

    return NULL;
}

/**
 * @brief Start captive DNS exclusively on the AP interface and IPv4 address.
 * @return Zero on success, or -1 after releasing acquired resources.
 */
static int portal_dns_start(void)
{
    struct portal_dns *dns;
    struct sockaddr_in addr = {0};
    int ret = -1;
    int wait_ret = 0;
    int starting = 0;

    pthread_mutex_lock(&g_dns_mutex);
    while (g_dns_busy && !wait_ret)
        wait_ret = pthread_cond_wait(&g_dns_cond, &g_dns_mutex);
    if (!wait_ret && !atomic_load(&g_stop_requested)) {
        if (g_portal_dns) {
            ret = atomic_load(&g_portal_dns->stopping) ? -1 : 0;
        } else {
            g_dns_busy = 1;
            starting = 1;
        }
    }
    pthread_mutex_unlock(&g_dns_mutex);
    if (!starting) {
        if (wait_ret)
            whc_loge("[http_config] DNS start wait failed: %s", strerror(wait_ret));

        return ret;
    }

    dns = calloc(1, sizeof(*dns));
    if (!dns) {
        whc_loge("[http_config] DNS allocation failed");
        goto err_idle;
    }
    atomic_init(&dns->stopping, 0);
    addr.sin_family = AF_INET;
    addr.sin_port = htons(53);
    if (inet_pton(AF_INET, g_cfg.ap_ip, &addr.sin_addr) != 1) {
        whc_loge("[http_config] invalid AP IP for DNS");
        goto err_free;
    }
    dns->addr = addr.sin_addr;
    dns->sock = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (dns->sock < 0) {
        whc_loge("[http_config] DNS socket failed: %s", strerror(errno));
        goto err_free;
    }
    if (setsockopt(dns->sock, SOL_SOCKET, SO_BINDTODEVICE,
                   g_cfg.ap_ifname, strlen(g_cfg.ap_ifname) + 1) < 0 ||
        bind(dns->sock, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        whc_loge("[http_config] DNS bind failed: %s", strerror(errno));
        goto err_sock;
    }
    ret = pthread_create(&dns->thread, NULL, portal_dns_thread, dns);
    if (ret) {
        whc_loge("[http_config] DNS thread failed: %s", strerror(ret));
        goto err_sock;
    }
    pthread_mutex_lock(&g_dns_mutex);
    g_portal_dns = dns;
    g_dns_busy = 0;
    pthread_cond_broadcast(&g_dns_cond);
    pthread_mutex_unlock(&g_dns_mutex);
    whc_logi("[http_config] captive DNS started on %s:53", g_cfg.ap_ip);

    return 0;

err_sock:
    close(dns->sock);
err_free:
    free(dns);
err_idle:
    pthread_mutex_lock(&g_dns_mutex);
    g_dns_busy = 0;
    pthread_cond_broadcast(&g_dns_cond);
    pthread_mutex_unlock(&g_dns_mutex);

    return -1;
}

/**
 * @brief Join the DNS worker before releasing the AP socket.
 */
static void portal_dns_stop(void)
{
    struct portal_dns *dns = NULL;
    int ret;
    int wait_ret = 0;

    pthread_mutex_lock(&g_dns_mutex);
    while (g_dns_busy && !wait_ret)
        wait_ret = pthread_cond_wait(&g_dns_cond, &g_dns_mutex);
    if (!wait_ret && g_portal_dns) {
        dns = g_portal_dns;
        g_dns_busy = 1;
        atomic_store(&dns->stopping, 1);
    }
    pthread_mutex_unlock(&g_dns_mutex);
    if (!dns) {
        if (wait_ret)
            whc_loge("[http_config] DNS stop wait failed: %s", strerror(wait_ret));
        return;
    }

    ret = pthread_join(dns->thread, NULL);
    if (ret) {
        whc_loge("[http_config] DNS join failed: %s", strerror(ret));
    } else {
        close(dns->sock);
        free(dns);
    }
    pthread_mutex_lock(&g_dns_mutex);
    if (!ret)
        g_portal_dns = NULL;
    g_dns_busy = 0;
    pthread_cond_broadcast(&g_dns_cond);
    pthread_mutex_unlock(&g_dns_mutex);
}

/* ==================== Forward declarations ==================== */

static int get_line(int sock, char *buff, int size);
static void handle_get(int sock, char *url);
static void handle_scan(int sock);
static int handle_post(int sock, char *url);
static int do_http(int sock);
static void not_found(int sock);
static void responce_headers(int sock, FILE *file);
static void responce_bodys(int sock, FILE *file);
static void unimplement(int sock);
static void do_responce(int sock, const char *path);
static void bad_request(int client);
static int hex_to_char(char c);
static char *url_decode(const char *str);
static int parse_wificonfig_info(char *buff, char *ssid, char *password);
static int recv_all(int sock, char *buff, int len);

/*
 * Read PID from pid_file, send SIGTERM (wait up to 500ms), then SIGKILL.
 * PID file is removed regardless of outcome.
 */
static void kill_daemon(const char *pid_file)
{
    FILE *fp;
    pid_t pid;
    int wait_ms;

    fp = fopen(pid_file, "r");
    if (!fp)
        return;

    if (fscanf(fp, "%d", (int *)&pid) == 1 && pid > 0) {
        if (kill(pid, SIGTERM) == 0) {
            for (wait_ms = 500; wait_ms > 0; wait_ms -= 50) {
                if (kill(pid, 0) != 0)
                    break;
                usleep(50000);
            }
        }
        if (kill(pid, 0) == 0)
            kill(pid, SIGKILL);
    }
    fclose(fp);
    unlink(pid_file);
}

/**
 * @brief Is the process named by @p pid_file still the daemon it claims?
 *
 * kill(pid, 0) alone also says yes for a reused pid, and a pid file left
 * behind by a killed demo would then pass for a live daemon -- which is how
 * a stale portal keeps looking healthy.
 *
 * @param pid_file Path of the pid file.
 * @param name     Expected process name, as /proc/<pid>/comm reports it.
 * @return 1 when that pid is alive and still @p name, otherwise 0.
 */
static int daemon_alive(const char *pid_file, const char *name)
{
    char path[64];
    char comm[64];
    FILE *fp;
    long pid = -1;
    size_t name_len;

    fp = fopen(pid_file, "r");
    if (!fp)
        return 0;
    if (fscanf(fp, "%ld", &pid) != 1)
        pid = -1;
    fclose(fp);

    if (pid <= 0 || kill((pid_t)pid, 0) != 0)
        return 0;

    snprintf(path, sizeof(path), "/proc/%ld/comm", pid);
    fp = fopen(path, "r");
    if (!fp)
        return 0;
    if (!fgets(comm, sizeof(comm), fp)) {
        fclose(fp);
        return 0;
    }
    fclose(fp);

    name_len = strlen(name);

    return strncmp(comm, name, name_len) == 0 && comm[name_len] == '\n';
}

/**
 * @brief Is the setup portal really up, rather than merely requested?
 *
 * The in-memory flags say what was asked for.  A daemon that died, a
 * listener that was closed under us or one left over from an earlier
 * process all leave them lying, so this asks the system instead: the two
 * daemons through their pid files, the HTTP side by connecting to the
 * address it would have bound.
 *
 * @return 1 when the AP and its portal are both up, otherwise 0.
 */
/**
 * @brief Is anything listening on @p ip : @p port?
 *
 * Read out of /proc/net/tcp rather than probed with connect(): the portal
 * binds to the AP's own interface, so a connection this device makes to its
 * own AP address travels over loopback and is refused even while the portal
 * is perfectly reachable from the hotspot.
 *
 * @param ip   IPv4 address in text form.
 * @param port Port in host byte order.
 * @return 1 when a listening socket holds that address, otherwise 0.
 */
static int portal_listening(const char *ip, uint16_t port)
{
    struct in_addr addr;
    char want[32];
    char line[256];
    FILE *fp;
    int found = 0;

    if (inet_pton(AF_INET, ip, &addr) != 1)
        return 0;

    /* /proc/net/tcp writes the address as the raw bytes read little-endian
     * (127.0.0.1 is "0100007F"), which is exactly s_addr on this target. */
    snprintf(want, sizeof(want), "%08X:%04X", (unsigned)addr.s_addr,
             (unsigned)port);

    fp = fopen("/proc/net/tcp", "r");
    if (!fp)
        return 0;

    /* Skip the header line. */
    if (!fgets(line, sizeof(line), fp)) {
        fclose(fp);
        return 0;
    }

    while (fgets(line, sizeof(line), fp)) {
        char local[32];
        unsigned state = 0;

        if (sscanf(line, " %*d: %31s %*s %X", local, &state) != 2)
            continue;
        /* 0A is TCP_LISTEN. */
        if (state == 0x0A && strcmp(local, want) == 0) {
            found = 1;
            break;
        }
    }
    fclose(fp);

    return found;
}

int wifi_cfg_portal_health(void)
{
    if (!daemon_alive(WHC_HOSTAPD_PID_FILE, "hostapd") ||
        !daemon_alive(WHC_UDHCPD_PID_FILE, "udhcpd"))
        return 0;

    return portal_listening(g_cfg.ap_ip, g_cfg.http_port);
}

/* STA functions (following wifi_p2p_config.c patterns) */
static int sta_interface_up(const char *ifname);
static int sta_wpa_ctrl_open(const char *ifname);
static void sta_wpa_ctrl_close(void);
static int sta_send_command(const char *cmd, char *reply, size_t *reply_len);
static int sta_connect(const char *ssid, const char *password);
static int sta_get_wpa_state(char *state_buf, size_t buf_len);
static int sta_is_connected(void);
static int sta_start_wpa_supplicant(const char *ifname);
static void sta_start_dhcpc(const char *ifname);
static pid_t is_wpa_supplicant_running(const char *ifname);

/* AP mode functions */
static int ap_mode_start(void);
static void ap_mode_stop(void);

/* Threads */
static void *http_accept_thread(void *arg);
static void *event_monitor_thread(void *arg);
static int do_wifi_connect_and_monitor(const char *ssid, const char *password);

/* HTTP server helpers */
static int http_server_start(void);
static void http_server_stop(void);

/* ==================== HTTP server functions ==================== */

static int get_line(int sock, char *buff, int size)
{
    int count = 0;
    char ch = '\0';
    int len;

    while (count < size - 1 && ch != '\n') {
        len = read(sock, &ch, 1);
        if (len == 1) {
            if (ch == '\r')
                continue;
            else if (ch == '\n')
                break;
            buff[count] = ch;
            count++;
        } else if (len == -1) {
            if (errno == EAGAIN || errno == EWOULDBLOCK)
                whc_logw("[http_config] client stalled, dropping request");
            else
                whc_loge("[http_config] read error: %s", strerror(errno));
            count = -1;
            break;
        } else {
            whc_loge("[http_config] client disconnected");
            count = -1;
            break;
        }
    }
    if (count >= 0)
        buff[count] = '\0';

    return count;
}

/**
 * @brief Identify common Android, Apple, Windows and Linux connectivity probes.
 * @param url Request path or absolute HTTP(S) URI without the query string.
 * @return One for a connectivity probe, otherwise zero.
 */
static int portal_is_probe(const char *url)
{
    static const char *const paths[] = {
        "/generate_204", "/generate204", "/gen_204", "/hotspot-detect.html", "/library/test/success.html",
        "/connecttest.txt", "/ncsi.txt", "/redirect", "/canonical.html", "/success.txt",
        "/check_network_status.txt"
    };
    size_t i;

    if (strncasecmp(url, "http://", 7) == 0)
        url = strchr(url + 7, '/');
    else if (strncasecmp(url, "https://", 8) == 0)
        url = strchr(url + 8, '/');
    if (!url)
        return 0;

    for (i = 0; i < sizeof(paths) / sizeof(paths[0]); i++) {
        if (strcmp(url, paths[i]) == 0)
            return 1;
    }

    return 0;
}

/**
 * @brief Direct the system network-login window to the existing setup page.
 * @param sock Connected HTTP client socket.
 */
static void portal_redirect(int sock)
{
    char response[256];
    int len;
    size_t sent = 0;
    ssize_t ret;

    len = snprintf(response, sizeof(response),
                   "HTTP/1.0 302 Found\r\n"
                   "Location: http://%s/\r\n"
                   "Cache-Control: no-store\r\n"
                   "Content-Length: 0\r\n"
                   "Connection: close\r\n\r\n", g_cfg.ap_ip);
    if (len < 0 || len >= (int)sizeof(response)) {
        whc_loge("[http_config] portal redirect is too long");
        return;
    }
    while (sent < (size_t)len) {
        ret = send(sock, response + sent, len - sent, MSG_NOSIGNAL);
        if (ret < 0 && errno == EINTR)
            continue;
        if (ret <= 0) {
            whc_loge("[http_config] portal redirect failed: %s", strerror(errno));
            return;
        }
        sent += ret;
    }
}

static void handle_get(int sock, char *url)
{
    int len = 0;
    char buff[512];
    char path[256];

    snprintf(path, sizeof(path), "%s%s", g_cfg.html_dir, url);
    whc_logd("[http_config] GET %s", url);

    do {
        len = get_line(sock, buff, sizeof(buff));
    } while (len > 0);

    if (portal_is_probe(url)) {
        portal_redirect(sock);
        return;
    }

    struct stat st;
    if (stat(path, &st) == -1) {
        whc_loge("[http_config] file not found: %s", path);
        not_found(sock);
    } else {
        do_responce(sock, path);
    }
}

/*
 * Parse wpa_supplicant.conf and extract up to max_ssids saved SSIDs.
 * Returns the number of saved SSIDs found.
 */
static int get_saved_ssids(char ssids[][65], int max_ssids)
{
    FILE *fp;
    char line[256];
    int count = 0;
    int in_network = 0;
    char *p, *q;

    fp = fopen(WHC_WPA_CONF, "r");
    if (!fp)
        return 0;

    while (fgets(line, sizeof(line), fp) && count < max_ssids) {
        /* Strip leading whitespace */
        p = line;
        while (*p == ' ' || *p == '\t')
            p++;

        if (strncmp(p, "network=", 8) == 0) {
            in_network = 1;
            continue;
        }

        if (in_network && p[0] == '}') {
            in_network = 0;
            continue;
        }

        if (in_network && strncmp(p, "ssid=", 5) == 0) {
            p += 5;
            if (*p == '"') {
                p++;
                q = strchr(p, '"');
                if (q) {
                    size_t len = (size_t)(q - p);
                    if (len >= 65) len = 64;
                    strncpy(ssids[count], p, len);
                    ssids[count][len] = '\0';
                    count++;
                }
            }
        }
    }

    fclose(fp);
    return count;
}

static int is_saved_ssid(const char *ssid, char saved[][65], int saved_count)
{
    int i;
    for (i = 0; i < saved_count; i++) {
        if (strcmp(ssid, saved[i]) == 0)
            return 1;
    }
    return 0;
}

static void handle_scan(int sock)
{
    int len;
    char buff[512];
    char json_buf[4096];
    char reply[4096];
    size_t reply_len;
    int retry, has_results;
    char *p, *line, *saveptr;
    int json_len;
    char saved_ssids[8][65];
    int saved_count;

    whc_logi("[http_config] GET /scan");

    /* Consume remaining request headers */
    do {
        len = get_line(sock, buff, sizeof(buff));
    } while (len > 0);

    /* Load saved SSIDs for priority sorting */
    saved_count = get_saved_ssids(saved_ssids, 8);

    /* Try cached scan results first (wpa_supplicant scans periodically) */
    has_results = 0;
    reply_len = sizeof(reply) - 1;
    if (sta_send_command("SCAN_RESULTS", reply, &reply_len) == 0) {
        reply[reply_len] = '\0';
        p = strchr(reply, '\n');
        if (p && *(p + 1) != '\0')
            has_results = 1;
    }

    if (!has_results) {
        /* No cached results — trigger a fresh scan */
        whc_logi("[http_config] no cached results, triggering SCAN");
        if (sta_send_command("SCAN", NULL, NULL) < 0) {
            whc_loge("[http_config] SCAN command failed");
            snprintf(json_buf, sizeof(json_buf), "[]");
            goto send_response;
        }

        /* Poll SCAN_RESULTS until we have data, up to 4 seconds */
        for (retry = 0; retry < 40; retry++) {
            usleep(100000);
            reply_len = sizeof(reply) - 1;
            if (sta_send_command("SCAN_RESULTS", reply, &reply_len) < 0)
                continue;
            reply[reply_len] = '\0';
            p = strchr(reply, '\n');
            if (p && *(p + 1) != '\0') {
                has_results = 1;
                break;
            }
        }
    } else {
        whc_logi("[http_config] using cached scan results");
    }

    if (!has_results) {
        whc_loge("[http_config] scan returned no results");
        snprintf(json_buf, sizeof(json_buf), "[]");
        goto send_response;
    }
    whc_logi("[http_config] scan results received");

    /* Build JSON array from SCAN_RESULTS.
     * Line format: bssid\tfreq\tsignal\tflags\tssid */
    json_buf[0] = '[';
    json_len = 1;

    line = strtok_r(p + 1, "\n", &saveptr);
    while (line && json_len < (int)sizeof(json_buf) - 64) {
        char ssid[65] = {0};
        int signal = 0;
        int secure = 0;
        char *fields[5];
        int nf = 0;
        char *tok, *save2;
        int ci, ei;
        char escaped[128];

        tok = strtok_r(line, "\t", &save2);
        while (tok && nf < 5) {
            fields[nf++] = tok;
            tok = strtok_r(NULL, "\t", &save2);
        }

        if (nf >= 5) {
            strncpy(ssid, fields[4], sizeof(ssid) - 1);
            ssid[sizeof(ssid) - 1] = '\0';
            signal = atoi(fields[2]);

            /* Determine security: anything beyond plain [ESS] */
            if (strstr(fields[3], "WPA") || strstr(fields[3], "WEP") ||
                strstr(fields[3], "WPS") || strstr(fields[3], "IEEE8021X") ||
                strstr(fields[3], "EAP"))
                secure = 1;

            if (ssid[0] != '\0') {
                /* JSON-escape the SSID */
                ei = 0;
                for (ci = 0; ssid[ci] && ei < (int)sizeof(escaped) - 4; ci++) {
                    if (ssid[ci] == '"') {
                        escaped[ei++] = '\\';
                        escaped[ei++] = '"';
                    } else if (ssid[ci] == '\\') {
                        escaped[ei++] = '\\';
                        escaped[ei++] = '\\';
                    } else {
                        escaped[ei++] = ssid[ci];
                    }
                }
                escaped[ei] = '\0';

                if (json_len > 1)
                    json_buf[json_len++] = ',';

                if (is_saved_ssid(ssid, saved_ssids, saved_count)) {
                    json_len += snprintf(json_buf + json_len,
                                         sizeof(json_buf) - json_len,
                                         "{\"s\":\"%s\",\"sg\":%d,\"sec\":%d,\"saved\":1}",
                                         escaped, signal, secure);
                } else {
                    json_len += snprintf(json_buf + json_len,
                                         sizeof(json_buf) - json_len,
                                         "{\"s\":\"%s\",\"sg\":%d,\"sec\":%d}",
                                         escaped, signal, secure);
                }
            }
        }

        line = strtok_r(NULL, "\n", &saveptr);
    }

    if (json_len + 2 < (int)sizeof(json_buf))
        json_buf[json_len++] = ']';
    json_buf[json_len] = '\0';

send_response:
    /* Send HTTP response with JSON body */
    {
        char hdr[256];
        int body_len = (int)strlen(json_buf);

        whc_logi("[http_config] /scan response: %d bytes", body_len);

        snprintf(hdr, sizeof(hdr),
                 "HTTP/1.0 200 OK\r\n"
                 "Content-Type: application/json\r\n"
                 "Access-Control-Allow-Origin: *\r\n"
                 "Content-Length: %d\r\n"
                 "Connection: close\r\n"
                 "\r\n", body_len);
        send(sock, hdr, strlen(hdr), 0);
        send(sock, json_buf, body_len, 0);
    }
}

static void bad_request(int client)
{
    char buf[128];

    snprintf(buf, sizeof(buf), "HTTP/1.0 400 BAD REQUEST\r\n");
    send(client, buf, strlen(buf), 0);
    snprintf(buf, sizeof(buf), "Content-type: text/html\r\n");
    send(client, buf, strlen(buf), 0);
    snprintf(buf, sizeof(buf), "\r\n");
    send(client, buf, strlen(buf), 0);
    snprintf(buf, sizeof(buf), "<P>Your browser sent a bad request, ");
    send(client, buf, strlen(buf), 0);
    snprintf(buf, sizeof(buf), "such as a POST without a Content-Length.\r\n");
    send(client, buf, strlen(buf), 0);
}

static int hex_to_char(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    return -1;
}

static char *url_decode(const char *str)
{
    if (str == NULL)
        return NULL;

    size_t len = strlen(str);
    char *decoded = (char *)malloc(len + 1);
    if (decoded == NULL)
        return NULL;

    size_t i = 0, j = 0;
    while (str[i] != '\0') {
        if (str[i] == '%' && str[i + 1] != '\0' && str[i + 2] != '\0') {
            int high = hex_to_char(str[i + 1]);
            int low = hex_to_char(str[i + 2]);
            if (high != -1 && low != -1) {
                decoded[j++] = (char)((high << 4) | low);
                i += 3;
                continue;
            } else {
                decoded[j++] = str[i++];
            }
        } else {
            decoded[j++] = str[i++];
        }
    }
    decoded[j] = '\0';
    return decoded;
}

/* Truncated, credential-free copy of a request body, for the logs. */
static char g_log_body[96];

/**
 * @brief Copy the head of @p body into g_log_body, stopping at "password=".
 *
 * The body is client-controlled and may carry a credential: the log wants
 * enough of it to tell a broken client from a broken parse, and nothing
 * that would leak what the user typed.
 *
 * @param body Request body, NUL-terminated.
 * @param max  Maximum bytes of the body to keep.
 */
static void log_body_prefix(const char *body, size_t max)
{
    size_t keep = strlen(body);
    const char *secret = strstr(body, "password=");

    if (secret && (size_t)(secret - body) < keep)
        keep = (size_t)(secret - body);
    if (keep > max)
        keep = max;
    if (keep >= sizeof(g_log_body))
        keep = sizeof(g_log_body) - 1;

    memcpy(g_log_body, body, keep);
    g_log_body[keep] = '\0';
}

/**
 * @brief Read exactly @p len bytes, or as many as the peer sends.
 *
 * A blocking recv() returns as soon as any data arrives, so a body that was
 * split across TCP segments would otherwise leave the tail of the buffer
 * holding whatever the previous request left there.
 *
 * @param sock Connected socket, with a receive timeout already set.
 * @param buff Destination buffer.
 * @param len  Bytes expected.
 * @return Bytes read; less than @p len means the peer stopped early.
 */
static int recv_all(int sock, char *buff, int len)
{
    int got = 0;

    while (got < len) {
        int n = recv(sock, buff + got, len - got, 0);

        if (n > 0) {
            got += n;
            continue;
        }
        if (n < 0 && errno == EINTR)
            continue;
        break;
    }

    return got;
}

static int parse_wificonfig_info(char *buff, char *ssid, char *password)
{
    char *ptr = NULL;
    int i;
    char *decode = NULL;

    decode = url_decode(buff);
    if (!decode) {
        whc_loge("[http_config] url decode error");
        return -1;
    }

    ptr = strstr(decode, "ssid=");
    if (ptr == NULL) {
        /* What arrived is the only thing that tells a broken client apart
         * from a broken parse, and this submit is the one request on this
         * AP that has to work.  Bounded, and cut at "password=" so the log
         * can never carry a credential. */
        log_body_prefix(buff, 80);
        whc_loge("[http_config] Can't get ssid info from POST body "
                 "(%u bytes: %s)", (unsigned)strlen(buff), g_log_body);
        free(decode);
        return -1;
    }
    ptr += 5;

    for (i = 0; *ptr != '&' && *ptr != '\0' && i < 64; i++) {
        ssid[i] = *ptr;
        ptr++;
    }
    ssid[i] = '\0';

    ptr = strstr(ptr, "password=");
    if (ptr == NULL) {
        whc_loge("[http_config] Can't get password info from POST body");
        free(decode);
        return -1;
    }
    ptr += 9;
    for (i = 0; *ptr != '\0' && i < 64; i++) {
        password[i] = *ptr;
        ptr++;
    }
    password[i] = '\0';
    whc_logi("[http_config] Got ssid=[%s]", ssid);

    free(decode);
    return 0;
}

static int handle_post(int sock, char *url)
{
    int len = 0;
    char buff[1024];
    char *ptr = NULL;
    char ssid[65];
    char password[65];
    int content_length = -1;
    int connect_ret;
    char new_path[256];
    struct stat st;

    whc_logd("[http_config] POST %s", url);

    memset(ssid, 0, sizeof(ssid));
    memset(password, 0, sizeof(password));

    do {
        len = get_line(sock, buff, sizeof(buff));
        if (len < 0)
            return 0;

        if (len == 0 && content_length != -1) {
            whc_logd("[http_config] content_length=%d", content_length);

            /* Refuse rather than overrun buff[]: the length comes from the
             * client. */
            if (content_length < 0 || content_length >= (int)sizeof(buff)) {
                whc_loge("[http_config] POST body length out of range: %d",
                         content_length);
                content_length = -1;
                break;
            }

            len = recv_all(sock, buff, content_length);
            if (len != content_length) {
                whc_loge("[http_config] short POST body: %d of %d bytes",
                         len, content_length);
                content_length = -1;
                break;
            }

            buff[content_length] = '\0';
            whc_logd("[http_config] POST body: %s", buff);
            break;
        }

        ptr = strstr(buff, "Content-Length:");
        if (ptr != NULL) {
            content_length = atoi(&(ptr[16]));
        }
    } while (len > 0);

    if (content_length == -1) {
        bad_request(sock);
        return 0;
    }

    if (parse_wificonfig_info(buff, ssid, password) != 0) {
        bad_request(sock);
        return 0;
    }

    /* Do WiFi connect with wpa_ctrl event monitoring.
     * AP stays up during the whole process so the client can receive the response. */
    connect_ret = do_wifi_connect_and_monitor(ssid, password);
    if (connect_ret == 0) {
        snprintf(new_path, sizeof(new_path), "%ssuccess_result.html", g_cfg.html_dir);
        if (stat(new_path, &st) == -1) {
            whc_loge("[http_config] file not found: %s", new_path);
            not_found(sock);
        } else {
            do_responce(sock, new_path);
        }
    } else {
        /* Serve fail page with reason injected as a script tag */
        snprintf(new_path, sizeof(new_path), "%sfail_result.html", g_cfg.html_dir);
        FILE *fp = fopen(new_path, "r");
        if (!fp) {
            whc_loge("[http_config] file not found: %s", new_path);
            not_found(sock);
        } else {
            struct stat fst;
            fstat(fileno(fp), &fst);
            char script_tag[160];
            int tag_len = snprintf(script_tag, sizeof(script_tag),
                                   "<script>window.__failReason=\"%s\";</script>\n",
                                   g_fail_reason);
            char hdr[256];
            int total_len = tag_len + (int)fst.st_size;
            snprintf(hdr, sizeof(hdr),
                     "HTTP/1.0 200 OK\r\n"
                     "Content-Type: text/html\r\n"
                     "Content-Length: %d\r\n"
                     "Connection: close\r\n"
                     "\r\n", total_len);
            send(sock, hdr, strlen(hdr), 0);
            send(sock, script_tag, tag_len, 0);
            /* Send file content */
            char *fbuf = (char *)malloc(fst.st_size);
            if (fbuf) {
                fread(fbuf, 1, fst.st_size, fp);
                send(sock, fbuf, fst.st_size, 0);
                free(fbuf);
            }
            fclose(fp);
        }
    }

    /* Stop AP mode after STA successfully got IP.
     * Brief delay for TCP stack to flush the response to the client. */
    if (connect_ret == 0) {
        sleep(2);
        ap_mode_stop();
    }

    /* Return 1 on success to signal server shutdown, 0 on failure to keep running */
    return (connect_ret == 0) ? 1 : 0;
}

int do_http(int sock)
{
    int len = 0;
    char buff[512];
    char url[256];
    char method[64];
    int i = 0, j = 0;
    char *p;

    len = get_line(sock, buff, sizeof(buff));
    if (len <= 0)
        return 0;

    /* Parse method */
    while (!isspace(buff[j]) && i < (int)sizeof(method) - 1) {
        method[i] = buff[j];
        i++;
        j++;
    }
    method[i] = '\0';
    whc_logd("[http_config] method: %s", method);

    /* Skip whitespace and parse URL */
    while (isspace(buff[j])) j++;
    i = 0;
    while (!isspace(buff[j]) && i < (int)sizeof(url) - 1) {
        url[i] = buff[j];
        i++;
        j++;
    }
    url[i] = '\0';

    /* Strip query string */
    p = strchr(url, '?');
    if (p)
        *p = '\0';

    /* Default to index.html for root */
    if (url[0] == '\0' || (url[0] == '/' && url[1] == '\0'))
        strcat(url, "index.html");

    whc_logd("[http_config] url: %s", url);

    if (strncasecmp(method, "GET", i) == 0) {
        if (strcmp(url, "/scan") == 0)
            handle_scan(sock);
        else
            handle_get(sock, url);
    } else if (strncasecmp(method, "POST", i) == 0) {
        return handle_post(sock, url);
    } else {
        whc_logw("[http_config] unsupported method: %s", method);
        do {
            len = get_line(sock, buff, sizeof(buff));
        } while (len > 0);
        unimplement(sock);
    }
    return 0;
}

void not_found(int sock)
{
    char buf[128];

    snprintf(buf, sizeof(buf), "HTTP/1.0 404 NOT FOUND\r\n");
    send(sock, buf, strlen(buf), 0);
    snprintf(buf, sizeof(buf), SERVER_STRING);
    send(sock, buf, strlen(buf), 0);
    snprintf(buf, sizeof(buf), "Content-Type: text/html\r\n");
    send(sock, buf, strlen(buf), 0);
    snprintf(buf, sizeof(buf), "\r\n");
    send(sock, buf, strlen(buf), 0);
    snprintf(buf, sizeof(buf), "<HTML><TITLE>Not Found</TITLE>\r\n");
    send(sock, buf, strlen(buf), 0);
    snprintf(buf, sizeof(buf), "<BODY><P>The server could not fulfill\r\n");
    send(sock, buf, strlen(buf), 0);
    snprintf(buf, sizeof(buf), "your request because the resource specified\r\n");
    send(sock, buf, strlen(buf), 0);
    snprintf(buf, sizeof(buf), "is unavailable or nonexistent.\r\n");
    send(sock, buf, strlen(buf), 0);
    snprintf(buf, sizeof(buf), "</BODY></HTML>\r\n");
    send(sock, buf, strlen(buf), 0);
}

/**
 * @brief Write a whole buffer to a socket, retrying short writes.
 * @param sock Connected client socket.
 * @param buf Data to send.
 * @param len Number of bytes to send.
 * @return 0 when everything was written, -1 on socket error.
 *
 * A blocking write() may still return a short count when a signal
 * interrupts it; leaving the rest unsent stalls the browser on a body it
 * was promised by Content-Length.
 */
static int send_all(int sock, const char *buf, size_t len)
{
    size_t sent = 0;

    while (sent < len) {
        ssize_t ret = send(sock, buf + sent, len - sent, MSG_NOSIGNAL);

        if (ret < 0 && errno == EINTR)
            continue;
        if (ret <= 0) {
            whc_loge("[http_config] send failed after %zu/%zu bytes: %s",
                     sent, len, strerror(errno));
            return -1;
        }
        sent += (size_t)ret;
    }

    return 0;
}

void responce_headers(int sock, FILE *file)
{
    struct stat st;
    char buff[1024] = {0};
    char temp[64];
    const char *head =
        "HTTP/1.0 200 OK\r\n"
        "Server:ArtInChip Private Server\r\n"
        "Content-Type: text/html\r\n"
        "Connection: Close\r\n";

    strcpy(buff, head);

    int fd = fileno(file);
    fstat(fd, &st);

    int size = st.st_size;
    snprintf(temp, sizeof(temp), "Content-Length:%d\r\n\r\n", size);

    strcat(buff, temp);

    send_all(sock, buff, strlen(buff));
    whc_logd("[http_config] response headers: size=%d", size);
}

void responce_bodys(int sock, FILE *file)
{
    fseek(file, 0, SEEK_END);
    long fileSize = ftell(file);
    rewind(file);

    if (fileSize <= 0) {
        whc_loge("[http_config] invalid response body size: %ld", fileSize);
        return;
    }

    char *buffer = (char *)malloc((size_t)fileSize);
    if (buffer == NULL) {
        whc_loge("[http_config] Failed to allocate memory for response body");
        return;
    }

    size_t got = fread(buffer, 1, (size_t)fileSize, file);
    if (send_all(sock, buffer, got) == 0)
        whc_logd("[http_config] response body: %zu bytes", got);

    free(buffer);
}

void unimplement(int sock)
{
    char buf[128];

    snprintf(buf, sizeof(buf), "HTTP/1.0 501 Method Not Implemented\r\n");
    send(sock, buf, strlen(buf), 0);
    snprintf(buf, sizeof(buf), SERVER_STRING);
    send(sock, buf, strlen(buf), 0);
    snprintf(buf, sizeof(buf), "Content-Type: text/html\r\n");
    send(sock, buf, strlen(buf), 0);
    snprintf(buf, sizeof(buf), "\r\n");
    send(sock, buf, strlen(buf), 0);
    snprintf(buf, sizeof(buf), "<HTML><HEAD><TITLE>Method Not Implemented\r\n");
    send(sock, buf, strlen(buf), 0);
    snprintf(buf, sizeof(buf), "</TITLE></HEAD>\r\n");
    send(sock, buf, strlen(buf), 0);
    snprintf(buf, sizeof(buf), "<BODY><P>HTTP request method not supported.\r\n");
    send(sock, buf, strlen(buf), 0);
    snprintf(buf, sizeof(buf), "</BODY></HTML>\r\n");
    send(sock, buf, strlen(buf), 0);
}

void do_responce(int sock, const char *path)
{
    FILE *resource = NULL;

    resource = fopen(path, "r");
    if (resource == NULL) {
        whc_loge("[http_config] open file %s error", path);
        not_found(sock);
        return;
    }

    responce_headers(sock, resource);
    responce_bodys(sock, resource);
    fclose(resource);
}

/* ==================== STA functions (wpa_ctrl based) ==================== */

static pid_t is_wpa_supplicant_running(const char *ifname)
{
    FILE *fp;
    char cmd[128];
    char line[256];
    pid_t pid = 0;

    if (!ifname)
        return 0;

    snprintf(cmd, sizeof(cmd), "ps | grep wpa_supplicant | grep -v grep | grep '%s'", ifname);
    fp = popen(cmd, "r");
    if (fp == NULL) {
        whc_loge("[http_config] popen failed");
        return 0;
    }

    if (fgets(line, sizeof(line), fp) != NULL) {
        sscanf(line, "%d", &pid);
    }
    pclose(fp);
    return pid;
}

/* The SDIO probe of the built-in WLAN driver can trail the start of the
 * init sequence, so the interface may not exist yet when the caller is
 * reached.  Waiting here keeps that timing detail out of the init script. */
#define WHC_IFACE_WAIT_MS      10000
#define WHC_IFACE_WAIT_STEP_MS 200

/**
 * @brief Wait until the kernel has created a network interface.
 * @param ifname Interface name.
 * @param timeout_ms Maximum time to wait, in milliseconds.
 * @return 0 once the interface exists, or -1 on timeout.
 */
static int sta_wait_interface(const char *ifname, int timeout_ms)
{
    int waited;

    if (!ifname)
        return -1;

    /* Probe first, sleep after: the final round must not pay for one more
     * step, which would put the real ceiling past the declared timeout. */
    for (waited = 0; waited <= timeout_ms; waited += WHC_IFACE_WAIT_STEP_MS) {
        if (if_nametoindex(ifname) != 0)
            return 0;
        if (waited < timeout_ms)
            usleep(WHC_IFACE_WAIT_STEP_MS * 1000);
    }

    whc_loge("[http_config] interface %s did not appear in %d ms",
             ifname, timeout_ms);
    return -1;
}

static int sta_interface_up(const char *ifname)
{
    char cmd[128];
    if (!ifname)
        return -1;
    if (sta_wait_interface(ifname, WHC_IFACE_WAIT_MS) < 0)
        return -1;
    snprintf(cmd, sizeof(cmd), "ifconfig %s up", ifname);
    if (system(cmd) != 0) {
        whc_loge("[http_config] failed to bring up %s", ifname);
        return -1;
    }
    whc_logi("[http_config] interface %s up", ifname);
    return 0;
}

static int sta_wpa_ctrl_open(const char *ifname)
{
    char path[128];
    int retry;

    if (!ifname)
        return -1;

    snprintf(path, sizeof(path), "/var/run/wpa_supplicant/%s", ifname);

    /* Retry up to 5 times (40ms each, total ~200ms) for the control
     * socket to appear — wpa_supplicant may not have created it yet. */
    for (retry = 0; retry < 5; retry++) {
        g_sta_ctrl = wpa_ctrl_open(path);
        if (g_sta_ctrl)
            break;
        usleep(40000);
    }
    if (!g_sta_ctrl) {
        whc_loge("[http_config] wpa_ctrl_open failed for %s", ifname);
        return -1;
    }
    if (wpa_ctrl_attach(g_sta_ctrl) != 0) {
        wpa_ctrl_close(g_sta_ctrl);
        g_sta_ctrl = NULL;
        whc_loge("[http_config] wpa_ctrl_attach failed for %s", ifname);
        return -1;
    }

    /* Deliberately not attached: it only ever sends commands.  Falling
     * back to the attached socket keeps the old behaviour if this one
     * cannot be opened. */
    g_sta_cmd_ctrl = wpa_ctrl_open(path);
    if (!g_sta_cmd_ctrl)
        whc_logw("[http_config] no command channel, sharing the event one");

    strncpy(g_sta_ifname, ifname, sizeof(g_sta_ifname) - 1);
    return 0;
}

static void sta_wpa_ctrl_close(void)
{
    if (g_sta_cmd_ctrl) {
        wpa_ctrl_close(g_sta_cmd_ctrl);
        g_sta_cmd_ctrl = NULL;
    }

    if (g_sta_ctrl) {
        wpa_ctrl_detach(g_sta_ctrl);
        wpa_ctrl_close(g_sta_ctrl);
        g_sta_ctrl = NULL;
    }

    pid_t pid = is_wpa_supplicant_running(g_sta_ifname);
    if (pid > 0) {
        kill(pid, SIGKILL);
    }
}

static int sta_send_command(const char *cmd, char *reply, size_t *reply_len)
{
    size_t len = 0;

    struct wpa_ctrl *ctrl = g_sta_cmd_ctrl ? g_sta_cmd_ctrl : g_sta_ctrl;

    if (!ctrl || !cmd)
        return -1;

    len = reply_len ? *reply_len : 0;
    pthread_mutex_lock(&g_ctrl_mutex);
    int ret = wpa_ctrl_request(ctrl, cmd, strlen(cmd), reply, &len, NULL);
    pthread_mutex_unlock(&g_ctrl_mutex);
    if (ret < 0) {
        whc_loge("[http_config] STA command '%s' failed", cmd);
        return -1;
    }

    if (reply && reply_len) {
        if (len > 0 && len < *reply_len) {
            reply[len] = '\0';
        }
        *reply_len = len;
    }
    return 0;
}

/**
 * @brief Find the wpa_supplicant network id of a saved SSID.
 * @param ssid SSID previously stored in wpa_supplicant.conf.
 * @param id Receives the network id.
 * @return 0 on success, -1 when the SSID is not saved.
 */
static int whc_find_network_id(const char *ssid, int *id)
{
    char reply[2048];
    size_t reply_len = sizeof(reply) - 1;
    char *line;
    char *saveptr;

    if (!ssid || !id || !g_sta_ctrl)
        return -1;

    if (sta_send_command("LIST_NETWORKS", reply, &reply_len) < 0)
        return -1;
    reply[reply_len] = '\0';

    line = strtok_r(reply, "\n", &saveptr);
    while (line) {
        char *tab1 = strchr(line, '\t');

        if (tab1) {
            char *tab2 = strchr(tab1 + 1, '\t');

            if (tab2 && tab2 != tab1 + 1) {
                *tab2 = '\0';
                if (strcmp(tab1 + 1, ssid) == 0) {
                    *id = atoi(line);
                    return 0;
                }
            }
        }
        line = strtok_r(NULL, "\n", &saveptr);
    }

    return -1;
}

static int sta_connect(const char *ssid, const char *password)
{
    char reply[256];
    size_t reply_len;
    int network_id = -1;
    char cmd[256];

    /* Reuse the saved entry when this SSID is already known, so a
     * re-configuration updates its password instead of dropping the
     * other saved networks. */
    if (whc_find_network_id(ssid, &network_id) < 0) {
        reply_len = sizeof(reply);
        if (sta_send_command("ADD_NETWORK", reply, &reply_len) < 0)
            return -1;
        network_id = atoi(reply);
        if (network_id < 0) {
            whc_loge("[http_config] ADD_NETWORK failed: %s", reply);
            return -1;
        }
    }

    snprintf(cmd, sizeof(cmd), "SET_NETWORK %d ssid \"%s\"", network_id, ssid);
    if (sta_send_command(cmd, NULL, NULL) < 0)
        return -1;

    if (password && password[0]) {
        snprintf(cmd, sizeof(cmd), "SET_NETWORK %d psk \"%s\"",
                 network_id, password);
        if (sta_send_command(cmd, NULL, NULL) < 0)
            return -1;
    } else {
        /* Open network: an empty psk would be rejected. */
        snprintf(cmd, sizeof(cmd), "SET_NETWORK %d key_mgmt NONE", network_id);
        sta_send_command(cmd, NULL, NULL);
    }

    snprintf(cmd, sizeof(cmd), "ENABLE_NETWORK %d", network_id);
    if (sta_send_command(cmd, NULL, NULL) < 0)
        return -1;

    snprintf(cmd, sizeof(cmd), "SELECT_NETWORK %d", network_id);
    sta_send_command(cmd, NULL, NULL);

    sta_send_command("SAVE_CONFIG", NULL, NULL);

    whc_logi("[http_config] STA connecting to SSID: %s", ssid);
    return 0;
}

static int sta_get_wpa_state(char *state_buf, size_t buf_len)
{
    char reply[512];
    size_t reply_len = sizeof(reply);
    char *p;

    if (sta_send_command("STATUS", reply, &reply_len) < 0)
        return -1;

    p = strstr(reply, "wpa_state=");
    if (p) {
        p += 10;
        char *end = strchr(p, '\n');
        size_t len = end ? (size_t)(end - p) : strlen(p);
        if (len >= buf_len) len = buf_len - 1;
        strncpy(state_buf, p, len);
        state_buf[len] = '\0';
        return 0;
    }
    return -1;
}

static int sta_is_connected(void)
{
    char state[32] = {0};
    if (sta_get_wpa_state(state, sizeof(state)) < 0)
        return 0;
    return (strcmp(state, "COMPLETED") == 0);
}

/*
 * Check whether wpa_supplicant.conf contains at least one network={} block.
 * Returns 1 if saved networks exist, 0 otherwise.
 */
static int has_saved_networks(void)
{
    FILE *fp;
    char line[256];
    int found = 0;

    fp = fopen(WHC_WPA_CONF, "r");
    if (!fp)
        return 0;

    while (fgets(line, sizeof(line), fp)) {
        /* Strip leading whitespace */
        char *p = line;
        while (*p == ' ' || *p == '\t')
            p++;
        if (strncmp(p, "network=", 8) == 0) {
            found = 1;
            break;
        }
    }
    fclose(fp);
    return found;
}

/*
 * Poll sta_is_connected() every poll_ms until timeout_ms elapses.
 * Returns 1 if connected within timeout, 0 otherwise.
 */
static int sta_wait_auto_connect(int timeout_ms, int poll_ms)
{
    while (timeout_ms > 0) {
        if (sta_is_connected())
            return 1;
        usleep(poll_ms * 1000);
        timeout_ms -= poll_ms;
    }
    return 0;
}

int sta_has_ip(const char *ifname)
{
    char cmd[128];
    char line[256];
    FILE *fp;
    int has_ip = 0;

    snprintf(cmd, sizeof(cmd), "ifconfig %s", ifname);
    fp = popen(cmd, "r");
    if (!fp)
        return 0;

    while (fgets(line, sizeof(line), fp)) {
        if (strstr(line, "inet addr:") || strstr(line, "inet ")) {
            if (!strstr(line, "127.0.0.1")) {
                has_ip = 1;
                break;
            }
        }
    }
    pclose(fp);
    return has_ip;
}

static int sta_start_wpa_supplicant(const char *ifname)
{
    char cmd[256];

    if (!ifname)
        return -1;

    if (is_wpa_supplicant_running(ifname) > 0) {
        whc_logd("[http_config] wpa_supplicant for %s already running", ifname);
        return 0;
    }

    snprintf(cmd, sizeof(cmd),
             "wpa_supplicant -i%s -Dnl80211 -c /etc/wifi/wpa_supplicant.conf -B",
             ifname);
    if (system(cmd) != 0) {
        whc_loge("[http_config] failed to start wpa_supplicant for %s", ifname);
        return -1;
    }

    whc_logi("[http_config] wpa_supplicant for %s started", ifname);
    return 0;
}

static void sta_start_dhcpc(const char *ifname)
{
    char cmd[160];
    if (!ifname)
        return;

    kill_daemon(WHC_UDHCPC_PID_FILE);

    snprintf(cmd, sizeof(cmd),
             "udhcpc -b -p " WHC_UDHCPC_PID_FILE " -i %s", ifname);
    system(cmd);
    whc_logi("[http_config] Started udhcpc on %s", ifname);
}

/* ==================== AP mode functions ==================== */

static int ap_mode_start(void)
{
    struct in_addr ap_addr;

    if (inet_pton(AF_INET, g_cfg.ap_ip, &ap_addr) != 1) {
        whc_loge("[http_config] refusing to start AP: invalid ap_ip '%s'",
                 g_cfg.ap_ip);
        return -1;
    }

    char cmd[256];
    char conf_buf[1024];
    char *conf_content = NULL;
    int conf_len;
    FILE *fp;

    whc_logi("[http_config] Starting AP mode on %s", g_cfg.ap_ifname);
    g_ap_mode = 1;

    /* hostapd does not create its control socket directory; without it
     * the daemon refuses to start. */
    mkdir("/var/run/hostapd", 0777);

    /* Read hostapd.conf template, replace SSID and interface dynamically */
    conf_len = whc_read_file(&conf_content, g_cfg.hostapd_conf);
    if (conf_content && conf_len > 0) {
        char *work = conf_content;
        char tmp[1024];

        /* 1. Replace ssid= line */
        {
            char new_ssid[64];
            char *pos = strstr(work, "ssid=");
            snprintf(new_ssid, sizeof(new_ssid), "ssid=%s", g_cfg.cast_name);
            if (pos) {
                char *eol = strchr(pos, '\n');
                size_t pre = pos - work;
                size_t suf_start = eol ? (size_t)(eol - work) : pre + strlen(pos);
                snprintf(tmp, sizeof(tmp), "%.*s%s\n%.*s",
                         (int)pre, work, new_ssid,
                         (int)(conf_len - suf_start), work + suf_start);
                strncpy(conf_buf, tmp, sizeof(conf_buf) - 1);
            } else {
                snprintf(conf_buf, sizeof(conf_buf), "%s\n%s", new_ssid, work);
            }
        }

        /* 2. Replace interface= line in the result */
        {
            char new_iface[64];
            char *pos = strstr(conf_buf, "interface=");
            snprintf(new_iface, sizeof(new_iface), "interface=%s", g_cfg.ap_ifname);
            if (pos) {
                char *eol = strchr(pos, '\n');
                size_t pre = pos - conf_buf;
                size_t suf_start = eol ? (size_t)(eol - conf_buf) : pre + strlen(pos);
                snprintf(tmp, sizeof(tmp), "%.*s%s\n%.*s",
                         (int)pre, conf_buf, new_iface,
                         (int)((int)strlen(conf_buf) - suf_start), conf_buf + suf_start);
                strncpy(conf_buf, tmp, sizeof(conf_buf) - 1);
            } else {
                snprintf(tmp, sizeof(tmp), "%s\n%s", new_iface, conf_buf);
                strncpy(conf_buf, tmp, sizeof(conf_buf) - 1);
            }
        }

        /* Render into /tmp: rewriting the template in place made every
         * restart append another blank line and eventually stripped the
         * file down to interface/ssid, leaving hostapd on defaults. */
        fp = fopen(WHC_HOSTAPD_RUN_CONF, "w");
        if (fp) {
            fputs(conf_buf, fp);
            fclose(fp);
            snprintf(cmd, sizeof(cmd),
                     "hostapd -B -P " WHC_HOSTAPD_PID_FILE
                     " " WHC_HOSTAPD_RUN_CONF);
            system(cmd);
        }
        free(conf_content);
    } else {
        snprintf(cmd, sizeof(cmd),
                 "hostapd -B -P " WHC_HOSTAPD_PID_FILE
                 " %s", g_cfg.hostapd_conf);
        system(cmd);
    }

    snprintf(cmd, sizeof(cmd), "ifconfig %s %s", g_cfg.ap_ifname, g_cfg.ap_ip);
    system(cmd);

    /* Best-effort: without captive DNS the setup page is still reachable by IP */
    portal_dns_start();

    /* Generate udhcpd config dynamically from AP IP and interface */
    {
        char prefix[64];
        FILE *fp_udhcpd;

        strncpy(prefix, g_cfg.ap_ip, sizeof(prefix) - 1);
        prefix[sizeof(prefix) - 1] = '\0';
        char *last_dot = strrchr(prefix, '.');
        if (last_dot) *last_dot = '\0';

        fp_udhcpd = fopen("/etc/wifi/udhcpd.conf", "w");
        if (fp_udhcpd) {
            fprintf(fp_udhcpd, "start %s.2\nend   %s.254\ninterface %s\n"
                        "opt subnet 255.255.255.0\nopt router %s\nopt dns %s\n",
                        prefix, prefix, g_cfg.ap_ifname, g_cfg.ap_ip, g_cfg.ap_ip);
            fclose(fp_udhcpd);
            snprintf(cmd, sizeof(cmd),
                     "udhcpd -f /etc/wifi/udhcpd.conf & echo $! > " WHC_UDHCPD_PID_FILE);
            system(cmd);
        } else {
            snprintf(cmd, sizeof(cmd),
                     "udhcpd -f %s & echo $! > " WHC_UDHCPD_PID_FILE, g_cfg.udhcpd_conf);
            system(cmd);
        }
    }

    whc_logi("[http_config] AP mode started, IP=%s, if=%s", g_cfg.ap_ip, g_cfg.ap_ifname);

    return 0;
}

static void ap_mode_stop(void)
{
    char cmd[128];

    g_ap_mode = 0;
    portal_dns_stop();
    kill_daemon(WHC_HOSTAPD_PID_FILE);
    kill_daemon(WHC_UDHCPD_PID_FILE);

    /* Bring down AP interface to avoid routing conflicts with STA */
    snprintf(cmd, sizeof(cmd), "ifconfig %s down", g_cfg.ap_ifname);
    system(cmd);
    whc_logi("[http_config] AP interface %s down", g_cfg.ap_ifname);
}

/* ==================== WiFi connect with event monitoring ==================== */

/*
 * Issue sta_connect and wait for the event_monitor_thread to signal result.
 * The event_monitor_thread handles all wpa_ctrl events continuously.
 */
static int do_wifi_connect_and_monitor(const char *ssid, const char *password)
{
    int result;

    /* Reset sync state before issuing connect */
    pthread_mutex_lock(&g_event_mutex);
    g_connect_done = 0;
    g_connect_result = -1;
    g_auth_failed = 0;
    strncpy(g_fail_reason, "timeout", sizeof(g_fail_reason) - 1);
    pthread_mutex_unlock(&g_event_mutex);

    if (sta_connect(ssid, password) < 0) {
        whc_loge("[http_config] failed to initiate STA connection");
        pthread_mutex_lock(&g_event_mutex);
        g_connect_done = 1;
        pthread_mutex_unlock(&g_event_mutex);

        return -1;
    }

    /* Wait for event_monitor_thread to signal connection result (30s timeout) */
    {
        struct timespec ts;
        clock_gettime(CLOCK_REALTIME, &ts);
        ts.tv_sec += 30;

        pthread_mutex_lock(&g_event_mutex);
        while (!g_connect_done) {
            if (pthread_cond_timedwait(&g_event_cond, &g_event_mutex, &ts) == ETIMEDOUT)
                break;
        }
        result = g_connect_result;
        g_connect_done = 1;
        pthread_mutex_unlock(&g_event_mutex);
    }

    if (result == 0) {
        whc_logi("[http_config] WiFi config success for SSID [%s]", ssid);
    } else {
        whc_loge("[http_config] WiFi config failed for SSID [%s]", ssid);
    }

    return result;
}

/* ==================== HTTP accept thread ==================== */

/**
 * @brief Shut a client socket down without discarding the response.
 * @param sock Connected client socket.
 *
 * close() on a socket with unread receive data makes the kernel emit RST,
 * and the peer then throws away the response it just received. Half-close
 * first, drain whatever the client still sends, then close.
 */
static void http_close_client(int sock)
{
    char drain[512];

    shutdown(sock, SHUT_WR);
    while (recv(sock, drain, sizeof(drain), 0) > 0) {
    }

    close(sock);
}

/**
 * @brief Serve one client connection on its own thread.
 * @param arg Client socket passed as an intptr_t.
 * @return Always NULL.
 *
 * Phones without internet keep retrying proxied URLs, and a serial accept
 * loop lets that flood starve the setup page the user is waiting for.
 */
static void *http_client_thread(void *arg)
{
    int client_sock = (int)(intptr_t)arg;
    struct timeval request_timeout = {.tv_sec = 2};
    int ret;

    if (setsockopt(client_sock, SOL_SOCKET, SO_RCVTIMEO,
                   &request_timeout, sizeof(request_timeout)) < 0) {
        whc_loge("[http_config] set request timeout failed: %s", strerror(errno));
        close(client_sock);
        return NULL;
    }

    ret = do_http(client_sock);
    http_close_client(client_sock);

    /* On successful WiFi config (ret == 1), stop the server: the whole
     * portal, listener included.  Clearing the flag alone left the socket
     * open and its accept thread parked on it. */
    if (ret) {
        whc_logi("[http_config] WiFi config success, stopping HTTP server");
        http_server_stop();
    }

    return NULL;
}

static void *http_accept_thread(void *arg)
{
    const int server_sock = (int)(intptr_t)arg;

    whc_logi("[http_config] HTTP accept thread started, port=%d \n", g_cfg.http_port);

    g_http_ready = 1;

    while (g_running) {
        struct sockaddr_in client_addr;
        socklen_t client_length = sizeof(client_addr);
        char client_ip[64];
        pthread_t thread;

        int client_sock = accept(server_sock,
                                 (struct sockaddr *)&client_addr,
                                 &client_length);
        if (client_sock == -1) {
            if (!g_running)
                break;
            /* A socket that was stopped under us: this thread belongs to the
             * previous portal and must retire, not spin on it. */
            if (errno == EBADF || errno == EINVAL || errno == ENOTSOCK)
                break;
            whc_loge("[http_config] accept error: %s", strerror(errno));
            continue;
        }

        inet_ntop(AF_INET, &client_addr.sin_addr, client_ip, sizeof(client_ip));
        whc_logi("[http_config] client connected: %s:%d", client_ip, ntohs(client_addr.sin_port));

        /* Same reason as the listener: a client socket must not be handed
         * to whatever system() runs next. */
        fcntl(client_sock, F_SETFD, FD_CLOEXEC);

        if (pthread_create(&thread, NULL, http_client_thread,
                           (void *)(intptr_t)client_sock) == 0) {
            pthread_detach(thread);
        } else {
            whc_loge("[http_config] failed to create client thread");
            close(client_sock);
        }
    }

    /* Only the fd this thread was handed: by the time an old generation
     * exits, g_server_sock may already be a newer server's. */
    close(server_sock);

    return NULL;
}

/* ==================== Public API ==================== */

/* ==================== HTTP server helpers ==================== */

static int http_server_start(void)
{
    struct sockaddr_in server_addr;
    int on = 1;
    int defer_accept = 10;

    memset(&server_addr, 0, sizeof(server_addr));
    server_addr.sin_family = AF_INET;
    server_addr.sin_port = htons(g_cfg.http_port);

    /* On the setup AP's own address and interface, the way the captive DNS
     * already is.  Bound to every interface instead, the portal stayed
     * reachable -- unauthenticated, and serving files -- from whatever
     * network the device joined afterwards. */
    if (inet_pton(AF_INET, g_cfg.ap_ip, &server_addr.sin_addr) != 1) {
        whc_loge("[http_config] invalid AP IP for the portal: '%s'",
                 g_cfg.ap_ip);
        return -1;
    }

    /* CLOEXEC, and just as important as the bind below: the AP helpers are
     * started through system(), and a child that inherits this socket keeps
     * the port listening for as long as it lives -- with nobody accepting
     * on it, so connections to the portal vanish instead of being refused. */
    g_server_sock = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (g_server_sock < 0) {
        whc_loge("[http_config] socket failed: %s", strerror(errno));
        return -1;
    }

    if (setsockopt(g_server_sock, SOL_SOCKET, SO_BINDTODEVICE,
                   g_cfg.ap_ifname, strlen(g_cfg.ap_ifname) + 1) < 0) {
        whc_loge("[http_config] portal bind to %s failed: %s",
                 g_cfg.ap_ifname, strerror(errno));
        close(g_server_sock);
        g_server_sock = -1;
        return -1;
    }

    if ((setsockopt(g_server_sock, SOL_SOCKET, SO_REUSEADDR | SO_REUSEPORT, &on, sizeof(on))) < 0) {
        whc_loge("[http_config] setsockopt failed: %s", strerror(errno));
        close(g_server_sock);
        g_server_sock = -1;
        return -1;
    }

    /** @brief Keep idle browser preconnections from blocking connectivity probes. */
    if (setsockopt(g_server_sock, IPPROTO_TCP, TCP_DEFER_ACCEPT, &defer_accept, sizeof(defer_accept)) < 0)
        whc_loge("[http_config] set deferred accept failed: %s", strerror(errno));

    if (bind(g_server_sock, (struct sockaddr *)&server_addr, sizeof(server_addr)) < 0) {
        whc_loge("[http_config] bind failed: %s", strerror(errno));
        close(g_server_sock);
        g_server_sock = -1;
        return -1;
    }

    if (listen(g_server_sock, 128) < 0) {
        whc_loge("[http_config] listen failed: %s", strerror(errno));
        close(g_server_sock);
        g_server_sock = -1;
        return -1;
    }

    g_running = 1;
    g_http_ready = 0;
    if (pthread_create(&g_http_thread, NULL, http_accept_thread,
                       (void *)(intptr_t)g_server_sock) != 0) {
        whc_loge("[http_config] failed to create HTTP thread");
        close(g_server_sock);
        g_server_sock = -1;
        g_running = 0;
        return -1;
    }
    pthread_detach(g_http_thread);

    /* Wait for thread to be ready */
    while (!g_http_ready) {
        usleep(50000);
    }

    whc_logi("[http_config] HTTP server started");
    return 0;
}

static void http_server_stop(void)
{
    g_running = 0;

    if (g_server_sock != -1) {
        /* shutdown() is what wakes an accept() another thread is blocked
         * in; close() on its own leaves that thread parked on a socket
         * that stays open, which is how the portal outlived the AP it
         * belonged to. */
        shutdown(g_server_sock, SHUT_RDWR);
        close(g_server_sock);
        g_server_sock = -1;
    }

    whc_logi("[http_config] HTTP server stopped");
}

/* ==================== time sync ==================== */

/*
 * A connected station is the only moment this board can reach an NTP
 * server, so the sync hangs off the monitor's "got IP" branch.  Plain SNTP
 * over a UDP socket rather than a helper binary: the image ships neither
 * ntpd nor ntpdate.  The vendor's own provisioning library did the same
 * thing here (nex_time_sync_trigger), down to writing the RTC back.
 */

#define WHC_NTP_PORT        "123"
#define WHC_NTP_PACKET_SIZE 48
#define WHC_NTP_TIMEOUT_MS  3000
#define WHC_NTP_ROUNDS      3
#define WHC_NTP_ROUND_GAP_S 10
/* Seconds between the NTP era (1900) and the UNIX era (1970). */
#define WHC_NTP_UNIX_OFFSET 2208988800UL
#define WHC_RTC_DEV         "/dev/rtc0"

static const char *const g_ntp_servers[] = {
    "ntp.aliyun.com",
    "cn.pool.ntp.org",
    "ntp.tencent.com",
};

/* The monitor thread is the only caller of time_sync_start(). */
static volatile int g_time_sync_running = 0;
static volatile int g_time_synced = 0;
static pthread_t g_time_thread;

/**
 * @brief Ask one NTP server for the current time.
 *
 * @param server  Host name of the server.
 * @param[out] out Time reported by the server, in seconds since the epoch.
 * @return 0 on success, -1 on failure.
 */
static int ntp_query(const char *server, time_t *out)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    struct timeval tv;
    uint8_t packet[WHC_NTP_PACKET_SIZE];
    uint32_t secs;
    int sock = -1;
    int ret = -1;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;

    if (getaddrinfo(server, WHC_NTP_PORT, &hints, &res) != 0 || res == NULL) {
        whc_logw("[time sync] cannot resolve %s", server);
        return -1;
    }

    sock = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (sock < 0) {
        whc_logw("[time sync] socket failed: %s", strerror(errno));
        goto err_free;
    }

    tv.tv_sec = WHC_NTP_TIMEOUT_MS / 1000;
    tv.tv_usec = (WHC_NTP_TIMEOUT_MS % 1000) * 1000;
    if (setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)) < 0) {
        whc_logw("[time sync] SO_RCVTIMEO failed: %s", strerror(errno));
        goto err_close;
    }

    memset(packet, 0, sizeof(packet));
    /* LI = 0 (no warning), VN = 4 (NTPv4), Mode = 3 (client). */
    packet[0] = (uint8_t)((0 << 6) | (4 << 3) | 3);

    if (sendto(sock, packet, sizeof(packet), 0, res->ai_addr,
               res->ai_addrlen) != (ssize_t)sizeof(packet)) {
        whc_logw("[time sync] send to %s failed: %s", server, strerror(errno));
        goto err_close;
    }

    if (recv(sock, packet, sizeof(packet), 0) != (ssize_t)sizeof(packet)) {
        whc_logw("[time sync] no reply from %s: %s", server, strerror(errno));
        goto err_close;
    }

    /* Mode 4 = server; stratum 0 is a kiss-o'-death packet, not a time. */
    if ((packet[0] & 0x07) != 4 || packet[1] == 0) {
        whc_logw("[time sync] %s answered with an unusable packet", server);
        goto err_close;
    }

    /* Transmit timestamp, seconds field. */
    memcpy(&secs, packet + 40, sizeof(secs));
    secs = ntohl(secs);
    if (secs < WHC_NTP_UNIX_OFFSET) {
        whc_logw("[time sync] %s sent an unusable timestamp", server);
        goto err_close;
    }

    *out = (time_t)(secs - WHC_NTP_UNIX_OFFSET);
    ret = 0;

err_close:
    close(sock);
err_free:
    freeaddrinfo(res);

    return ret;
}

/**
 * @brief Store UTC in the RTC so the clock survives a power cycle.
 *
 * @param now Time to store, in seconds since the epoch.
 * @return 0 on success, -1 on failure.
 */
static int rtc_store(time_t now)
{
    struct rtc_time rtc_tm;
    struct tm tm_buf;
    int fd;
    int ret;

    if (gmtime_r(&now, &tm_buf) == NULL) {
        whc_logw("[time sync] gmtime_r failed");
        return -1;
    }

    memset(&rtc_tm, 0, sizeof(rtc_tm));
    rtc_tm.tm_sec = tm_buf.tm_sec;
    rtc_tm.tm_min = tm_buf.tm_min;
    rtc_tm.tm_hour = tm_buf.tm_hour;
    rtc_tm.tm_mday = tm_buf.tm_mday;
    rtc_tm.tm_mon = tm_buf.tm_mon;
    rtc_tm.tm_year = tm_buf.tm_year;
    rtc_tm.tm_wday = tm_buf.tm_wday;
    rtc_tm.tm_yday = tm_buf.tm_yday;

    fd = open(WHC_RTC_DEV, O_WRONLY);
    if (fd < 0) {
        whc_logw("[time sync] cannot open %s: %s", WHC_RTC_DEV,
                 strerror(errno));
        return -1;
    }

    ret = ioctl(fd, RTC_SET_TIME, &rtc_tm);
    if (ret < 0)
        whc_logw("[time sync] RTC_SET_TIME failed: %s", strerror(errno));

    close(fd);

    return ret;
}

/**
 * @brief Try the NTP servers until one answers, then set clock and RTC.
 *
 * @param arg Unused.
 * @return Always NULL.
 */
static void *time_sync_thread(void *arg)
{
    const size_t count = sizeof(g_ntp_servers) / sizeof(g_ntp_servers[0]);
    struct timeval tv;
    time_t stamp;
    size_t i;
    int round;

    (void)arg;

    for (round = 0; round < WHC_NTP_ROUNDS; round++) {
        for (i = 0; i < count; i++) {
            if (ntp_query(g_ntp_servers[i], &stamp) < 0)
                continue;

            tv.tv_sec = stamp;
            tv.tv_usec = 0;
            if (settimeofday(&tv, NULL) < 0) {
                whc_logw("[time sync] settimeofday failed: %s",
                         strerror(errno));
                continue;
            }

            g_time_synced = 1;
            rtc_store(stamp);
            whc_logi("[time sync] clock set from %s: %ld",
                     g_ntp_servers[i], (long)stamp);
            goto out;
        }

        if (round + 1 < WHC_NTP_ROUNDS)
            sleep(WHC_NTP_ROUND_GAP_S);
    }

    whc_logw("[time sync] no NTP server answered");

out:
    g_time_sync_running = 0;

    return NULL;
}

/**
 * @brief Sync the clock in the background, once per connection.
 */
static void time_sync_start(void)
{
    if (g_time_synced || g_time_sync_running)
        return;

    g_time_sync_running = 1;
    if (pthread_create(&g_time_thread, NULL, time_sync_thread, NULL) != 0) {
        g_time_sync_running = 0;
        whc_logw("[time sync] cannot start the sync thread");
        return;
    }

    pthread_detach(g_time_thread);
    whc_logi("[time sync] started");
}

/**
 * @brief React to the STA interface having obtained an address.
 *
 * Restores the multicast route udhcpc dropped, arms the clock sync, releases
 * a handle_post() waiting on the connect, and then tears the portal down
 * when this library had raised it by itself.
 */
static void monitor_sta_got_ip(void)
{
    char mcast_cmd[128];
    int was_waiting = 0;

    /* Ensure SSDP multicast route exists on STA iface.
     * udhcpc deletes old routes; without a multicast route the
     * kernel returns ENETUNREACH when sending to 239.255.255.250.
     * Use the exact SSDP address to avoid interfering with other
     * multicast traffic. */
    snprintf(mcast_cmd, sizeof(mcast_cmd),
             "ip route replace 239.255.255.250/32 dev %s",
             g_sta_ifname);
    system(mcast_cmd);

    /* The link is up and DNS is in place: this is the only moment
     * an NTP server can be reached, so bring the clock in line. */
    time_sync_start();

    /* Signal waiting handle_post */
    pthread_mutex_lock(&g_event_mutex);
    if (!g_connect_done) {
        g_connect_result = 0;
        g_connect_done = 1;
        was_waiting = 1;
        pthread_cond_signal(&g_event_cond);
    }
    pthread_mutex_unlock(&g_event_mutex);

    /* Auto-connect: stop the AP -- but only one this library
     * raised by itself.  In manual mode the AP is the user's, and
     * the STA reconnecting on its own (which it does as soon as it
     * has a lease) would otherwise tear down the portal they are
     * halfway through using.  The POST handler stops that one. */
    if (g_running && !was_waiting && g_auto_ap) {
        whc_logi("[http_config] auto-connected, stopping AP");
        http_server_stop();
        ap_mode_stop();
    }
}

/* ==================== STA connection monitor thread ==================== */

/*
 * Persistent wpa_ctrl event monitor thread.
 *
 * State machine:
 *   WAIT_CONNECT: poll wpa_ctrl @1s, wait for CTRL-EVENT-CONNECTED
 *   WAIT_IP:      after CONNECTED, check IP every poll cycle
 *   GOT_IP:       check IP @2s, toggle AP on/off
 *
 * Only checks sta_has_ip() after CTRL-EVENT-CONNECTED is received.  Every
 * state keeps reading the event socket: a switch to another network raises
 * CTRL-EVENT-CONNECTED while the address of the network left behind is
 * still configured, so the address check alone cannot see that the lease
 * no longer belongs to the network we are on.
 */
static void *event_monitor_thread(void *arg)
{
    struct pollfd pfd;
    char ev[EVENT_BUF_SIZE];
    enum monitor_state state = WAIT_CONNECT;
    int timeout_ms;
    int was_waiting;
    int has_event;
    int ret;

    (void)arg;

    pfd.fd = wpa_ctrl_get_fd(g_sta_ctrl);
    pfd.events = POLLIN | POLLPRI;

    whc_logi("[http_config] event monitor started");

    while (!g_stop_requested) {

        /* Every state watches the event socket; only the cadence differs.
         * GOT_IP used to sleep here and never read an event, which left the
         * monitor sitting on the address of a network the user had already
         * switched away from. */
        timeout_ms = (state == GOT_IP) ? 2000 : 1000;

        pfd.revents = 0;
        ret = poll(&pfd, 1, timeout_ms);
        if (ret < 0) {
            whc_loge("[http_config] poll error: %s", strerror(errno));
            break;
        }

        /* Check IP only after CONNECTED (WAIT_IP state) */
        if (state == WAIT_IP && sta_has_ip(g_sta_ifname)) {
            whc_logi("[http_config] STA got IP");
            g_sta_has_ip = 1;
            state = GOT_IP;
            monitor_sta_got_ip();
            continue;
        }

        if (state == GOT_IP && !sta_has_ip(g_sta_ifname)) {
            /* IP lost */
            whc_logw("[http_config] STA lost IP");
            g_sta_has_ip = 0;
            if (!g_stop_requested && g_auto_ap)
                wifi_cfg_ap_start();
            state = WAIT_CONNECT;
            continue;
        }

        if (ret == 0)
            continue;  /* poll timeout */

        /* Process wpa_ctrl event */
        if (!(pfd.revents & (POLLIN | POLLPRI)))
            continue;

        size_t ev_len = EVENT_BUF_SIZE - 1;
        pthread_mutex_lock(&g_ctrl_mutex);
        has_event = (wpa_ctrl_pending(g_sta_ctrl) > 0 &&
                         wpa_ctrl_recv(g_sta_ctrl, ev, &ev_len) == 0);
        pthread_mutex_unlock(&g_ctrl_mutex);
        if (!has_event)
            continue;

        ev[ev_len] = '\0';
        char *payload = ev;
        if (*payload == '<') {
            payload = strchr(payload, '>');
            if (payload) payload++;
        }
        whc_logd("[http_config] wpa event: %s", payload);

        if (strstr(payload, "CTRL-EVENT-CONNECTED")) {
            whc_logi("[http_config] CTRL-EVENT-CONNECTED, starting dhcpc");
            sta_start_dhcpc(g_sta_ifname);
            state = WAIT_IP;
            continue;
        }

        if (strstr(payload, "CTRL-EVENT-DISCONNECTED")) {
            whc_logw("[http_config] CTRL-EVENT-DISCONNECTED");
            g_sta_has_ip = 0;
            /* Only act on DISCONNECTED if we had an established connection.
             * In WAIT_IP, a DISCONNECTED is likely stale (from
             * REMOVE_NETWORK all before a new connect). */
            if (state == GOT_IP) {
                if (!g_stop_requested && g_auto_ap)
                    wifi_cfg_ap_start();
                state = WAIT_CONNECT;
            }
            continue;
        }

        /* Terminal failures — signal handle_post with a specific reason. */
        if (strstr(payload, "CTRL-EVENT-SSID-TEMP-DISABLED")) {
            whc_loge("[http_config] WiFi auth failed (wrong password or AP rejected)");
            strncpy(g_fail_reason, "auth_failed", sizeof(g_fail_reason) - 1);

            pthread_mutex_lock(&g_event_mutex);
            if (!g_connect_done) {
                g_auth_failed = 1;
                g_connect_result = -1;
                g_connect_done = 1;
                pthread_cond_signal(&g_event_cond);
            }
            pthread_mutex_unlock(&g_event_mutex);
            state = WAIT_CONNECT;
        } else if (strstr(payload, "CTRL-EVENT-NETWORK-NOT-FOUND")) {
            was_waiting = 0;
            pthread_mutex_lock(&g_event_mutex);
            if (!g_connect_done) {
                strncpy(g_fail_reason, "ap_not_found", sizeof(g_fail_reason) - 1);
                g_connect_result = -1;
                g_connect_done = 1;
                was_waiting = 1;
                pthread_cond_signal(&g_event_cond);
            }
            pthread_mutex_unlock(&g_event_mutex);
            if (was_waiting) {
                whc_loge("[http_config] WiFi network not found");
                state = WAIT_CONNECT;
            }
        } else if (strstr(payload, "CTRL-EVENT-ASSOC-REJECT")) {
            whc_loge("[http_config] WiFi association rejected");
            strncpy(g_fail_reason, "assoc_rejected", sizeof(g_fail_reason) - 1);

            pthread_mutex_lock(&g_event_mutex);
            if (!g_connect_done) {
                g_auth_failed = 1;
                g_connect_result = -1;
                g_connect_done = 1;
                pthread_cond_signal(&g_event_cond);
            }
            pthread_mutex_unlock(&g_event_mutex);
            state = WAIT_CONNECT;
        }
    }

    return NULL;
}

int wifi_cfg_start(const char *sta_ifname, const char *ap_ip,
                              const char *cast_name)
{
    const char *ap_ifname;
    struct in_addr ap_addr;

    if (g_running) {
        whc_loge("[http_config] already running");
        return -1;
    }

    /* Reset global state from a previous start/stop cycle */
    g_stop_requested  = 0;
    g_sta_has_ip      = 0;
    g_connect_done    = 1;
    g_connect_result  = -1;
    g_auth_failed     = 0;

    if (!sta_ifname) {
        whc_loge("[http_config] invalid sta_ifname");
        return -1;
    }

    /* Set config with defaults from compile-time macros */
    memset(&g_cfg, 0, sizeof(g_cfg));
    strncpy(g_cfg.sta_ifname, sta_ifname, sizeof(g_cfg.sta_ifname) - 1);
    strncpy(g_sta_ifname, sta_ifname, sizeof(g_sta_ifname) - 1);

    ap_ifname = (strcmp(sta_ifname, "wlan0") == 0) ? "wlan1" : "wlan0";
    strncpy(g_cfg.ap_ifname, ap_ifname, sizeof(g_cfg.ap_ifname) - 1);

    if (!ap_ip || !ap_ip[0] || inet_pton(AF_INET, ap_ip, &ap_addr) != 1) {
        whc_loge("[http_config] invalid ap_ip '%s'", ap_ip ? ap_ip : "(null)");
        return -1;
    }
    snprintf(g_cfg.ap_ip, sizeof(g_cfg.ap_ip), "%s", ap_ip);
    snprintf(g_cfg.cast_name, sizeof(g_cfg.cast_name), "%s",
             (cast_name && cast_name[0]) ? cast_name : "AiCast");
    g_cfg.html_dir       = WHC_HTML_DIR;
    g_cfg.hostapd_conf   = WHC_HOSTAPD_CONF;
    g_cfg.udhcpd_conf    = WHC_UDHCPD_CONF;
    g_cfg.http_port       = 80;

    if (sta_interface_up(g_cfg.sta_ifname) < 0) {
        whc_loge("[http_config] failed to bring up STA interface %s", g_cfg.sta_ifname);
        return -1;
    }

    if (sta_start_wpa_supplicant(g_cfg.sta_ifname) < 0) {
        whc_loge("[http_config] failed to start STA wpa_supplicant");
        return -1;
    }

    if (sta_wpa_ctrl_open(g_cfg.sta_ifname) < 0) {
        whc_loge("[http_config] failed to open STA wpa_ctrl");
        return -1;
    }

    /* Start event monitor before any wait — don't miss CTRL-EVENT-CONNECTED */
    if (pthread_create(&g_event_thread, NULL, event_monitor_thread, NULL) != 0) {
        whc_loge("[http_config] failed to create event monitor thread");
        return -1;
    }
    g_event_thread_running = 1;

    if (!has_saved_networks()) {
        /* No saved networks — nothing to auto-connect to, go straight to AP */
        whc_logi("[http_config] no saved networks, starting AP directly");
    } else if (g_auto_ap) {
        /* Wait for the saved network only when the AP is allowed to come
         * up on failure; in manual mode the wait would only delay the
         * caller by up to five seconds. */
        sta_wait_auto_connect(5000, 200);
    }

    if (sta_is_connected()) {
        whc_logi("[http_config] STA connected, skipping AP/HTTP setup");
    } else if (g_auto_ap) {
        if (wifi_cfg_ap_start() < 0)
            return -1;
    } else {
        whc_logi("[http_config] manual mode: AP stays off until requested");
    }

    whc_logi("[http_config] HTTP config server started successfully");
    return 0;
}

int wifi_cfg_start_manual(const char *sta_ifname, const char *ap_ip,
                          const char *ap_ssid)
{
    /* The AP only comes up when the user asks for setup. */
    g_auto_ap = 0;

    return wifi_cfg_start(sta_ifname, ap_ip, ap_ssid);
}

int wifi_cfg_ap_stop(void)
{
    if (!g_ap_mode)
        return 0;

    http_server_stop();
    ap_mode_stop();
    whc_logi("[http_config] AP config stopped");

    return 0;
}

int wifi_cfg_stop(void)
{
    g_stop_requested = 1;

    http_server_stop();

    /* Wake up handle_post() if it's waiting on g_connect_done,
     * otherwise deadlocks after we close wpa_ctrl below. */
    pthread_mutex_lock(&g_event_mutex);
    if (!g_connect_done) {
        g_connect_result = -1;
        g_connect_done = 1;
        pthread_cond_signal(&g_event_cond);
    }
    pthread_mutex_unlock(&g_event_mutex);

    ap_mode_stop();
    sta_wpa_ctrl_close();
    kill_daemon(WHC_UDHCPC_PID_FILE);

    if (g_event_thread_running) {
        pthread_join(g_event_thread, NULL);
        g_event_thread_running = 0;
    }

    whc_logi("[http_config] stopped");
    return 0;
}

int wifi_cfg_ap_start(void)
{
    if (g_running) {
        /* Trust the flag only if the portal actually answers: otherwise
         * this call would be a silent no-op and the user would be left
         * pressing a button that does nothing.  Clear the leftovers and
         * carry on. */
        if (wifi_cfg_portal_health()) {
            whc_logi("[http_config] AP config already running");
            return 0;
        }

        whc_logw("[http_config] portal state was stale, restarting it");
        http_server_stop();
        ap_mode_stop();
    }

    if (!g_event_thread_running) {
        whc_loge("[http_config] STA not initialized, call wifi_cfg_start first");
        return -1;
    }

    /* Trigger an early scan so results are cached by the time
     * the user opens the browser — avoids "Scanning..." delay. */
    sta_send_command("SCAN", NULL, NULL);
    whc_logi("[http_config] early scan triggered");

    if (ap_mode_start() < 0)
        return -1;
    sleep(1);

    if (http_server_start() < 0) {
        ap_mode_stop();
        return -1;
    }

    whc_logi("[http_config] AP config started");
    return 0;
}

/* ==================== Status and saved-network helpers ==================== */

/**
 * @brief Copy the IPv4 address of an interface into a string.
 * @param ifname Interface name.
 * @param out Buffer for the dotted-quad address, empty when unassigned.
 * @param out_len Buffer capacity in bytes.
 */
static void whc_iface_ip(const char *ifname, char *out, size_t out_len)
{
    struct ifaddrs *ifaddr;
    struct ifaddrs *ifa;

    if (!out || out_len == 0)
        return;

    out[0] = '\0';
    if (getifaddrs(&ifaddr) != 0)
        return;

    for (ifa = ifaddr; ifa; ifa = ifa->ifa_next) {
        if (!ifa->ifa_addr || ifa->ifa_addr->sa_family != AF_INET)
            continue;
        if (strcmp(ifa->ifa_name, ifname) != 0)
            continue;
        if (!inet_ntop(AF_INET,
                       &((struct sockaddr_in *)ifa->ifa_addr)->sin_addr,
                       out, (socklen_t)out_len))
            out[0] = '\0';
        break;
    }

    freeifaddrs(ifaddr);
}

/**
 * @brief Copy a key=value field of a wpa_supplicant reply into a string.
 * @param reply Multi-line reply from wpa_ctrl.
 * @param key Field name including the trailing '='.
 * @param out Buffer for the value.
 * @param out_len Buffer capacity in bytes.
 */
static void whc_reply_field(const char *reply, const char *key,
                            char *out, size_t out_len)
{
    const char *p;
    size_t len;

    if (!reply || !key || !out || out_len == 0)
        return;

    out[0] = '\0';
    p = strstr(reply, key);
    if (!p)
        return;

    p += strlen(key);
    len = strcspn(p, "\r\n");
    if (len >= out_len)
        len = out_len - 1;
    memcpy(out, p, len);
    out[len] = '\0';
}

int wifi_cfg_get_status(struct wifi_cfg_status *status)
{
    char reply[1024];
    size_t reply_len;
    char state[32] = {0};
    char *p;

    if (!status)
        return -1;

    memset(status, 0, sizeof(*status));
    status->rssi = -100;

    /* Report the setup AP only when it really is up: the UI drives its
     * button from this, and a stale flag used to leave that button with
     * nothing to do. */
    if (g_ap_mode && wifi_cfg_portal_health()) {
        status->state = WIFI_CFG_AP_MODE;
        if (g_cfg.ap_ip[0])
            snprintf(status->ip, sizeof(status->ip), "%s", g_cfg.ap_ip);
        return 0;
    }

    if (!g_sta_ctrl) {
        status->state = WIFI_CFG_DISCONNECTED;
        return 0;
    }

    reply_len = sizeof(reply) - 1;
    if (sta_send_command("STATUS", reply, &reply_len) < 0) {
        status->state = WIFI_CFG_DISCONNECTED;
        return 0;
    }
    reply[reply_len] = '\0';

    /* Same event-interleave hazard as the saved-network list: a reply
     * without the state field is a transient miss, not a disconnect.
     * Reporting it as an error keeps the last known status on screen. */
    if (strstr(reply, "wpa_state=") == NULL)
        return -1;

    whc_reply_field(reply, "wpa_state=", state, sizeof(state));

    /* bssid= also contains "ssid="; anchor the search on the line start */
    p = strstr(reply, "\nssid=");
    if (p)
        whc_reply_field(p + 1, "ssid=", status->ssid, sizeof(status->ssid));
    else if (strncmp(reply, "ssid=", 5) == 0)
        whc_reply_field(reply, "ssid=", status->ssid, sizeof(status->ssid));

    if (strcmp(state, "COMPLETED") == 0) {
        whc_iface_ip(g_cfg.sta_ifname, status->ip, sizeof(status->ip));
        status->state = status->ip[0] ? WIFI_CFG_CONNECTED
                                      : WIFI_CFG_CONNECTING;
    } else if (strcmp(state, "DISCONNECTED") == 0 ||
               strcmp(state, "INACTIVE") == 0 ||
               strcmp(state, "INTERFACE_DISABLED") == 0) {
        status->state = WIFI_CFG_DISCONNECTED;
    } else {
        status->state = WIFI_CFG_CONNECTING;
    }

    if (status->state == WIFI_CFG_CONNECTED) {
        char sig[512];
        size_t sig_len = sizeof(sig) - 1;

        if (sta_send_command("SIGNAL_POLL", sig, &sig_len) == 0) {
            sig[sig_len] = '\0';
            p = strstr(sig, "RSSI=");
            if (p)
                status->rssi = atoi(p + 5);
        }
    }

    return 0;
}

int wifi_cfg_list_saved(struct wifi_cfg_network *list, int max)
{
    char reply[2048];
    size_t reply_len = sizeof(reply) - 1;
    char *line;
    char *saveptr;
    int count = 0;

    if (!list || max <= 0 || !g_sta_ctrl)
        return 0;

    if (sta_send_command("LIST_NETWORKS", reply, &reply_len) < 0)
        return -1;
    reply[reply_len] = '\0';

    /* wpa_supplicant interleaves event messages on the same control
     * socket. While switching networks the event flood can displace the
     * command reply; without the table header the parse would yield an
     * empty list and blank the UI, so report a transient failure. */
    if (strstr(reply, "network id") == NULL)
        return -1;

    line = strtok_r(reply, "\n", &saveptr);
    while (line && count < max) {
        char *tab1 = strchr(line, '\t');

        if (tab1) {
            char *tab2 = strchr(tab1 + 1, '\t');

            if (tab2 && tab2 != tab1 + 1) {
                size_t len = (size_t)(tab2 - tab1 - 1);

                if (len >= sizeof(list[count].ssid))
                    len = sizeof(list[count].ssid) - 1;
                memcpy(list[count].ssid, tab1 + 1, len);
                list[count].ssid[len] = '\0';
                list[count].current = strstr(line, "[CURRENT]") ? 1 : 0;
                count++;
            }
        }
        line = strtok_r(NULL, "\n", &saveptr);
    }

    return count;
}

int wifi_cfg_connect_saved(const char *ssid)
{
    char cmd[64];
    int id;

    if (!ssid || whc_find_network_id(ssid, &id) < 0) {
        whc_loge("[http_config] no saved network for '%s'", ssid ? ssid : "");
        return -1;
    }

    if (g_ap_mode) {
        http_server_stop();
        ap_mode_stop();
    }

    snprintf(cmd, sizeof(cmd), "SELECT_NETWORK %d", id);
    if (sta_send_command(cmd, NULL, NULL) < 0)
        return -1;

    whc_logi("[http_config] selecting saved network '%s'", ssid);

    return 0;
}

int wifi_cfg_remove_saved(const char *ssid)
{
    char cmd[64];
    int id;

    if (!ssid || whc_find_network_id(ssid, &id) < 0) {
        whc_loge("[http_config] no saved network for '%s'", ssid ? ssid : "");
        return -1;
    }

    snprintf(cmd, sizeof(cmd), "REMOVE_NETWORK %d", id);
    if (sta_send_command(cmd, NULL, NULL) < 0)
        return -1;

    sta_send_command("SAVE_CONFIG", NULL, NULL);
    whc_logi("[http_config] removed saved network '%s'", ssid);

    return 0;
}
