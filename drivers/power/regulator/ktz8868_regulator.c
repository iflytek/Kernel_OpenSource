/*
 * Copyright (C) 2015 Google, Inc
 * Written by Simon Glass <sjg@chromium.org>
 *
 * Based on Rockchip's drivers/power/pmic/pmic_ktz8868.c:
 * Copyright (C) 2012 rockchips
 * zyw <zyw@rock-chips.com>
 *
 * SPDX-License-Identifier:	GPL-2.0+
 */

#include <common.h>
#include <dm.h>
#include <errno.h>
#include <power/ktz8868_pmic.h>
#include <power/pmic.h>
#include <power/regulator.h>

struct ktz8868_reg_priv {
	struct gpio_desc enable_gpio;
};

static int reg_set_enable(struct udevice *dev, bool enable)
{
	struct ktz8868_reg_priv *priv = dev_get_priv(dev);

	if (dm_gpio_is_valid(&priv->enable_gpio))
		dm_gpio_set_value(&priv->enable_gpio, 1);

	return 0;
}

static int reg_get_enable(struct udevice *dev)
{
	return 0;
}

static int ktz8868_reg_probe(struct udevice *dev)
{
	struct ktz8868_reg_priv *priv = dev_get_priv(dev);
	int ret;

	ret = gpio_request_by_name(dev, "enable-gpios", 0,
				   &priv->enable_gpio, GPIOD_IS_OUT);
	if (ret && ret != -ENOENT) {
		printf("%s: Cannot get enable GPIO: %d\n", __func__, ret);
		return ret;
	}

	return 0;
}

static const struct dm_regulator_ops ktz8868_reg_ops = {
	.get_enable = reg_get_enable,
	.set_enable = reg_set_enable,
};

U_BOOT_DRIVER(ktz8868_reg) = {
	.name = "ktz8868_reg",
	.id = UCLASS_REGULATOR,
	.ops = &ktz8868_reg_ops,
	.priv_auto_alloc_size = sizeof(struct ktz8868_reg_priv),
	.probe = ktz8868_reg_probe,
};
