/*
 * Copyright (c) 2021 HPMicro
 * Copyright (C) 2026 1BitSquared <info@1bitsquared.com>
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * This file is derived from:
 * https://github.com/hpmicro/hpm_sdk/tree/main/samples/openocd_algo
 */

MEMORY { sram (rwx): ORIGIN = 0x00000000, LENGTH = 0x00010000 }

SECTIONS
{
	.text :
	{
		KEEP(*(.func_table))
		*(.text.*, .text)
		*(.rodata.*, .rodata)
		*(.data.*, .data)
		*(.sdata.*, .sdata)
		*(.bss.*, .bss)
		*(.sbss.*, .sbss)
	} > sram
}
