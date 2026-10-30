/*
 * Copyright (C) 2015 Google, Inc
 * Copyright (C) 2024-2026 Anhui Yunshu Zhihui Technology Co., Ltd.
 * Written by Simon Glass <sjg@chromium.org>
 *
 * SPDX-License-Identifier:	GPL-2.0+
 */

#include <common.h>
#include <dm.h>
#include <errno.h>
#include <fdtdec.h>
#include <linux/libfdt.h>
#include <power/regulator.h>
#include <power/ktz8868_pmic.h>
#include <power/pmic.h>

struct ktz8868_pmic_priv {
	struct udevice *power_supply;
};

struct reg_sequence ktz8868_reg_default[] = {
	{ LCD_BOOST_CFG,		0x32 },
	{ OUTP_CFG,			0x28 },
	{ OUTN_CFG,			0x28 },
	{ LCD_BIAS_CFG1,		0x99 },
	{ BL_CFG1,			0xbb },
	{ BL_CFG2,			0x8d },
	{ BL_EN,			0x3f },
	{ BL_OPTION2,			0x77 },
	{ PWM_UP_DOWN_RAMP_AND_IFS,	0x58 },
	{ BACKLIGHT_ENABLE,		0x01 },
};

static const struct pmic_child_info pmic_children_info[] = {
	{ .prefix = "outp", .driver = "ktz8868_reg"},
	{ .prefix = "outn", .driver = "ktz8868_reg"},
	{},
};

static int ktz8868_reg_count(struct udevice *dev)
{
	return KTZ8868_NUM_OF_REGS;
}

static int ktz8868_write(struct udevice *dev, uint reg, const uint8_t *buff,
			  int len)
{
	if (dm_i2c_write(dev, reg, buff, len)) {
		printf("write error to device: %p register: %#x!\n", dev, reg);

		return -EIO;
	}

	return 0;
}

static int ktz8868_read(struct udevice *dev, uint reg, uint8_t *buff, int len)
{
	if (dm_i2c_read(dev, reg, buff, len)) {
		printf("read error from device: %p register: %#x!\n", dev, reg);

		return -EIO;
	}

	return 0;
}

static int ktz8868_bind(struct udevice *dev)
{
	int children;

	children = pmic_bind_children(dev, dev->node, pmic_children_info);
	if (!children)
		printk("%s: %s - no child found\n", __func__, dev->name);

	/* Always return success for this device */
	return 0;
}

static int ktz8868_pmic_probe(struct udevice *dev)
{
	struct ktz8868_pmic_priv *priv = dev_get_priv(dev);
	int ret;
	u8 val, i;

	ret = uclass_get_device_by_phandle(UCLASS_REGULATOR, dev,
					   "power-supply", &priv->power_supply);
	if (ret && ret != -ENOENT) {
		printf("%s: Cannot get power supply: %d\n", __func__, ret);
		return ret;
	}

	if (priv->power_supply)
		regulator_set_enable(priv->power_supply, 1);

	mdelay(10);

	ktz8868_read(dev, 0x00, &val, 1);
	printf("%s:vesion:0x%x\n", dev->name, val);

	for (i = 0; i < ARRAY_SIZE(ktz8868_reg_default); i++) {
		ktz8868_write(dev, ktz8868_reg_default[i].reg,
			       &ktz8868_reg_default[i].def, 1);

		mdelay(ktz8868_reg_default[i].delay_ms);
		ktz8868_read(dev, ktz8868_reg_default[i].reg, &val, 1);
		//printf("%s:reg:0x%x, 0x%x\n", dev->name,
		//       ktz8868_reg_default[i].reg, val);
	}

	return 0;
}

static struct dm_pmic_ops ktz8868_ops = {
	.reg_count = ktz8868_reg_count,
	.read = ktz8868_read,
	.write = ktz8868_write,
};

static const struct udevice_id ktz8868_ids[] = {
	{ .compatible = "ktz8868" },
	{ }
};

U_BOOT_DRIVER(pmic_ktz8868) = {
	.name = "ktz8868_pmic",
	.id = UCLASS_PMIC,
	.of_match = ktz8868_ids,
	.bind = ktz8868_bind,
	.probe = ktz8868_pmic_probe,
	.priv_auto_alloc_size = sizeof(struct ktz8868_pmic_priv),
	.ops = &ktz8868_ops,
};
