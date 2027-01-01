#include "net.h"

#include <stdio.h>
#include <string.h>

#include "cyw43.h"
#include "lwip/apps/mdns.h"
#include "lwip/dhcp.h"
#include "lwip/igmp.h"
#include "lwip/netif.h"
#include "lwip/udp.h"
#include "pico/cyw43_arch.h"
#include "pico/unique_id.h"

#define PASSWORD "12345678"

static struct {
  sb_app *app;
  struct udp_pcb *dhcp, *dns;
  hotspot_leases leases;
  bool leaving, joining, joined, mdns, second_try;
  int first;  // what the first try said
  uint32_t left_at, lost_at, look_at;
} n;

enum { LEAVE_MS = 600, LOST_MS = 5000, LOOK_MS = 250 };

static struct netif *sta(void) { return &cyw43_state.netif[CYW43_ITF_STA]; }
static struct netif *ap(void) { return &cyw43_state.netif[CYW43_ITF_AP]; }

// --- hotspot

static void answer(struct udp_pcb *pcb, const uint8_t *data, size_t len, const ip_addr_t *to, uint16_t port) {
  struct pbuf *p = pbuf_alloc(PBUF_TRANSPORT, (u16_t)len, PBUF_RAM);
  if (!p) return;
  pbuf_take(p, data, (u16_t)len);
  udp_sendto_if(pcb, p, to, port, ap());
  pbuf_free(p);
}

static void on_dhcp(void *arg, struct udp_pcb *pcb, struct pbuf *p, const ip_addr_t *from, u16_t port) {
  (void)arg;
  (void)from;
  (void)port;
  uint8_t in[576], out[300];
  size_t len = pbuf_copy_partial(p, in, sizeof in, 0);
  pbuf_free(p);
  len = dhcp_answer(&n.leases, in, len, out, sizeof out);
  if (len) answer(pcb, out, len, IP_ADDR_BROADCAST, 68);
}

static void on_dns(void *arg, struct udp_pcb *pcb, struct pbuf *p, const ip_addr_t *from, u16_t port) {
  (void)arg;
  uint8_t in[300], out[316];
  ip_addr_t to = *from;  // `from` lives in the packet
  size_t len = pbuf_copy_partial(p, in, sizeof in, 0);
  pbuf_free(p);
  len = dns_answer(in, len, out, sizeof out);
  if (len) answer(pcb, out, len, &to, port);
}

static struct udp_pcb *serve(uint16_t port, udp_recv_fn on) {
  struct udp_pcb *pcb = udp_new();
  if (!pcb) return NULL;
  ip_set_option(pcb, SOF_BROADCAST);
  udp_bind(pcb, IP_ANY_TYPE, port);
  udp_bind_netif(pcb, ap());
  udp_recv(pcb, on, NULL);
  return pcb;
}

static void hotspot(bool on) {
  if (on) {
    cyw43_arch_enable_ap_mode(n.app->ap_name, PASSWORD, CYW43_AUTH_WPA2_AES_PSK);
    memset(&n.leases, 0, sizeof n.leases);
    n.dhcp = serve(67, on_dhcp);
    n.dns = serve(53, on_dns);
    netif_set_default(sta());
  } else {
    if (n.dhcp) udp_remove(n.dhcp);
    if (n.dns) udp_remove(n.dns);
    n.dhcp = n.dns = NULL;
    cyw43_arch_disable_ap_mode();
  }
  rec_note(n.app->rec, to_ms_since_boot(get_absolute_time()), on ? "hotspot on" : "hotspot off");
}

// --- home network

// The radio reports the end of the old connection a moment after it was told to leave. Joining before that would mix the
// two: the old address would look like success, or the late report would cancel the new attempt.
static void leave(uint32_t now) {
  cyw43_wifi_leave(&cyw43_state, CYW43_ITF_STA);
  n.joining = n.joined = false;
  n.leaving = true;
  n.left_at = now;
  n.app->ip[0] = 0;
}

static void join(bool wpa3) {
  const sb_network *t = &n.app->wifi.target;
  uint32_t auth = !t->pass[0] ? CYW43_AUTH_OPEN : wpa3 ? CYW43_AUTH_WPA3_SAE_AES_PSK : CYW43_AUTH_WPA2_MIXED_PSK;
  n.joining = true;
  cyw43_arch_wifi_connect_async(t->ssid, t->pass[0] ? t->pass : NULL, auth);
}

static void look(uint32_t now) {
  sb_app *a = n.app;
  if ((n.leaving || n.joining) && (a->wifi.state != WIFI_JOINING || a->wifi.join_now)) {  // given up meanwhile
    leave(now);
    n.leaving = false;
    return;
  }
  if (n.leaving) {
    if (now - n.left_at < LEAVE_MS) return;
    n.leaving = false;
    dhcp_release_and_stop(sta());  // forget the address of the network before
    dhcp_start(sta());
    join(n.second_try);
    return;
  }
  int s = cyw43_tcpip_link_status(&cyw43_state, CYW43_ITF_STA);
  if (n.joining) {
    if (s == CYW43_LINK_UP) {
      n.joining = false;
      n.joined = true;
      n.lost_at = 0;
      snprintf(a->ip, sizeof a->ip, "%s", ip4addr_ntoa(netif_ip4_addr(sta())));
      netif_set_default(sta());
      if (n.mdns) mdns_resp_announce(sta());
      rec_note(a->rec, now, "online");
      if (wifi_up(&a->wifi, &a->set, now)) a->dirty = true, a->dirty_at = now;
      a->ctl.revision++;
    } else if (s < 0) {
      // A network that only speaks WPA3 refuses the first attempt, or even looks as if it were not there.
      if (!n.second_try && a->wifi.target.pass[0]) {
        n.first = s;
        n.second_try = true;
        leave(now);
        return;
      }
      if (n.second_try && s != CYW43_LINK_BADAUTH) s = n.first;  // the first try fits most networks: believe it
      n.joining = false;
      rec_note(a->rec, now, s == CYW43_LINK_NONET ? "network not found" : s == CYW43_LINK_BADAUTH ? "password refused" : "could not join");
      wifi_down(&a->wifi, &a->set, s == CYW43_LINK_NONET ? WIFI_NOT_FOUND : s == CYW43_LINK_BADAUTH ? WIFI_BAD_PASSWORD : WIFI_FAILED, now);
      a->ctl.revision++;
    }
    return;
  }
  if (!n.joined) return;
  if (s == CYW43_LINK_UP) {
    n.lost_at = 0;
    const char *ip = ip4addr_ntoa(netif_ip4_addr(sta()));
    if (strcmp(ip, a->ip)) snprintf(a->ip, sizeof a->ip, "%s", ip);
    int32_t rssi;
    if (!cyw43_wifi_get_rssi(&cyw43_state, &rssi)) a->rssi = (int)rssi;
  } else if (!n.lost_at) {
    n.lost_at = now | 1;
  } else if (now - n.lost_at >= LOST_MS) {
    n.joined = false;
    a->ip[0] = 0;
    a->rssi = 0;
    rec_note(a->rec, now, "connection lost");
    wifi_down(&a->wifi, &a->set, WIFI_FAILED, now);
    a->ctl.revision++;
  }
}

// --- list of networks

static int found(void *env, const cyw43_ev_scan_result_t *r) {
  (void)env;
  sb_app *a = n.app;
  if (!r || !r->ssid_len || r->ssid_len > 32) return 0;
  char name[33] = {0};
  memcpy(name, r->ssid, r->ssid_len);
  int i = 0;
  while (i < a->scans && strcmp(a->scan[i].ssid, name)) i++;
  if (i < a->scans) {
    if (a->scan[i].rssi >= r->rssi) return 0;
  } else if (a->scans < SCAN_MAX) {
    a->scans++;
  } else {
    i = SCAN_MAX - 1;
    if (a->scan[i].rssi >= r->rssi) return 0;
  }
  sb_scan e = {.rssi = (int8_t)r->rssi, .locked = r->auth_mode != 0};
  memcpy(e.ssid, name, sizeof e.ssid);
  for (; i > 0 && a->scan[i - 1].rssi < e.rssi; i--) a->scan[i] = a->scan[i - 1];  // strongest first
  a->scan[i] = e;
  return 0;
}

static void scan(void) {
  sb_app *a = n.app;
  if (a->scanning) {
    if (!cyw43_wifi_scan_active(&cyw43_state)) a->scanning = false;
  } else if (a->scan_wanted && !n.joining) {
    cyw43_wifi_scan_options_t o = {0};
    a->scans = 0;
    a->scan_wanted = false;
    a->scanning = !cyw43_wifi_scan(&cyw43_state, &o, NULL, found);
  }
}

// --- start and loop

static void describe(struct mdns_service *s, void *arg) {
  (void)arg;
  mdns_resp_add_service_txtitem(s, "path=/", 6);
}

bool net_start(sb_app *app) {
  n.app = app;
  pico_unique_board_id_t id;
  pico_get_unique_board_id(&id);
  snprintf(app->ap_name, sizeof app->ap_name, "SoundBlaster-%04lu", (unsigned long)(sb_crc32(0, id.id, sizeof id.id) % 10000));
  snprintf(app->host, sizeof app->host, "soundblaster.local");
  if (cyw43_arch_init()) return false;
  cyw43_arch_enable_sta_mode();
  cyw43_wifi_pm(&cyw43_state, CYW43_NO_POWERSAVE_MODE);  // a button must work at once
  netif_set_hostname(sta(), "soundblaster");
  mdns_resp_init();
  n.mdns = mdns_resp_add_netif(sta(), "soundblaster") == ERR_OK;
  if (n.mdns) mdns_resp_add_service(sta(), "Sound Blaster", "_http", DNSSD_PROTO_TCP, 80, describe, NULL);
  return true;
}

void net_poll(uint32_t now) {
  cyw43_arch_poll();
  switch (wifi_next(&n.app->wifi, &n.app->set, now)) {
    case WIFI_JOIN:
      n.second_try = false;
      leave(now);
      break;
    case WIFI_AP_ON: hotspot(true); break;
    case WIFI_AP_OFF: hotspot(false); break;
    case WIFI_NONE: break;
  }
  if (now - n.look_at < LOOK_MS) return;
  n.look_at = now;
  look(now);
  scan();
}

void net_led(bool on) { cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, on); }
