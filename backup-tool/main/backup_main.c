// CGDN1 backup tool: step one of the web installer (web-flasher/).
//
// The original firmware's own update puts it into the spare slot. It joins the network the original
// firmware is on, and offers the whole flash and the eFuses as one zip download on the local network.
// It tells the installer page its address through the installer's MQTT relay. The zip never goes there:
// it holds the unit's keys and the Wi-Fi password, so the address also carries a random key.
//
// It can't leave the unit stuck: the first thing it does is select the original firmware for the next
// start. A power cut, the page's "done" and GIVE_UP_S without a download all lead back there. That
// record is its only flash write.
//
// Messages (JSON, on the topics the original firmware was given):
//   up    {"type":"backup","url":"http://IP/KEY/","got":0|3,     every 3 s; got: 3 = the zip was sent
//          "rev":1,"pkg":3,"flash":4,"parts":1,                  the board check, judged by the page:
//          "i2c":7,"tries":1,"low":0}
//          chip revision and package from the eFuses, flash in MB, partition table as expected,
//          i2c: 1 = CO2 sensor, 2 = temperature sensor, 4 = touch strip answer the ESP32 directly.
//          (The older board has an extra microcontroller between them and the ESP32.)
//          A part that doesn't answer is asked again before every message; tries counts the rounds.
//          low: bus lines found stuck low, 1/2 = sensor SDA/SCL, 4/8 = touch SDA/SCL (for diagnosis).
//   down  {"type":"backup","cmd":"done"}                         restart into the original firmware
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_event.h"
#include "esp_flash.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_ota_ops.h"
#include "esp_random.h"
#include "esp_rom_crc.h"
#include "esp_rom_gpio.h"
#include "esp_rom_sys.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"
#include "mqtt_client.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "soc/efuse_reg.h"
#include "soc/gpio_reg.h"
#include "soc/gpio_sig_map.h"

#define PIN_POWER_LATCH 23
#define PIN_LED_G 21
#define PIN_SENSOR_POWER 13  // also keeps the CO2 sensor awake; the original firmware holds it high
#define FLASH_SIZE (4 * 1024 * 1024)
#define CHUNK 4096
#define GIVE_UP_S 900
#define GOT_IP BIT0

static const char *TAG = "backup";
static EventGroupHandle_t s_wifi;
static char s_url[64], s_base[24];  // "/KEY/"
static volatile int s_got;
static volatile bool s_done;
static volatile int64_t s_last;     // last sign of life from the user, in microseconds

// ---- pins: hold the power latch before IDF starts, so a unit on battery stays on
static void pin(int n, int on) {
  esp_rom_gpio_pad_select_gpio(n);
  esp_rom_gpio_connect_out_signal(n, SIG_GPIO_OUT_IDX, false, false);
  REG_WRITE(on ? GPIO_OUT_W1TS_REG : GPIO_OUT_W1TC_REG, 1u << n);
  REG_WRITE(GPIO_ENABLE_W1TS_REG, 1u << n);
}
static void __attribute__((constructor)) latch_early(void) { pin(PIN_POWER_LATCH, 1); }

// ---- the original firmware's server settings: "test" partition, two 4 KB pages used in turn.
// Page: AA 55, u16 checksum (differs on every save), u32 size, then entries of u32 id, u32 length, data (strings with their NUL).
typedef struct { char host[96], port[8], user[64], pass[64], down[96], up[96]; } relay_t;

static bool relay_load(int page, relay_t *r) {
  static uint8_t b[4096];
  const esp_partition_t *p = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_TEST, NULL);
  if (!p || esp_partition_read(p, page * 4096, b, sizeof(b)) != ESP_OK || memcmp(b, "\xAA\x55", 2)) return false;
  memset(r, 0, sizeof(*r));
  const struct { uint32_t id; char *to; size_t max; } want[] = {
      {2, r->host, sizeof(r->host)}, {3, r->port, sizeof(r->port)}, {4, r->user, sizeof(r->user)},
      {5, r->pass, sizeof(r->pass)}, {7, r->down, sizeof(r->down)}, {8, r->up, sizeof(r->up)}};
  uint32_t size;
  memcpy(&size, b + 4, 4);
  if (size > sizeof(b) - 8) return false;
  // entries come in any order, and there are many more than the ones wanted here
  for (size_t at = 8, end = 8 + size; at + 8 <= end;) {
    uint32_t id, len;
    memcpy(&id, b + at, 4);
    memcpy(&len, b + at + 4, 4);
    at += 8;
    if (len > end - at) break;
    for (size_t i = 0; i < sizeof(want) / sizeof(want[0]); i++) {
      if (want[i].id == id && len > 0 && len <= want[i].max && b[at + len - 1] == 0) memcpy(want[i].to, b + at, len);
    }
    at += len;
  }
  // only an installer page's own topics: never talk to anybody else's server
  return r->host[0] && atoi(r->port) > 0 && !strncmp(r->up, "aml/", 4) && !strncmp(r->down, "aml/", 4);
}

// ---- Wi-Fi: the network the original firmware saved
static void on_net(void *arg, esp_event_base_t base, int32_t id, void *data) {
  if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
    esp_wifi_connect();
  } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
    esp_wifi_connect();
  } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
    const ip_event_got_ip_t *e = data;
    snprintf(s_url, sizeof(s_url), "http://" IPSTR "%s", IP2STR(&e->ip_info.ip), s_base);
    ESP_LOGI(TAG, "got ip " IPSTR, IP2STR(&e->ip_info.ip));
    xEventGroupSetBits(s_wifi, GOT_IP);
  }
}

static bool wifi_up(void) {
  nvs_handle_t h;
  struct { uint32_t len; char ssid[32]; } s = {0};
  char pass[65] = "";
  size_t sn = sizeof(s), pn = sizeof(pass);
  if (nvs_flash_init() != ESP_OK || nvs_open("nvs.net80211", NVS_READONLY, &h) != ESP_OK) return false;
  bool ok = nvs_get_blob(h, "sta.ssid", &s, &sn) == ESP_OK && sn == sizeof(s) && s.len > 0 && s.len <= 32 &&
            nvs_get_blob(h, "sta.pswd", pass, &pn) == ESP_OK;
  nvs_close(h);
  if (!ok) return false;
  pass[64] = 0;
  s_wifi = xEventGroupCreate();
  ESP_ERROR_CHECK(esp_netif_init());
  ESP_ERROR_CHECK(esp_event_loop_create_default());
  esp_netif_create_default_wifi_sta();
  wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
  ESP_ERROR_CHECK(esp_wifi_init(&cfg));
  esp_wifi_set_storage(WIFI_STORAGE_RAM);
  esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_net, NULL);
  esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_net, NULL);
  wifi_config_t wc = {0};
  memcpy(wc.sta.ssid, s.ssid, s.len);
  memcpy(wc.sta.password, pass, strnlen(pass, sizeof(wc.sta.password)));
  wc.sta.threshold.authmode = pass[0] ? WIFI_AUTH_WPA_PSK : WIFI_AUTH_OPEN;
  ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
  ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wc));
  ESP_ERROR_CHECK(esp_wifi_start());
  esp_wifi_set_ps(WIFI_PS_NONE);
  return true;
}

// ---- the backup: one zip, stored without compression, so its size is known and the browser notices
// a download that breaks off
static const char PAGE[] =
    "<!doctype html><meta charset=utf-8><meta name=viewport content='width=device-width,initial-scale=1'><title>Monitor backup</title>"
    "<style>body{font:17px/1.5 system-ui,sans-serif;max-width:480px;margin:40px auto;padding:0 18px;color-scheme:light dark}"
    "a{display:block;background:#0a6cff;color:#fff;text-decoration:none;font-weight:600;text-align:center;border-radius:12px;padding:14px;margin:12px 0}</style>"
    "<h1>Monitor backup</h1><p>The download starts by itself. If your browser asks, choose <b>Keep</b>.</p>"
    "<a href=cgdn1-backup.zip>Download again (4 MB)</a>"
    "<p>The zip holds the full flash and the eFuses. <b>Keep it private:</b> it contains this monitor's keys and your Wi-Fi password.</p>"
    "<p>Then go back to the installer page.</p>"
    "<script>setTimeout(function(){location.href='cgdn1-backup.zip'},300)</script>";

#define EFUSE_WORDS 31
static uint32_t s_efuse[EFUSE_WORDS];
static uint32_t s_flash_crc;
static bool s_flash_ok;

static void put(uint8_t **p, uint32_t v, int bytes) {
  while (bytes--) { *(*p)++ = v; v >>= 8; }
}
// the fields a local file header and a central directory entry have in common
static void zip_common(uint8_t **p, const char *name, uint32_t crc, uint32_t size) {
  put(p, 20, 2); put(p, 0, 2); put(p, 0, 2);     // version needed, flags, stored
  put(p, 0, 2); put(p, 0x21, 2);                 // 1980-01-01: the tool has no clock
  put(p, crc, 4); put(p, size, 4); put(p, size, 4);
  put(p, strlen(name), 2); put(p, 0, 2);
}
static size_t zip_local(uint8_t *b, const char *name, uint32_t crc, uint32_t size) {
  uint8_t *p = b;
  put(&p, 0x04034b50, 4);
  zip_common(&p, name, crc, size);
  memcpy(p, name, strlen(name));
  return p - b + strlen(name);
}
static size_t zip_central(uint8_t *b, const char *name, uint32_t crc, uint32_t size, uint32_t at) {
  uint8_t *p = b;
  put(&p, 0x02014b50, 4); put(&p, 20, 2);
  zip_common(&p, name, crc, size);
  put(&p, 0, 2); put(&p, 0, 2); put(&p, 0, 2); put(&p, 0, 4); put(&p, at, 4);
  memcpy(p, name, strlen(name));
  return p - b + strlen(name);
}

// before the server starts. Nothing writes the flash after this.
static void zip_prepare(void) {
  static const struct { uint32_t reg; int words; } blk[4] = {{EFUSE_BLK0_RDATA0_REG, 7}, {EFUSE_BLK1_RDATA0_REG, 8},
                                                             {EFUSE_BLK2_RDATA0_REG, 8}, {EFUSE_BLK3_RDATA0_REG, 8}};
  int n = 0;
  for (int b = 0; b < 4; b++) {
    for (int i = 0; i < blk[b].words; i++) s_efuse[n++] = REG_READ(blk[b].reg + 4 * i);  // read only
  }
  static uint8_t buf[CHUNK];
  s_flash_ok = true;
  for (uint32_t at = 0; at < FLASH_SIZE && s_flash_ok; at += CHUNK) {
    s_flash_ok = esp_flash_read(NULL, buf, at, CHUNK) == ESP_OK;
    s_flash_crc = esp_rom_crc32_le(s_flash_crc, buf, CHUNK);
    if (at % (64 * CHUNK) == 0) vTaskDelay(1);
  }
}

static bool send_all(httpd_req_t *req, const void *data, size_t n) {
  for (const char *p = data; n;) {
    int k = httpd_send(req, p, n);
    if (k <= 0) return false;
    p += k;
    n -= k;
  }
  return true;
}

// The installer page fetches this itself (hence the CORS header; the random key in the address is the
// protection). PAGE is only for browsers that can't do that.
static esp_err_t zip_get(httpd_req_t *req) {
  static const char F[] = "cgdn1-backup.bin", E[] = "cgdn1-backup-efuse.bin";
  static uint8_t buf[CHUNK];
  uint8_t l1[64], l2[64], end[192];
  if (!s_flash_ok) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "The flash can't be read.");
  uint32_t ecrc = esp_rom_crc32_le(0, (const uint8_t *)s_efuse, sizeof(s_efuse));
  size_t n1 = zip_local(l1, F, s_flash_crc, FLASH_SIZE), n2 = zip_local(l2, E, ecrc, sizeof(s_efuse));
  uint32_t at2 = n1 + FLASH_SIZE, dir = at2 + n2 + sizeof(s_efuse);
  size_t n3 = zip_central(end, F, s_flash_crc, FLASH_SIZE, 0);
  n3 += zip_central(end + n3, E, ecrc, sizeof(s_efuse), at2);
  uint8_t *p = end + n3;
  put(&p, 0x06054b50, 4); put(&p, 0, 4); put(&p, 2, 2); put(&p, 2, 2); put(&p, n3, 4); put(&p, dir, 4); put(&p, 0, 2);
  n3 = p - end;

  char h[320];
  int hn = snprintf(h, sizeof(h), "HTTP/1.1 200 OK\r\nContent-Type: application/zip\r\nContent-Length: %u\r\n"
                    "Content-Disposition: attachment; filename=\"cgdn1-backup.zip\"\r\nCache-Control: no-store\r\n"
                    "Access-Control-Allow-Origin: *\r\n\r\n",
                    (unsigned)(dir + n3));
  bool ok = send_all(req, h, hn) && send_all(req, l1, n1);
  uint32_t crc = 0;
  for (uint32_t at = 0; ok && at < FLASH_SIZE; at += CHUNK) {
    ok = esp_flash_read(NULL, buf, at, CHUNK) == ESP_OK;
    crc = esp_rom_crc32_le(crc, buf, CHUNK);
    ok = ok && send_all(req, buf, CHUNK);
    s_last = esp_timer_get_time();
  }
  ok = ok && crc == s_flash_crc && send_all(req, l2, n2) && send_all(req, s_efuse, sizeof(s_efuse)) && send_all(req, end, n3);
  if (ok) s_got = 3;
  ESP_LOGI(TAG, "zip sent: %s", ok ? "ok" : "broken off");
  return ok ? ESP_OK : ESP_FAIL;  // a failure closes the connection: the browser reports it
}

static esp_err_t any_get(httpd_req_t *req) {
  size_t n = strlen(s_base);
  if (!strncmp(req->uri, s_base, n)) {
    const char *f = req->uri + n;
    if (!strcmp(f, "cgdn1-backup.zip")) return zip_get(req);
    if (!*f) {
      httpd_resp_set_type(req, "text/html");
      return httpd_resp_send(req, PAGE, sizeof(PAGE) - 1);
    }
  }
  return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "Open the link on the installer page.");
}

// ---- the installer page, through the relay
static relay_t s_relay;
static volatile bool s_online;
static void on_mqtt(void *arg, esp_event_base_t base, int32_t id, void *data) {
  esp_mqtt_event_handle_t e = data;
  if (id == MQTT_EVENT_CONNECTED) {
    esp_mqtt_client_subscribe(e->client, s_relay.down, 0);
    s_online = true;
    ESP_LOGI(TAG, "relay connected");
  } else if (id == MQTT_EVENT_DISCONNECTED) {
    s_online = false;
  } else if (id == MQTT_EVENT_DATA) {
    char m[96] = "";
    memcpy(m, e->data, e->data_len < sizeof(m) - 1 ? e->data_len : sizeof(m) - 1);
    if (strstr(m, "\"backup\"") && strstr(m, "\"done\"")) s_done = true;
  }
}

// ---- is this the board the firmware is made for?
static int s_i2c, s_tries, s_low, s_rev, s_pkg, s_flash_mb;
static bool s_parts;

// A chip that was talking when the ESP32 restarted can hold SDA low, and then nobody on that bus
// answers. Clocking it lets it finish. Returns the lines that were low: 1 = SDA, 2 = SCL.
static int bus_free(int sda, int scl) {
  const gpio_config_t io = {.pin_bit_mask = 1ULL << sda | 1ULL << scl, .mode = GPIO_MODE_INPUT_OUTPUT_OD, .pull_up_en = 1};
  gpio_set_level(sda, 1);
  gpio_set_level(scl, 1);
  gpio_config(&io);
  esp_rom_delay_us(50);
  int low = (gpio_get_level(sda) ? 0 : 1) | (gpio_get_level(scl) ? 0 : 2);
  for (int i = 0; i < 9; i++) {
    gpio_set_level(scl, 0);
    esp_rom_delay_us(10);
    gpio_set_level(scl, 1);
    esp_rom_delay_us(10);
  }
  gpio_set_level(scl, 0);  // then a STOP
  esp_rom_delay_us(10);
  gpio_set_level(sda, 0);
  esp_rom_delay_us(10);
  gpio_set_level(scl, 1);
  esp_rom_delay_us(10);
  gpio_set_level(sda, 1);
  esp_rom_delay_us(10);
  return low;
}

// One round. A device counts when it answers twice in a row.
static int probe(int port, int sda, int scl, const uint8_t *addr, int n, int *low) {
  *low = bus_free(sda, scl);
  i2c_master_bus_handle_t bus;
  const i2c_master_bus_config_t bc = {.i2c_port = port, .sda_io_num = sda, .scl_io_num = scl,
                                      .clk_source = I2C_CLK_SRC_DEFAULT, .glitch_ignore_cnt = 7,
                                      .flags.enable_internal_pullup = true};
  if (i2c_new_master_bus(&bc, &bus) != ESP_OK) return 0;
  int found = 0;
  for (int i = 0; i < n; i++) {
    if (i2c_master_probe(bus, addr[i], 50) == ESP_OK && i2c_master_probe(bus, addr[i], 50) == ESP_OK) found |= 1 << i;
  }
  // nobody lives at 0x33: an answer there means a stuck line, not a device
  if (i2c_master_probe(bus, 0x33, 50) == ESP_OK) found = 0;
  i2c_del_master_bus(bus);
  return found;
}

// asks only the parts that haven't answered yet
static void probe_missing(void) {
  static const uint8_t air[] = {0x62, 0x44}, strip[] = {0x0c};
  int low = 0;
  s_tries++;
  if ((s_i2c & 3) != 3) { s_i2c |= probe(0, 26, 27, air, 2, &low); s_low |= low; }
  if (!(s_i2c & 4)) { s_i2c |= probe(1, 12, 14, strip, 1, &low) << 2; s_low |= low << 2; }
  ESP_LOGI(TAG, "i2c %d after round %d, lines low %d", s_i2c, s_tries, s_low);
}

static void check_board(void) {
  static const struct { const char *name; uint32_t at, size; } want[] = {
      {"nvs", 0x9000, 0x4000}, {"otadata", 0xd000, 0x2000}, {"phy_init", 0xf000, 0x1000},
      {"miio_fw1", 0x10000, 0x1E0000}, {"miio_fw2", 0x1F0000, 0x1E0000}, {"test", 0x3D0000, 0x23000},
      {"factory_nvs", 0x3F3000, 0x4000}, {"nvs_keys", 0x3F7000, 0x1000}, {"minvs", 0x3F8000, 0x4000}};
  s_parts = true;
  for (size_t i = 0; i < sizeof(want) / sizeof(want[0]); i++) {
    const esp_partition_t *p = esp_partition_find_first(ESP_PARTITION_TYPE_ANY, ESP_PARTITION_SUBTYPE_ANY, want[i].name);
    if (!p || p->address != want[i].at || p->size != want[i].size) s_parts = false;
  }
  uint32_t size = 0;
  if (esp_flash_get_physical_size(NULL, &size) == ESP_OK) s_flash_mb = size >> 20;
  uint32_t r3 = REG_READ(EFUSE_BLK0_RDATA3_REG), r5 = REG_READ(EFUSE_BLK0_RDATA5_REG);
  s_pkg = (r3 >> 9 & 7) | (r3 >> 2 & 1) << 3;
  s_rev = (r3 >> 15 & 1) + (r5 >> 20 & 1);
  for (int k = 0; k < 10 && s_i2c != 7; k++) {  // the CO2 sensor needs a moment after power-up
    probe_missing();
    if (s_i2c != 7) vTaskDelay(pdMS_TO_TICKS(300));
  }
  ESP_LOGI(TAG, "board: rev %d, package %d, flash %d MB, partitions %s, i2c %d", s_rev, s_pkg, s_flash_mb,
           s_parts ? "ok" : "DIFFERENT", s_i2c);
}

static void back(const char *why) {
  ESP_LOGI(TAG, "%s: restarting into the original firmware", why);
  vTaskDelay(pdMS_TO_TICKS(700));
  esp_restart();
}

void app_main(void) {
  pin(PIN_LED_G, 1);
  pin(PIN_SENSOR_POWER, 1);
  const esp_partition_t *orig = esp_ota_get_next_update_partition(NULL);
  esp_err_t e = orig ? esp_ota_set_boot_partition(orig) : ESP_ERR_NOT_FOUND;
  ESP_LOGI(TAG, "next start: %s (%s)", orig ? orig->label : "?", esp_err_to_name(e));
  s_last = esp_timer_get_time();

  int pages = 0;
  static relay_t cand[2];
  for (int i = 0; i < 2; i++) {
    if (relay_load(i, &cand[pages])) pages++;
  }
  uint8_t k[8];
  if (!wifi_up()) back("no saved Wi-Fi");
  esp_fill_random(k, sizeof(k));  // after Wi-Fi started: true random
  snprintf(s_base, sizeof(s_base), "/%02x%02x%02x%02x%02x%02x%02x%02x/", k[0], k[1], k[2], k[3], k[4], k[5], k[6], k[7]);
  if (!(xEventGroupWaitBits(s_wifi, GOT_IP, pdFALSE, pdTRUE, pdMS_TO_TICKS(120000)) & GOT_IP)) back("no Wi-Fi");
  esp_netif_ip_info_t ip;
  esp_netif_get_ip_info(esp_netif_get_default_netif(), &ip);
  snprintf(s_url, sizeof(s_url), "http://" IPSTR "%s", IP2STR(&ip.ip), s_base);
  if (!pages) back("not started by the installer page");

  check_board();
  zip_prepare();

  httpd_handle_t srv = NULL;
  httpd_config_t hc = HTTPD_DEFAULT_CONFIG();
  hc.uri_match_fn = httpd_uri_match_wildcard;
  hc.lru_purge_enable = true;
  hc.stack_size = 6144;
  ESP_ERROR_CHECK(httpd_start(&srv, &hc));
  httpd_register_uri_handler(srv, &(httpd_uri_t){.uri = "/*", .method = HTTP_GET, .handler = any_get});

  s_relay = cand[pages - 1];
  esp_mqtt_client_config_t mc = {.broker.address = {.hostname = s_relay.host, .port = atoi(s_relay.port),
                                                    .transport = MQTT_TRANSPORT_OVER_TCP},
                                 .credentials = {.username = s_relay.user, .authentication.password = s_relay.pass},
                                 .session.keepalive = 30, .network.reconnect_timeout_ms = 3000};
  esp_mqtt_client_handle_t c = esp_mqtt_client_init(&mc);
  esp_mqtt_client_register_event(c, ESP_EVENT_ANY_ID, on_mqtt, NULL);
  esp_mqtt_client_start(c);

  while (!s_done && esp_timer_get_time() - s_last < GIVE_UP_S * 1000000LL) {
    if (s_i2c != 7) probe_missing();
    if (s_online) {
      char m[256];
      snprintf(m, sizeof(m), "{\"type\":\"backup\",\"url\":\"%s\",\"got\":%d,\"rev\":%d,\"pkg\":%d,\"flash\":%d,\"parts\":%d,\"i2c\":%d,\"tries\":%d,\"low\":%d}",
               s_url, s_got, s_rev, s_pkg, s_flash_mb, s_parts, s_i2c, s_tries, s_low);
      esp_mqtt_client_publish(c, s_relay.up, m, 0, 0, 0);
    }
    for (int i = 0; i < 30 && !s_done; i++) vTaskDelay(pdMS_TO_TICKS(100));
  }
  back(s_done ? "done" : "nobody came");
}
