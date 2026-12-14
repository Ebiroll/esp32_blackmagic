// SPDX-License-Identifier: BSD-3-Clause
/*
 * This file is part of the Black Magic Debug project.
 *
 * Copyright (c) 2021 HPMicro
 * Copyright (C) 2026 jiance.zhang
 * Copyright (C) 2026 1BitSquared <info@1bitsquared.com>
 * Modified by jiance.zhang <zhangjiance@outlook.com>
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are met:
 *
 * 1. Redistributions of source code must retain the above copyright notice, this
 *    list of conditions and the following disclaimer.
 *
 * 2. Redistributions in binary form must reproduce the above copyright notice,
 *    this list of conditions and the following disclaimer in the documentation
 *    and/or other materials provided with the distribution.
 *
 * 3. Neither the name of the copyright holder nor the names of its
 *    contributors may be used to endorse or promote products derived from
 *    this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
 * DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE
 * FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
 * DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
 * SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
 * CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY,
 * OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 *
 * This file references implementation details from:
 * https://github.com/hpmicro/hpm_sdk/tree/main/samples/openocd_algo
 */

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

/*
 * Build Note:
 *   CC=${CC:-riscv-none-elf-gcc}
 *   OBJCOPY=${OBJCOPY:-riscv-none-elf-objcopy}
 *   COMMON_FLAGS="-march=rv32imac_zicsr_zifencei -mabi=ilp32 -nostartfiles -nodefaultlibs -nostdlib -ffreestanding -Os"
 *   $CC $COMMON_FLAGS -c hpmicro.c -o hpmicro.c.o
 *   $CC $COMMON_FLAGS -T hpmicro.ld hpmicro.c.o -o hpmicro_stub.elf
 *   $OBJCOPY -Obinary -j .text hpmicro_stub.elf hpmicro_stub.bin
 *   hexdump -v -e '/2 "0x%04X, "' hpmicro_stub.bin > hpmicro.stub
 */

#define HPM_CSR_MCACHE_CTL         0x7c1U
#define HPM_MCACHE_CTL_DC_EN_SHIFT 1U
#define HPM_MCACHE_CTL_DC_EN_MASK  (1U << HPM_MCACHE_CTL_DC_EN_SHIFT)

#define XPI_USE_PORT_B_MASK 0x100U

#define HPM_XPI_CS_1_CFG0_OFFSET 0x60U

/* ROM API table address - fixed for HPMicro chips */
#define ROM_API_TABLE_ROOT ((const boot_api_tbl_s *)0x2001ff00U)
#define ROMAPI_SUPPORTS_HYBRIDXPI()                               \
	(ROM_API_TABLE_ROOT->xpi_nor_dri_if->version >= 0x56010300 && \
		ROM_API_TABLE_ROOT->xpi_nor_dri_if->enable_hybrid_xpi != NULL)

#define XPI_CFG_OPT_HEADER_TAG_SHIFT          16U
#define XPI_CFG_OPT_HEADER_TAG_MASK           0xffffU
#define XPI_CFG_OPT_HEADER_OPTION_WORDS_SHIFT 8U
#define XPI_CFG_OPT_HEADER_OPTION_WORDS_MASK  0xfU

#define XPI_CFG_OPT_OPTION1_CONNECTION_SEL_SHIFT 8U
#define XPI_CFG_OPT_OPTION1_CONNECTION_SEL_MASK  0xfU

#define XPI_NOR_CONNECTION_SEL_CHNB_CS0 1U

typedef struct xpi_nor_opt {
	uint32_t header;
	uint32_t option0;
	uint32_t option1;
	uint32_t reserved[13];
} xpi_nor_opt_s;

typedef struct xpi_dev_info {
	uint32_t size_in_kbytes;
	uint32_t sector_size_kbytes;
	uint32_t block_size_kbytes;
	uint32_t page_size;
	uint32_t clk_freq_for_non_read_cmd;
	uint32_t reserved[11];
} xpi_dev_info_s;

typedef struct xpi_nor_cfg {
	xpi_dev_info_s device_info;
	uint32_t reserved[128];
} xpi_nor_cfg_s;

typedef struct xpi {
	volatile uint32_t reserved[HPM_XPI_CS_1_CFG0_OFFSET / sizeof(uint32_t)];
	volatile uint32_t cs1_cfg0;
	volatile uint32_t cs1_cfg1;
} xpi_s;

typedef enum xpi_ch {
	xpi_channel_a1 = 0,
	xpi_channel_b1 = 1,
} xpi_ch_e;

/*
 * Reference:
 * https://github.com/hpmicro/hpm_sdk/blob/main/drivers/inc/hpm_romapi_xpi_nor_def.h
 */
typedef struct xpi_nor_if {
	uint32_t version;
	uintptr_t rsv0[5];
	int32_t (*erase)(xpi_s *base, xpi_ch_e ch, const xpi_nor_cfg_s *cfg, uint32_t addr, uint32_t len);
	int32_t (*erase_chip)(xpi_s *base, xpi_ch_e ch, const xpi_nor_cfg_s *cfg);
	uintptr_t rsv1;
	int32_t (*erase_block)(xpi_s *base, xpi_ch_e ch, const xpi_nor_cfg_s *cfg, uint32_t addr);
	int32_t (*program)(
		xpi_s *base, xpi_ch_e ch, const xpi_nor_cfg_s *cfg, const uint32_t *src, uint32_t addr, uint32_t len);
	uintptr_t rsv2[8];
	int32_t (*auto_config)(xpi_s *base, xpi_nor_cfg_s *cfg, xpi_nor_opt_s *opt);
	int32_t (*get_property)(xpi_s *base, xpi_nor_cfg_s *cfg, uint32_t prop, uint32_t *val);
	uintptr_t rsv3[7];
	void (*enable_hybrid_xpi)(xpi_s *base);
	void (*disable_hybrid_xpi)(xpi_s *base);
} xpi_nor_if_s;

/*
 * Reference:
 * https://github.com/hpmicro/hpm_sdk/blob/main/soc/HPM5300/HPM5361/hpm_romapi.h
 */
typedef struct boot_api_tbl {
	uint32_t version;
	uintptr_t rsv0[4];
	const xpi_nor_if_s *xpi_nor_dri_if;
	uintptr_t rsv1[2];
} boot_api_tbl_s;

/*
 * Function table entry point
 * This creates the jump table at the start of the stub code
 */
__asm__(".section .func_table, \"ax\"\n"
		".global _init\n"
		"_init:\n"
		"\tjal flash_init\n"
		"\tebreak\n"
		"\tjal flash_erase\n"
		"\tebreak\n"
		"\tjal flash_program\n"
		"\tebreak\n"
		"\tjal flash_erase_chip\n"
		"\tebreak\n");

xpi_nor_cfg_s nor_config;
bool xpi_inited = false;
uint32_t ch = xpi_channel_a1;
xpi_s *xpi_base;

static inline int32_t rom_xpi_nor_erase_chip(xpi_s *base, xpi_ch_e ch, const xpi_nor_cfg_s *cfg)
{
	return ROM_API_TABLE_ROOT->xpi_nor_dri_if->erase_chip(base, ch, cfg);
}

static inline void l1c_dcache_disable(void)
{
	__asm__ volatile("csrci %0, %1" : : "i"(HPM_CSR_MCACHE_CTL), "i"(HPM_MCACHE_CTL_DC_EN_MASK));
}

static inline void hpm_memzero(void *const ptr, const size_t len)
{
	uint8_t *const data = (uint8_t *)ptr;
	for (size_t i = 0; i < len; ++i)
		data[i] = 0;
}

static inline uint32_t hpm_flash_addr(const uint32_t flash_base, uint32_t address)
{
	if (ROMAPI_SUPPORTS_HYBRIDXPI())
		address += flash_base;
	return address;
}

void refresh_device_size(xpi_s *base, xpi_nor_opt_s *option)
{
	bool enable_channelb = false;
	const uint32_t option_words =
		(option->header >> XPI_CFG_OPT_HEADER_OPTION_WORDS_SHIFT) & XPI_CFG_OPT_HEADER_OPTION_WORDS_MASK;
	if (option_words > 1) {
		const uint32_t connection_sel =
			(option->option1 >> XPI_CFG_OPT_OPTION1_CONNECTION_SEL_SHIFT) & XPI_CFG_OPT_OPTION1_CONNECTION_SEL_MASK;
		enable_channelb = connection_sel == XPI_NOR_CONNECTION_SEL_CHNB_CS0;
	}
	if (enable_channelb) {
		base->cs1_cfg0 = 0;
		base->cs1_cfg1 = 0;
	}
}

__attribute__((used)) uint32_t flash_init(
	uint32_t flash_base, uint32_t header, uint32_t opt0, uint32_t opt1, uint32_t xpi_base_addr)
{
	xpi_nor_opt_s cfg_option;
	int32_t stat = 0;
	(void)flash_base;

	/* NOLINTNEXTLINE(performance-no-int-to-ptr): xpi_base_addr is a hardware register address from caller ABI. */
	xpi_base = (xpi_s *)(uintptr_t)xpi_base_addr;
	if (xpi_inited)
		return stat;

	l1c_dcache_disable();
	hpm_memzero(&cfg_option, sizeof(cfg_option));
	hpm_memzero(&nor_config, sizeof(nor_config));

	cfg_option.header = header;
	cfg_option.option0 = opt0;
	cfg_option.option1 = opt1;

	if (opt1 & XPI_USE_PORT_B_MASK)
		ch = xpi_channel_b1;
	else
		ch = xpi_channel_a1;

	stat = ROM_API_TABLE_ROOT->xpi_nor_dri_if->auto_config(xpi_base, &nor_config, &cfg_option);
	if (stat)
		return stat;

	if (ROMAPI_SUPPORTS_HYBRIDXPI())
		ROM_API_TABLE_ROOT->xpi_nor_dri_if->enable_hybrid_xpi(xpi_base);

	refresh_device_size(xpi_base, &cfg_option);

	nor_config.device_info.clk_freq_for_non_read_cmd = 0;
	if (!xpi_inited)
		xpi_inited = true;
	return stat;
}

__attribute__((used)) uint32_t flash_erase(uint32_t flash_base, uint32_t address, uint32_t size)
{
	int32_t stat = 0;
	uint32_t left = size;
	uint32_t start = hpm_flash_addr(flash_base, address);
	const uint32_t block_size = nor_config.device_info.block_size_kbytes * 1024U;
	if (left >= block_size) {
		const uint32_t align = block_size - (start % block_size);
		if (align != block_size) {
			stat = ROM_API_TABLE_ROOT->xpi_nor_dri_if->erase(xpi_base, ch, &nor_config, start, align);
			if (stat != 0)
				return stat;
			left -= align;
			start += align;
		}

		size_t offset = 0U;
		for (; offset < left; offset += block_size) {
			if (left - offset < block_size)
				break;
			stat = ROM_API_TABLE_ROOT->xpi_nor_dri_if->erase_block(xpi_base, ch, &nor_config, start + offset);
			if (stat != 0)
				break;
		}
		left -= offset;
		start += offset;
	}

	if (stat == 0 && left != 0U)
		stat = ROM_API_TABLE_ROOT->xpi_nor_dri_if->erase(xpi_base, ch, &nor_config, start, left);
	return stat;
}

__attribute__((used)) uint32_t flash_program(uint32_t flash_base, uint32_t address, uint32_t *buf, uint32_t size)
{
	address = hpm_flash_addr(flash_base, address);
	return ROM_API_TABLE_ROOT->xpi_nor_dri_if->program(xpi_base, ch, &nor_config, buf, address, size);
}

__attribute__((used)) uint32_t flash_erase_chip(uint32_t flash_base)
{
	(void)flash_base;

	return rom_xpi_nor_erase_chip(xpi_base, ch, &nor_config);
}
