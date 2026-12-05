// SPDX-License-Identifier: BSD-3-Clause
/*
 * This file is part of the Black Magic Debug project.
 *
 * Copyright (C) 2026 jiance.zhang
 * Copyright (C) 2026 1BitSquared <info@1bitsquared.com>
 * Written by jiance.zhang <zhangjiance@outlook.com>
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
 */

/*
 * This file implements support for Hpmicro devices, providing
 * memory maps and Flash programming routines.
 *
 * References:
 * https://github.com/hpmicro/hpm_sdk/tree/main/samples/openocd_algo
 * https://github.com/openocd-org/openocd/blob/master/src/flash/nor/hpm_xpi.c
 * https://github.com/hpmicro/hpm_sdk/tree/main/boards/openocd/boards
 * https://www.hpmicro.com/Public/Uploads/uploadfile/files/20251126/HPM5300DSV012.pdf
 * https://www.hpmicro.com/Public/Uploads/uploadfile/files/20251124/HPM5300UMV11.pdf
 * https://www.hpmicro.com/Public/Uploads/uploadfile/files/20251124/HPM67006400DSV27.pdf
 * https://www.hpmicro.com/Public/Uploads/uploadfile/files/20251124/HPM67006400UMV26.pdf
 * https://www.hpmicro.com/Public/Uploads/uploadfile/files/20251128/HPM6800DSV12.pdf
 * https://www.hpmicro.com/Public/Uploads/uploadfile/files/20251124/HPM6800UMV12.pdf
 * https://www.hpmicro.com/Public/Uploads/uploadfile/files/20251124/HPM6P00DSV14.pdf
 * https://www.hpmicro.com/Public/Uploads/uploadfile/files/20251124/HPM6P00UMV12.pdf
 */

#include "general.h"
#include "target.h"
#include "target_internal.h"
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include "riscv_debug.h"
#include "jep106.h"

#define ANDES_RV_GPR_RA  1U
#define ANDES_RV_GPR_SP  2U
#define ANDES_RV_GPR_A0  10U
#define ANDES_RV_GPR_A1  11U
#define ANDES_RV_GPR_A2  12U
#define ANDES_RV_GPR_A3  13U
#define ANDES_RV_GPR_A4  14U
#define ANDES_RV_GPR_DPC 32U

#define HPM_XPI0_FLASH_BASE 0x80000000U
#define HPM_XPI1_FLASH_BASE 0x90000000U
#define HPM_XPI_FLASH_SIZE  0x0fff0000U
#define HPM_XPI_PAGE_SIZE   0x00001000U
#define HPM_XPI_HDR_DEFAULT 0xfcf90001U

/*
 *   - option0:
 *       [31:28] Flash probe type
 *         0 - SFDP SDR / 1 - SFDP DDR
 *         2 - 1-4-4 Read (0xeb, 24-bit address) / 3 - 1-2-2 Read(0xbb, 24-bit address)
 *         4 - HyperFLASH 1.8V / 5 - HyperFLASH 3V
 *         6 - OctaBus DDR (SPI -> OPI DDR)
 *         8 - Xccela DDR (SPI -> OPI DDR)
 *         10 - EcoXiP DDR (SPI -> OPI DDR)
 *       [27:24] Command Pads after Power-on Reset
 *         0 - SPI / 1 - DPI / 2 - QPI / 3 - OPI
 *       [23:20] Command Pads after Configuring FLASH
 *         0 - SPI / 1 - DPI / 2 - QPI / 3 - OPI
 *       [19:16] Quad Enable Sequence (for the device support SFDP 1.0 only)
 *         0 - Not needed
 *         1 - QE bit is at bit6 in Status Register 1
 *         2 - QE bit is at bit1 in Status Register 2
 *         3 - QE bit is at bit7 in Status Register 2
 *         4 - QE bit is at bit1 in Status Register 2 and should be programmed by 0x31
 *       [15:8] Dummy cycles
 *         0 - Auto-probed / detected / default value
 *         Others - User specified value, for DDR read, the dummy cycles should be 2 * cycles on FLASH datasheet
 *       [7:4] Misc.
 *         0 - Not used
 *         1 - SPI mode
 *         2 - Internal loopback
 *         3 - External DQS
 *       [3:0] Frequency option
 *         1 - 30MHz / 2 - 50MHz / 3 - 66MHz / 4 - 80MHz / 5 - 100MHz / 6 - 120MHz / 7 - 133MHz / 8 - 166MHz
 */
#define HPM_XPI_OPT0_DEFAULT 0x00000007U

/*
 *   - option1:
 *       [31:20]  Reserved
 *       [19:16] IO voltage
 *         0 - 3V / 1 - 1.8V
 *       [15:12] Pin group
 *         0 - 1st group / 1 - 2nd group
 *       [11:8] Connection selection
 *         0 - CA_CS0 / 1 - CB_CS0 / 2 - CA_CS0 + CB_CS0 (Two FLASH connected to CA and CB respectively)
 *       [7:0] Drive Strength
 *         0 - Default value
 */
#define HPM_XPI_OPT1_DEFAULT 0x00000000U

#define HPM68XX_XPI_CTL_BASE  0xf3000000U
#define HPM68XX_SRAM_ILM_BASE 0x00000000U
#define HPM68XX_SRAM_ILM_SIZE (256U * 1024U)
#define HPM68XX_SRAM_DLM_BASE 0x00080000U
#define HPM68XX_SRAM_DLM_SIZE (256U * 1024U)
#define HPM68XX_AXI_SRAM_BASE 0x01200000U
#define HPM68XX_AXI_SRAM_SIZE (512U * 1024U)
#define HPM68XX_AHB_SRAM_BASE 0xf0400000U
#define HPM68XX_AHB_SRAM_SIZE (32U * 1024U)
#define HPM68XX_APB_SRAM_BASE 0xf4130000U
#define HPM68XX_APB_SRAM_SIZE (16U * 1024U)

#define HPM67XX_XPI_CTL_BASE  0xf3040000U
#define HPM67XX_SRAM_ILM_BASE 0x00000000U
#define HPM67XX_SRAM_ILM_SIZE (256U * 1024U)
#define HPM67XX_SRAM_DLM_BASE 0x00080000U
#define HPM67XX_SRAM_DLM_SIZE (256U * 1024U)
#define HPM67XX_AXI_SRAM_BASE 0x01080000U
#define HPM67XX_AXI_SRAM_SIZE (1024U * 1024U)
#define HPM67XX_AHB_SRAM_BASE 0xf0300000U
#define HPM67XX_AHB_SRAM_SIZE (32U * 1024U)
#define HPM67XX_APB_SRAM_BASE 0xf40f0000U
#define HPM67XX_APB_SRAM_SIZE (8U * 1024U)

#define HPM53XX_XPI_CTL_BASE  0xf3000000U
#define HPM53XX_XPI_HDR       (HPM_XPI_HDR_DEFAULT + 1U)
#define HPM53XX_XPI_OPT0      0x00000005U
#define HPM53XX_XPI_OPT1      0x00001000U
#define HPM53XX_SRAM_ILM_BASE 0x00000000U
#define HPM53XX_SRAM_ILM_SIZE (256U * 1024U)
#define HPM53XX_SRAM_DLM_BASE 0x00080000U
#define HPM53XX_SRAM_DLM_SIZE (256U * 1024U)
#define HPM53XX_AHB_SRAM_BASE 0xf0400000U
#define HPM53XX_AHB_SRAM_SIZE (32U * 1024U)

#define HPM6PXX_XPI_CTL_BASE  (0xf3000000U)
#define HPM6PXX_XPI_HDR       (HPM_XPI_HDR_DEFAULT + 1U)
#define HPM6PXX_XPI_OPT0      (0x00000005U)
#define HPM6PXX_XPI_OPT1      (0x00001000U)
#define HPM6PXX_SRAM_ILM_BASE (0x00000000U)
#define HPM6PXX_SRAM_ILM_SIZE (128U * 1024U)
#define HPM6PXX_SRAM_DLM_BASE (0x00040000U)
#define HPM6PXX_SRAM_DLM_SIZE (128U * 1024U)
#define HPM6PXX_AXI_SRAM_BASE (0x01200000U)
#define HPM6PXX_AXI_SRAM_SIZE (256U * 1024U)
#define HPM6PXX_AHB_SRAM_BASE (0xf0200000U)
#define HPM6PXX_AHB_SRAM_SIZE (32U * 1024U)

#define HPM_STUB_LOAD_ADDR   0x00000000U
#define HPM_STUB_STACK_ADDR  (HPM_STUB_LOAD_ADDR + 10240U)
#define HPM_STUB_BUFFER_ADDR (HPM_STUB_STACK_ADDR + 256U)

#define HPM_STUB_FLASH_INIT_ADDR       (HPM_STUB_LOAD_ADDR + 0x0U)
#define HPM_STUB_FLASH_ERASE_ADDR      (HPM_STUB_LOAD_ADDR + 0x4U)
#define HPM_STUB_FLASH_PROGRAM_ADDR    (HPM_STUB_LOAD_ADDR + 0x8U)
#define HPM_STUB_FLASH_ERASE_CHIP_ADDR (HPM_STUB_LOAD_ADDR + 0xcU)

#define HPM_ALGO_ERASE_TIMEOUT 100000U
#define HPM_ALGO_WRITE_TIMEOUT 10000U
#define HPM_ALGO_CMD_TIMEOUT   500U

#define HPM_ARCHID_ANDES_D45 0x80000045U
#define HPM_ARCHID_ANDES_D25 0x80000025U
#define HPM_IMPLID_HPM68XX   0x00000d00U
#define HPM_IMPLID_HPM67XX   0x00000330U
#define HPM_IMPLID_HPM53XX   0x00000410U
#define HPM_IMPLID_HPM6PXX   0x00001420U

typedef struct hpm_chip_id {
	uint32_t vendor;  /* mvendorid (converted) */
	uint32_t arch;    /* marchid */
	uint32_t impl;    /* mimpid */
	const char *name; /* Chip name */
} hpm_chip_id_s;

typedef struct hpm_priv {
	uint32_t header;
	uint32_t xpi_base;
	uint32_t flash_base;
	uint32_t flash_size;
	uint32_t sector_size;
	uint32_t opt0;
	uint32_t opt1;
} hpm_priv_s;

static const hpm_chip_id_s hpm_chip_table[] = {
	{JEP106_MANUFACTURER_ANDES, HPM_ARCHID_ANDES_D45, HPM_IMPLID_HPM68XX, "HPM68xx"},
	{JEP106_MANUFACTURER_ANDES, HPM_ARCHID_ANDES_D45, HPM_IMPLID_HPM67XX, "HPM67xx"},
	{JEP106_MANUFACTURER_ANDES, HPM_ARCHID_ANDES_D25, HPM_IMPLID_HPM53XX, "HPM53xx"},
	{JEP106_MANUFACTURER_ANDES, HPM_ARCHID_ANDES_D45, HPM_IMPLID_HPM6PXX, "HPM6Pxx"},
	{0, 0, 0, NULL},
};

static const hpm_priv_s hpm68xx_xpi_cfg = {
	.header = HPM_XPI_HDR_DEFAULT,
	.xpi_base = HPM68XX_XPI_CTL_BASE,
	.flash_base = HPM_XPI0_FLASH_BASE,
	.flash_size = HPM_XPI_FLASH_SIZE,
	.sector_size = HPM_XPI_PAGE_SIZE,
	.opt0 = HPM_XPI_OPT0_DEFAULT,
	.opt1 = HPM_XPI_OPT1_DEFAULT,
};

static const hpm_priv_s hpm67xx_xpi_cfg = {
	.header = HPM_XPI_HDR_DEFAULT,
	.xpi_base = HPM67XX_XPI_CTL_BASE,
	.flash_base = HPM_XPI0_FLASH_BASE,
	.flash_size = HPM_XPI_FLASH_SIZE,
	.sector_size = HPM_XPI_PAGE_SIZE,
	.opt0 = HPM_XPI_OPT0_DEFAULT,
	.opt1 = HPM_XPI_OPT1_DEFAULT,
};

static const hpm_priv_s hpm6pxx_xpi_cfg = {
	.header = HPM6PXX_XPI_HDR,
	.xpi_base = HPM6PXX_XPI_CTL_BASE,
	.flash_base = HPM_XPI0_FLASH_BASE,
	.flash_size = HPM_XPI_FLASH_SIZE,
	.sector_size = HPM_XPI_PAGE_SIZE,
	.opt0 = HPM6PXX_XPI_OPT0,
	.opt1 = HPM6PXX_XPI_OPT1,
};

static const hpm_priv_s hpm53xx_xpi_cfg = {
	.header = HPM53XX_XPI_HDR,
	.xpi_base = HPM53XX_XPI_CTL_BASE,
	.flash_base = HPM_XPI0_FLASH_BASE,
	.flash_size = HPM_XPI_FLASH_SIZE,
	.sector_size = HPM_XPI_PAGE_SIZE,
	.opt0 = HPM53XX_XPI_OPT0,
	.opt1 = HPM53XX_XPI_OPT1,
};

static const char *hpm_identify_chip(uint32_t vendor, uint32_t arch, uint32_t impl)
{
	if (vendor != JEP106_MANUFACTURER_ANDES)
		return NULL;
	for (size_t i = 0; hpm_chip_table[i].name != NULL; i++) {
		if (hpm_chip_table[i].arch == arch && hpm_chip_table[i].impl == impl)
			return hpm_chip_table[i].name;
	}
	return NULL;
}

static const uint16_t hpm_flash_algo[] = {
#include "flashstub/hpmicro.stub"
};

static bool hpm_run_stub(target_s *target, uint32_t start_addr, uint32_t stack_ptr, uint32_t a0, uint32_t a1,
	uint32_t a2, uint32_t a3, uint32_t a4, uint32_t timeout_ms);
static bool hpm_xpi_cmd_config(target_s *target, int argc, const char **argv);
static bool hpm_xpi_flash_prepare(target_flash_s *flash);
static bool hpm_xpi_flash_mass_erase(target_flash_s *flash, platform_timeout_s *print_progess);
static bool hpm_xpi_flash_erase(target_flash_s *flash, target_addr_t addr, size_t len);
static bool hpm_xpi_flash_write(target_flash_s *flash, target_addr_t dest, const void *src, size_t len);

const command_s hpm_xpi_cmd_list[] = {
	{"xpi_cfg", hpm_xpi_cmd_config, "<flash_base> <flash_size> <xpi_base> [opt0] [opt1]"},
	{NULL, NULL, NULL},
};

static void hpm_xpi_add_flash(target_s *const target, uint32_t addr, size_t length, size_t erasesize)
{
	target_flash_s *flash = calloc(1, sizeof(*flash));
	flash->start = addr;
	flash->length = length;
	flash->blocksize = erasesize;
	flash->mass_erase = hpm_xpi_flash_mass_erase;
	flash->prepare = hpm_xpi_flash_prepare;
	flash->erase = hpm_xpi_flash_erase;
	flash->write = hpm_xpi_flash_write;
	flash->erased = 0xff;
	target_add_flash(target, flash);
}

bool hpm_xpi_probe(target_s *const target)
{
	riscv_hart_s *hart = riscv_hart_struct(target);

	const char *chip_name = hpm_identify_chip(hart->vendorid, hart->archid, hart->implid);
	if (!chip_name)
		return false;

	target->driver = chip_name;

	const hpm_priv_s *default_priv = NULL;
	if (hart->archid == HPM_ARCHID_ANDES_D45) {
		switch (hart->implid) {
		case HPM_IMPLID_HPM68XX:
			default_priv = &hpm68xx_xpi_cfg;
			target_add_ram32(target, HPM68XX_SRAM_ILM_BASE, HPM68XX_SRAM_ILM_SIZE);
			target_add_ram32(target, HPM68XX_SRAM_DLM_BASE, HPM68XX_SRAM_DLM_SIZE);
			target_add_ram32(target, HPM68XX_AXI_SRAM_BASE, HPM68XX_AXI_SRAM_SIZE);
			target_add_ram32(target, HPM68XX_AHB_SRAM_BASE, HPM68XX_AHB_SRAM_SIZE);
			target_add_ram32(target, HPM68XX_APB_SRAM_BASE, HPM68XX_APB_SRAM_SIZE);
			break;
		case HPM_IMPLID_HPM67XX:
			default_priv = &hpm67xx_xpi_cfg;
			target_add_ram32(target, HPM67XX_SRAM_ILM_BASE, HPM67XX_SRAM_ILM_SIZE);
			target_add_ram32(target, HPM67XX_SRAM_DLM_BASE, HPM67XX_SRAM_DLM_SIZE);
			target_add_ram32(target, HPM67XX_AXI_SRAM_BASE, HPM67XX_AXI_SRAM_SIZE);
			target_add_ram32(target, HPM67XX_AHB_SRAM_BASE, HPM67XX_AHB_SRAM_SIZE);
			target_add_ram32(target, HPM67XX_APB_SRAM_BASE, HPM67XX_APB_SRAM_SIZE);
			break;
		case HPM_IMPLID_HPM6PXX:
			default_priv = &hpm6pxx_xpi_cfg;
			target_add_ram32(target, HPM6PXX_SRAM_ILM_BASE, HPM6PXX_SRAM_ILM_SIZE);
			target_add_ram32(target, HPM6PXX_SRAM_DLM_BASE, HPM6PXX_SRAM_DLM_SIZE);
			target_add_ram32(target, HPM6PXX_AXI_SRAM_BASE, HPM6PXX_AXI_SRAM_SIZE);
			target_add_ram32(target, HPM6PXX_AHB_SRAM_BASE, HPM6PXX_AHB_SRAM_SIZE);
			break;
		default:
			return false;
		}
	} else if (hart->archid == HPM_ARCHID_ANDES_D25) {
		switch (hart->implid) {
		case HPM_IMPLID_HPM53XX:
			default_priv = &hpm53xx_xpi_cfg;
			target_add_ram32(target, HPM53XX_SRAM_ILM_BASE, HPM53XX_SRAM_ILM_SIZE);
			target_add_ram32(target, HPM53XX_SRAM_DLM_BASE, HPM53XX_SRAM_DLM_SIZE);
			target_add_ram32(target, HPM53XX_AHB_SRAM_BASE, HPM53XX_AHB_SRAM_SIZE);
			break;
		default:
			return false;
		}
	} else {
		return false;
	}

	hpm_priv_s *const priv = malloc(sizeof(*priv));
	if (!priv)
		return false;
	*priv = *default_priv;
	target->target_storage = priv;

	hpm_xpi_add_flash(target, priv->flash_base, priv->flash_size, priv->sector_size);
	target_add_commands(target, hpm_xpi_cmd_list, target->driver);
	return true;
}

static bool hpm_run_stub(target_s *const target, const uint32_t start_addr, const uint32_t stack_ptr, const uint32_t a0,
	const uint32_t a1, const uint32_t a2, const uint32_t a3, const uint32_t a4, const uint32_t timeout_ms)
{
	target_reg_write(target, ANDES_RV_GPR_SP, &stack_ptr, sizeof(stack_ptr));
	target_reg_write(target, ANDES_RV_GPR_A0, &a0, sizeof(a0));
	target_reg_write(target, ANDES_RV_GPR_A1, &a1, sizeof(a1));
	target_reg_write(target, ANDES_RV_GPR_A2, &a2, sizeof(a2));
	target_reg_write(target, ANDES_RV_GPR_A3, &a3, sizeof(a3));
	target_reg_write(target, ANDES_RV_GPR_A4, &a4, sizeof(a4));
	target_reg_write(target, ANDES_RV_GPR_DPC, &start_addr, sizeof(start_addr));

	const uint32_t return_addr = start_addr + 2U;
	target_reg_write(target, ANDES_RV_GPR_RA, &return_addr, sizeof(return_addr));

	if (target_check_error(target))
		return false;

	target_halt_resume(target, false);
	platform_timeout_s timeout;
	platform_timeout_set(&timeout, timeout_ms);
	target_halt_reason_e reason = TARGET_HALT_RUNNING;

	while (reason == TARGET_HALT_RUNNING) {
		if (platform_timeout_is_expired(&timeout)) {
			DEBUG_WARN("Stub timeout\n");
			return false;
		}
		reason = target_halt_poll(target, NULL);
	}

	if (reason != TARGET_HALT_BREAKPOINT) {
		DEBUG_WARN("Stub failed: unexpected halt reason %d\n", reason);
		return false;
	}

	uint32_t result = 0U;
	target_reg_read(target, ANDES_RV_GPR_A0, &result, sizeof(result));

	return result == 0U;
}

static bool hpm_xpi_flash_prepare(target_flash_s *const flash)
{
	target_s *const target = flash->t;
	const hpm_priv_s *const priv = (const hpm_priv_s *)target->target_storage;

	if (target_mem32_write(target, HPM_STUB_LOAD_ADDR, hpm_flash_algo, sizeof(hpm_flash_algo)) != 0)
		return false;

	return hpm_run_stub(target, HPM_STUB_FLASH_INIT_ADDR, HPM_STUB_STACK_ADDR, priv->flash_base, priv->header,
		priv->opt0, priv->opt1, priv->xpi_base, HPM_ALGO_CMD_TIMEOUT);
}

static bool hpm_xpi_flash_mass_erase(target_flash_s *const flash, platform_timeout_s *print_progess)
{
	(void)print_progess;
	target_s *const target = flash->t;
	const hpm_priv_s *const priv = (const hpm_priv_s *)target->target_storage;
	return hpm_run_stub(target, HPM_STUB_FLASH_ERASE_CHIP_ADDR, HPM_STUB_STACK_ADDR, priv->flash_base, 0, 0, 0, 0,
		HPM_ALGO_ERASE_TIMEOUT);
}

static bool hpm_xpi_flash_erase(target_flash_s *const flash, target_addr_t addr, size_t len)
{
	target_s *const target = flash->t;
	const hpm_priv_s *const priv = (const hpm_priv_s *)target->target_storage;
	const uint32_t offset = addr - priv->flash_base;
	return hpm_run_stub(target, HPM_STUB_FLASH_ERASE_ADDR, HPM_STUB_STACK_ADDR, priv->flash_base, offset, len, 0, 0,
		HPM_ALGO_ERASE_TIMEOUT);
}

static bool hpm_xpi_flash_write(target_flash_s *const flash, target_addr_t dest, const void *src, size_t len)
{
	target_s *const target = flash->t;
	const hpm_priv_s *const priv = (const hpm_priv_s *)target->target_storage;
	const uint32_t offset = dest - priv->flash_base;
	target_mem32_write(target, HPM_STUB_BUFFER_ADDR, src, len);
	return hpm_run_stub(target, HPM_STUB_FLASH_PROGRAM_ADDR, HPM_STUB_STACK_ADDR, priv->flash_base, offset,
		HPM_STUB_BUFFER_ADDR, len, 0U, HPM_ALGO_WRITE_TIMEOUT);
}

/* External Flash Configuration
 *   https://github.com/openocd-org/openocd/blob/master/src/flash/nor/hpm_xpi.c
 *   https://github.com/hpmicro/hpm_sdk/tree/main/boards/openocd/boards
 */
static bool hpm_xpi_cmd_config(target_s *const target, int argc, const char **argv)
{
	if (argc < 4 || argc > 6) {
		DEBUG_ERROR("Invalid arguments\n");
		return false;
	}
	hpm_priv_s *const priv = (hpm_priv_s *)target->target_storage;
	if (!priv)
		return false;

	priv->flash_base = strtoul(argv[1], NULL, 0);
	priv->flash_size = strtoul(argv[2], NULL, 0);
	priv->xpi_base = strtoul(argv[3], NULL, 0);
	switch (argc) {
	case 4:
		priv->header = HPM_XPI_HDR_DEFAULT;
		priv->opt0 = HPM_XPI_OPT0_DEFAULT;
		priv->opt1 = HPM_XPI_OPT1_DEFAULT;
		break;
	case 5:
		priv->header = HPM_XPI_HDR_DEFAULT + 1U;
		priv->opt0 = strtoul(argv[4], NULL, 0);
		priv->opt1 = HPM_XPI_OPT1_DEFAULT;
		break;
	case 6:
		priv->header = HPM_XPI_HDR_DEFAULT + 1U;
		priv->opt0 = strtoul(argv[4], NULL, 0);
		priv->opt1 = strtoul(argv[5], NULL, 0);
		break;
	default:
		break;
	}
	if (target->flash == NULL)
		return false;
	target->flash->start = priv->flash_base;
	target->flash->length = priv->flash_size;
	return true;
}
