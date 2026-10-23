/*
 * Copyright (C) 2017 Spreadtrum Communications Inc.
 *
 * This software is licensed under the terms of the GNU General Public
 * License version 2, as published by the Free Software Foundation, and
 * may be copied, distributed, and modified under those terms.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 */

#include "../sprd_panel.h"

extern struct panel_driver dummy_mipi_driver;
extern struct panel_driver nv160wum_nh0_option_mipi_driver;
extern struct panel_driver tv133wum_nw0_option_mipi_driver;

static struct panel_cfg supported_panel[] = {
#ifdef CONFIG_LCD_TV133WUM_NW0_MIPI_HD
	{
		.lcd_id = 0x8006,
		.drv = &tv133wum_nw0_option_mipi_driver,
	},
#endif
#ifdef CONFIG_LCD_NV160_WUM_NH0_OPTION_MIPI_HD
	{
		.drv = &nv160wum_nh0_option_mipi_driver,
	},
#endif
	{
		.lcd_id = 0xFFFF,
		.drv = &dummy_mipi_driver,
	},
};
