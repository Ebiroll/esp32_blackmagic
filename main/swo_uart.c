/*
 * This file is part of the Black Magic Debug project.
 *
 * Copyright (C) 2019  Olof Åstrand.
 * Written by Olof Åstrand <olof.astrand@gmail.com>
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
 * SWO capture in NRZ (UART) mode for the ESP32.
 *
 * The SWO pin is connected to UART1. Received data is printed to the
 * GDB console, there is no USB endpoint and no ITM decoding on this probe.
 */

#include "general.h"
#include "platform.h"
#include "gdb_packet.h"
#include "swo.h"

#include "driver/uart.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define SWO_UART      UART_NUM_1
#define SWO_BUF_SIZE  64U

static const char *TAG = "swo";

swo_coding_e swo_current_mode = swo_none;

static TaskHandle_t swo_task = NULL;
static volatile bool swo_stop = false;

static void swo_uart_task(void *const params)
{
	(void)params;
	char data[SWO_BUF_SIZE + 1U];

	while (!swo_stop) {
		const int size = uart_read_bytes(SWO_UART, data, SWO_BUF_SIZE, pdMS_TO_TICKS(100));
		if (size > 0) {
			data[size] = '\0';
			gdb_out(data);
		}
	}

	uart_driver_delete(SWO_UART);
	swo_task = NULL;
	vTaskDelete(NULL);
}

void swo_init(const swo_coding_e swo_mode, const uint32_t baudrate, const uint32_t itm_stream_bitmask)
{
	(void)itm_stream_bitmask;

	if (swo_mode != swo_nrz_uart) {
		gdb_out("Only UART (NRZ) SWO is supported on this platform\n");
		return;
	}
	if (swo_task) {
		gdb_out("SWO capture already running, disable it first to change the baud rate\n");
		return;
	}

	const uart_config_t uart_config = {
		.baud_rate = (int)baudrate,
		.data_bits = UART_DATA_8_BITS,
		.parity = UART_PARITY_DISABLE,
		.stop_bits = UART_STOP_BITS_1,
		.flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
		.rx_flow_ctrl_thresh = 122,
	};
	/* On the ESP32-C3 the UART bridge uses the same UART while a client is connected */
	if (uart_is_driver_installed(SWO_UART)) {
		gdb_out("The SWO UART is in use (UART bridge client or uart_scan)\n");
		return;
	}
	if (uart_driver_install(SWO_UART, 1024, 0, 0, NULL, 0) != ESP_OK) {
		gdb_out("Could not install the SWO UART driver\n");
		return;
	}
	if (uart_param_config(SWO_UART, &uart_config) != ESP_OK ||
		uart_set_pin(SWO_UART, SWO_DUMMY_TX_PIN, SWO_PIN, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE) != ESP_OK) {
		uart_driver_delete(SWO_UART);
		gdb_out("Could not configure the SWO UART\n");
		return;
	}

	ESP_LOGI(TAG, "SWO on pin %d, baudrate %" PRIu32, SWO_PIN, baudrate);
	swo_stop = false;
	swo_current_mode = swo_mode;
	xTaskCreate(swo_uart_task, "swo_thread", 4096, NULL, 8, &swo_task);
}

void swo_deinit(const bool deallocate)
{
	(void)deallocate;
	swo_current_mode = swo_none;
	if (!swo_task)
		return;
	/* The task deletes the UART driver and itself when it sees the flag */
	swo_stop = true;
	while (swo_task)
		platform_delay(10);
}
