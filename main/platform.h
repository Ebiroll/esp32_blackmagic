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

/* ESP32 platform definitions for Black Magic Debug */

#ifndef PLATFORM_H
#define PLATFORM_H

#include "sdkconfig.h"
#include "timing.h"
#include "driver/gpio.h"
#include <freertos/FreeRTOS.h>

#define PLATFORM_IDENT "(ESP32) "

/* Custom monitor commands (uart_scan, uart_send) are in platform.c */
#define PLATFORM_HAS_CUSTOM_COMMANDS

/* "monitor wifi [SSID,password]" shows or changes the WiFi settings, see wifi.c */
#define PLATFORM_HAS_WIFI
const char *platform_wifi_state(int argc, const char **argv);

/* SWO is received with a UART (NRZ encoding), see swo_uart.c */
#define PLATFORM_HAS_SWO
#define SWO_ENCODING 2

/* Length of the serial_no string, see serialno.h */
#define DFU_SERIAL_LENGTH 13

#define SET_RUN_STATE(state)   ((void)(state))
#define SET_IDLE_STATE(state)  ((void)(state))
#define SET_ERROR_STATE(state) ((void)(state))

#ifndef ENABLE_DEBUG
#define ENABLE_DEBUG 1
#endif

/*
 * Pin assignment, set in menuconfig ("Black Magic Probe" -> "Debug pins")
 * https://docs.espressif.com/projects/esp-idf/en/latest/esp32c3/api-reference/peripherals/gpio.html
 *
 * The ESP32 has no GPIO ports (unlike the STM32), the *_PORT values are dummies
 * so the common bit-banging code can be used unchanged.
 */
#define TMS_PORT 0
#define TDI_PORT 0
#define TDO_PORT 0
#define TCK_PORT 0

#define TMS_PIN CONFIG_BMP_PIN_SWDIO
#define TDI_PIN CONFIG_BMP_PIN_TDI
#define TDO_PIN CONFIG_BMP_PIN_TDO
#define TCK_PIN CONFIG_BMP_PIN_SWCLK

#define SWDIO_PIN CONFIG_BMP_PIN_SWDIO
#define SWCLK_PIN CONFIG_BMP_PIN_SWCLK

#define SWDIO_PORT    0
#define SWCLK_PORT    0
#define SWDIO_IN_PORT SWDIO_PORT
#define SWDIO_IN_PIN  SWDIO_PIN

#define NRST_PORT 0
#define NRST_PIN  CONFIG_BMP_PIN_NRST

/* SWO input, also used by the stm32flash UART boot loader commands */
#define SWO_PIN CONFIG_BMP_PIN_SWO
/* The UART driver needs a TX pin as well */
#define SWO_DUMMY_TX_PIN CONFIG_BMP_PIN_SWO_DUMMY_TX

/* TCK and SWCLK share a pin. Hold each level for at least half a period. */
void platform_clock_wait(void);

#define gpio_set_val(port, pin, value) \
	do {                               \
		(void)(port);                  \
		gpio_set_level(pin, value);    \
		if ((pin) == SWCLK_PIN)        \
			platform_clock_wait();     \
	} while (0)

#define gpio_set(port, pin)   gpio_set_val(port, pin, 1)
#define gpio_clear(port, pin) gpio_set_val(port, pin, 0)
#define gpio_get(port, pin)   gpio_get_level(pin)

#define TMS_SET_MODE() \
	do {               \
	} while (0)

#define SWDIO_MODE_FLOAT()                                \
	do {                                                  \
		gpio_set_direction(SWDIO_PIN, GPIO_MODE_INPUT);   \
		gpio_set_pull_mode(SWDIO_PIN, GPIO_FLOATING);     \
	} while (0)

#define SWDIO_MODE_DRIVE()                                \
	do {                                                  \
		gpio_set_direction(SWDIO_PIN, GPIO_MODE_OUTPUT);  \
	} while (0)

/* Called by main.c to hand the accepted/listening GDB sockets to gdb_if.c */
void set_gdb_socket(int socket);
void set_gdb_listen(int socket);

#endif /* PLATFORM_H */
