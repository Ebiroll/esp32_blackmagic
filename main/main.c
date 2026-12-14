/*
 * This file is part of the Black Magic Debug project.
 *
 * Copyright (C) 2011  Black Sphere Technologies Ltd.
 * Written by Gareth McMullin <gareth@blacksphere.co.nz>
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
 * ESP32 entry point: bring up WiFi, then run the GDB server (the upstream
 * main loop) and the UART bridge.
 */

#include "general.h"
#include "platform.h"
#include "gdb_if.h"
#include "gdb_main.h"
#include "target.h"
#include "exception.h"
#include "gdb_packet.h"
#include "morse.h"
#include "command.h"
#ifdef ENABLE_RTT
#include "rtt.h"
#endif

#include "wifi.h"
#include "uart_bridge.h"

#include "sdkconfig.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "blackmagic";

static void bmp_poll_loop(void)
{
	SET_IDLE_STATE(false);
	while (gdb_target_running && cur_target) {
		gdb_poll_target();

		// Check again, as `gdb_poll_target()` may
		// alter these variables.
		if (!gdb_target_running || !cur_target)
			break;
		char c = gdb_if_getchar_to(0);
		if (c == '\x03' || c == '\x04')
			target_halt_request(cur_target);
#ifdef ENABLE_RTT
		else if (rtt_enabled)
			poll_rtt(cur_target);
#endif
		platform_pace_poll();
		/*
		 * Give lower-priority tasks (IDLE, which feeds the task watchdog) a tick: without it this loop polls the
		 * target nonstop for as long as it runs and the watchdog reports gdb_thread every 5 s.
		 */
		vTaskDelay(1);
	}

	SET_IDLE_STATE(true);
	const gdb_packet_s *const packet = gdb_packet_receive();
	// If port closed and target detached, stay idle
	if (packet->data[0] != '\x04' || cur_target)
		SET_IDLE_STATE(false);
	gdb_main(packet);
}

/* This is the upstream main() loop from src/main.c, run as a FreeRTOS task */
static void gdb_application_thread(void *pvParameters)
{
	(void)pvParameters;

	if (gdb_if_init() != 0) {
		ESP_LOGE(TAG, "Unable to start the GDB server");
		vTaskDelete(NULL);
		return;
	}

	while (true) {
		TRY (EXCEPTION_ALL) {
			bmp_poll_loop();
		}
		CATCH () {
		default:
			gdb_put_packet_error(0xffU);
			target_list_free();
			gdb_outf("Uncaught exception: %s\n", exception_frame.msg);
			morse("TARGET LOST.", true);
		}
	}
}

void app_main(void)
{
	esp_err_t ret = nvs_flash_init();
	if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
		ESP_ERROR_CHECK(nvs_flash_erase());
		ret = nvs_flash_init();
	}
	ESP_ERROR_CHECK(ret);

	wifi_init();
	/* In station mode this asks on the serial console for a network if needed */
	wifi_wait_connected();

	platform_init();
	xTaskCreate(&gdb_application_thread, "gdb_thread", 4 * 4096, NULL, 17, NULL);
	uart_bridge_start();

	char ip[16] = "192.168.4.1";
	wifi_get_ip(ip, sizeof(ip));
	ESP_LOGI(TAG, "GDB: target extended-remote %s:%d", ip, CONFIG_BMP_GDB_PORT);
#if CONFIG_BMP_UART_BRIDGE
	ESP_LOGI(TAG, "UART: nc %s %d", ip, CONFIG_BMP_UART_BRIDGE_PORT);
#endif

	/* Reconnect when the connection is lost, never returns */
	wifi_supervise();
}
