/*
 * (C) Copyright 2017 Rockchip Electronics Co., Ltd
 *
 * SPDX-License-Identifier:     GPL-2.0+
 */

#ifndef VIDEO_ROCKCHIP_H
#define VIDEO_ROCKCHIP_H

#ifdef CONFIG_ROCKCHIP_DISPLAY_IN_VIDCONSOLE
/*
 * This mode is only used for displaying text on screen.
 */
#define DRM_ROCKCHIP_FB_WIDTH		1920
#define DRM_ROCKCHIP_FB_HEIGHT		1080
#define DRM_ROCKCHIP_FB_BPP		VIDEO_BPP32
void lcd_print_line(char *line, bool is_mid_align);
#else
#define DRM_ROCKCHIP_FB_WIDTH		0
#define DRM_ROCKCHIP_FB_HEIGHT		0
#define DRM_ROCKCHIP_FB_BPP		VIDEO_BPP32
inline void lcd_print_line(char *line, bool is_mid_align)
{
	return;
}
#endif

#define MEMORY_POOL_SIZE	CONFIG_DRM_MEM_RESERVED_SIZE_MBYTES * 1024 * 1024

#define DRM_ROCKCHIP_FB_SIZE \
	VNBYTES(DRM_ROCKCHIP_FB_BPP) * DRM_ROCKCHIP_FB_WIDTH * DRM_ROCKCHIP_FB_HEIGHT

int rockchip_show_bmp(const char *bmp);
int rockchip_show_logo(void);
void rockchip_display_fixup(void *blob);
#ifdef CONFIG_DISPLAY_LOGO_CHARGE
void rockchip_set_logo_charge(void);
#endif
#endif
