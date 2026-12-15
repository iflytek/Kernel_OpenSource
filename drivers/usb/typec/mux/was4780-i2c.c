// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (c) 2018-2020, The Linux Foundation. All rights reserved.
 * Copyright (c) 2024-2025, Anhui Yunshu Zhihui Technology Co., Ltd.
 */

#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/power_supply.h>
#include <linux/regmap.h>
#include <linux/i2c.h>
#include <linux/mutex.h>
#include <linux/usb/was4780-i2c.h>

#define WAS4780_I2C_NAME	"was4780-driver"

#define WAS4780_DEVICE_INFO	0x00
#define WAS4780_SWITCH_SETTINGS	0x04
#define WAS4780_SWITCH_CONTROL	0x05
#define WAS4780_SWITCH_STATUS0	0x06
#define WAS4780_SWITCH_STATUS1	0x07
#define WAS4780_SLOW_L		0x08
#define WAS4780_SLOW_R		0x09
#define WAS4780_SLOW_MIC	0x0A
#define WAS4780_SLOW_SENSE	0x0B
#define WAS4780_SLOW_GND	0x0C
#define WAS4780_DELAY_L_R	0x0D
#define WAS4780_DELAY_L_MIC	0x0E
#define WAS4780_DELAY_L_SENSE	0x0F
#define WAS4780_DELAY_L_AGND	0x10
#define WAS4780_FUNC_EN		0x12
#define WAS4780_JACK_STAT	0x17
#define WAS4780_ADJ_LVL1	0x1A
#define WAS4780_ADJ_LVL2	0x1B
#define WAS4780_RESET		0x1E
#define WAS4780_SRC_SET		0x1F

#define WAS4780_SRC_SET_DEF	0x07
#define WAS4780_ATTA_UNATTACH	0x01
#define WAS4780_ADJ_LVL_INVAL	0xFF

struct WAS4780_priv {
	struct regmap *regmap;
	struct device *dev;
	struct power_supply *usb_psy;
	struct notifier_block psy_nb;
	atomic_t usbc_mode;
	struct work_struct usbc_analog_work;
	struct blocking_notifier_head WAS4780_notifier;
	struct mutex notification_lock;
};

struct WAS4780_priv *was4780_priv1;

void was4780_tcpc_event_changed(int event);
void was4780_tcpc_micgnd_changed(bool dir);
bool was4780_tcpc_get_micgnd_status(void);

struct WAS4780_reg_val {
	u16 reg;
	u8 val;
};

static const struct regmap_config WAS4780_regmap_config = {
	.reg_bits = 8,
	.val_bits = 8,
	.max_register = WAS4780_SRC_SET,
};

static const struct WAS4780_reg_val was4780__reg_i2c_defaults[] = {
	{WAS4780_SLOW_L, 0x00},
	{WAS4780_SLOW_R, 0x00},
	{WAS4780_SLOW_MIC, 0x00},
	{WAS4780_SLOW_SENSE, 0x00},
	{WAS4780_SLOW_GND, 0x00},
	{WAS4780_DELAY_L_R, 0x00},
	{WAS4780_DELAY_L_MIC, 0x00},
	{WAS4780_DELAY_L_SENSE, 0x00},
	{WAS4780_DELAY_L_AGND, 0x09},
	{WAS4780_SWITCH_SETTINGS, 0x98},
};

static void was4780_config_audio_channel(struct WAS4780_priv *priv, int is_retry)
{
	u32 reg_val = 0;
	int cnt = 0;
	u32 reg_1a = 0;
	u32 reg_1b = 0;

	if (priv == NULL) {
		pr_err("%s, Invalid priv data!", __func__);
		return;
	}

	regmap_write(priv->regmap, WAS4780_SWITCH_SETTINGS, 0x9f);
	usleep_range(50, 55);
	regmap_write(priv->regmap, WAS4780_SWITCH_CONTROL, 0x0);
	usleep_range(50, 55);

	regmap_read(priv->regmap, WAS4780_SRC_SET, &reg_val);
	if (is_retry) {
		/**
		 * is retry to detect, try decrease inpedance.
		 */
		regmap_read(priv->regmap, WAS4780_ADJ_LVL1, &reg_1a);
		regmap_read(priv->regmap, WAS4780_ADJ_LVL2, &reg_1b);

		if(reg_1a == WAS4780_ADJ_LVL_INVAL &&
		   reg_1b == WAS4780_ADJ_LVL_INVAL &&
		   reg_val > 0x02) {
			pr_info("%s, invalid detected inpedance, write reg[%x] to 0x02\n",
				__func__, WAS4780_SRC_SET);
			regmap_write(priv->regmap, WAS4780_SRC_SET, 0x02);
		}
	} else if (reg_val <= 0x02) {
		regmap_write(priv->regmap, WAS4780_SRC_SET, WAS4780_SRC_SET_DEF);
	}

	regmap_read(priv->regmap, WAS4780_FUNC_EN, &reg_val);
	regmap_write(priv->regmap, WAS4780_FUNC_EN, reg_val | 0x1);
	pr_info("%s, reg[%x]: 0x%02x, set bit0\n",
		__func__, WAS4780_FUNC_EN, reg_val);

	do {
		/**
		 * wait reg12 bit0 to be clear, that mean detect finished.
		 */
		usleep_range(260, 300);
		regmap_read(priv->regmap, WAS4780_FUNC_EN, &reg_val);
	} while(++cnt < 5 && (reg_val & 0x1) == 0x1);

	pr_info("%s, wait recognize times:%d\n", __func__, cnt);
}

static ssize_t reg_show(struct device *dev,
			struct device_attribute *attr,
			char *buf) {
	struct WAS4780_priv *priv = dev_get_drvdata(dev);
	unsigned char tmpbuf[30];
	unsigned char addr = 0;
	u32 val = 0;
	int idx = 0;
	int len = 0;
	int ret = 0;

	if (priv == NULL) {
		pr_err("%s, Invalid priv data!", __func__);
		return -EINVAL;
	}

	for (addr = WAS4780_DEVICE_INFO; addr <= WAS4780_SRC_SET; addr++) {
		ret = regmap_read(priv->regmap, addr, &val);
		if (ret >= 0) {
			len = snprintf(tmpbuf, 30, "Reg[%.2X] = 0x%.2x\n",
				addr, val);
			memcpy((void *)&buf[idx], tmpbuf, len);
			idx += len;
		} else
			dev_err(priv->dev, "Fail to read reg%x\n", addr);
	}

	return idx;
}

static ssize_t reg_store(struct device *dev,
			 struct device_attribute *attr,
			 const char *buf, size_t count) {
	struct WAS4780_priv *priv = dev_get_drvdata(dev);
	unsigned char reg;
	u32 val;
	int ret;

	if (priv == NULL) {
		pr_err("%s, Invalid priv data!", __func__);
		return -EINVAL;
	}

	ret = sscanf(buf, "%x %x", &reg, &val);
	if ((ret == 2) && (reg >= WAS4780_DEVICE_INFO) && (reg <= WAS4780_SRC_SET))
		regmap_write(priv->regmap, reg, val);
	else {
		dev_err(priv->dev, "Invalid parameter written for was4780\n");
		return -EINVAL;
	}

	return count;
}

static DEVICE_ATTR_RW(reg);

static void was4780_create_device_node(struct device *dev) {
	int ret = 0;

	ret = device_create_file(dev, &dev_attr_reg);
	if (ret) {
		dev_err(dev, "fail to create resigters sysfs\n");
	}
}

static void WAS4780_usbc_update_settings(struct WAS4780_priv *was4780_priv,
		u32 switch_control, u32 switch_enable)
{
	u32 switch_status;
	u32 switch_status1;

	if (!was4780_priv) {
		pr_err("%s, Invalid priv!\n", __func__);
		return;
	}

	if (!was4780_priv->regmap) {
		dev_err(was4780_priv->dev, "%s: regmap invalid\n", __func__);
		return;
	}

	regmap_write(was4780_priv->regmap, WAS4780_SWITCH_SETTINGS, 0x80);
	regmap_write(was4780_priv->regmap, WAS4780_SWITCH_CONTROL, switch_control);
	/* WAS4780 chip hardware requirement */
	usleep_range(50, 55);
	regmap_write(was4780_priv->regmap, WAS4780_SWITCH_SETTINGS, switch_enable);

	usleep_range(50, 55);

	regmap_read(was4780_priv->regmap, WAS4780_SWITCH_STATUS0, &switch_status);
	regmap_read(was4780_priv->regmap, WAS4780_SWITCH_STATUS1, &switch_status1);
	dev_info(was4780_priv->dev, "%s switch_control = %x switch_enable = %x\n",
		 __func__, switch_control ,switch_enable);
	dev_info(was4780_priv->dev, "%s 0x06 = %x 0x07 = %x\n",
		 __func__, switch_status ,switch_status1);
}

#if 0
static int WAS4780_usbc_event_changed(struct notifier_block *nb,
				      unsigned long evt, void *ptr)
{
	int ret;
	union power_supply_propval mode;
	struct WAS4780_priv *was4780_priv =
			container_of(nb, struct WAS4780_priv, psy_nb);
	struct device *dev;

	if (!was4780_priv)
		return -EINVAL;

	dev = was4780_priv->dev;
	if (!dev)
		return -EINVAL;

	if ((struct power_supply *)ptr != was4780_priv->usb_psy ||
				evt != PSY_EVENT_PROP_CHANGED)
		return 0;

	ret = power_supply_get_property(was4780_priv->usb_psy,
			POWER_SUPPLY_PROP_TYPEC_MODE, &mode);
	if (ret) {
		dev_err(dev, "%s: Unable to read USB TYPEC_MODE: %d\n",
			__func__, ret);
		return ret;
	}

	dev_dbg(dev, "%s: USB change event received, supply mode %d, usbc mode %d, expected %d\n",
		__func__, mode.intval, was4780_priv->usbc_mode.counter,
		POWER_SUPPLY_TYPEC_SINK_AUDIO_ADAPTER);

	switch (mode.intval) {
		case POWER_SUPPLY_TYPEC_SINK_AUDIO_ADAPTER:
		case POWER_SUPPLY_TYPEC_NONE:
			if (atomic_read(&(was4780_priv->usbc_mode)) == mode.intval)
				break; /* filter notifications received before */
			atomic_set(&(was4780_priv->usbc_mode), mode.intval);

			dev_dbg(dev, "%s: queueing usbc_analog_work\n",
				__func__);
			pm_stay_awake(was4780_priv->dev);
			queue_work(system_freezable_wq, &was4780_priv->usbc_analog_work);
			break;
		default:
			break;
	}
	return ret;
}
#endif

static int WAS4780_usbc_analog_setup_switches(struct WAS4780_priv *was4780_priv)
{
	int rc = 0;
	union power_supply_propval mode;
	struct device *dev;

	if (!was4780_priv)
		return -EINVAL;
	dev = was4780_priv->dev;
	if (!dev)
		return -EINVAL;

	pr_info("WAS4780_usbc_analog_setup_switches 0 \n");
	mutex_lock(&was4780_priv->notification_lock);
	/* get latest mode again within locked context */
	rc = power_supply_get_property(was4780_priv->usb_psy,
			POWER_SUPPLY_PROP_TYPEC_MODE, &mode);
	if (rc) {
		dev_err(dev, "%s: Unable to read USB TYPEC_MODE: %d\n",
			__func__, rc);
		goto done;
	}
	dev_dbg(dev, "%s: setting GPIOs active = %d\n",
		__func__, mode.intval != POWER_SUPPLY_TYPEC_NONE);

	switch (mode.intval) {
		/* add all modes was4780 should notify for in here */
		case POWER_SUPPLY_TYPEC_SINK_AUDIO_ADAPTER:
			/* activate switches */
			WAS4780_usbc_update_settings(was4780_priv, 0x00, 0x9F);

			/* notify call chain on event */
			blocking_notifier_call_chain(&was4780_priv->WAS4780_notifier,
			mode.intval, NULL);
			break;
		case POWER_SUPPLY_TYPEC_NONE:
			/* notify call chain on event */
			blocking_notifier_call_chain(&was4780_priv->WAS4780_notifier,
					POWER_SUPPLY_TYPEC_NONE, NULL);

			/* deactivate switches */
			WAS4780_usbc_update_settings(was4780_priv, 0x18, 0x98);
			break;
		default:
			/* ignore other usb connection modes */
			break;
	}

done:
	mutex_unlock(&was4780_priv->notification_lock);
	return rc;
}

/*
 * WAS4780_reg_notifier - register notifier block with was4780_ driver
 *
 * @nb - notifier block of WAS4780
 * @node - phandle node to WAS4780 device
 *
 * Returns 0 on success, or error code
 */
int WAS4780_reg_notifier(struct notifier_block *nb,
			 struct device_node *node)
{
	int rc = 0;
	struct i2c_client *client = of_find_i2c_device_by_node(node);
	struct WAS4780_priv *was4780_priv;

	if (!client)
		return -EINVAL;

	pr_info("WAS4780_reg_notifier 0 \n");

	was4780_priv = (struct WAS4780_priv *)i2c_get_clientdata(client);
	if (!was4780_priv)
		return -EINVAL;

	rc = blocking_notifier_chain_register
				(&was4780_priv->WAS4780_notifier, nb);
	if (rc)
		return rc;

	/*
	 * as part of the init sequence check if there is a connected
	 * USB C analog adapter
	 */
	dev_dbg(was4780_priv->dev, "%s: verify if USB adapter is already inserted\n",
		__func__);
	rc = WAS4780_usbc_analog_setup_switches(was4780_priv);
	if (rc)
		blocking_notifier_chain_unregister(&was4780_priv->WAS4780_notifier,
						   nb);

	return rc;
}
EXPORT_SYMBOL(WAS4780_reg_notifier);

/*
 * WAS4780_unreg_notifier - unregister notifier block with was4780_ driver
 *
 * @nb - notifier block of was4480
 * @node - phandle node to was4480 device
 *
 * Returns 0 on pass, or error code
 */
int WAS4780_unreg_notifier(struct notifier_block *nb,
			     struct device_node *node)
{
	int rc = 0;
	struct i2c_client *client = of_find_i2c_device_by_node(node);
	struct WAS4780_priv *was4780_priv;
	struct device *dev;
	union power_supply_propval mode;

	if (!client)
		return -EINVAL;

	pr_info("WAS4780_unreg_notifier 0 \n");
	was4780_priv = (struct WAS4780_priv *)i2c_get_clientdata(client);
	if (!was4780_priv)
		return -EINVAL;
	dev = was4780_priv->dev;
	if (!dev)
		return -EINVAL;

	mutex_lock(&was4780_priv->notification_lock);
	/* get latest mode within locked context */
	rc = power_supply_get_property(was4780_priv->usb_psy,
			POWER_SUPPLY_PROP_TYPEC_MODE, &mode);
	if (rc) {
		dev_dbg(dev, "%s: Unable to read USB TYPEC_MODE: %d\n",
			__func__, rc);
		goto done;
	}
	/* Do not reset switch settings for usb digital hs */
	if (mode.intval == POWER_SUPPLY_TYPEC_SINK_AUDIO_ADAPTER)
		WAS4780_usbc_update_settings(was4780_priv, 0x18, 0x98);
	rc = blocking_notifier_chain_unregister
					(&was4780_priv->WAS4780_notifier, nb);
done:
	mutex_unlock(&was4780_priv->notification_lock);
	return rc;
}
EXPORT_SYMBOL(WAS4780_unreg_notifier);

static int WAS4780_validate_display_port_settings(struct WAS4780_priv *was4780_priv)
{
	u32 switch_status = 0;

	pr_info("WAS4780_validate_display_port_settings 0 \n");

	regmap_read(was4780_priv->regmap, WAS4780_SWITCH_STATUS1, &switch_status);

	if ((switch_status != 0x23) && (switch_status != 0x1C)) {
		pr_err("AUX SBU1/2 switch status is invalid = %u\n",
				switch_status);
		return -EIO;
	}

	return 0;
}
/*
 * WAS4780_switch_event - configure WAS4780 switch position based on event
 *
 * @node - phandle node to WAS4780 device
 * @event - was4780_function enum
 *
 * Returns int on whether the switch happened or not
 */
int WAS4780_switch_event(struct device_node *node,
			 enum was4780_function event)
{
	int switch_control = 0;
	struct i2c_client *client = of_find_i2c_device_by_node(node);
	struct WAS4780_priv *was4780_priv;

	if (!client)
		return -EINVAL;

	pr_info("WAS4780_switch_event\n");
	was4780_priv = (struct WAS4780_priv *)i2c_get_clientdata(client);
	if (!was4780_priv)
		return -EINVAL;
	if (!was4780_priv->regmap)
		return -EINVAL;

	switch (event) {
		case WAS4780_MIC_GND_SWAP:
			regmap_read(was4780_priv->regmap, WAS4780_SWITCH_CONTROL,
					&switch_control);
			if ((switch_control & 0x07) == 0x07)
				switch_control = 0x0;
			else
				switch_control = 0x7;
			WAS4780_usbc_update_settings(was4780_priv, switch_control, 0x9F);
			break;
		case WAS4780_USBC_ORIENTATION_CC1:
			WAS4780_usbc_update_settings(was4780_priv, 0x18, 0xF8);
			return WAS4780_validate_display_port_settings(was4780_priv);
		case WAS4780_USBC_ORIENTATION_CC2:
			WAS4780_usbc_update_settings(was4780_priv, 0x78, 0xF8);
			return WAS4780_validate_display_port_settings(was4780_priv);
		case WAS4780_USBC_DISPLAYPORT_DISCONNECTED:
			WAS4780_usbc_update_settings(was4780_priv, 0x18, 0x98);
			break;
		default:
			break;
	}

	return 0;
}
EXPORT_SYMBOL(WAS4780_switch_event);

#if 0
static void WAS4780_usbc_analog_work_fn(struct work_struct *work)
{
	struct WAS4780_priv *was4780_priv =
		container_of(work, struct WAS4780_priv, usbc_analog_work);

	if (!was4780_priv) {
		pr_err("%s: was4780 container invalid\n", __func__);
		return;
	}
	WAS4780_usbc_analog_setup_switches(was4780_priv);
	pm_relax(was4780_priv->dev);
}
#endif

static void WAS4780_update_reg_defaults(struct regmap *regmap)
{
	u8 i;

	if(!regmap) {
		pr_err("%s, Invalide regmap\n", __func__);
		return;
	}

	for (i = 0; i < ARRAY_SIZE(was4780__reg_i2c_defaults); i++)
		regmap_write(regmap, was4780__reg_i2c_defaults[i].reg,
				   was4780__reg_i2c_defaults[i].val);
}

/*切换hplhpr/dpdl，1表示切到hplhpr，0表示切到dpd1*/
void was4780_tcpc_event_changed(int event)
{
	struct WAS4780_priv *priv;
	u32 switch_status = 0;
	u32 switch_status1 = 0;
	int retry = 0;

	priv = was4780_priv1;
	if (priv == NULL) {
		pr_err("%s, Invalid priv data!", __func__);
		return;
	}

	pr_info("%s event %d\n", __func__, event);
	if (event) {
		was4780_config_audio_channel(priv, 0);

		regmap_read(priv->regmap, WAS4780_JACK_STAT, &switch_status);
		if (switch_status == WAS4780_ATTA_UNATTACH) {
			pr_info("%s, cannot recognize audio(reg%x = 0x%02x), try again\n",
				__func__, WAS4780_JACK_STAT, switch_status);
			was4780_config_audio_channel(priv, 1);

			regmap_read(priv->regmap, WAS4780_JACK_STAT, &switch_status);
			pr_info("%s, audio attach state: reg%x = 0x%02x",
				__func__, WAS4780_JACK_STAT, switch_status);
		}

		regmap_read(priv->regmap, WAS4780_SWITCH_STATUS0, &switch_status);
		regmap_read(priv->regmap, WAS4780_SWITCH_STATUS1, &switch_status1);
		pr_info("%s, 0x06 = %x 0x07 = %x\n", __func__, switch_status ,switch_status1);
	} else{
		do {
			if (retry > 0) {
				pr_info("%s, Have not switch to dpdn correctly:0x06(0x%02x),0x07(0x%02x), try again...\n",
					__func__, switch_status, switch_status1);
			}

			WAS4780_usbc_update_settings(priv, 0x18, 0x9F);
			usleep_range(260, 300);

			regmap_read(priv->regmap, WAS4780_SWITCH_STATUS0, &switch_status);
			regmap_read(priv->regmap, WAS4780_SWITCH_STATUS1, &switch_status1);
		} while((switch_status & 0x5) != 0x5 && retry++ < 5);

		pr_info("%s 0x06 = %x 0x07 = %x\n",
			__func__, switch_status ,switch_status1);
	}
}
EXPORT_SYMBOL(was4780_tcpc_event_changed);

/*切换micgnd gndmic */
void was4780_tcpc_micgnd_changed(bool dir)
{
	struct WAS4780_priv *priv;
	u32 switch_status = 0;
	u32 switch_status1 = 0;

	int ctrl_val = 0;

	priv = was4780_priv1;
	if (!priv) {
		pr_err("%s, Invalid priv\n", __func__);
		return;
	}

	regmap_read(priv->regmap, WAS4780_SWITCH_STATUS0, &switch_status);
	regmap_read(priv->regmap, WAS4780_SWITCH_STATUS1, &switch_status1);
	pr_info("%s, ctrl_val= %d 0x06 = %x 0x07 = %x\n",
		__func__, ctrl_val,switch_status,switch_status1);

	regmap_read(priv->regmap, WAS4780_SWITCH_CONTROL, &ctrl_val);
	if (dir) {
		regmap_write(priv->regmap, WAS4780_SWITCH_CONTROL,
						ctrl_val | 0x07);
	}else {
		regmap_write(priv->regmap, WAS4780_SWITCH_CONTROL,
						ctrl_val & 0xF8);
	}

	regmap_read(priv->regmap, WAS4780_SWITCH_STATUS0, &switch_status);
	regmap_read(priv->regmap, WAS4780_SWITCH_STATUS1, &switch_status1);
	pr_info("%s, ctrl_val= %d 0x06 = %x 0x07 = %x\n",
		__func__, ctrl_val,switch_status,switch_status1);
}
EXPORT_SYMBOL(was4780_tcpc_micgnd_changed);

/* 获取micgnd/gndmic切换状态*/
bool was4780_tcpc_get_micgnd_status(void)
{
	struct WAS4780_priv *priv;

	int ctrl_val;

	priv = was4780_priv1;
	if (!priv) {
		pr_err("%s, Invalid priv\n", __func__);
		return -EINVAL;
	}

	regmap_read(priv->regmap, WAS4780_SWITCH_CONTROL, &ctrl_val);

	return ((ctrl_val&0x07)==0x07) ? true : false;
}
EXPORT_SYMBOL(was4780_tcpc_get_micgnd_status);

static int WAS4780_probe(struct i2c_client *i2c,
			 const struct i2c_device_id *id)
{
	struct WAS4780_priv *was4780_priv;
	int rc = 0;
	u32 switch_status, switch_status1;

	if (i2c == NULL) {
		pr_err("%s, client is null!\n", __func__);
		return -EPROBE_DEFER;
	}

	was4780_priv = devm_kzalloc(&i2c->dev, sizeof(*was4780_priv),
				    GFP_KERNEL);
	if (!was4780_priv){
		dev_err(&i2c->dev, "%s, fail to alloc dev data mem\n");
		return -ENOMEM;
	}

	was4780_priv1 = was4780_priv;
	was4780_priv->dev = &i2c->dev;

	/*was4780_priv->usb_psy = power_supply_get_by_name("usb");
	if (!was4780_priv->usb_psy) {
		rc = -EPROBE_DEFER;
		dev_err(was4780_priv->dev,
			"%s: could not get USB psy info: %d\n",
			__func__, rc);
		//goto err_data;
	}*/

	was4780_priv->regmap = devm_regmap_init_i2c(i2c, &WAS4780_regmap_config);
	if (IS_ERR_OR_NULL(was4780_priv->regmap)) {
		dev_err(was4780_priv->dev, "%s: Failed to initialize regmap: %d\n",
			__func__, rc);
		if (!was4780_priv->regmap) {
			rc = -EINVAL;
			goto err_supply;
		}
		rc = PTR_ERR(was4780_priv->regmap);
		goto err_supply;
	}

	//create register control node
	i2c_set_clientdata(i2c, was4780_priv);
	was4780_create_device_node(was4780_priv->dev);

	regmap_write(was4780_priv->regmap, WAS4780_RESET, 0x1);	//reset
	usleep_range(260, 300);

	WAS4780_update_reg_defaults(was4780_priv->regmap);

	/*was4780_priv->psy_nb.notifier_call = WAS4780_usbc_event_changed;
	was4780_priv->psy_nb.priority = 0;
	rc = power_supply_reg_notifier(&was4780_priv->psy_nb);
	if (rc) {
		dev_err(was4780_priv->dev, "%s: power supply reg failed: %d\n",
			__func__, rc);
		goto err_supply;
	}

	dev_err(&i2c->dev, "===WAS4780_probe succeed ===4\n");

	mutex_init(&was4780_priv->notification_lock);
	i2c_set_clientdata(i2c, was4780_priv);

	INIT_WORK(&was4780_priv->usbc_analog_work,
		  WAS4780_usbc_analog_work_fn);

	was4780_priv->WAS4780_notifier.rwsem =
		(struct rw_semaphore)__RWSEM_INITIALIZER
		((was4780_priv->WAS4780_notifier).rwsem);
	was4780_priv->WAS4780_notifier.head = NULL;*/

	dev_info(&i2c->dev, "===WAS4780_probe succeed ===\n");
	regmap_read(was4780_priv->regmap, WAS4780_SWITCH_STATUS0, &switch_status);
	regmap_read(was4780_priv->regmap, WAS4780_SWITCH_STATUS1, &switch_status1);
	dev_info(&i2c->dev, "%s, get reg 0x06(0x%02x), 0x07(0x%02x)\n", __func__, switch_status, switch_status1);

	return 0;

err_supply:
	power_supply_put(was4780_priv->usb_psy);
	devm_kfree(&i2c->dev, was4780_priv);
	return rc;
}

static int WAS4780_remove(struct i2c_client *i2c)
{
	struct WAS4780_priv *was4780_priv =
			(struct WAS4780_priv *)i2c_get_clientdata(i2c);

	if (!was4780_priv)
		return -EINVAL;

	WAS4780_usbc_update_settings(was4780_priv, 0x18, 0x98);
	cancel_work_sync(&was4780_priv->usbc_analog_work);
	pm_relax(was4780_priv->dev);
	/* deregister from PMI */
	power_supply_unreg_notifier(&was4780_priv->psy_nb);
	power_supply_put(was4780_priv->usb_psy);
	mutex_destroy(&was4780_priv->notification_lock);
	dev_set_drvdata(&i2c->dev, NULL);

	return 0;
}

static const struct of_device_id WAS4780_i2c_dt_match[] = {
	{
		.compatible = "sprd,WAS4780-i2c",
	},
	{}
};

static struct i2c_driver WAS4780_i2c_driver = {
	.driver = {
		.name = WAS4780_I2C_NAME,
		.of_match_table = WAS4780_i2c_dt_match,
	},
	.probe = WAS4780_probe,
	.remove = WAS4780_remove,
};

static int __init WAS4780_init(void)
{
	int rc;

	pr_info("WAS4780_init\n");

	rc = i2c_add_driver(&WAS4780_i2c_driver);
	if (rc)
		pr_err("WAS4780: Failed to register I2C driver: %d\n", rc);

	return rc;
}
module_init(WAS4780_init);

static void __exit WAS4780_exit(void)
{
	i2c_del_driver(&WAS4780_i2c_driver);
}
module_exit(WAS4780_exit);

MODULE_DESCRIPTION("WAS4780 I2C driver");
MODULE_LICENSE("GPL v2");
