/*
 * SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2023, Anhui Yunshu Zhihui Technology Co., Ltd.
 */
#include "sprd_panel.h"
#include "sprd_dsi.h"
#include "dsi/mipi_dsi_api.h"
#include "sprd_dphy.h"
#include <i2c.h>

static uint8_t init_data[] = {
	0x05, 0xC8, 0x00, 0x01, 0x11,
	0x05, 0x64, 0x00, 0x01, 0x29,
	CMD_END
};

static uint8_t sleep_in_data[] = {
    0x15, 0x0A, 0x00, 0x01, 0x28,
    0x15, 0x65, 0x00, 0x01, 0x10,
    CMD_END
};

static int mipi_dsi_send_cmds(struct sprd_dsi *dsi, void *data)
{
	uint16_t len;
	struct dsi_cmd_desc *cmds = data;

	if ((cmds == NULL) || (dsi == NULL))
		return -1;

	for (; cmds->data_type != CMD_END;) {
		len = (cmds->wc_h << 8) | cmds->wc_l;
		mipi_dsi_dcs_write(dsi, cmds->payload, len);
		if (cmds->wait)
			msleep(cmds->wait);
		cmds = (struct dsi_cmd_desc *)(cmds->payload + len);
	}
	return 0;
}

static int tv133wum_nw0_option_init(void)
{
	struct sprd_dsi *dsi = &dsi_device;
	struct sprd_dphy *dphy = &dphy_device;

	mipi_dsi_lp_cmd_enable(dsi, true);
	mipi_dsi_send_cmds(dsi, init_data);
	mipi_dsi_set_work_mode(dsi, SPRD_MIPI_MODE_VIDEO);
	mipi_dsi_state_reset(dsi);
	mipi_dphy_hs_clk_en(dphy, true);

	return 0;
}

static int tv133wum_nw0_option_uninit(void)
{
    struct sprd_dsi *dsi = &dsi_device;

    mipi_dsi_set_work_mode(dsi, SPRD_MIPI_MODE_CMD);
    mipi_dsi_lp_cmd_enable(dsi, true);
    mipi_dsi_send_cmds(dsi, sleep_in_data);

	return 0;
}

static int tv133wum_nw0_option_readid(void)
{
	return 0;
}

static int tv133wum_nw0_option_power(int on)
{

	sprd_gpio_request(NULL, EDP1V8_EN);
	sprd_gpio_request(NULL, EDP_GPIO6_EN);
	sprd_gpio_request(NULL, BL_EN);
	sprd_gpio_request(NULL, BL_VDD_EN);
	sprd_gpio_request(NULL, GPIO_50_EDP_RST);
	sprd_gpio_request(NULL, LCM3V3_EN);

# if 0
	sprd_gpio_direction_output(NULL, EDP1V8_EN, 0);
	sprd_gpio_direction_output(NULL, EDP_GPIO6_EN, 0);
	sprd_gpio_direction_output(NULL, BL_EN, 0);
	sprd_gpio_direction_output(NULL, BL_VDD_EN, 0);
	sprd_gpio_direction_output(NULL, GPIO_50_EDP_RST, 0);
	sprd_gpio_direction_output(NULL, LCM3V3_EN, 0);

	mdelay(400);
#endif

    if (on) {

		sprd_gpio_direction_output(NULL, LCM3V3_EN, 1);
		mdelay(50);

		sprd_gpio_direction_output(NULL, BL_VDD_EN, 1);
		mdelay(20);

		sprd_gpio_direction_output(NULL, EDP1V8_EN, 1);
		mdelay(5);

		sprd_gpio_direction_output(NULL, EDP_GPIO6_EN, 1);
		mdelay(5);

		sprd_gpio_direction_output(NULL, GPIO_50_EDP_RST, 1);
		mdelay(80);

		sprd_gpio_direction_output(NULL, BL_EN, 1);
		mdelay(5);

		sprd_gpio_direction_output(NULL, GPIO_50_EDP_RST, 0);
		mdelay(10);
		sprd_gpio_direction_output(NULL, GPIO_50_EDP_RST, 1);
		mdelay(10);

	} else {
		sprd_gpio_direction_output(NULL, BL_EN, 0);
		mdelay(5);

		sprd_gpio_direction_output(NULL, BL_VDD_EN, 0);
		mdelay(10);

		sprd_gpio_direction_output(NULL, GPIO_50_EDP_RST, 0);
		mdelay(5);

		sprd_gpio_direction_output(NULL, EDP1V8_EN, 0);
		mdelay(5);

		sprd_gpio_direction_output(NULL, EDP_GPIO6_EN, 0);
		mdelay(5);

		sprd_gpio_direction_output(NULL, LCM3V3_EN, 0);
		mdelay(10);
	}

	return 0;
}

static struct panel_ops tv133wum_nw0_option_ops = {
	.init = tv133wum_nw0_option_init,
	.read_id = tv133wum_nw0_option_readid,
	.power  = tv133wum_nw0_option_power,
	.uninit = tv133wum_nw0_option_uninit,
};

static struct panel_info tv133wum_nw0_option_info = {
	/* common parameters */
	.lcd_name = "lcd_tv133wum_nw0_option_mipi_hd",
	.type = SPRD_PANEL_TYPE_MIPI,
	.bpp = 24,
//	.fps = 60,
	.width = 1920,
	.height = 1200,

	/* DPI specific parameters */
	.pixel_clk = 153600000, /*Hz*/
	.rgb_timing = {
		.hfp = 36,
		.hbp = 40,
		.hsync = 36,
		.vfp = 3,
		.vbp = 53,
		.vsync = 4,
	},

	/* MIPI DSI specific parameters */
	.phy_freq = 1105000,
	.lane_num = 4,
	.work_mode = SPRD_MIPI_MODE_VIDEO,
	.burst_mode = PANEL_VIDEO_BURST_MODE,
	.nc_clk_en = false,
};

struct panel_driver tv133wum_nw0_option_driver = {
	.info = &tv133wum_nw0_option_info,
	.ops = &tv133wum_nw0_option_ops,
};
