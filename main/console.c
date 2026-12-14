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

/* Line input from the ESP32's own serial console (UART or USB-Serial-JTAG) */

#include "console.h"

#include <stdio.h>
#include "sdkconfig.h"
#include "freertos/FreeRTOS.h"

#if CONFIG_ESP_CONSOLE_UART
#include "driver/uart.h"
#include "driver/uart_vfs.h"
#elif CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#endif

static bool last_was_cr = false;

static bool console_init(void)
{
#if CONFIG_ESP_CONSOLE_UART
	if (!uart_is_driver_installed(CONFIG_ESP_CONSOLE_UART_NUM)) {
		if (uart_driver_install(CONFIG_ESP_CONSOLE_UART_NUM, 256, 0, 0, NULL, 0) != ESP_OK)
			return false;
		/* Let stdout go through the driver too, so output and input don't fight over the FIFO */
		uart_vfs_dev_use_driver(CONFIG_ESP_CONSOLE_UART_NUM);
	}
	return true;
#elif CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG
	if (!usb_serial_jtag_is_driver_installed()) {
		usb_serial_jtag_driver_config_t config = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
		if (usb_serial_jtag_driver_install(&config) != ESP_OK)
			return false;
		usb_serial_jtag_vfs_use_driver();
	}
	return true;
#else
	return false;
#endif
}

static int console_getchar(const TickType_t timeout)
{
	uint8_t c = 0;
#if CONFIG_ESP_CONSOLE_UART
	if (uart_read_bytes(CONFIG_ESP_CONSOLE_UART_NUM, &c, 1, timeout) == 1)
		return c;
#elif CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG
	if (usb_serial_jtag_read_bytes(&c, 1, timeout) == 1)
		return c;
#else
	(void)timeout;
#endif
	return -1;
}

bool console_available(void)
{
	return console_init();
}

bool console_read_line(char *const buf, const size_t len, const uint32_t timeout_ms, const bool hide)
{
	if (!len || !console_init())
		return false;

	const TickType_t timeout = timeout_ms ? pdMS_TO_TICKS(timeout_ms) : portMAX_DELAY;
	size_t used = 0;
	buf[0] = '\0';

	while (true) {
		const int c = console_getchar(timeout);
		if (c < 0)
			return false; /* Nobody typed anything for timeout_ms */

		/* A terminal sends CR, LF or CR LF for enter; the LF of a CR LF pair is not a second line */
		const bool was_cr = last_was_cr;
		last_was_cr = c == '\r';
		if (c == '\n' && was_cr)
			continue;
		if (c == '\r' || c == '\n') {
			buf[used] = '\0';
			printf("\n");
			fflush(stdout);
			return true;
		}
		if (c == '\b' || c == 0x7f) {
			if (used) {
				--used;
				printf("\b \b");
				fflush(stdout);
			}
			continue;
		}
		if (c < ' ' || used + 1U >= len)
			continue;

		buf[used++] = (char)c;
		buf[used] = '\0';
		putchar(hide ? '*' : c);
		fflush(stdout);
	}
}
