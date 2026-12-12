/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * WiFi configuration over a captive HTTP portal. The device brings up a
 * soft-AP next to the station interface; a phone joins it, opens the setup
 * page and hands the target AP credentials to the device.
 */

#ifndef WIFI_HTTP_CONFIG_H
#define WIFI_HTTP_CONFIG_H

#ifdef __cplusplus
extern "C" {
#endif

#define WIFI_CFG_SSID_MAX 64
#define WIFI_CFG_IP_MAX   32

/**
 * @brief Link state reported by wifi_cfg_get_status().
 */
enum wifi_cfg_state {
    WIFI_CFG_DISCONNECTED = 0, /* Not associated, or the interface is down */
    WIFI_CFG_CONNECTING,       /* Associating or waiting for DHCP */
    WIFI_CFG_CONNECTED,        /* Associated and holding an IPv4 address */
    WIFI_CFG_AP_MODE,          /* Captive portal serving on the AP interface */
};

struct wifi_cfg_status {
    enum wifi_cfg_state state;
    char ssid[WIFI_CFG_SSID_MAX];
    char ip[WIFI_CFG_IP_MAX];
    int rssi;
};

struct wifi_cfg_network {
    char ssid[WIFI_CFG_SSID_MAX];
    int current;
};

int wifi_cfg_start(const char *sta_ifname, const char *ap_ip,
                   const char *ap_ssid);

/* Like wifi_cfg_start(), but the setup AP stays off until the caller
 * runs wifi_cfg_ap_start(). */
int wifi_cfg_start_manual(const char *sta_ifname, const char *ap_ip,
                          const char *ap_ssid);

int wifi_cfg_stop(void);
int wifi_cfg_ap_start(void);

/**
 * @brief Is the setup portal actually running?
 *
 * Checks the two AP daemons and the HTTP listener instead of the library's
 * own flags, so a state left behind by a dead demo can be told from a live
 * one.  Cheap enough for a once-a-second UI poll.
 *
 * @return 1 when the AP and its portal are both up, otherwise 0.
 */
int wifi_cfg_portal_health(void);

/* Tears the setup AP down but keeps the station monitor running, so
 * wifi_cfg_ap_start() can raise it again. */
int wifi_cfg_ap_stop(void);

int wifi_cfg_get_status(struct wifi_cfg_status *status);
int wifi_cfg_list_saved(struct wifi_cfg_network *list, int max);
int wifi_cfg_connect_saved(const char *ssid);
int wifi_cfg_remove_saved(const char *ssid);

#ifdef __cplusplus
}
#endif

#endif /* WIFI_HTTP_CONFIG_H */
