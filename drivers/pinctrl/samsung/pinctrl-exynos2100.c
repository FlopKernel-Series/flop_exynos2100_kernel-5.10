// SPDX-License-Identifier: GPL-2.0+
//
// Exynos2100 specific support for Samsung pinctrl/gpiolib driver
// with eint support.
//
// Copyright (c) 2012 Samsung Electronics Co., Ltd.
//		http://www.samsung.com
// Copyright (c) 2012 Linaro Ltd
//		http://www.linaro.org
// Copyright (c) 2017 Krzysztof Kozlowski <krzk@kernel.org>
//
// This file contains the Exynos2100 specific information required by the
// the Samsung pinctrl/gpiolib driver. It also includes the implementation of
// external gpio and wakeup interrupt support.

#include <linux/module.h>
#include <linux/slab.h>
#include <linux/soc/samsung/exynos-regs-pmu.h>

#include "pinctrl-samsung.h"
#include "pinctrl-exynos.h"

#define EXYNOS9_PIN_BANK_EINTN(types, pins, reg, id)	\
	{						\
		.type		= &types,		\
		.pctl_offset	= reg,			\
		.nr_pins	= pins,			\
		.eint_type	= EINT_TYPE_NONE,	\
		.name		= id			\
	}

#define EXYNOS9_PIN_BANK_EINTG(types, pins, reg, id, offs, fltcon_offs)	\
	{						\
		.type		= &types,		\
		.pctl_offset	= reg,			\
		.nr_pins	= pins,			\
		.eint_type	= EINT_TYPE_GPIO,	\
		.eint_offset	= offs,			\
		.fltcon_offset	= fltcon_offs,		\
		.name		= id			\
	}

#define EXYNOS9_PIN_BANK_EINTW(types, pins, reg, id, offs, fltcon_offs)	\
	{						\
		.type		= &types,		\
		.pctl_offset	= reg,			\
		.nr_pins	= pins,			\
		.eint_type	= EINT_TYPE_WKUP,	\
		.eint_offset	= offs,			\
		.fltcon_offset	= fltcon_offs,		\
		.name		= id			\
	}

#define EXYNOS_CMGP_PIN_BANK_EINTW(types, pins, reg, id, offs, fltcon_offs, sysreg_offs, sysreg_bit)   \
	{                                               \
		.type           = &types,               \
		.pctl_offset    = reg,                  \
		.nr_pins        = pins,                 \
		.eint_type      = EINT_TYPE_WKUP,       \
		.eint_offset    = offs,                 \
		.fltcon_offset  = fltcon_offs,          \
		.sysreg_cmgp_offs = sysreg_offs,        \
		.sysreg_cmgp_bit = sysreg_bit,          \
		.name           = id                    \
	}

/*
 * Bank type for non-alive type. Bit fields:
 * CON: 4, DAT: 1, PUD: 4, DRV: 4, CONPDN: 2, PUDPDN: 4
 */
static struct samsung_pin_bank_type bank_type_off  = {
	.fld_width = { 4, 1, 4, 4, 2, 4, },
	.reg_offset = { 0x00, 0x04, 0x08, 0x0c, 0x10, 0x14, },
};

/*
 * Bank type for alive type. Bit fields:
 * CON: 4, DAT: 1, PUD: 4, DRV: 4
 */
static struct samsung_pin_bank_type bank_type_alive = {
	.fld_width = { 4, 1, 4, 4, },
	.reg_offset = { 0x00, 0x04, 0x08, 0x0c, },
};

/* pin banks of exynos2100 pin-controller (GPIO_ALIVE=0x15850000) */
static struct samsung_pin_bank_data exynos2100_pin_alive[] = {
	EXYNOS9_PIN_BANK_EINTN(bank_type_alive, 4, 0x0,  "gpq0"),
	EXYNOS9_PIN_BANK_EINTN(bank_type_alive, 3, 0x20, "gpq1"),
	EXYNOS9_PIN_BANK_EINTN(bank_type_alive, 2, 0x40, "gpq2"),
	EXYNOS9_PIN_BANK_EINTG(bank_type_alive, 4, 0x60, "gpb5", 0x00, 0x00),
};

/* pin banks of exynos2100 pin-controller (GPIO_CMGP=0x14e30000) */
static struct samsung_pin_bank_data exynos2100_pin_cmgp[] = {
	EXYNOS_CMGP_PIN_BANK_EINTW(bank_type_alive, 2, 0x0,   "gpm0",  0x00, 0x00, 0x288, 0),
	EXYNOS_CMGP_PIN_BANK_EINTW(bank_type_alive, 2, 0x20,  "gpm1",  0x04, 0x04, 0x288, 2),
	EXYNOS_CMGP_PIN_BANK_EINTW(bank_type_alive, 2, 0x40,  "gpm2",  0x08, 0x08, 0x288, 4),
	EXYNOS_CMGP_PIN_BANK_EINTW(bank_type_alive, 2, 0x60,  "gpm3",  0x0c, 0x0c, 0x288, 6),
	EXYNOS_CMGP_PIN_BANK_EINTW(bank_type_alive, 2, 0x80,  "gpm4",  0x10, 0x10, 0x288, 8),
	EXYNOS_CMGP_PIN_BANK_EINTW(bank_type_alive, 2, 0xa0,  "gpm5",  0x14, 0x14, 0x288, 10),
	EXYNOS_CMGP_PIN_BANK_EINTW(bank_type_alive, 2, 0xc0,  "gpm6",  0x18, 0x18, 0x288, 12),
	EXYNOS_CMGP_PIN_BANK_EINTW(bank_type_alive, 2, 0xe0,  "gpm7",  0x1c, 0x1c, 0x288, 14),
	EXYNOS_CMGP_PIN_BANK_EINTW(bank_type_alive, 1, 0x100, "gpm8",  0x20, 0x20, 0x288, 16),
	EXYNOS_CMGP_PIN_BANK_EINTW(bank_type_alive, 1, 0x120, "gpm9",  0x24, 0x24, 0x288, 17),
	EXYNOS_CMGP_PIN_BANK_EINTW(bank_type_alive, 1, 0x140, "gpm10", 0x28, 0x28, 0x288, 18),
	EXYNOS_CMGP_PIN_BANK_EINTW(bank_type_alive, 1, 0x160, "gpm11", 0x2c, 0x2c, 0x288, 19),
	EXYNOS_CMGP_PIN_BANK_EINTW(bank_type_alive, 1, 0x180, "gpm12", 0x30, 0x30, 0x288, 20),
	EXYNOS_CMGP_PIN_BANK_EINTW(bank_type_alive, 1, 0x1a0, "gpm13", 0x34, 0x34, 0x288, 21),
	EXYNOS_CMGP_PIN_BANK_EINTW(bank_type_alive, 1, 0x1c0, "gpm14", 0x38, 0x38, 0x288, 22),
	EXYNOS_CMGP_PIN_BANK_EINTW(bank_type_alive, 1, 0x1e0, "gpm15", 0x3c, 0x3c, 0x288, 23),
	EXYNOS_CMGP_PIN_BANK_EINTW(bank_type_alive, 1, 0x200, "gpm16", 0x40, 0x40, 0x288, 24),
	EXYNOS_CMGP_PIN_BANK_EINTW(bank_type_alive, 1, 0x220, "gpm17", 0x44, 0x44, 0x288, 25),
	EXYNOS_CMGP_PIN_BANK_EINTW(bank_type_alive, 1, 0x240, "gpm18", 0x48, 0x48, 0x288, 26),
	EXYNOS_CMGP_PIN_BANK_EINTW(bank_type_alive, 1, 0x260, "gpm19", 0x4c, 0x4c, 0x288, 27),
	EXYNOS_CMGP_PIN_BANK_EINTW(bank_type_alive, 1, 0x280, "gpm20", 0x50, 0x50, 0x288, 28),
	EXYNOS_CMGP_PIN_BANK_EINTW(bank_type_alive, 1, 0x2a0, "gpm21", 0x54, 0x54, 0x288, 29),
	EXYNOS_CMGP_PIN_BANK_EINTW(bank_type_alive, 1, 0x2c0, "gpm22", 0x58, 0x58, 0x288, 30),
	EXYNOS_CMGP_PIN_BANK_EINTW(bank_type_alive, 1, 0x2e0, "gpm23", 0x5c, 0x5c, 0x288, 31),
	EXYNOS_CMGP_PIN_BANK_EINTW(bank_type_alive, 1, 0x300, "gpm24", 0x60, 0x60, 0x2B8, 0),
	EXYNOS_CMGP_PIN_BANK_EINTW(bank_type_alive, 1, 0x320, "gpm25", 0x64, 0x64, 0x2B8, 1),
};

/* pin banks of exynos2100 pin-controller (GPIO_CMGPEINT=0x14ec0000) */
static struct samsung_pin_bank_data exynos2100_pin_cmgpeint[] = {
	EXYNOS9_PIN_BANK_EINTW(bank_type_alive, 8, 0x0,  "gpa0", 0x00, 0x00),
	EXYNOS9_PIN_BANK_EINTW(bank_type_alive, 8, 0x20, "gpa1", 0x04, 0x08),
	EXYNOS9_PIN_BANK_EINTW(bank_type_alive, 8, 0x40, "gpa2", 0x08, 0x10),
	EXYNOS9_PIN_BANK_EINTW(bank_type_alive, 8, 0x60, "gpa3", 0x0c, 0x18),
	EXYNOS9_PIN_BANK_EINTW(bank_type_alive, 2, 0x80, "gpa4", 0x10, 0x20),
};

/* pin banks of exynos2100 pin-controller (GPIO_HSI1=0x11040000) */
static struct samsung_pin_bank_data exynos2100_pin_hsi1[] = {
	EXYNOS9_PIN_BANK_EINTG(bank_type_off, 4, 0x0, "gpf0", 0x00, 0x00),
#ifndef CONFIG_SOC_EXYNOS2100_EVT0
	EXYNOS9_PIN_BANK_EINTG(bank_type_off, 6, 0x20, "gpf1", 0x04, 0x04),
	EXYNOS9_PIN_BANK_EINTG(bank_type_off, 3, 0x40, "gpf2", 0x08, 0x0c),
#endif
};

#ifdef CONFIG_SOC_EXYNOS2100_EVT0
/* pin banks of exynos2100 pin-controller (GPIO_HSI2=0x13040000) */
static struct samsung_pin_bank_data exynos2100_pin_hsi2[] = {
	EXYNOS9_PIN_BANK_EINTG(bank_type_off, 6, 0x0,  "gpf1", 0x00, 0x00),
	EXYNOS9_PIN_BANK_EINTG(bank_type_off, 3, 0x20, "gpf2", 0x04, 0x08),
};
#endif

/* pin banks of exynos2100 pin-controller (GPIO_PERIC0=0x10430000) */
static struct samsung_pin_bank_data exynos2100_pin_peric0[] = {
	EXYNOS9_PIN_BANK_EINTG(bank_type_off, 4, 0x0,   "gpp0",  0x00, 0x00),
	EXYNOS9_PIN_BANK_EINTG(bank_type_off, 4, 0x20,  "gpp1",  0x04, 0x04),
	EXYNOS9_PIN_BANK_EINTG(bank_type_off, 4, 0x40,  "gpp2",  0x08, 0x08),
	EXYNOS9_PIN_BANK_EINTG(bank_type_off, 4, 0x60,  "gpp3",  0x0c, 0x0c),
	EXYNOS9_PIN_BANK_EINTG(bank_type_off, 4, 0x80,  "gpp4",  0x10, 0x10),
	EXYNOS9_PIN_BANK_EINTG(bank_type_off, 4, 0xa0,  "gpp5",  0x14, 0x14),
	EXYNOS9_PIN_BANK_EINTG(bank_type_off, 4, 0xc0,  "gpp13", 0x18, 0x18),
	EXYNOS9_PIN_BANK_EINTG(bank_type_off, 4, 0xe0,  "gpp14", 0x1c, 0x1c),
	EXYNOS9_PIN_BANK_EINTG(bank_type_off, 4, 0x100, "gpp15", 0x20, 0x20),
	EXYNOS9_PIN_BANK_EINTG(bank_type_off, 6, 0x120, "gpg0",  0x24, 0x24),
};

#ifdef CONFIG_SOC_EXYNOS2100_EVT0
/* pin banks of exynos2100 pin-controller (GPIO_PERIC1=0x10730000) */
static struct samsung_pin_bank_data exynos2100_pin_peric1[] = {
	EXYNOS9_PIN_BANK_EINTG(bank_type_off, 4, 0x0,   "gpp9",  0x00, 0x00),
	EXYNOS9_PIN_BANK_EINTG(bank_type_off, 4, 0x20,  "gpp10", 0x04, 0x04),
	EXYNOS9_PIN_BANK_EINTG(bank_type_off, 4, 0x40,  "gpp11", 0x08, 0x08),
	EXYNOS9_PIN_BANK_EINTG(bank_type_off, 4, 0x60,  "gpp12", 0x0c, 0x0c),
	EXYNOS9_PIN_BANK_EINTG(bank_type_off, 4, 0x80,  "gpp16", 0x10, 0x10),
	EXYNOS9_PIN_BANK_EINTG(bank_type_off, 4, 0xa0,  "gpp17", 0x14, 0x14),
	EXYNOS9_PIN_BANK_EINTG(bank_type_off, 4, 0xc0,  "gpp18", 0x18, 0x18),
	EXYNOS9_PIN_BANK_EINTG(bank_type_off, 6, 0xe0,  "gpg1",  0x1c, 0x1c),
	EXYNOS9_PIN_BANK_EINTG(bank_type_off, 4, 0x100, "gpg2",  0x20, 0x24),
	EXYNOS9_PIN_BANK_EINTG(bank_type_off, 4, 0x120, "gpb0",  0x24, 0x28),
	EXYNOS9_PIN_BANK_EINTG(bank_type_off, 4, 0x140, "gpb1",  0x28, 0x2c),
	EXYNOS9_PIN_BANK_EINTG(bank_type_off, 4, 0x160, "gpb2",  0x2c, 0x30),
	EXYNOS9_PIN_BANK_EINTG(bank_type_off, 4, 0x180, "gpb3",  0x30, 0x34),
	EXYNOS9_PIN_BANK_EINTG(bank_type_off, 4, 0x1a0, "gpb4",  0x34, 0x38),
};

/* pin banks of exynos2100 pin-controller (GPIO_PERIC2=0x11d30000) */
static struct samsung_pin_bank_data exynos2100_pin_peric2[] = {
	EXYNOS9_PIN_BANK_EINTG(bank_type_off, 4, 0x0,  "gpp6", 0x00, 0x00),
	EXYNOS9_PIN_BANK_EINTG(bank_type_off, 4, 0x20, "gpp7", 0x04, 0x04),
	EXYNOS9_PIN_BANK_EINTG(bank_type_off, 4, 0x40, "gpp8", 0x08, 0x08),
};
#else
/* pin banks of exynos2100 pin-controller (GPIO_PERIC1=0x10730000) */
static struct samsung_pin_bank_data exynos2100_pin_peric1[] = {
	EXYNOS9_PIN_BANK_EINTG(bank_type_off, 4, 0x0,   "gpb3",  0x00, 0x00),
	EXYNOS9_PIN_BANK_EINTG(bank_type_off, 4, 0x20,  "gpb4",  0x04, 0x04),
	EXYNOS9_PIN_BANK_EINTG(bank_type_off, 4, 0x40,  "gpp11", 0x08, 0x08),
	EXYNOS9_PIN_BANK_EINTG(bank_type_off, 4, 0x60,  "gpp12", 0x0c, 0x0c),
	EXYNOS9_PIN_BANK_EINTG(bank_type_off, 4, 0x80,  "gpp16", 0x10, 0x10),
	EXYNOS9_PIN_BANK_EINTG(bank_type_off, 4, 0xa0,  "gpp17", 0x14, 0x14),
	EXYNOS9_PIN_BANK_EINTG(bank_type_off, 4, 0xc0,  "gpp18", 0x18, 0x18),
	EXYNOS9_PIN_BANK_EINTG(bank_type_off, 6, 0xe0,  "gpg1",  0x1c, 0x1c),
	EXYNOS9_PIN_BANK_EINTG(bank_type_off, 4, 0x100, "gpg2",  0x20, 0x24),
	EXYNOS9_PIN_BANK_EINTG(bank_type_off, 4, 0x120, "gpb0",  0x24, 0x28),
	EXYNOS9_PIN_BANK_EINTG(bank_type_off, 4, 0x140, "gpb1",  0x28, 0x2c),
	EXYNOS9_PIN_BANK_EINTG(bank_type_off, 4, 0x160, "gpb2",  0x2c, 0x30),
};

/* pin banks of exynos2100 pin-controller (GPIO_PERIC2=0x11d30000) */
static struct samsung_pin_bank_data exynos2100_pin_peric2[] = {
	EXYNOS9_PIN_BANK_EINTG(bank_type_off, 4, 0x0,  "gpp6",  0x00, 0x00),
	EXYNOS9_PIN_BANK_EINTG(bank_type_off, 4, 0x20, "gpp7",  0x04, 0x04),
	EXYNOS9_PIN_BANK_EINTG(bank_type_off, 4, 0x40, "gpp8",  0x08, 0x08),
	EXYNOS9_PIN_BANK_EINTG(bank_type_off, 4, 0x60, "gpp9",  0x0c, 0x0c),
	EXYNOS9_PIN_BANK_EINTG(bank_type_off, 4, 0x80, "gpp10", 0x10, 0x10),
};
#endif

/* pin banks of exynos2100 pin-controller (GPIO_VTS=0x15580000) */
static struct samsung_pin_bank_data exynos2100_pin_vts[] = {
	EXYNOS9_PIN_BANK_EINTG(bank_type_off, 7, 0x0, "gpv0", 0x00, 0x00),
};

static const struct samsung_pin_ctrl exynos2100_pin_ctrl[] __initconst = {
	{
		/* pin-controller instance 0 ALIVE data */
		.pin_banks	= exynos2100_pin_alive,
		.nr_banks	= ARRAY_SIZE(exynos2100_pin_alive),
		.eint_gpio_init = exynos_eint_gpio_init,
		.suspend	= exynos_pinctrl_suspend,
		.resume		= exynos_pinctrl_resume,
	}, {
		/* pin-controller instance 1 CMGP data */
		.pin_banks	= exynos2100_pin_cmgp,
		.nr_banks	= ARRAY_SIZE(exynos2100_pin_cmgp),
		.eint_gpio_init = exynos_eint_gpio_init,
		.eint_wkup_init = exynos_eint_wkup_init,
		.suspend	= exynos_pinctrl_suspend,
		.resume		= exynos_pinctrl_resume,
	}, {
		/* pin-controller instance 2 GPIO_CMGPEINT data */
		.pin_banks	= exynos2100_pin_cmgpeint,
		.nr_banks	= ARRAY_SIZE(exynos2100_pin_cmgpeint),
		.eint_gpio_init = exynos_eint_gpio_init,
		.eint_wkup_init = exynos_eint_wkup_init,
		.suspend	= exynos_pinctrl_suspend,
		.resume		= exynos_pinctrl_resume,
	}, {
		/* pin-controller instance 3 HSI1 data */
		.pin_banks	= exynos2100_pin_hsi1,
		.nr_banks	= ARRAY_SIZE(exynos2100_pin_hsi1),
		.eint_gpio_init = exynos_eint_gpio_init,
		.suspend	= exynos_pinctrl_suspend,
		.resume		= exynos_pinctrl_resume,
	}, {
#ifdef CONFIG_SOC_EXYNOS2100_EVT0
		/* pin-controller instance 4 HSI2 data */
		.pin_banks	= exynos2100_pin_hsi2,
		.nr_banks	= ARRAY_SIZE(exynos2100_pin_hsi2),
		.eint_gpio_init = exynos_eint_gpio_init,
		.suspend	= exynos_pinctrl_suspend,
		.resume		= exynos_pinctrl_resume,
	}, {
#endif
		/* pin-controller instance 5 PERIC0 data */
		.pin_banks	= exynos2100_pin_peric0,
		.nr_banks	= ARRAY_SIZE(exynos2100_pin_peric0),
		.eint_gpio_init = exynos_eint_gpio_init,
		.suspend	= exynos_pinctrl_suspend,
		.resume		= exynos_pinctrl_resume,
	}, {
		/* pin-controller instance 6 PERIC1 data */
		.pin_banks	= exynos2100_pin_peric1,
		.nr_banks	= ARRAY_SIZE(exynos2100_pin_peric1),
		.eint_gpio_init = exynos_eint_gpio_init,
		.suspend	= exynos_pinctrl_suspend,
		.resume		= exynos_pinctrl_resume,
	}, {
		/* pin-controller instance 7 PERIC2 data */
		.pin_banks	= exynos2100_pin_peric2,
		.nr_banks	= ARRAY_SIZE(exynos2100_pin_peric2),
		.eint_gpio_init = exynos_eint_gpio_init,
		.suspend	= exynos_pinctrl_suspend,
		.resume		= exynos_pinctrl_resume,
	}, {
		/* For this block, pinctrl will not care for interrupt and S2R */
		/* pin-controller instance 8 VTS data */
		.pin_banks	= exynos2100_pin_vts,
		.nr_banks	= ARRAY_SIZE(exynos2100_pin_vts),
	},
};

const struct samsung_pinctrl_of_match_data exynos2100_of_data __initconst = {
	.ctrl		= exynos2100_pin_ctrl,
	.num_ctrl	= ARRAY_SIZE(exynos2100_pin_ctrl),
};
