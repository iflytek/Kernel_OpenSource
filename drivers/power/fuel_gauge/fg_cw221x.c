/*
 * (C) Copyright 2008-2015 Fuzhou Rockchip Electronics Co., Ltd
 *
 * SPDX-License-Identifier:	GPL-2.0+
 */
#include <common.h>
#include <asm/gpio.h>
#include <dm.h>
#include <dm/device.h>
#include <errno.h>
#include <fdtdec.h>
#include <i2c.h>
#include <linux/usb/phy-rockchip-usb2.h>
#include <malloc.h>
#include <power/battery.h>
#include <power/fuel_gauge.h>
#include <power/pmic.h>
#include "fg_regs.h"

DECLARE_GLOBAL_DATA_PTR;

#define COMPAT_ROCKCHIP_CW221X "cw221x"

#define REG_CHIP_ID		0x00
#define REG_VCELL_H		0x02
#define REG_VCELL_L		0x03
#define REG_SOC_INT		0x04
#define REG_SOC_DECIMAL		0x05
#define REG_TEMP		0x06
#define REG_MODE_CONFIG		0x08
#define REG_GPIO_CONFIG		0x0A
#define REG_SOC_ALERT		0x0B
#define REG_TEMP_MAX		0x0C
#define REG_TEMP_MIN		0x0D
#define REG_CURRENT_H		0x0E
#define REG_CURRENT_L		0x0F
#define REG_T_HOST_H		0xA0
#define REG_T_HOST_L		0xA1
#define REG_USER_CONF		0xA2
#define REG_CYCLE_H		0xA4
#define REG_CYCLE_L		0xA5
#define REG_SOH			0xA6
#define REG_IC_STATE		0xA7
#define REG_FW_VERSION		0xAB
#define REG_BAT_PROFILE		0x10

#define CONFIG_MODE_RESTART	0x30
#define CONFIG_MODE_ACTIVE	0x00
#define CONFIG_MODE_SLEEP	0xF0
#define CONFIG_UPDATE_FLG	0x80
#define IC_VCHIP_ID		0xA0
#define IC_READY_MARK		0x0C

#define GPIO_ENABLE_MIN_TEMP	0
#define GPIO_ENABLE_MAX_TEMP	0
#define GPIO_ENABLE_SOC_CHANGE		0
#define GPIO_SOC_IRQ_VALUE		0x0 /* 0x7F */
#define DEFINED_MAX_TEMP		45
#define DEFINED_MIN_TEMP		0

#define CWFG_NAME			"cw221X"
#define SIZE_OF_PROFILE			80

/* mhom rsense * 1000 for convenience calculation */
#define USER_RSENSE			1500

#define queue_delayed_work_time		5000
#define queue_start_work_time		50

#define CW_SLEEP_20MS			20
#define CW_SLEEP_10MS			10
#define CW_UI_FULL			100
#define COMPLEMENT_CODE_U16		0x8000
#define CW_SLEEP_100MS			100
#define CW_SLEEP_200MS			200
#define CW_SLEEP_COUNTS			50
#define CW_TRUE				1
#define CW_RETRY_COUNT			3
#define CW_VOL_UNIT			1000
#define CW_LOW_VOLTAGE_REF		2500
#define CW_LOW_VOLTAGE			3000
#define CW_LOW_VOLTAGE_STEP		10

#define CW221X_NOT_ACTIVE		1
#define CW221X_PROFILE_NOT_READY	2
#define CW221X_PROFILE_NEED_UPDATE	3

#define CW2215_MARK			0x80
#define CW2217_MARK			0x40
#define CW2218_MARK			0x00

static unsigned char config_profile_info[SIZE_OF_PROFILE] = {
	0x5A, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xA0, 0xB2,
	0xC2, 0xCA, 0xC2, 0xBD, 0x9C, 0x5C, 0x38, 0xFF, 0xFF, 0xC4,
	0x86, 0x74, 0x60, 0x55, 0x4F, 0x4D, 0x4B, 0x80, 0xC0, 0xDB,
	0xCD, 0xD0, 0xCE, 0xD2, 0xD3, 0xD2, 0xD0, 0xCE, 0xC3, 0xD5,
	0xB9, 0xC9, 0xC5, 0xA3, 0x92, 0x8A, 0x80, 0x72, 0x63, 0x62,
	0x74, 0x90, 0xA6, 0x7E, 0x5F, 0x48, 0x80, 0x00, 0xAB, 0x10,
	0x00, 0xA1, 0xFB, 0x00, 0x00, 0x00, 0x64, 0x1E, 0xB1, 0x04,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x4D,
};

enum charger_type {
	CHARGER_TYPE_NO = 0,
	CHARGER_TYPE_USB,
	CHARGER_TYPE_AC,
	CHARGER_TYPE_DC,
	CHARGER_TYPE_UNDEF,
};

struct cw221x_info {
	struct udevice *dev;
	int capacity;
	unsigned char *cw_bat_config_info;
	int divider_res1;
	int divider_res2;
	int hw_id_check;
	struct gpio_desc hw_id0;
	struct gpio_desc hw_id1;
	int support_dc_adp;
	struct gpio_desc dc_det_gpio;
	int dc_det_flag;
	bool dual_cell;

	u8 *bat_profile;
	int chip_id;
	int voltage;
	int ic_soc_h;
	int ic_soc_l;
	int ui_soc;
	int temp;
	long cw_current;
	int cycle;
	int soh;
	int fw_version;
};

static u8 cw221x_read(struct cw221x_info *cw221x, u8 reg)
{
	u8 val;
	int ret;

	ret = dm_i2c_read(cw221x->dev, reg, &val, 1);
	if (ret) {
		debug("write error to device: %p register: %#x!",
		      cw221x->dev, reg);
		return ret;
	}

	return val;
}
#if 0
static int cw221x_write(struct cw221x_info *cw221x, u8 reg, u8 val)
{
	int ret;

	ret = dm_i2c_write(cw221x->dev, reg, &val, 1);
	if (ret) {
		debug("write error to device: %p register: %#x!",
		      cw221x->dev, reg);
		return ret;
	}

	return 0;
}
#endif
static u16 cw221x_read_half_word(struct cw221x_info *cw221x, int reg)
{
	u8 vall, valh;
	u16 val;

	valh = cw221x_read(cw221x, reg);
	vall = cw221x_read(cw221x, reg + 1);
	val = ((u16)valh << 8) | vall;

	return val;
}

static int cw221x_parse_config_info(struct cw221x_info *cw221x)
{
	int i, len, size;
	const u8 *info;
	struct udevice *dev = cw221x->dev;

	if (!dev_read_prop(dev, "cellwise,battery-profile", &len))
		return -EINVAL;

	size = sizeof(*cw221x->cw_bat_config_info) * len;
	cw221x->cw_bat_config_info = calloc(size, 1);
	if (!cw221x->cw_bat_config_info) {
		debug("calloc cw_bat_config_info fail\n");
		return -EINVAL;
	}

	info = dev_read_u8_array_ptr(dev, "cellwise,battery-profile", len);
	if (!info) {
		debug("fdtdec_get battery profile fail\n");
		return -EINVAL;
	}
	for (i = 0; i < len; i++) {
		cw221x->cw_bat_config_info[i] = info[i];
		debug("%#x ", cw221x->cw_bat_config_info[i]);
		if ((i+1) % 8 == 0)
			debug("\n");
	}

	return 0;
}

static int cw221x_ofdata_to_platdata(struct udevice *dev)
{
	struct cw221x_info *cw221x = dev_get_priv(dev);

	cw221x->dev = dev;
	cw221x_parse_config_info(cw221x);

	return 0;
}

static int cw221x_get_vol(struct cw221x_info *cw221x)
{
	u16 value16, value16_1, value16_2;
	int voltage;

	value16 = cw221x_read_half_word(cw221x, REG_VCELL_H);
	mdelay(10);

	value16_1 = cw221x_read_half_word(cw221x, REG_VCELL_H);
	mdelay(10);

	if (value16 != value16_1) {
		value16_2 = cw221x_read_half_word(cw221x, REG_VCELL_H);
		if (value16_2 < 0)
			return -1;
		voltage = value16_2 * 5 / 16;
		printf("the cw221x voltage=%d\n", voltage);

		return voltage;
	}

	voltage = value16 * 5 / 16;
	printf("line: %d cw221x voltage=%d\n", __LINE__, voltage);

	return voltage;
}

static int cw221x_dwc_otg_check_dpdm(void)
{
#if defined(CONFIG_PHY_ROCKCHIP_INNO_USB2) && !defined(CONFIG_SPL_BUILD)
	return rockchip_chg_get_type();
#else
	debug("rockchip_chg_get_type() is not implement\n");
	return CHARGER_TYPE_NO;
#endif
}

static int cw221x_get_usb_state(struct cw221x_info *cw221x)
{
	int charger_type;

	switch (cw221x_dwc_otg_check_dpdm()) {
	case 0:
		charger_type = CHARGER_TYPE_NO;
		break;
	case 1:
	case 3:
		charger_type = CHARGER_TYPE_USB;
		break;
	case 2:
		charger_type = CHARGER_TYPE_AC;
		break;
	default:
		charger_type = CHARGER_TYPE_NO;
		break;
	}

	return charger_type;
}

static bool cw221x_check_charge(struct cw221x_info *cw221x)
{
	if (cw221x_get_usb_state(cw221x) != CHARGER_TYPE_NO)
		return true;

	return false;
}

static int cw221x_get_soc(struct cw221x_info *cw221x)
{
	int cap, i = 0;

	while (i < 10) {
		cap = cw221x_read(cw221x, REG_SOH);
		if ((cap < 0) || (cap > 100))
			cap = cw221x->capacity;
		i++;
		if (cap)
			break;
	}
	cw221x->capacity = cap;
	printf("soc: %d\n", cap);
	return cw221x->capacity;
}

static int cw221x_update_get_soc(struct udevice *dev)
{
	struct cw221x_info *cw221x = dev_get_priv(dev);

	return cw221x_get_soc(cw221x);
}

static int cw221x_update_get_voltage(struct udevice *dev)
{
	struct cw221x_info *cw221x = dev_get_priv(dev);

	return cw221x_get_vol(cw221x);
}

static int cw221x_update_get_current(struct udevice *dev)
{
	return 0;
}

static bool cw221x_update_get_chrg_online(struct udevice *dev)
{
	struct cw221x_info *cw221x = dev_get_priv(dev);

	return cw221x_check_charge(cw221x);
}

static int cw221x_capability(struct udevice *dev)
{
	return FG_CAP_FUEL_GAUGE;
}

static struct dm_fuel_gauge_ops cw221x_fg_ops = {
	.capability = cw221x_capability,
	.get_soc = cw221x_update_get_soc,
	.get_voltage = cw221x_update_get_voltage,
	.get_current = cw221x_update_get_current,
	.get_chrg_online = cw221x_update_get_chrg_online,
};

static int cw221x_fg_cfg(struct cw221x_info *cw221x)
{
	return 0;

	cw221x->cw_bat_config_info = config_profile_info;
	return 0;
}

static int cw221x_fg_probe(struct udevice *dev)
{
	struct cw221x_info *cw221x = dev_get_priv(dev);

	cw221x->dev = dev;
	cw221x_fg_cfg(cw221x);
	printf("xxxxxxxxxxxxxxxxxxxxxxxxxxxcw221x_fg_probexxxxxxxxxxxxxxxxxxxxxxxx\n");
	printf("vol: %d, soc: %d\n",
	      cw221x_get_vol(cw221x), cw221x_get_soc(cw221x));

	return 0;
}

static const struct udevice_id cw221x_ids[] = {
	{ .compatible = "cellwise,cw221X" },
	{ }
};

U_BOOT_DRIVER(cw221x_fg) = {
	.name = "cw221x_fg",
	.id = UCLASS_FG,
	.of_match = cw221x_ids,
	.probe = cw221x_fg_probe,
	.ofdata_to_platdata = cw221x_ofdata_to_platdata,
	.ops = &cw221x_fg_ops,
	.priv_auto_alloc_size = sizeof(struct cw221x_info),
};
