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
 * UART to TCP bridge: everything received on the UART is sent to the TCP
 * client and everything from the client is written to the UART, e.g.
 *   nc <probe-ip> 2346
 *
 * The UART driver is only installed while a client is connected, so on chips
 * with two UARTs (ESP32-C3) UART1 can be used by SWO and uart_scan otherwise.
 */

#include "uart_bridge.h"

#include "sdkconfig.h"

#if CONFIG_BMP_UART_BRIDGE

#include <string.h>
#include "driver/uart.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "nvs.h"
#include "lwip/sockets.h"
#include "soc/soc_caps.h"

#if defined(SOC_UART_HP_NUM)
#define BRIDGE_UART_COUNT SOC_UART_HP_NUM
#else
#define BRIDGE_UART_COUNT SOC_UART_NUM
#endif

/* UART0 is the ESP32's console. Use UART2 when there is one, else share UART1 */
#if BRIDGE_UART_COUNT > 2
#define BRIDGE_UART UART_NUM_2
#else
#define BRIDGE_UART UART_NUM_1
#endif

#define BRIDGE_BUFFER_SIZE 1024U

static const char *TAG = "uart_bridge";

/* The GDB task changes the rate. Serialize with bridge ownership and TX,
 * since another service may own the same UART between connections. */
static SemaphoreHandle_t bridge_lock;
static bool bridge_active;
static uint32_t selected_baud = CONFIG_BMP_UART_BRIDGE_BAUD;

static bool valid_baud(uint32_t baud)
{
	return baud >= 1200 && baud <= 4000000;
}

static void load_baud(void)
{
	nvs_handle_t handle;
	if (nvs_open("uart_bridge", NVS_READONLY, &handle) != ESP_OK)
		return;
	uint32_t baud;
	if (nvs_get_u32(handle, "baud", &baud) == ESP_OK && valid_baud(baud))
		selected_baud = baud;
	nvs_close(handle);
}

uint32_t uart_bridge_baud(void)
{
	xSemaphoreTake(bridge_lock, portMAX_DELAY);
	const uint32_t baud = selected_baud;
	xSemaphoreGive(bridge_lock);
	return baud;
}

esp_err_t uart_bridge_set_baud(uint32_t baud)
{
	if (!valid_baud(baud))
		return ESP_ERR_INVALID_ARG;

	xSemaphoreTake(bridge_lock, portMAX_DELAY);
	if (baud == selected_baud) {
		xSemaphoreGive(bridge_lock);
		return ESP_OK;
	}

	nvs_handle_t handle;
	esp_err_t err = nvs_open("uart_bridge", NVS_READWRITE, &handle);
	if (err == ESP_OK) {
		if (bridge_active) {
			err = uart_wait_tx_done(BRIDGE_UART, pdMS_TO_TICKS(2000));
			if (err == ESP_OK)
				err = uart_set_baudrate(BRIDGE_UART, baud);
		}
		if (err == ESP_OK) {
			err = nvs_set_u32(handle, "baud", baud);
			if (err == ESP_OK)
				err = nvs_commit(handle);
			if (err == ESP_OK)
				selected_baud = baud;
			else if (bridge_active)
				ESP_ERROR_CHECK_WITHOUT_ABORT(uart_set_baudrate(BRIDGE_UART, selected_baud));
		}
		nvs_close(handle);
	}
	xSemaphoreGive(bridge_lock);
	return err;
}

static bool send_all(const int sock, const void *const data, const size_t len)
{
	size_t sent = 0;
	while (sent < len) {
		const ssize_t result = send(sock, (const char *)data + sent, len - sent, 0);
		if (result <= 0)
			return false;
		sent += (size_t)result;
	}
	return true;
}

static bool bridge_uart_open(void)
{
	if (uart_is_driver_installed(BRIDGE_UART))
		return false;

	const uart_config_t config = {
		.baud_rate = (int)selected_baud,
		.data_bits = UART_DATA_8_BITS,
		.parity = UART_PARITY_DISABLE,
		.stop_bits = UART_STOP_BITS_1,
		.flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
		.source_clk = UART_SCLK_DEFAULT,
	};
	if (uart_driver_install(BRIDGE_UART, BRIDGE_BUFFER_SIZE * 2U, BRIDGE_BUFFER_SIZE * 2U, 0, NULL, 0) != ESP_OK)
		return false;
	if (uart_param_config(BRIDGE_UART, &config) != ESP_OK ||
		uart_set_pin(BRIDGE_UART, CONFIG_BMP_UART_BRIDGE_TX_PIN, CONFIG_BMP_UART_BRIDGE_RX_PIN, UART_PIN_NO_CHANGE,
			UART_PIN_NO_CHANGE) != ESP_OK) {
		uart_driver_delete(BRIDGE_UART);
		return false;
	}
	uart_flush_input(BRIDGE_UART);
	return true;
}

static void bridge_serve_client(const int sock)
{
	static uint8_t buffer[BRIDGE_BUFFER_SIZE];

	while (true) {
		/* UART -> TCP, waiting at most 10ms so the other direction stays responsive */
		const int received = uart_read_bytes(BRIDGE_UART, buffer, sizeof(buffer), pdMS_TO_TICKS(10));
		if (received > 0 && !send_all(sock, buffer, (size_t)received))
			return;

		/* TCP -> UART, without blocking */
		fd_set fds;
		FD_ZERO(&fds);
		FD_SET(sock, &fds);
		struct timeval tv = {0};
		if (select(sock + 1, &fds, NULL, NULL, &tv) > 0) {
			const ssize_t length = recv(sock, buffer, sizeof(buffer), 0);
			if (length <= 0)
				return;
			xSemaphoreTake(bridge_lock, portMAX_DELAY);
			uart_write_bytes(BRIDGE_UART, buffer, (size_t)length);
			xSemaphoreGive(bridge_lock);
		}
	}
}

static void uart_bridge_task(void *const params)
{
	(void)params;

	const int listen_sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	if (listen_sock < 0) {
		ESP_LOGE(TAG, "Unable to create socket: errno %d", errno);
		vTaskDelete(NULL);
		return;
	}
	const int opt = 1;
	setsockopt(listen_sock, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
	struct sockaddr_in addr = {
		.sin_family = AF_INET,
		.sin_port = htons(CONFIG_BMP_UART_BRIDGE_PORT),
		.sin_addr.s_addr = htonl(INADDR_ANY),
	};
	if (bind(listen_sock, (struct sockaddr *)&addr, sizeof(addr)) != 0 || listen(listen_sock, 1) != 0) {
		ESP_LOGE(TAG, "Unable to listen on port %d: errno %d", CONFIG_BMP_UART_BRIDGE_PORT, errno);
		close(listen_sock);
		vTaskDelete(NULL);
		return;
	}
	ESP_LOGI(TAG, "UART%d (TX GPIO%d, RX GPIO%d, %d baud) on TCP port %d", BRIDGE_UART,
		CONFIG_BMP_UART_BRIDGE_TX_PIN, CONFIG_BMP_UART_BRIDGE_RX_PIN, (int)uart_bridge_baud(),
		CONFIG_BMP_UART_BRIDGE_PORT);

	while (true) {
		struct sockaddr_in remote;
		socklen_t remote_len = sizeof(remote);
		const int sock = accept(listen_sock, (struct sockaddr *)&remote, &remote_len);
		if (sock < 0) {
			ESP_LOGE(TAG, "Unable to accept connection: errno %d", errno);
			vTaskDelay(pdMS_TO_TICKS(100));
			continue;
		}

		const int keep_alive = 1;
		const int keep_idle = 5;
		const int keep_interval = 10;
		const int keep_count = 4;
		const int no_delay = 1;
		setsockopt(sock, SOL_SOCKET, SO_KEEPALIVE, &keep_alive, sizeof(int));
		setsockopt(sock, IPPROTO_TCP, TCP_KEEPIDLE, &keep_idle, sizeof(int));
		setsockopt(sock, IPPROTO_TCP, TCP_KEEPINTVL, &keep_interval, sizeof(int));
		setsockopt(sock, IPPROTO_TCP, TCP_KEEPCNT, &keep_count, sizeof(int));
		setsockopt(sock, IPPROTO_TCP, TCP_NODELAY, &no_delay, sizeof(int));

		char addr_str[16];
		inet_ntoa_r(remote.sin_addr, addr_str, sizeof(addr_str));

		xSemaphoreTake(bridge_lock, portMAX_DELAY);
		bridge_active = bridge_uart_open();
		xSemaphoreGive(bridge_lock);
		if (!bridge_active) {
			static const char busy[] = "UART is in use (SWO or uart_scan), try again when it is free\r\n";
			ESP_LOGW(TAG, "Refused %s, UART%d is in use", addr_str, BRIDGE_UART);
			send_all(sock, busy, sizeof(busy) - 1U);
			close(sock);
			continue;
		}

		ESP_LOGI(TAG, "Client %s connected", addr_str);
		bridge_serve_client(sock);
		ESP_LOGI(TAG, "Client %s disconnected", addr_str);
		close(sock);
		xSemaphoreTake(bridge_lock, portMAX_DELAY);
		bridge_active = false;
		uart_driver_delete(BRIDGE_UART);
		xSemaphoreGive(bridge_lock);
	}
}

void uart_bridge_start(void)
{
	bridge_lock = xSemaphoreCreateMutex();
	ESP_ERROR_CHECK(bridge_lock ? ESP_OK : ESP_ERR_NO_MEM);
	load_baud();
	xTaskCreate(uart_bridge_task, "uart_bridge", 4096, NULL, 10, NULL);
}

#else

void uart_bridge_start(void)
{
}

#endif /* CONFIG_BMP_UART_BRIDGE */
