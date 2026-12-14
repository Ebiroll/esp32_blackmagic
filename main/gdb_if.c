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
 * This file implements a transparent channel over which the GDB Remote
 * Serial Debugging protocol is implemented. On the ESP32 this is a TCP
 * server, by default on port 2345.
 */

#include "general.h"
#include "platform.h"
#include "gdb_if.h"
#include "exception.h"

#include "sdkconfig.h"
#include "esp_log.h"
#include "lwip/sockets.h"

#define GDB_TCP_PORT CONFIG_BMP_GDB_PORT

static const char *TAG = "gdb_if";

static int gdb_if_serv = -1;
static int gdb_if_conn = -1;

static char send_buffer[2048];
static size_t send_buffer_used = 0;

void set_gdb_socket(const int socket)
{
	gdb_if_conn = socket;
}

void set_gdb_listen(const int socket)
{
	gdb_if_serv = socket;
}

int gdb_if_init(void)
{
	const int sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	if (sock < 0) {
		ESP_LOGE(TAG, "Unable to create socket: errno %d", errno);
		return -1;
	}

	const int opt = 1;
	setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

	struct sockaddr_in addr = {
		.sin_family = AF_INET,
		.sin_port = htons(GDB_TCP_PORT),
		.sin_addr.s_addr = htonl(INADDR_ANY),
	};
	if (bind(sock, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
		ESP_LOGE(TAG, "Unable to bind socket: errno %d", errno);
		close(sock);
		return -1;
	}
	if (listen(sock, 1) != 0) {
		ESP_LOGE(TAG, "Unable to listen on socket: errno %d", errno);
		close(sock);
		return -1;
	}

	ESP_LOGI(TAG, "Listening on TCP port %d", GDB_TCP_PORT);
	gdb_if_serv = sock;
	return 0;
}

static void gdb_if_accept(void)
{
	while (gdb_if_conn < 0) {
		struct sockaddr_in remote;
		socklen_t remote_len = sizeof(remote);
		const int sock = accept(gdb_if_serv, (struct sockaddr *)&remote, &remote_len);
		if (sock < 0) {
			ESP_LOGE(TAG, "Unable to accept connection: errno %d", errno);
			platform_delay(100);
			continue;
		}

		/* Detect dead peers (e.g. WiFi dropped) and send small packets right away */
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
		ESP_LOGI(TAG, "Accepted GDB connection from %s", addr_str);
		gdb_if_conn = sock;
	}
}

static void gdb_if_disconnect(void)
{
	ESP_LOGI(TAG, "GDB connection closed");
	close(gdb_if_conn);
	gdb_if_conn = -1;
	send_buffer_used = 0;
}

char gdb_if_getchar(void)
{
	if (gdb_if_conn < 0)
		gdb_if_accept();

	char value = '\0';
	const ssize_t result = recv(gdb_if_conn, &value, 1, 0);
	if (result <= 0) {
		gdb_if_disconnect();
		/*
		 * Unwind to the main loop, which detaches from and frees the targets,
		 * so the next GDB connection starts from a clean state.
		 */
		raise_exception(EXCEPTION_ERROR, "Target lost in stub");
		/* Not reached. Return '+' in case we were waiting for an ACK */
		return '+';
	}
	return value;
}

char gdb_if_getchar_to(const uint32_t timeout)
{
	if (gdb_if_conn < 0)
		return -1;

	fd_set fds;
	FD_ZERO(&fds);
	FD_SET(gdb_if_conn, &fds);

	struct timeval tv = {
		.tv_sec = timeout / 1000U,
		.tv_usec = (timeout % 1000U) * 1000U,
	};

	if (select(gdb_if_conn + 1, &fds, NULL, NULL, &tv) > 0)
		return gdb_if_getchar();

	return -1;
}

void gdb_if_flush(const bool force)
{
	(void)force;
	if (gdb_if_conn < 0 || send_buffer_used == 0)
		return;

	size_t sent = 0;
	while (sent < send_buffer_used) {
		const ssize_t result = send(gdb_if_conn, send_buffer + sent, send_buffer_used - sent, 0);
		if (result <= 0) {
			gdb_if_disconnect();
			return;
		}
		sent += (size_t)result;
	}
	send_buffer_used = 0;
}

void gdb_if_putchar(const char c, const bool flush)
{
	if (gdb_if_conn < 0)
		return;

	send_buffer[send_buffer_used++] = c;
	if (flush || send_buffer_used == sizeof(send_buffer))
		gdb_if_flush(flush);
}
