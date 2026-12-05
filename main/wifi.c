/*
 * This file is part of the Black Magic Debug project.
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

/*
 * WiFi handling for the ESP32 probe.
 *
 * Station mode: connect with the settings saved in flash (or the menuconfig
 * defaults). When that fails, scan for networks and ask on the serial console
 * which network and password to use. Settings that connect are saved to flash
 * and used until they fail again.
 *
 * Access point mode: the probe creates its own network.
 */

#include "wifi.h"
#include "console.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sdkconfig.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"

#define WIFI_STARTED_BIT   BIT0
#define WIFI_CONNECTED_BIT BIT1
#define WIFI_FAIL_BIT      BIT2
#define WIFI_RECONNECT_BIT BIT3

#define NVS_NAMESPACE "bmp_wifi"
#define SCAN_MAX_APS  20U

static const char *TAG = "wifi";

static EventGroupHandle_t wifi_events;
static esp_netif_t *wifi_netif;

#if CONFIG_BMP_WIFI_MODE_STA
typedef struct wifi_credentials {
	char ssid[33];
	char psk[65];
} wifi_credentials_s;

/* Set while we want the event handler to retry after a disconnect */
static volatile bool auto_reconnect = false;
static volatile int retry_count = 0;
static volatile uint8_t last_disconnect_reason = 0;
static char current_ssid[33];

/* Settings given with "monitor wifi", tried by wifi_supervise() */
static wifi_credentials_s requested;

static bool credentials_load(wifi_credentials_s *const credentials)
{
	nvs_handle_t handle;
	if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &handle) != ESP_OK)
		return false;
	size_t length = sizeof(credentials->ssid);
	const bool result = nvs_get_str(handle, "ssid", credentials->ssid, &length) == ESP_OK && credentials->ssid[0];
	length = sizeof(credentials->psk);
	if (result && nvs_get_str(handle, "psk", credentials->psk, &length) != ESP_OK)
		credentials->psk[0] = '\0';
	nvs_close(handle);
	return result;
}

static void credentials_save(const wifi_credentials_s *const credentials)
{
	nvs_handle_t handle;
	esp_err_t result = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle);
	if (result == ESP_OK) {
		result = nvs_set_str(handle, "ssid", credentials->ssid);
		if (result == ESP_OK)
			result = nvs_set_str(handle, "psk", credentials->psk);
		if (result == ESP_OK)
			result = nvs_commit(handle);
		nvs_close(handle);
	}
	if (result == ESP_OK)
		ESP_LOGI(TAG, "Saved the settings for \"%s\" to flash", credentials->ssid);
	else
		ESP_LOGE(TAG, "Could not save the WiFi settings: %s", esp_err_to_name(result));
}

static bool credentials_equal(const wifi_credentials_s *const a, const wifi_credentials_s *const b)
{
	return !strcmp(a->ssid, b->ssid) && !strcmp(a->psk, b->psk);
}
#endif

static void wifi_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
	(void)arg;
	if (base == WIFI_EVENT && (id == WIFI_EVENT_STA_START || id == WIFI_EVENT_AP_START))
		xEventGroupSetBits(wifi_events, WIFI_STARTED_BIT);
#if CONFIG_BMP_WIFI_MODE_STA
	else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
		const wifi_event_sta_disconnected_t *const event = data;
		xEventGroupClearBits(wifi_events, WIFI_CONNECTED_BIT);
		/* Leaving on purpose (new settings, scanning) is not a failure */
		if (event->reason == WIFI_REASON_ASSOC_LEAVE || !auto_reconnect)
			return;
		last_disconnect_reason = event->reason;
		if (retry_count < CONFIG_BMP_WIFI_MAX_RETRY) {
			++retry_count;
			ESP_LOGI(TAG, "Disconnected from \"%s\" (reason %u), retry %d of %d", current_ssid, event->reason,
				retry_count, CONFIG_BMP_WIFI_MAX_RETRY);
			esp_wifi_connect();
		} else {
			auto_reconnect = false;
			xEventGroupSetBits(wifi_events, WIFI_FAIL_BIT);
		}
	} else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
		const ip_event_got_ip_t *const event = data;
		ESP_LOGI(TAG, "Connected to \"%s\", IP address " IPSTR, current_ssid, IP2STR(&event->ip_info.ip));
		retry_count = 0;
		xEventGroupClearBits(wifi_events, WIFI_FAIL_BIT);
		xEventGroupSetBits(wifi_events, WIFI_CONNECTED_BIT);
	}
#else
	else if (base == WIFI_EVENT && id == WIFI_EVENT_AP_STACONNECTED) {
		const wifi_event_ap_staconnected_t *const event = data;
		ESP_LOGI(TAG, "Station " MACSTR " joined, AID=%d", MAC2STR(event->mac), event->aid);
	} else if (base == WIFI_EVENT && id == WIFI_EVENT_AP_STADISCONNECTED) {
		const wifi_event_ap_stadisconnected_t *const event = data;
		ESP_LOGI(TAG, "Station " MACSTR " left, AID=%d", MAC2STR(event->mac), event->aid);
	}
#endif
}

void wifi_init(void)
{
	wifi_events = xEventGroupCreate();

	ESP_ERROR_CHECK(esp_netif_init());
	ESP_ERROR_CHECK(esp_event_loop_create_default());
#if CONFIG_BMP_WIFI_MODE_STA
	wifi_netif = esp_netif_create_default_wifi_sta();
#else
	wifi_netif = esp_netif_create_default_wifi_ap();
#endif

	const wifi_init_config_t init_config = WIFI_INIT_CONFIG_DEFAULT();
	ESP_ERROR_CHECK(esp_wifi_init(&init_config));
	/* The settings are kept in our own NVS namespace, don't let the driver store them too */
	ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));

	ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event_handler, NULL, NULL));
	ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_event_handler, NULL, NULL));

#if CONFIG_BMP_WIFI_MODE_STA
	ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
#else
	wifi_config_t config = {
		.ap =
			{
				.ssid = CONFIG_BMP_AP_SSID,
				.ssid_len = strlen(CONFIG_BMP_AP_SSID),
				.channel = CONFIG_BMP_AP_CHANNEL,
				.password = CONFIG_BMP_AP_PASSWORD,
				.max_connection = 3,
				.authmode = WIFI_AUTH_WPA2_PSK,
				.pmf_cfg = {.required = true},
			},
	};
	if (strlen(CONFIG_BMP_AP_PASSWORD) == 0) {
		config.ap.authmode = WIFI_AUTH_OPEN;
		config.ap.pmf_cfg.required = false;
	}
	ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_AP));
	ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &config));
#endif
	ESP_ERROR_CHECK(esp_wifi_start());
	xEventGroupWaitBits(wifi_events, WIFI_STARTED_BIT, pdFALSE, pdTRUE, portMAX_DELAY);
#if CONFIG_BMP_WIFI_MODE_AP
	ESP_LOGI(TAG, "Access point \"%s\" started on channel %d", CONFIG_BMP_AP_SSID, CONFIG_BMP_AP_CHANNEL);
#endif
}

#if CONFIG_BMP_WIFI_MODE_STA
static bool wifi_try_connect(const wifi_credentials_s *const credentials)
{
	wifi_config_t config = {0};
	strlcpy((char *)config.sta.ssid, credentials->ssid, sizeof(config.sta.ssid));
	strlcpy((char *)config.sta.password, credentials->psk, sizeof(config.sta.password));
	/* Accept whatever security the network uses, even an open one when no password is given */
	config.sta.threshold.authmode = credentials->psk[0] ? WIFI_AUTH_WEP : WIFI_AUTH_OPEN;
	config.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
	config.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
	config.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;

	auto_reconnect = false;
	esp_wifi_disconnect();
	ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &config));
	strlcpy(current_ssid, credentials->ssid, sizeof(current_ssid));
	xEventGroupClearBits(wifi_events, WIFI_CONNECTED_BIT | WIFI_FAIL_BIT);
	retry_count = 0;
	last_disconnect_reason = 0;
	auto_reconnect = true;

	ESP_LOGI(TAG, "Connecting to \"%s\"", credentials->ssid);
	esp_wifi_connect();
	const EventBits_t bits =
		xEventGroupWaitBits(wifi_events, WIFI_CONNECTED_BIT | WIFI_FAIL_BIT, pdFALSE, pdFALSE, portMAX_DELAY);
	if (bits & WIFI_CONNECTED_BIT)
		return true;
	ESP_LOGW(TAG, "Could not connect to \"%s\" (reason %u)", credentials->ssid, last_disconnect_reason);
	return false;
}

static const char *auth_mode_name(const wifi_auth_mode_t mode)
{
	switch (mode) {
	case WIFI_AUTH_OPEN:
		return "open";
	case WIFI_AUTH_WEP:
		return "WEP";
	case WIFI_AUTH_WPA_PSK:
		return "WPA";
	case WIFI_AUTH_WPA2_PSK:
		return "WPA2";
	case WIFI_AUTH_WPA_WPA2_PSK:
		return "WPA/WPA2";
	case WIFI_AUTH_WPA3_PSK:
		return "WPA3";
	case WIFI_AUTH_WPA2_WPA3_PSK:
		return "WPA2/WPA3";
	case WIFI_AUTH_WPA2_ENTERPRISE:
		return "WPA2-Ent";
	default:
		return "other";
	}
}

/*
 * Scan for networks and ask on the console which one to use.
 * Returns false when nobody answered within the timeout (only used if there are
 * saved settings to fall back on) or when there is no console to ask on.
 */
static bool wifi_ask_credentials(wifi_credentials_s *const result, const bool have_fallback)
{
	if (!console_available()) {
		ESP_LOGW(TAG, "No serial console to ask for WiFi settings on");
		return false;
	}

	/* Don't let scanning trigger the reconnect logic */
	auto_reconnect = false;
	esp_wifi_disconnect();

	/* Keep log messages from cluttering the prompt */
	esp_log_level_set("*", ESP_LOG_WARN);
	const uint32_t timeout_ms = have_fallback ? CONFIG_BMP_WIFI_PROMPT_TIMEOUT * 1000U : 0U;
	bool answered = false;

	while (!answered) {
		printf("\nScanning for WiFi networks...\n");
		const wifi_scan_config_t scan_config = {.show_hidden = false};
		uint16_t count = 0;
		wifi_ap_record_t *records = NULL;
		if (esp_wifi_scan_start(&scan_config, true) == ESP_OK) {
			esp_wifi_scan_get_ap_num(&count);
			if (count > SCAN_MAX_APS)
				count = SCAN_MAX_APS;
			records = calloc(count ? count : 1U, sizeof(*records));
			if (!records || esp_wifi_scan_get_ap_records(&count, records) != ESP_OK)
				count = 0;
		} else
			printf("Scan failed\n");
		esp_wifi_clear_ap_list();

		printf("\n  #  RSSI  Ch  Security   SSID\n");
		for (uint16_t i = 0; i < count; ++i)
			printf(" %2u  %4d  %2u  %-9s  %s\n", i + 1U, records[i].rssi, records[i].primary,
				auth_mode_name(records[i].authmode), (const char *)records[i].ssid);
		if (!count)
			printf("  (no networks found)\n");

		printf("\nEnter a network number or an SSID, or nothing to scan again");
		if (timeout_ms)
			printf(".\nThe saved network is tried again after %d s without input", CONFIG_BMP_WIFI_PROMPT_TIMEOUT);
		printf(": ");
		fflush(stdout);

		wifi_credentials_s answer = {0};
		char line[sizeof(answer.ssid)];
		if (!console_read_line(line, sizeof(line), timeout_ms, false)) {
			free(records);
			printf("\nNo answer, trying the saved network again\n");
			break;
		}
		if (!line[0]) {
			free(records);
			continue;
		}

		bool open_network = false;
		char *end = NULL;
		const unsigned long choice = strtoul(line, &end, 10);
		if (*end == '\0' && choice >= 1U && choice <= count) {
			strlcpy(answer.ssid, (const char *)records[choice - 1U].ssid, sizeof(answer.ssid));
			open_network = records[choice - 1U].authmode == WIFI_AUTH_OPEN;
		} else
			strlcpy(answer.ssid, line, sizeof(answer.ssid));
		free(records);

		if (!open_network) {
			printf("Password for \"%s\" (nothing for an open network): ", answer.ssid);
			fflush(stdout);
			if (!console_read_line(answer.psk, sizeof(answer.psk), timeout_ms, true)) {
				printf("\nNo answer, trying the saved network again\n");
				break;
			}
		}
		*result = answer;
		answered = true;
	}

	esp_log_level_set("*", CONFIG_LOG_DEFAULT_LEVEL);
	return answered;
}

/*
 * Connect, trying first (if given), then the saved settings, then asking on
 * the console. Settings that connect are saved to flash.
 */
static void wifi_station_connect(const wifi_credentials_s *const first)
{
	wifi_credentials_s saved = {0};
	bool have_saved = credentials_load(&saved);
	if (!have_saved && CONFIG_WIFI_SSID[0]) {
		/* Nothing saved yet, use the menuconfig defaults */
		strlcpy(saved.ssid, CONFIG_WIFI_SSID, sizeof(saved.ssid));
		strlcpy(saved.psk, CONFIG_WIFI_PASSWORD, sizeof(saved.psk));
		have_saved = true;
	}

	wifi_credentials_s next = first ? *first : saved;
	bool have_next = first || have_saved;
	while (true) {
		if (have_next) {
			if (wifi_try_connect(&next)) {
				wifi_credentials_s stored;
				if (!credentials_load(&stored) || !credentials_equal(&stored, &next))
					credentials_save(&next);
				return;
			}
		}

		printf("\nCould not connect to WiFi%s%s%s\n", have_next ? " \"" : "", have_next ? next.ssid : "",
			have_next ? "\"" : ", no network configured");
		if (wifi_ask_credentials(&next, have_saved))
			have_next = true;
		else {
			next = saved;
			have_next = have_saved;
			/* No console and nothing saved: nothing to do but wait */
			vTaskDelay(pdMS_TO_TICKS(have_next ? 1000 : 10000));
		}
	}
}
#endif

void wifi_wait_connected(void)
{
#if CONFIG_BMP_WIFI_MODE_STA
	wifi_station_connect(NULL);
#endif
}

void wifi_supervise(void)
{
#if CONFIG_BMP_WIFI_MODE_STA
	while (true) {
		const EventBits_t bits =
			xEventGroupWaitBits(wifi_events, WIFI_FAIL_BIT | WIFI_RECONNECT_BIT, pdTRUE, pdFALSE, portMAX_DELAY);
		if (bits & WIFI_RECONNECT_BIT) {
			/* Let the reply to "monitor wifi" reach GDB before the connection goes away */
			vTaskDelay(pdMS_TO_TICKS(1000));
			const wifi_credentials_s first = requested;
			wifi_station_connect(&first);
		} else {
			ESP_LOGW(TAG, "Lost the connection to \"%s\"", current_ssid);
			wifi_station_connect(NULL);
		}
	}
#else
	while (true)
		vTaskDelay(portMAX_DELAY);
#endif
}

bool wifi_get_ip(char *const buf, const size_t len)
{
	esp_netif_ip_info_t info;
	if (!wifi_netif || esp_netif_get_ip_info(wifi_netif, &info) != ESP_OK || !info.ip.addr)
		return false;
	snprintf(buf, len, IPSTR, IP2STR(&info.ip));
	return true;
}

/* "monitor wifi [SSID,password]" */
const char *platform_wifi_state(const int argc, const char **const argv)
{
	static char state[200];
#if CONFIG_BMP_WIFI_MODE_STA
	if (argc >= 2) {
		/* The command line is split at spaces, join it back to allow spaces in the SSID */
		char line[sizeof(requested.ssid) + sizeof(requested.psk) + 1U] = "";
		for (int i = 1; i < argc; ++i) {
			if (i > 1)
				strlcat(line, " ", sizeof(line));
			strlcat(line, argv[i], sizeof(line));
		}
		char *const comma = strchr(line, ',');
		if (comma)
			*comma = '\0';
		if (!line[0] || strlen(line) >= sizeof(requested.ssid)) {
			snprintf(state, sizeof(state), "Usage: monitor wifi SSID,password\n");
			return state;
		}
		strlcpy(requested.ssid, line, sizeof(requested.ssid));
		strlcpy(requested.psk, comma ? comma + 1 : "", sizeof(requested.psk));
		xEventGroupSetBits(wifi_events, WIFI_RECONNECT_BIT);
		snprintf(state, sizeof(state),
			"Connecting to \"%s\", the GDB connection will drop. The settings are saved if it works.\n",
			requested.ssid);
		return state;
	}

	char ip[16] = "none";
	wifi_get_ip(ip, sizeof(ip));
	wifi_ap_record_t ap;
	if ((xEventGroupGetBits(wifi_events) & WIFI_CONNECTED_BIT) && esp_wifi_sta_get_ap_info(&ap) == ESP_OK)
		snprintf(state, sizeof(state), "Station mode, connected to \"%s\", channel %u, RSSI %d dBm, IP %s\n",
			current_ssid, ap.primary, ap.rssi, ip);
	else
		snprintf(state, sizeof(state), "Station mode, not connected\n");
#else
	(void)argv;
	if (argc >= 2)
		snprintf(state, sizeof(state), "The probe is an access point, set it to station mode in menuconfig\n");
	else
		snprintf(state, sizeof(state), "Access point \"%s\", channel %d, IP 192.168.4.1\n", CONFIG_BMP_AP_SSID,
			CONFIG_BMP_AP_CHANNEL);
#endif
	return state;
}
