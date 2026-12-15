/* SPDX-License-Identifier: GPL-2.0-only */
/* Copyright (c) 2018, The Linux Foundation. All rights reserved.
 * Copyright (c) 2024, Anhui Yunshu Zhihui Technology Co., Ltd.
 */
#ifndef WAS4780__I2C_H
#define WAS4780__I2C_H

#include <linux/of.h>
#include <linux/notifier.h>

enum was4780_function {
	WAS4780_MIC_GND_SWAP,
	WAS4780_USBC_ORIENTATION_CC1,
	WAS4780_USBC_ORIENTATION_CC2,
	WAS4780_USBC_DISPLAYPORT_DISCONNECTED,
	WAS4780_EVENT_MAX,
};

void was4780_tcpc_event_changed(int event);
void was4780_tcpc_micgnd_changed(bool dir);
bool was4780_tcpc_get_micgnd_status(void);

#if IS_ENABLED(CONFIG_QCOM_WAS4780__I2C)
int was4780_switch_event(struct device_node *node,
			 enum was4780_function event);
int was4780_reg_notifier(struct notifier_block *nb,
			 struct device_node *node);
int was4780_unreg_notifier(struct notifier_block *nb,
			   struct device_node *node);
#else


static inline int was4780_switch_event(struct device_node *node,
				       enum was4780_function event)
{
	return 0;
}

static inline int was4780_reg_notifier(struct notifier_block *nb,
				       struct device_node *node)
{
	return 0;
}

static inline int was4780_unreg_notifier(struct notifier_block *nb,
					 struct device_node *node)
{
	return 0;
}
#endif /* CONFIG_QCOM_WAS4780__I2C */

#endif /* WAS4780__I2C_H */

