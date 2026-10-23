// SPDX-License-Identifier: GPL-2.0-only
#include<linux/gpio/consumer.h>
#include<linux/regulator/consumer.h>
#include"../sprd_panel.h"
#include"../sprd_dsi.h"
//#include "panel_cfg.h"

extern int sprd_panel_send_cmds(struct mipi_dsi_device *dsi,
				const void *data, int size);

static int nv160wum_nh0_option_mipi_init(struct sprd_panel* panel)
{
	DRM_INFO("lcd init\n");

	sprd_panel_send_cmds(panel->slave,
			     panel->info.cmds[CMD_CODE_INIT],
			     panel->info.cmds_len[CMD_CODE_INIT]);

	return 0;
}

static int nv160wum_nh0_option_mipi_uninit(struct sprd_panel* panel) {

	DRM_INFO("lcd uninit\n");

	sprd_panel_send_cmds(panel->slave,
			     panel->info.cmds[CMD_CODE_SLEEP_IN],
			     panel->info.cmds_len[CMD_CODE_SLEEP_IN]);

    return 0;
}

/* define lcd pin */
static struct gpio_desc *lcd3v3_gpio;
static struct gpio_desc *edp1v8_gpio;
static struct gpio_desc *edpen_gpio;
static struct gpio_desc *lt8911_rst;
static struct gpio_desc *bl_en_gpio;
static struct gpio_desc *lcm12v_en_gpio;

/* end */

static int nv160wum_nh0_option_power_init(struct device *dev)
{

	lcd3v3_gpio = devm_gpiod_get_optional(dev, "lcd3v3", GPIOD_ASIS);
	if (IS_ERR_OR_NULL(lcd3v3_gpio))
		DRM_WARN("can't get panel lcd3v3 gpio: %ld\n", PTR_ERR(lcd3v3_gpio));

	edp1v8_gpio = devm_gpiod_get_optional(dev, "edp1v8", GPIOD_ASIS);
	if (IS_ERR_OR_NULL(edp1v8_gpio))
		DRM_WARN("can't get panel edp_1v8 gpio: %ld\n", PTR_ERR(edp1v8_gpio));

	edpen_gpio = devm_gpiod_get_optional(dev, "edpen", GPIOD_ASIS);
	if (IS_ERR_OR_NULL(edpen_gpio))
		DRM_WARN("can't get panel edpen gpio: %ld\n", PTR_ERR(edpen_gpio));

	lt8911_rst = devm_gpiod_get_optional(dev, "lt8911rst", GPIOD_ASIS);
	if (IS_ERR_OR_NULL(lt8911_rst))
		DRM_WARN("can't get panel lt8911rst gpio: %ld\n", PTR_ERR(lt8911_rst));

	bl_en_gpio = devm_gpiod_get_optional(dev, "blen", GPIOD_ASIS);
	if (IS_ERR_OR_NULL(bl_en_gpio))
		DRM_WARN("can't get panel bl_en gpio: %ld\n", PTR_ERR(bl_en_gpio));

	lcm12v_en_gpio = devm_gpiod_get_optional(dev, "lcm12v_en", GPIOD_ASIS);
	if (IS_ERR_OR_NULL(lcm12v_en_gpio))
		DRM_WARN("can't get panel lcm12v_en gpio: %ld\n", PTR_ERR(lcm12v_en_gpio));

	return 0;
}

static int power_on(struct sprd_panel* panel)
{

	if (edp1v8_gpio) {
		gpiod_direction_output(edp1v8_gpio, 1);
		mdelay(2);
		DRM_INFO("edp1v8 power on\n");
	}

	if (edpen_gpio) {
		gpiod_direction_output(edpen_gpio, 1);
		mdelay(2);
		DRM_INFO("edpen power on\n");
	}

	if (lt8911_rst) {
		gpiod_direction_output(lt8911_rst, 1);
		mdelay(5);
		DRM_INFO("lt8911_rst power on\n");
	}

	if (lcd3v3_gpio) {
		gpiod_direction_output(lcd3v3_gpio, 1);
		DRM_INFO("lcd3v3_gpio power on\n");
	}

	if (lcm12v_en_gpio) {
		gpiod_direction_output(lcm12v_en_gpio, 1);
		mdelay(20);
		DRM_INFO("lcm12v_en_gpio power on\n");
	}

	if (bl_en_gpio) {
		gpiod_direction_output(bl_en_gpio, 1);
		mdelay(5);
		DRM_INFO("edpen power on\n");
	}

	return 0;
}

static int power_off(struct sprd_panel* panel)
{
	if (bl_en_gpio) {
		gpiod_direction_output(bl_en_gpio, 0);
		mdelay(5);
		DRM_INFO("edpen power on\n");
	}

	if (lcm12v_en_gpio) {
		gpiod_direction_output(lcm12v_en_gpio, 0);
		mdelay(5);
		DRM_INFO("lcm12v_en_gpio power off\n");
	}

	if (lt8911_rst) {
		gpiod_direction_output(lt8911_rst, 0);
		mdelay(5);
		DRM_INFO("lt8911_rst power off\n");
	}

	if (edp1v8_gpio) {
		gpiod_direction_output(edp1v8_gpio, 0);
		mdelay(5);
		DRM_INFO("edp1v8 power off\n");
	}

	if (edpen_gpio) {
		gpiod_direction_output(edpen_gpio, 0);
		mdelay(5);
		DRM_INFO("edpen power off\n");
	}

	if (lcd3v3_gpio) {
		gpiod_direction_output(lcd3v3_gpio, 0);
		DRM_INFO("lcd3v3_gpio power off\n");
	}

	mdelay(360);

	return 0;
}

static int nv160wum_nh0_option_mipi_power(struct sprd_panel* panel, int on)
{

	if (on) {
		power_on(panel);
	} else {
		power_off(panel);
	}

	return 0;
}

static int nv160wum_nh0_option_get_backlight_delay_time(void)
{
	return 280;
}

static struct panel_ops nv160wum_nh0_option_mipi_ops = {
	.init       = nv160wum_nh0_option_mipi_init,
	.uninit     = nv160wum_nh0_option_mipi_uninit,
	.power      = nv160wum_nh0_option_mipi_power,
	.power_init = nv160wum_nh0_option_power_init,
	.get_backlight_delay_time = nv160wum_nh0_option_get_backlight_delay_time,
};

struct panel_driver nv160wum_nh0_option_mipi_driver = {
	.lcd_name = "lcd_nv160wum_nh0_option_mipi_hd",
	.ops = &nv160wum_nh0_option_mipi_ops,
};
