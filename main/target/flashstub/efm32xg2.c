/*
 * This file is part of the Black Magic Debug project.
 *
 * Copyright (C) 2015 Richard Meadows <richardeoin>
 * Copyright (C) 2022-2026 1BitSquared <info@1bitsquared.com>
 * Copyright (C) 2026 Paul Depping <pde@ssv-embedded.de>
 * Written by Paul Depping <pde@ssv-embedded.de>
 * Based on the EFM32 flash stub written by Richard Meadows <richardeoin>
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
#include <stdint.h>
#include "stub.h"

#define EFM32_ALIAS_SET_OFFSET 0x1000U

#define REG32(addr)     *((volatile uint32_t *)(addr)) // NOLINT(performance-no-int-to-ptr)
#define REG32_SET(addr) REG32((addr) + EFM32_ALIAS_SET_OFFSET)

#define EFM32_PERIPH_BASE  0x50000000U
#define EFM32_MSC_BASE     (EFM32_PERIPH_BASE + 0x30000U)
#define EFM32_MSC_WRITECMD (EFM32_MSC_BASE + 0x010U)
#define EFM32_MSC_ADDRB    (EFM32_MSC_BASE + 0x014U)
#define EFM32_MSC_WDATA    (EFM32_MSC_BASE + 0x018U)
#define EFM32_MSC_STATUS   (EFM32_MSC_BASE + 0x01cU)
#define EFM32_MSC_IF       (EFM32_MSC_BASE + 0x020U)

#define EFM32_MSC_WRITECMD_CLEARWDATA (1U << 12U)

#define EFM32_MSC_STATUS_BUSY       (1U << 0U)
#define EFM32_MSC_STATUS_LOCKED     (1U << 1U)
#define EFM32_MSC_STATUS_INVADDR    (1U << 2U)
#define EFM32_MSC_STATUS_WDATAREADY (1U << 3U)
#define EFM32_MSC_STATUS_WREADY     (1U << 27U)

#define EFM32_MSC_IF_WRITE (1U << 1U)

/*
 * The host unlocks the MSC and sets WRITECTRL.WREN (flash prepare) before running this stub,
 * and clears WREN and relocks afterwards (flash done), so the stub does neither.
 */
void __attribute__((naked)) efm32xg2_flash_write_stub(
	const uint32_t *const dest, const uint32_t *const src, const uint32_t words_to_write, const uint32_t unused)
{
	(void)unused;

	REG32_SET(EFM32_MSC_WRITECMD) = EFM32_MSC_WRITECMD_CLEARWDATA;
	REG32(EFM32_MSC_ADDRB) = (uintptr_t)dest;

	const uint32_t status = REG32(EFM32_MSC_STATUS);
	if (status & EFM32_MSC_STATUS_INVADDR || status & EFM32_MSC_STATUS_LOCKED) {
		stub_exit(0);
	}

	/* Wait for WREADY */
	while (!(REG32(EFM32_MSC_STATUS) & EFM32_MSC_STATUS_WREADY))
		continue;

	for (uint32_t i = 0; i < words_to_write; i++) {
		/* Wait for WDATAREADY */
		while (!(REG32(EFM32_MSC_STATUS) & EFM32_MSC_STATUS_WDATAREADY))
			continue;
		REG32(EFM32_MSC_WDATA) = src[i];
	}

	while (!(REG32(EFM32_MSC_IF) & EFM32_MSC_IF_WRITE))
		continue;
	stub_exit(1);
}
