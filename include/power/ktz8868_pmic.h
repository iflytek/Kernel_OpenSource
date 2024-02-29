/*
 * Copyright (C) 2015 Google, Inc
 * Written by Simon Glass <sjg@chromium.org>
 *
 * SPDX-License-Identifier:	GPL-2.0+
 */

#ifndef _PMIC_KTZ8868_H_
#define _PMIC_KTZ8868_H_

#include <asm/gpio.h>

#define KTZ8868_NUM_OF_REGS 22

struct  ktz8868_reg_table {
	char	*name;
	char	reg_ctl;
	char	reg_vol;
};

struct pmic_ktz8868 {
	struct pmic *pmic;
	int node;	/*device tree node*/
	struct udevice *power_supply;
	struct udevice *dev;
};

struct reg_sequence {
	uint reg;
	u8 def;
	u8 delay_ms;
};

enum {
	DEVICE_ID = 0x00,
	BACKLIGHT_ENABLE,
	BL_CFG1,
	BL_CFG2,
	BL_BRT_LSB,
	BL_BRT_MSB,
	BL_EN = 0x08,
	LCD_BIAS_CFG1,
	LCD_BIAS_CFG2,
	LCD_BIAS_CFG3,
	LCD_BOOST_CFG,
	OUTP_CFG,
	OUTN_CFG,
	FLAG,
	BL_OPTION1,
	BL_OPTION2,
	PWM2DIG_LSB,
	PWM2DIG_MSB,
	TURN_ON_OFF_RAMP,
	PWM_UP_DOWN_RAMP_AND_IFS,
};
#endif
