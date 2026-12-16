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

/* ESP32 implementation of the Black Magic Debug platform interface */

#include "general.h"
#include "platform.h"
#include "gdb_packet.h"
#include "target_internal.h"
#include "serialno.h"

#include "driver/gpio.h"
#include "esp_mac.h"
#include "esp_cpu.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define GPIO_OUTPUT_PIN_SEL ((1ULL << SWCLK_PIN) | (1ULL << SWDIO_PIN))

/* The ESP32 GPIO clock writes handle timing instead of the TAP loop delay. */
uint32_t target_clk_divider = 0;
static uint32_t clock_half_cycles;

void platform_clock_wait(void)
{
	const uint32_t start = esp_cpu_get_cycle_count();
	while ((uint32_t)(esp_cpu_get_cycle_count() - start) < clock_half_cycles)
		continue;
}

char serial_no[DFU_SERIAL_LENGTH];

/* Implemented in stm32flash/ */
void scan_uart_boot_mode(void);
void send_to_uart(int argc, const char **argv);

static bool cmd_uart_scan(target_s *target, int argc, const char **argv);
static bool cmd_uart_send(target_s *target, int argc, const char **argv);

#if CONFIG_BMP_BOARD_WROVER_KIT && TDI_PIN == 12 && TDO_PIN == 15
#include "soc/gpio_reg.h"
#include "soc/soc.h"

static bool cmd_test_pins(target_s *target, int argc, const char **argv)
{
	(void)target;
	(void)argv;
	if (argc != 1) {
		gdb_out("Usage: monitor test_pins (disconnect target TDI and TDO first)\n");
		return false;
	}

	/* Read the output latch because GPIO12 normally has its input disabled. */
	const uint32_t saved = REG_READ(GPIO_OUT_REG);
	gdb_out("GPIO12 / ADBUS1: 20 pulses, GPIO15 / ADBUS2: 10 pulses over 2 seconds\n");
	gpio_set_level(TDO_PIN, 0);
	gpio_set_direction(TDO_PIN, GPIO_MODE_OUTPUT);
	for (unsigned phase = 0; phase < 40; ++phase) {
		gpio_set_level(TDI_PIN, !(phase & 1U));
		gpio_set_level(TDO_PIN, !(phase & 2U));
		platform_delay(50);
	}
	gpio_set_direction(TDO_PIN, GPIO_MODE_INPUT);
	gpio_set_level(TDO_PIN, (saved >> TDO_PIN) & 1U);
	gpio_set_level(TDI_PIN, (saved >> TDI_PIN) & 1U);
	gdb_out("Pin test complete. TDO restored to input.\n");
	return true;
}
#endif

const command_s platform_cmd_list[] = {
#if CONFIG_BMP_BOARD_WROVER_KIT && TDI_PIN == 12 && TDO_PIN == 15
	{"test_pins", cmd_test_pins, "Toggle GPIO12 and GPIO15 for 2 s. Disconnect target TDI and TDO first"},
#endif
	{"uart_scan", cmd_uart_scan, "STM32 scan of the UART boot loader on the SWO pin, target must be in boot mode"},
	{"uart_send", cmd_uart_send, "Send bytes on the SWO dummy TX pin"},
	{NULL, NULL, NULL},
};

static bool cmd_uart_scan(target_s *target, int argc, const char **argv)
{
	(void)target;
	(void)argc;
	(void)argv;
	scan_uart_boot_mode();
	return true;
}

static bool cmd_uart_send(target_s *target, int argc, const char **argv)
{
	(void)target;
	if (argc < 2) {
		gdb_out("usage: monitor uart_send <text>\n");
		return false;
	}
	send_to_uart(argc, argv);
	gdb_outf("Sending: %s\n", argv[1]);
	platform_delay(500);
	return true;
}

void read_serial_number(void)
{
	uint8_t mac[6] = {0};
	esp_read_mac(mac, ESP_MAC_WIFI_STA);
	snprintf(serial_no, sizeof(serial_no), "%02X%02X%02X%02X%02X%02X", mac[0], mac[1], mac[2], mac[3], mac[4],
		mac[5]);
}

static void pins_init(void)
{
	const gpio_config_t io_conf = {
		.intr_type = GPIO_INTR_DISABLE,
		.mode = GPIO_MODE_OUTPUT,
		.pin_bit_mask = GPIO_OUTPUT_PIN_SEL,
		.pull_down_en = GPIO_PULLDOWN_DISABLE,
		.pull_up_en = GPIO_PULLUP_DISABLE,
	};
	gpio_config(&io_conf);

	/* JTAG: TDI is driven by us, TDO comes from the target (TMS/TCK are the SWD pins) */
	const gpio_config_t tdi_conf = {
		.intr_type = GPIO_INTR_DISABLE,
		.mode = GPIO_MODE_OUTPUT,
		.pin_bit_mask = 1ULL << TDI_PIN,
	};
	gpio_config(&tdi_conf);
	const gpio_config_t tdo_conf = {
		.intr_type = GPIO_INTR_DISABLE,
		.mode = GPIO_MODE_INPUT,
		.pin_bit_mask = 1ULL << TDO_PIN,
		.pull_up_en = GPIO_PULLUP_ENABLE,
	};
	gpio_config(&tdo_conf);
}

void platform_init(void)
{
#if CONFIG_BMP_BOARD_WROVER_KIT
	platform_max_frequency_set(100000U);
#endif
	read_serial_number();
	pins_init();
}

void platform_nrst_set_val(bool assert)
{
	/* nRST is not wired up on the ESP32 boards yet */
	(void)assert;
}

bool platform_nrst_get_val(void)
{
	return gpio_get(NRST_PORT, NRST_PIN) ? false : true;
}

const char *platform_target_voltage(void)
{
	return "Unknown";
}

uint32_t platform_target_voltage_sense(void)
{
	return 0;
}

uint32_t platform_time_ms(void)
{
	return (uint32_t)(esp_timer_get_time() / 1000);
}

void platform_delay(uint32_t ms)
{
	vTaskDelay(pdMS_TO_TICKS(ms));
}

int platform_hwversion(void)
{
	return 0;
}

void platform_target_clk_output_enable(bool enable)
{
	(void)enable;
}

void platform_max_frequency_set(const uint32_t frequency)
{
	/* Leave the current limit unchanged for zero (including invalid input).
	 * Bound very slow requests to keep a scan responsive. */
	if (!frequency)
		return;
	const uint32_t hz = frequency < 10000U ? 10000U : frequency;
	const uint32_t half_cpu = CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ * 500000U;
	clock_half_cycles = 1U + (half_cpu - 1U) / hz;
}

uint32_t platform_max_frequency_get(void)
{
	if (!clock_half_cycles)
		return FREQ_FIXED;
	return CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ * 500000U / clock_half_cycles;
}

/* There is no SPI Flash programming interface on this probe */
bool platform_spi_init(const spi_bus_e bus)
{
	(void)bus;
	return false;
}

bool platform_spi_deinit(const spi_bus_e bus)
{
	(void)bus;
	return false;
}

bool platform_spi_chip_select(const uint8_t device_select)
{
	(void)device_select;
	return false;
}

uint8_t platform_spi_xfer(const spi_bus_e bus, const uint8_t value)
{
	(void)bus;
	return value;
}

/* Semihosting/RTT output to the probe's stdout, goes to the ESP32 console */
void debug_serial_send_stdout(const uint8_t *const data, const size_t len)
{
	fwrite(data, 1, len, stdout);
	fflush(stdout);
}
