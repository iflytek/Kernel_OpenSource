/*
 * Driver for the CPS cps5601x charger.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation.
 */
#include <linux/alarmtimer.h>
#include <linux/gpio/consumer.h>
#include <linux/interrupt.h>
#include <linux/i2c.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_gpio.h>
#include <linux/of_platform.h>
#include <linux/platform_device.h>
#include <linux/power_supply.h>
#include <linux/power/charger-manager.h>
#include <linux/power/sprd_battery_info.h>
#include <linux/regmap.h>
#include <linux/regulator/driver.h>
#include <linux/regulator/machine.h>
#include <linux/sysfs.h>
#include <linux/pm_wakeup.h>

#include "cps5601x_reg.h"

#define CPS5601X_BATTERY_NAME			"sc27xx-fgu"

#define BIT_DP_DM_BC_ENB			BIT(0)
#define CPS5601X_DISABLE_PIN_MASK		BIT(0)
#define CPS5601X_DISABLE_PIN_MASK_2721		BIT(15)
#define CPS5601X_OTG_ALARM_TIMER_S		15

#define CPS5601X_OTG_VALID_MS			500
#define CPS5601X_FEED_WATCHDOG_VALID_MS		50
#define CPS5601X_OTG_RETRY_TIMES		10

#define CPS5601X_ROLE_MASTER_DEFAULT		1
#define CPS5601X_ROLE_SLAVE			2

#define CPS5601X_FCHG_OVP_6V			6000
#define CPS5601X_FCHG_OVP_9V			9000
#define CPS5601X_FCHG_OVP_14V			14000
#define CPS5601X_FAST_CHARGER_VOLTAGE_MAX	10500000
#define CPS5601X_NORMAL_CHARGER_VOLTAGE_MAX	6500000

#define CPS5601X_WAKE_UP_MS			1000
#define CPS5601X_CURRENT_WORK_MS		msecs_to_jiffies(100)

#define CPS5601X_VOTG_DEF_uV			(5000 * 1000)
#define CPS5601X_IOTG_DEF_uA			(1200 * 1000)

struct cps5601x_charger_sysfs {
	char *name;
	struct attribute_group attr_g;
	struct device_attribute attr_cps5601x_dump_reg;
	struct device_attribute attr_cps5601x_lookup_reg;
	struct device_attribute attr_cps5601x_sel_reg_id;
	struct device_attribute attr_cps5601x_reg_val;
	struct attribute *attrs[5];

	struct cps5601x_charger_info *info;
};

struct cps5601x_charge_current {
	int sdp_limit;
	int sdp_cur;
	int dcp_limit;
	int dcp_cur;
	int cdp_limit;
	int cdp_cur;
	int unknown_limit;
	int unknown_cur;
	int fchg_limit;
	int fchg_cur;
};

struct cps5601x_charger_info {
	struct i2c_client *client;
	struct device *dev;
	struct power_supply *psy_usb;
	struct cps5601x_charge_current cur;
	struct mutex lock;
	struct mutex input_limit_cur_lock;
	struct delayed_work otg_work;
	struct delayed_work wdt_work;
	struct delayed_work cur_work;
	struct regmap *pmic;
	struct gpio_desc *gpiod;
	struct extcon_dev *typec_extcon;
	struct alarm otg_timer;
	struct cps5601x_charger_sysfs *sysfs;
	u32 charger_detect;
	u32 charger_pd;
	u32 charger_pd_mask;
	u32 new_charge_limit_cur;
	u32 current_charge_limit_cur;
	u32 new_input_limit_cur;
	u32 current_input_limit_cur;
	u32 last_limit_cur;
	u32 actual_limit_cur;
	u32 role;
	bool charging;
	bool need_disable_Q1;
	int termination_cur;
	bool otg_enable;
	unsigned int irq_gpio;
	bool is_wireless_charge;
	bool is_charger_online;

	int reg_id;
	bool disable_power_path;
	bool use_typec_extcon;

	/** otg voltage and current */
	u32 votg;
	u32 iotg;
};

struct cps5601x_charger_reg_tab {
	int id;
	u32 addr;
	char *name;
};

static struct cps5601x_charger_reg_tab reg_tab[CPS5601X_REG_NUM + 1] = {
	{0, CPS5601X_REG_00, "PRODUCT_ID"},
	{1, CPS5601X_REG_01, "DEVICE_ID"},
	{2, CPS5601X_REG_02, "CHG_TMR/EN_CHG_TMR/EN_PRECHG_TMR/EN_TRICHG_TMR"
			    "/TMR2X_EN/SYSMIN"},
	{3, CPS5601X_REG_03, "VREG"},
	{4, CPS5601X_REG_04, "ICHG"},
	{5, CPS5601X_REG_05, "VRECHG/EN_TERM/IPRECHG"},
	{6, CPS5601X_REG_06, "TOP_OFF/ITERM"},
	{7, CPS5601X_REG_07, "BFET_OFF/VINDPM"},
	{8, CPS5601X_REG_08, "HVDCP_SET/IINDPM"},
	{9, CPS5601X_REG_09, "VPRECHG/VOTG"},
	{10, CPS5601X_REG_0A, "IBAT_OCP/IOTG"},
	{11, CPS5601X_REG_0B, "WATCHGOD/WD_RST/EN_HIZ/EN_CHG/EN_SYSDISCHG"
			     "/EN_BATDISCHG"},
	{12, CPS5601X_REG_0C, "REG_RST/TREG/FORCE_DPDM/AUTO_DPDM/EN_OTG"
			     "/BATFET_DLY/EN_SHIPMODE/SYS_RST"},
	{13, CPS5601X_REG_0D, "BHOT/BCOLD/DIS_STAT/VINDPM_BAT/VBUS_OVP/DIS_PFM"},
	{14, CPS5601X_REG_0E, "JEITA_VSET/JEITA_ISETH/JEITA_ISETC/EN_TS_BIAS"
			     "/TS_IGNORE"},
	{15, CPS5601X_REG_0F, "IINDPM_STAT/VINDPM_STAT/VSYS_STAT/WD_STAT/PG_STAT"
			     "/DPDM_STAT/BST_FAIL_STAT"},
	{16, CPS5601X_REG_10, "CHG_STAT/VBUS_STAT/BC1.2_DONE_STAT"},
	{17, CPS5601X_REG_11, "TREG_STAT/TRICHG_TMR_STAT/PRECHG_TMR_STAT"
			     "/CHG_TMR_STAT"},
	{18, CPS5601X_REG_12, "VBUS_OVP_STAT/VBAT_OVP_STAT/IBAT_OCP_STAT"
			     "/MOS_OCP_STAT/VSYS_OVP_STAT/OTG_OVP_STAT/OTG_UVP_STAT"},
	{19, CPS5601X_REG_13, "TS_COLD_STAT/TS_COOL_STAT/TS_WARM_STAT/TS_HOT_STAT"
			     "/TSHUT_STAT/BAT_SCP_STAT/OTG_SCP_STAT"},
	{20, CPS5601X_REG_14, "IINDPM_FLAG/VINDPM_FLAG/VSYS_FLAG/WD_FLAG/PG_FLAG"
			     "/DPDM_FLAG/BST_FAIL_FLAG"},
	{21, CPS5601X_REG_15, "TREG_FLAG/TRICHG_TMR_FLAG/PRECHG_TMR_FLAG"
			     "/CHG_TMR_FLAG/CHG_FLAG/VBUS_FLAG/BC1.2_DONE_FLAG"},
	{22, CPS5601X_REG_16, "VBUS_OVP_FLAG/VBAT_OVP_FLAG/IBAT_OCP_FLAG"
			     "/MOS_OCP_FLAG/VSYS_OVP_FLAG/VSYS_UVP_FLAG"
			     "/OTG_OVP_FLAG/OTG_UVP_FLAG"},
	{23, CPS5601X_REG_17, "TS_COLD_FLAG/TS_COOL_FLAG/TS_WARM_FLAG/TS_HOT_FLAG"
			     "/TSHUT_FLAG/BAT_SCP_FLAG/OTG_SCP_FLAG"},
	{24, CPS5601X_REG_18, "IINDPM_MASK/VINDPM_MASK/VSYS_MASK/WD_MASK/PG_MASK"
			     "/DPDM_MASK/BST_FAIL_MASK"},
	{25, CPS5601X_REG_19, "TREG_MASK/TRICHG_TMR_MASK/PRECHG_TMR_MASK"
			     "/CHG_TMR_MASK/CHG_MASK/VBUS_MASK/BC1.2_DONE_MASK"},
	{26, CPS5601X_REG_1A, "VBUS_OVP_MASK/VBAT_OVP_MASK/IBAT_OCP_MASK"
			     "/MOS_OCP_MASK/VSYS_OVP_MASK/VSYS_UVP_MASK"
			     "/OTG_OVP_MASK/OTG_UVP_MASK"},
	{27, CPS5601X_REG_1B, "TS_COLD_MASK/TS_COOL_MASK/TS_WARM_MASK"
			     "/TS_HOT_MASK/TSHUT_MASK/BAT_SCP_MASK/OTG_SCP_MASK"},
	{28, 0, "null"},
};

static void power_path_control(struct cps5601x_charger_info *info)
{
	struct device_node *cmdline_node;
	const char *cmd_line;
	int ret;
	char *match;
	char result[5];

	cmdline_node = of_find_node_by_path("/chosen");
	ret = of_property_read_string(cmdline_node, "bootargs", &cmd_line);
	if (ret) {
		info->disable_power_path = false;
		return;
	}

	if (strncmp(cmd_line, "charger", strlen("charger")) == 0)
		info->disable_power_path = true;

	match = strstr(cmd_line, "androidboot.mode=");
	if (match) {
		memcpy(result, (match + strlen("androidboot.mode=")),
			sizeof(result) - 1);
		if ((!strcmp(result, "cali")) || (!strcmp(result, "auto")))
			info->disable_power_path = true;
	}
}

static int cps5601x_charger_set_limit_current(struct cps5601x_charger_info *info,
					     u32 limit_cur, bool enable);
static u32 cps5601x_charger_get_limit_current(struct cps5601x_charger_info *info,
					     u32 *limit_cur);

static bool cps5601x_charger_is_bat_present(struct cps5601x_charger_info *info)
{
	struct power_supply *psy;
	union power_supply_propval val;
	bool present = false;
	int ret;

	psy = power_supply_get_by_name(CPS5601X_BATTERY_NAME);
	if (!psy) {
		dev_err(info->dev, "Failed to get psy of battery %s\n", CPS5601X_BATTERY_NAME);
		return present;
	}

	val.intval = 0;
	ret = power_supply_get_property(psy, POWER_SUPPLY_PROP_PRESENT,
					&val);
	if (ret == 0 && val.intval)
		present = true;
	power_supply_put(psy);

	if (ret)
		dev_err(info->dev,
			"Failed to get property of present:%d\n", ret);

	return present;
}

static int cps5601x_charger_is_fgu_present(struct cps5601x_charger_info *info)
{
	struct power_supply *psy;

	psy = power_supply_get_by_name(CPS5601X_BATTERY_NAME);
	if (!psy) {
		dev_err(info->dev, "Failed to get psy of battery %s\n", CPS5601X_BATTERY_NAME);
		return -ENODEV;
	}
	power_supply_put(psy);

	return 0;
}

static int cps5601x_read(struct cps5601x_charger_info *info, u8 reg, u8 *data)
{
	int ret;

	ret = i2c_smbus_read_byte_data(info->client, reg);
	if (ret < 0)
		return ret;

	*data = ret;
	return 0;
}

static int cps5601x_write(struct cps5601x_charger_info *info, u8 reg, u8 data)
{
	return i2c_smbus_write_byte_data(info->client, reg, data);
}

static int cps5601x_update_bits(struct cps5601x_charger_info *info, u8 reg,
			       u8 mask, u8 data)
{
	u8 v;
	int ret;

	ret = cps5601x_read(info, reg, &v);
	if (ret < 0)
		return ret;

	v &= ~mask;
	v |= (data & mask);

	return cps5601x_write(info, reg, v);
}

static int
cps5601x_charger_set_vindpm(struct cps5601x_charger_info *info, u32 vol)
{
	u8 reg_val;

	if (vol < (CPS5601X_VINDPM_BASE+ (CPS5601X_VINDPM_MINVAL* CPS5601X_VINDPM_LSB)))
		vol = CPS5601X_VINDPM_BASE + (CPS5601X_VINDPM_MINVAL * CPS5601X_VINDPM_LSB);
	else if (vol > (CPS5601X_VINDPM_BASE + (CPS5601X_VINDPM_MAXVAL * CPS5601X_VINDPM_LSB)))
		vol = CPS5601X_VINDPM_BASE + (CPS5601X_VINDPM_MAXVAL * CPS5601X_VINDPM_LSB);

	reg_val = (vol - CPS5601X_VINDPM_BASE) / CPS5601X_VINDPM_LSB;
	return cps5601x_update_bits(info, CPS5601X_REG_07,
				    CPS5601X_VINDPM_MASK, reg_val << CPS5601X_VINDPM_SHIFT);
}

static int
cps5601x_charger_set_ovp(struct cps5601x_charger_info *info, u32 vol)
{
	u8 reg_val;

	if (vol <= 6500)
		reg_val = CPS5601X_VBUS_OVP_6P5V;
	else if (vol <= 10500)
		reg_val = CPS5601X_VBUS_OVP_10P5V;
	else
		reg_val = CPS5601X_VBUS_OVP_15V;


	return cps5601x_update_bits(info, CPS5601X_REG_0D,
				    CPS5601X_VBUS_OVP_MASK,
				    reg_val << CPS5601X_VBUS_OVP_SHIFT);
}

static int
cps5601x_charger_set_termina_vol(struct cps5601x_charger_info *info, u32 vol)
{
	u8 reg_val;

	if (vol < CPS5601X_VREG_BASE)
		vol = CPS5601X_VREG_BASE;
	else if (vol > (CPS5601X_VREG_BASE + (CPS5601X_VREG_MAXVAL * CPS5601X_VREG_LSB)))
		vol = CPS5601X_VREG_BASE + (CPS5601X_VREG_MAXVAL * CPS5601X_VREG_LSB);

	reg_val = (vol - CPS5601X_VREG_BASE) / CPS5601X_VREG_LSB;

	return cps5601x_update_bits(info, CPS5601X_REG_03,
				    CPS5601X_VREG_MASK, reg_val << CPS5601X_VREG_SHIFT);
}

static int
cps5601x_charger_set_termina_cur(struct cps5601x_charger_info *info, u32 curr)
{
	u8 reg_val;

	if (curr < (CPS5601X_ITERM_BASE + ( CPS5601X_ITERM_MINVAL * CPS5601X_ITERM_LSB)))
		curr = CPS5601X_ITERM_BASE + (CPS5601X_ITERM_MINVAL * CPS5601X_ITERM_LSB);

	else if (curr > (CPS5601X_ITERM_BASE + (CPS5601X_ITERM_MAXVAL * CPS5601X_ITERM_LSB)))
		curr = CPS5601X_ITERM_BASE + (CPS5601X_ITERM_MAXVAL * CPS5601X_ITERM_LSB);

	reg_val = (curr - CPS5601X_ITERM_BASE) / CPS5601X_ITERM_LSB;

	return cps5601x_update_bits(info, CPS5601X_REG_06,
				    CPS5601X_ITERM_MASK, reg_val << CPS5601X_ITERM_SHIFT);
}

static int cps5601x_reset_chip(struct cps5601x_charger_info *info)
{
	u8 val = CPS5601X_REG_RST_RESET << CPS5601X_REG_RST_SHIFT;

	return cps5601x_update_bits(info, CPS5601X_REG_0C, CPS5601X_REG_RST_MASK, val);
}

static int cps5601x_set_otg_current(struct cps5601x_charger_info *info,
				    u32 curr)
{
	u8 val = 0;

	curr /= 1000;	//uA to mA
	if (curr < CPS5601X_IOTG_BASE + (CPS5601X_IOTG_MINVAL * CPS5601X_IOTG_LSB))
		curr = CPS5601X_IOTG_BASE + (CPS5601X_IOTG_MINVAL * CPS5601X_IOTG_LSB);
	else if (curr > CPS5601X_IOTG_BASE + (CPS5601X_IOTG_MAXVAL * CPS5601X_IOTG_LSB))
		curr = CPS5601X_IOTG_BASE + (CPS5601X_IOTG_MAXVAL * CPS5601X_IOTG_LSB);

	val = ((curr - CPS5601X_IOTG_BASE) / CPS5601X_IOTG_LSB);

	return cps5601x_update_bits(info, CPS5601X_REG_0A, CPS5601X_IOTG_MASK,
				    val << CPS5601X_IOTG_SHIFT);
}

static int cps5601x_set_otg_voltage(struct cps5601x_charger_info *info,
				    u32 volt)
{
	u8 val = 0;

	volt /= 1000;	//uV to mV
	if (volt < CPS5601X_VOTG_BASE)
		volt = CPS5601X_VOTG_BASE;
	else if (volt > CPS5601X_VOTG_BASE + (CPS5601X_VOTG_MAXVAL * CPS5601X_VOTG_LSB))
		volt = CPS5601X_VOTG_BASE + (CPS5601X_VOTG_MAXVAL * CPS5601X_VOTG_LSB);

	val = ((volt - CPS5601X_VOTG_BASE) / CPS5601X_VOTG_LSB) << CPS5601X_VOTG_SHIFT;

	return cps5601x_update_bits(info, CPS5601X_REG_09, CPS5601X_VOTG_MASK, val);
}

static int cps5601x_mask_some_irq(struct cps5601x_charger_info *info)
{
	int ret = 0;
	u8 mask_val = 0;

	mask_val = CPS5601X_IINDPM_MK_MASK | CPS5601X_VINDPM_MK_MASK |
		   CPS5601X_VSYS_MK_MASK | CPS5601X_DPDM_MK_MASK;
	ret = cps5601x_update_bits(info, CPS5601X_REG_18, mask_val, mask_val);
	if (ret) {
		dev_err(info->dev, "Set mask reg18 failed\n");
		return ret;
	}

	mask_val = CPS5601X_TREG_MK_MASK | CPS5601X_BC1P2_DONE_MK_MASK;
	ret = cps5601x_update_bits(info, CPS5601X_REG_19, mask_val, mask_val);
	if (ret) {
		dev_err(info->dev, "Set mask reg19 failed\n");
		return ret;
	}

	return ret;
}

static int cps5601x_charger_hw_init(struct cps5601x_charger_info *info)
{
	struct sprd_battery_info bat_info = {};
	int voltage_max_microvolt, termination_cur;
	int ret;

	ret = sprd_battery_get_battery_info(info->psy_usb, &bat_info);
	if (ret) {
		dev_warn(info->dev, "no battery information is supplied\n");

		info->cur.sdp_limit = 500000;
		info->cur.sdp_cur = 500000;
		info->cur.dcp_limit = 1500000;
		info->cur.dcp_cur = 1500000;
		info->cur.cdp_limit = 1000000;
		info->cur.cdp_cur = 1000000;
		info->cur.unknown_limit = 1000000;
		info->cur.unknown_cur = 1000000;

		/*
		 * If no battery information is supplied, we should set
		 * default charge termination current to 120 mA, and default
		 * charge termination voltage to 4.44V.
		 */
		voltage_max_microvolt = 4440;
		termination_cur = 120;
		info->termination_cur = termination_cur;
	} else {
		info->cur.sdp_limit = bat_info.cur.sdp_limit;
		info->cur.sdp_cur = bat_info.cur.sdp_cur;
		info->cur.dcp_limit = bat_info.cur.dcp_limit;
		info->cur.dcp_cur = bat_info.cur.dcp_cur;
		info->cur.cdp_limit = bat_info.cur.cdp_limit;
		info->cur.cdp_cur = bat_info.cur.cdp_cur;
		info->cur.unknown_limit = bat_info.cur.unknown_limit;
		info->cur.unknown_cur = bat_info.cur.unknown_cur;
		info->cur.fchg_limit = bat_info.cur.fchg_limit;
		info->cur.fchg_cur = bat_info.cur.fchg_cur;

		voltage_max_microvolt = bat_info.constant_charge_voltage_max_uv / 1000;
		termination_cur = bat_info.charge_term_current_ua / 1000;
		info->termination_cur = termination_cur;
		sprd_battery_put_battery_info(info->psy_usb, &bat_info);
	}

	ret = cps5601x_reset_chip(info);
	if (ret) {
		dev_err(info->dev, "reset cps5601x failed\n");
		return ret;
	}

	if (info->role == CPS5601X_ROLE_MASTER_DEFAULT) {
		ret = cps5601x_charger_set_ovp(info, CPS5601X_FCHG_OVP_6V);
		if (ret) {
			dev_err(info->dev, "set cps5601x ovp failed\n");
			return ret;
		}
	} else if (info->role == CPS5601X_ROLE_SLAVE) {
		ret = cps5601x_charger_set_ovp(info, CPS5601X_FCHG_OVP_9V);
		if (ret) {
			dev_err(info->dev, "set cps5601x slave ovp failed\n");
			return ret;
		}
	}

	ret = cps5601x_charger_set_vindpm(info, voltage_max_microvolt);
	if (ret) {
		dev_err(info->dev, "set cps5601x vindpm vol failed\n");
		return ret;
	}

	ret = cps5601x_charger_set_termina_vol(info, voltage_max_microvolt);
	if (ret) {
		dev_err(info->dev, "set cps5601x terminal vol failed\n");
		return ret;
	}

	ret = cps5601x_charger_set_termina_cur(info, termination_cur);
	if (ret) {
		dev_err(info->dev, "set cps5601x terminal cur failed\n");
		return ret;
	}

	ret = device_property_read_u32(info->dev,
				       "otg-voltage-microvolt",
				       &info->votg);
	if (ret)
		info->votg = CPS5601X_VOTG_DEF_uV;

	ret = device_property_read_u32(info->dev,
				       "otg-current-microamp",
				       &info->iotg);
	if (ret)
		info->iotg = CPS5601X_IOTG_DEF_uA;

	ret = cps5601x_set_otg_voltage(info, info->votg);
	if (ret) {
		dev_err(info->dev, "set cps5601x otg voltage failed\n");
		return ret;
	}

	ret = cps5601x_set_otg_current(info, info->iotg);
	if (ret) {
		dev_err(info->dev, "set cps5601x otg current failed\n");
		return ret;
	}

	ret = cps5601x_charger_set_limit_current(info, info->cur.unknown_cur, false);
	if (ret) {
		dev_err(info->dev, "set cps5601x limit current failed\n");
		return ret;
	}

	/** we need not dpdm detect on sprd, so just disable it */
	ret = cps5601x_update_bits(info, CPS5601X_REG_0C,
				   CPS5601X_AUTO_DPDM_MASK,
				   CPS5601X_AUTO_DPDM_DISABLE << CPS5601X_AUTO_DPDM_SHIFT);
	if (ret) {
		dev_err(info->dev, "Disable auto_dpdm failed\n");
		return ret;
	}

	/** ignore TS status */
	ret = cps5601x_update_bits(info, CPS5601X_REG_0E,
				   CPS5601X_TS_IGNORE_MASK,
				   CPS5601X_TS_IGNORE << CPS5601X_TS_IGNORE_SHIFT);
	if (ret) {
		dev_err(info->dev, "Ignore TS failed\n");
		return ret;
	}

	/* set recharge voltage threshold */
	ret = cps5601x_update_bits(info, CPS5601X_REG_05,
				   CPS5601X_VRECHG_MASK,
				   CPS5601X_VRECHG_200MV << CPS5601X_VRECHG_SHIFT);
	if (ret) {
		dev_err(info->dev, "set recharge vol failed\n");
		return ret;
	}

	/** mask some interrupt event */
	ret = cps5601x_mask_some_irq(info);
	if (ret)
		return ret;


	info->current_charge_limit_cur = CPS5601X_ICHG_LSB * 1000;
	info->current_input_limit_cur = CPS5601X_IINDPM_LSB * 1000;

	return ret;
}

static int
cps5601x_charger_get_charge_voltage(struct cps5601x_charger_info *info,
				   u32 *charge_vol)
{
	struct power_supply *psy;
	union power_supply_propval val;
	int ret;

	psy = power_supply_get_by_name(CPS5601X_BATTERY_NAME);
	if (!psy) {
		dev_err(info->dev, "failed to get psy %s\n", CPS5601X_BATTERY_NAME);
		return -ENODEV;
	}

	val.intval = 0;
	ret = power_supply_get_property(psy,
					POWER_SUPPLY_PROP_CONSTANT_CHARGE_VOLTAGE,
					&val);
	power_supply_put(psy);
	if (ret) {
		dev_err(info->dev, "failed to get CONSTANT_CHARGE_VOLTAGE\n");
		return ret;
	}

	*charge_vol = val.intval;

	return 0;
}

static int cps5601x_enable_hiz_mode(struct cps5601x_charger_info *info)
{
	int ret = 0;

	ret = cps5601x_update_bits(info, CPS5601X_REG_0B,
				   CPS5601X_EN_HIZ_MASK,
				   CPS5601X_EN_HIZ_ENABLE << CPS5601X_EN_HIZ_SHIFT);
	if (ret)
		dev_err(info->dev, "failed on %s", __func__);

	return ret;
}

static int cps5601x_exit_hiz_mode(struct cps5601x_charger_info *info)
{

	int ret = 0;

	ret = cps5601x_update_bits(info, CPS5601X_REG_0B, CPS5601X_EN_HIZ_MASK,
				   CPS5601X_EN_HIZ_DISABLE << CPS5601X_EN_HIZ_SHIFT);
	if (ret)
		dev_err(info->dev, "failed on %s", __func__);

	return ret;
}

static int cps5601x_get_hiz_mode(struct cps5601x_charger_info *info, u8 *state)
{
	u8 val;
	int ret = 0;

	ret = cps5601x_read(info, CPS5601X_REG_0B, &val);
	*state = (val & CPS5601X_EN_HIZ_MASK) >> CPS5601X_EN_HIZ_SHIFT;

	return ret;
}

static int cps5601x_set_watchdog(struct cps5601x_charger_info *info, u8 timeout)
{
	u8 val;

	val = (timeout - CPS5601X_WATCHDOG_BASE) / CPS5601X_WATCHDOG_LSB;
	val <<= CPS5601X_WATCHDOG_SHIFT;

	return cps5601x_update_bits(info, CPS5601X_REG_0B,
				    CPS5601X_WATCHDOG_MASK, val);

}

int cps5601x_disable_watchdog_timer(struct cps5601x_charger_info *info)
{
	u8 val = CPS5601X_WATCHDOG_DISABLE << CPS5601X_WATCHDOG_SHIFT;

	return cps5601x_update_bits(info, CPS5601X_REG_0B,
				    CPS5601X_WATCHDOG_MASK, val);
}

static int cps5601x_charger_feed_watchdog(struct cps5601x_charger_info *info)
{
	int ret = 0;

	return cps5601x_update_bits(info, CPS5601X_REG_0B,
				    CPS5601X_WD_RST_MASK,
				    CPS5601X_WD_RST_RESET << CPS5601X_WD_RST_SHIFT);
	if (ret) {
		dev_err(info->dev, "%s, reset cps5601x wdt failed\n", __func__);
		return ret;
	}

	if (info->otg_enable)
		return ret;

	ret = cps5601x_charger_set_limit_current(info, 0, true);
	if (ret)
		dev_err(info->dev, "set limit cur failed\n");

	return ret;
}

static int cps5601x_enable_charger(struct cps5601x_charger_info *info)
{
	int ret;

	u8 val = CPS5601X_EN_CHG_ENABLE << CPS5601X_EN_CHG_SHIFT;

	ret = cps5601x_update_bits(info, CPS5601X_REG_0B,
				   CPS5601X_EN_CHG_MASK, val);
	return ret;
}

static int cps5601x_disable_charger(struct cps5601x_charger_info *info)
{
	int ret;
	u8 val = CPS5601X_EN_CHG_DISABLE << CPS5601X_EN_CHG_SHIFT;

	ret = cps5601x_update_bits(info, CPS5601X_REG_0B,
				   CPS5601X_EN_CHG_MASK, val);
	return ret;
}

static int cps5601x_charger_start_charge(struct cps5601x_charger_info *info)
{
	int ret = 0;

	ret = cps5601x_exit_hiz_mode(info);
	if (ret)
		dev_err(info->dev, "disable HIZ mode failed\n");

	ret = cps5601x_set_watchdog(info, CPS5601X_WATCHDOG_LSB);
	if (ret) {
		dev_err(info->dev, "Failed to enable cps5601x watchdog\n");
		return ret;
	}

	if (info->role == CPS5601X_ROLE_MASTER_DEFAULT) {
		ret = regmap_update_bits(info->pmic, info->charger_pd,
					 info->charger_pd_mask, 0);
		if (ret) {
			dev_err(info->dev, "enable cps5601x charge failed\n");
			return ret;
		}

		ret = cps5601x_enable_charger(info);
		if (ret) {
			dev_err(info->dev, "enable cps5601x charge en failed\n");
			return ret;
		}
	} else if (info->role == CPS5601X_ROLE_SLAVE) {
		gpiod_set_value_cansleep(info->gpiod, 0);
	}

	ret = cps5601x_charger_set_limit_current(info, info->last_limit_cur, false);
	if (ret) {
		dev_err(info->dev, "failed to set limit current\n");
		return ret;
	}

	ret = cps5601x_charger_set_termina_cur(info, info->termination_cur);
	if (ret)
		dev_err(info->dev, "set cps5601x terminal cur failed\n");

	return ret;
}

static void cps5601x_charger_stop_charge(struct cps5601x_charger_info *info, bool present)
{
	int ret;

	if (info->role == CPS5601X_ROLE_MASTER_DEFAULT) {
		if (!present || info->need_disable_Q1) {
			ret = cps5601x_enable_hiz_mode(info);
			if (ret)
				dev_err(info->dev, "enable HIZ mode failed\n");

			info->need_disable_Q1 = false;
		}

		ret = regmap_update_bits(info->pmic, info->charger_pd,
					 info->charger_pd_mask,
					 info->charger_pd_mask);
		if (ret)
			dev_err(info->dev, "disable cps5601x charge failed\n");

		if (info->is_wireless_charge) {
			ret = cps5601x_disable_charger(info);
			if (ret)
				dev_err(info->dev, "disable cps5601x charge en failed\n");
		}
	} else if (info->role == CPS5601X_ROLE_SLAVE) {
		ret = cps5601x_enable_hiz_mode(info);
		if (ret)
			dev_err(info->dev, "enable HIZ mode failed\n");

		gpiod_set_value_cansleep(info->gpiod, 1);
	}

	if (info->disable_power_path) {
		ret = cps5601x_enable_hiz_mode(info);
		if (ret)
			dev_err(info->dev, "Failed to disable power path\n");
	}

	ret = cps5601x_disable_watchdog_timer(info);
	if (ret)
		dev_err(info->dev, "Failed to disable cps5601x watchdog\n");
}

static int cps5601x_charger_set_current(struct cps5601x_charger_info *info, u32 curr)
{
	u8 reg_val;

	curr /= 1000;	//uA to mA

	if (curr < (CPS5601X_ICHG_BASE + (CPS5601X_ICHG_MINVAL * CPS5601X_ICHG_LSB)))
		curr = CPS5601X_ICHG_BASE + (CPS5601X_ICHG_MINVAL * CPS5601X_ICHG_LSB);
	else if (curr > (CPS5601X_ICHG_BASE + (CPS5601X_ICHG_MAXVAL * CPS5601X_ICHG_LSB)))
		curr = CPS5601X_ICHG_BASE + (CPS5601X_ICHG_MAXVAL * CPS5601X_ICHG_LSB);

	reg_val = (curr - CPS5601X_ICHG_BASE) / CPS5601X_ICHG_LSB;
	dev_info(info->dev, "Set charge current %d\n", curr);

	return cps5601x_update_bits(info, CPS5601X_REG_04,
				    CPS5601X_ICHG_MASK,
				    reg_val << CPS5601X_ICHG_SHIFT);
}

static int cps5601x_charger_get_current(struct cps5601x_charger_info *info, u32 *curr)
{
	u8 reg_val;
	int ichg;
	int ret;

	ret = cps5601x_read(info, CPS5601X_REG_04, &reg_val);
	if (!ret) {
		ichg = (reg_val & CPS5601X_ICHG_MASK) >> CPS5601X_ICHG_SHIFT;
		ichg = ichg * CPS5601X_ICHG_LSB + CPS5601X_ICHG_BASE;
		*curr = ichg * 1000;
	}

	dev_dbg(info->dev, "%s, charge curr = %d\n", __func__, *curr);
	return ret;
}

static int cps5601x_charger_set_limit_current(struct cps5601x_charger_info *info,
					     u32 limit_cur, bool enable)
{
	u8 reg_val;
	int ret = 0;

	mutex_lock(&info->input_limit_cur_lock);
	if (enable) {
		ret = cps5601x_charger_get_limit_current(info, &limit_cur);
		if (ret) {
			dev_err(info->dev, "get limit cur failed\n");
			goto out;
		}

		if (limit_cur == info->actual_limit_cur)
			goto out;

		limit_cur = info->actual_limit_cur;
	}

	limit_cur /= 1000; 	//uA to mA
	if (limit_cur < CPS5601X_IINDPM_BASE + (CPS5601X_IINDPM_MINVAL * CPS5601X_IINDPM_LSB))
		limit_cur = CPS5601X_IINDPM_BASE + (CPS5601X_IINDPM_MINVAL * CPS5601X_IINDPM_LSB);
	else if (limit_cur > CPS5601X_IINDPM_BASE + (CPS5601X_IINDPM_MAXVAL * CPS5601X_IINDPM_LSB))
		limit_cur = CPS5601X_IINDPM_BASE + (CPS5601X_IINDPM_MAXVAL * CPS5601X_IINDPM_LSB);

	info->last_limit_cur = limit_cur * 1000;
	reg_val = (limit_cur - CPS5601X_IINDPM_BASE) / CPS5601X_IINDPM_LSB;
	info->actual_limit_cur = reg_val * CPS5601X_IINDPM_LSB + CPS5601X_IINDPM_BASE;
	info->actual_limit_cur *= 1000;

	dev_info(info->dev, "set limit current %u, actual_limit_cur = %u, enable: %d\n",
		 info->last_limit_cur, info->last_limit_cur, enable);

	ret = cps5601x_update_bits(info, CPS5601X_REG_08, CPS5601X_IINDPM_MASK,
				   reg_val << CPS5601X_IINDPM_SHIFT);

out:
	mutex_unlock(&info->input_limit_cur_lock);
	return ret;
}

static u32 cps5601x_charger_get_limit_current(struct cps5601x_charger_info *info, u32 *limit_cur)
{
	u8 reg_val;
	int ret;
	int icl;

	ret = cps5601x_read(info, CPS5601X_REG_08, &reg_val);
	if (!ret) {
		icl = (reg_val & CPS5601X_IINDPM_MASK) >> CPS5601X_IINDPM_SHIFT;
		icl = icl * CPS5601X_IINDPM_LSB + CPS5601X_IINDPM_BASE;
		*limit_cur = icl * 1000;
	}

	dev_dbg(info->dev, "%s, indpm curr = %u\n", __func__, *limit_cur);
	return ret;
}

static int cps5601x_charger_get_health(struct cps5601x_charger_info *info, u32 *health)
{
	*health = POWER_SUPPLY_HEALTH_GOOD;

	return 0;
}

static void cps5601x_dump_register(struct cps5601x_charger_info *info)
{
	int i, ret, len, idx = 0;
	u8 reg_val;
	char buf[20 * CPS5601X_REG_NUM];

	memset(buf, '\0', sizeof(buf));
	for (i = 0; i < CPS5601X_REG_NUM; i++) {
		ret = cps5601x_read(info,  reg_tab[i].addr, &reg_val);
		if (ret == 0) {
			len = snprintf(buf + idx, sizeof(buf) - idx,
				       "[REG_0x%.2x]=0x%.2x  ",
				       reg_tab[i].addr, reg_val);
			idx += len;
		}
	}

	dev_info(info->dev, "%s: %s", __func__, buf);
}

static irqreturn_t cps5601x_int_handler(int irq, void *dev_id)
{
	struct cps5601x_charger_info *info = dev_id;

	if (!info) {
		pr_err("%s:line%d: NULL pointer!!!\n", __func__, __LINE__);
		return IRQ_HANDLED;
	}

	dev_info(info->dev, "interrupt occurs\n");
	cps5601x_dump_register(info);

	return IRQ_HANDLED;
}

static int cps5601x_charger_get_status(struct cps5601x_charger_info *info)
{
	if (info->charging)
		return POWER_SUPPLY_STATUS_CHARGING;
	else
		return POWER_SUPPLY_STATUS_NOT_CHARGING;
}

static bool cps5601x_charger_get_power_path_status(struct cps5601x_charger_info *info)
{
	u8 value;
	int ret;
	bool power_path_enabled = true;

	ret = cps5601x_get_hiz_mode(info, &value);
	if (ret < 0) {
		dev_err(info->dev, "Fail to get power path status, ret = %d\n", ret);
		return power_path_enabled;
	}

	if (value)
		power_path_enabled = false;

	return power_path_enabled;
}

static int cps5601x_charger_set_power_path_status(struct cps5601x_charger_info *info, bool enable)
{
	int ret = 0;

	if (enable)
		ret = cps5601x_exit_hiz_mode(info);
	else
		ret = cps5601x_enable_hiz_mode(info);

	if (ret)
		dev_err(info->dev, "%s HIZ mode failed, ret = %d\n",
			enable ? "Enable" : "Disable", ret);

	return ret;
}

static int cps5601x_charger_check_power_path_status(struct cps5601x_charger_info *info)
{
	int ret = 0;

	if (info->disable_power_path)
		return 0;

	if (cps5601x_charger_get_power_path_status(info))
		return 0;

	dev_info(info->dev, "%s:line%d, disable HIZ\n", __func__, __LINE__);

	ret = cps5601x_enable_hiz_mode(info);

	return ret;
}

static void cps5601x_check_wireless_charge(struct cps5601x_charger_info *info, bool enable)
{
	int ret;

	if (!enable)
		cancel_delayed_work_sync(&info->cur_work);

	if (info->is_wireless_charge && enable) {
		cancel_delayed_work_sync(&info->cur_work);
		ret = cps5601x_charger_set_current(info, info->current_charge_limit_cur);
		if (ret < 0)
			dev_err(info->dev, "%s:set charge current failed\n", __func__);

		ret = cps5601x_charger_set_current(info, info->current_input_limit_cur);
		if (ret < 0)
			dev_err(info->dev, "%s:set charge current failed\n", __func__);

		pm_wakeup_event(info->dev, CPS5601X_WAKE_UP_MS);
		schedule_delayed_work(&info->cur_work, CPS5601X_CURRENT_WORK_MS);
	} else if (info->is_wireless_charge && !enable) {
		info->new_charge_limit_cur = info->current_charge_limit_cur;
		info->current_charge_limit_cur = CPS5601X_ICHG_LSB * 1000;
		info->new_input_limit_cur = info->current_input_limit_cur;
		info->current_input_limit_cur = CPS5601X_IINDPM_LSB * 1000;
	} else if (!info->is_wireless_charge && !enable) {
		info->new_charge_limit_cur = CPS5601X_ICHG_LSB * 1000;
		info->current_charge_limit_cur = CPS5601X_ICHG_LSB * 1000;
		info->new_input_limit_cur = CPS5601X_IINDPM_LSB * 1000;
		info->current_input_limit_cur = CPS5601X_IINDPM_LSB * 1000;
	}
}

static int cps5601x_charger_set_status(struct cps5601x_charger_info *info,
				       int val, u32 input_vol, bool bat_present)
{
	int ret = 0;

	if (val == CM_FAST_CHARGE_OVP_ENABLE_CMD) {
		ret = cps5601x_charger_set_ovp(info, CPS5601X_FCHG_OVP_9V);
		if (ret) {
			dev_err(info->dev, "failed to set fast charge 9V ovp\n");
			return ret;
		}
	} else if (val == CM_FAST_CHARGE_OVP_DISABLE_CMD) {
		ret = cps5601x_charger_set_ovp(info, CPS5601X_FCHG_OVP_6V);
		if (ret) {
			dev_err(info->dev, "failed to set fast charge 5V ovp\n");
			return ret;
		}
		if (info->role == CPS5601X_ROLE_MASTER_DEFAULT) {
			if (input_vol > CPS5601X_FAST_CHARGER_VOLTAGE_MAX)
				info->need_disable_Q1 = true;
		}
	} else if ((val == false) &&
		   (info->role == CPS5601X_ROLE_MASTER_DEFAULT)) {
		if (input_vol > CPS5601X_NORMAL_CHARGER_VOLTAGE_MAX)
			info->need_disable_Q1 = true;
	}

	if (val > CM_FAST_CHARGE_NORMAL_CMD)
		return 0;

	if (!val && info->charging) {
		cps5601x_check_wireless_charge(info, false);
		cps5601x_charger_stop_charge(info, bat_present);
		info->charging = false;
	} else if (val && !info->charging) {
		cps5601x_check_wireless_charge(info, true);
		ret = cps5601x_charger_start_charge(info);
		if (ret)
			dev_err(info->dev, "start charge failed\n");
		else
			info->charging = true;
	}

	return ret;
}

static void cps5601x_current_work(struct work_struct *data)
{
	struct delayed_work *dwork = to_delayed_work(data);
	struct cps5601x_charger_info *info =
		container_of(dwork, struct cps5601x_charger_info, cur_work);
	int ret = 0;
	bool need_return = false;

	if (!info) {
		pr_err("%s:line%d: NULL pointer!!!\n", __func__, __LINE__);
		return;
	}

	if (info->current_charge_limit_cur > info->new_charge_limit_cur) {
		ret = cps5601x_charger_set_current(info, info->new_charge_limit_cur);
		if (ret < 0)
			dev_err(info->dev, "%s: set charge limit cur failed\n", __func__);
		return;
	}

	if (info->current_input_limit_cur > info->new_input_limit_cur) {
		ret = cps5601x_charger_set_limit_current(info, info->new_input_limit_cur, false);
		if (ret < 0)
			dev_err(info->dev, "%s: set input limit cur failed\n", __func__);
		return;
	}

	if (info->current_charge_limit_cur + CPS5601X_ICHG_LSB * 1000 <=
	    info->new_charge_limit_cur)
		info->current_charge_limit_cur += CPS5601X_ICHG_LSB * 1000;
	else
		need_return = true;

	if (info->current_input_limit_cur + CPS5601X_IINDPM_LSB * 1000 <=
	    info->new_input_limit_cur)
		info->current_input_limit_cur += CPS5601X_IINDPM_LSB * 1000;
	else if (need_return)
		return;

	ret = cps5601x_charger_set_current(info, info->current_charge_limit_cur);
	if (ret < 0) {
		dev_err(info->dev, "set charge limit current failed\n");
		return;
	}

	ret = cps5601x_charger_set_limit_current(info, info->current_input_limit_cur, false);
	if (ret < 0) {
		dev_err(info->dev, "set input limit current failed\n");
		return;
	}

	dev_info(info->dev, "set charge_limit_cur %duA, input_limit_curr %duA\n",
		 info->current_charge_limit_cur, info->current_input_limit_cur);

	schedule_delayed_work(&info->cur_work, CPS5601X_CURRENT_WORK_MS);
}

static int cps5601x_charger_usb_get_property(struct power_supply *psy,
					    enum power_supply_property psp,
					    union power_supply_propval *val)
{
	struct cps5601x_charger_info *info = power_supply_get_drvdata(psy);
	u32 cur = 0, health, enabled = 0;
	int ret = 0;

	if (!info) {
		pr_err("%s:line%d: NULL pointer!!!\n", __func__, __LINE__);
		return -EINVAL;
	}

	mutex_lock(&info->lock);

	switch (psp) {
	case POWER_SUPPLY_PROP_STATUS:
		if (val->intval == CM_POWER_PATH_ENABLE_CMD ||
		    val->intval == CM_POWER_PATH_DISABLE_CMD) {
			val->intval = cps5601x_charger_get_power_path_status(info);
			break;
		}

		val->intval = cps5601x_charger_get_status(info);
		break;

	case POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT:
		if (!info->charging) {
			val->intval = 0;
		} else {
			ret = cps5601x_charger_get_current(info, &cur);
			if (ret)
				goto out;

			val->intval = cur;
		}
		break;

	case POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT:
		if (!info->charging) {
			val->intval = 0;
		} else {
			ret = cps5601x_charger_get_limit_current(info, &cur);
			if (ret)
				goto out;

			val->intval = cur;
		}
		break;

	case POWER_SUPPLY_PROP_HEALTH:
		if (info->charging) {
			val->intval = 0;
		} else {
			ret = cps5601x_charger_get_health(info, &health);
			if (ret)
				goto out;

			val->intval = health;
		}
		break;

	case POWER_SUPPLY_PROP_CALIBRATE:
		if (info->role == CPS5601X_ROLE_MASTER_DEFAULT) {
			ret = regmap_read(info->pmic, info->charger_pd, &enabled);
			if (ret) {
				dev_err(info->dev, "get cps5601x charge status failed\n");
				goto out;
			}
			val->intval = !(enabled & info->charger_pd_mask);
		} else if (info->role == CPS5601X_ROLE_SLAVE) {
			enabled = gpiod_get_value_cansleep(info->gpiod);
			val->intval = !enabled;
		}

		break;
	default:
		ret = -EINVAL;
	}

out:
	mutex_unlock(&info->lock);
	return ret;
}

static int cps5601x_charger_usb_set_property(struct power_supply *psy,
					    enum power_supply_property psp,
					    const union power_supply_propval *val)
{
	struct cps5601x_charger_info *info = power_supply_get_drvdata(psy);
	int ret = 0;
	u32 input_vol;
	bool bat_present;

	if (!info) {
		pr_err("%s:line%d: NULL pointer!!!\n", __func__, __LINE__);
		return -EINVAL;
	}

	/*
	 * input_vol and bat_present should be assigned a value, only if psp is
	 * POWER_SUPPLY_PROP_STATUS and POWER_SUPPLY_PROP_CALIBRATE.
	 */
	if (psp == POWER_SUPPLY_PROP_STATUS || psp == POWER_SUPPLY_PROP_CALIBRATE) {
		bat_present = cps5601x_charger_is_bat_present(info);
		ret = cps5601x_charger_get_charge_voltage(info, &input_vol);
		if (ret) {
			input_vol = 0;
			dev_err(info->dev, "failed to get charge voltage! ret = %d\n", ret);
		}
	}

	mutex_lock(&info->lock);

	switch (psp) {
	case POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT:
		if (info->is_wireless_charge) {
			cancel_delayed_work_sync(&info->cur_work);
			info->new_charge_limit_cur = val->intval;
			pm_wakeup_event(info->dev, CPS5601X_WAKE_UP_MS);
			schedule_delayed_work(&info->cur_work, CPS5601X_CURRENT_WORK_MS * 2);
			break;
		}

		ret = cps5601x_charger_set_current(info, val->intval);
		if (ret < 0)
			dev_err(info->dev, "set charge current failed\n");
		break;
	case POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT:
		if (info->is_wireless_charge) {
			cancel_delayed_work_sync(&info->cur_work);
			info->new_input_limit_cur = val->intval;
			pm_wakeup_event(info->dev, CPS5601X_WAKE_UP_MS);
			schedule_delayed_work(&info->cur_work, CPS5601X_CURRENT_WORK_MS * 2);
			break;
		}

		ret = cps5601x_charger_set_limit_current(info, val->intval, false);
		if (ret < 0)
			dev_err(info->dev, "set input current limit failed\n");
		break;

	case POWER_SUPPLY_PROP_STATUS:
		if (val->intval == CM_POWER_PATH_ENABLE_CMD) {
			ret = cps5601x_charger_set_power_path_status(info, true);
			break;
		} else if (val->intval == CM_POWER_PATH_DISABLE_CMD) {
			ret = cps5601x_charger_set_power_path_status(info, false);
			break;
		}

		ret = cps5601x_charger_set_status(info, val->intval, input_vol, bat_present);
		if (ret < 0)
			dev_err(info->dev, "set charge status failed\n");
		break;

	case POWER_SUPPLY_PROP_CONSTANT_CHARGE_VOLTAGE_MAX:
		ret = cps5601x_charger_set_termina_vol(info, val->intval / 1000);
		if (ret < 0)
			dev_err(info->dev, "failed to set terminate voltage\n");
		break;

	case POWER_SUPPLY_PROP_CALIBRATE:
		if (val->intval == true) {
			cps5601x_check_wireless_charge(info, true);
			ret = cps5601x_charger_start_charge(info);
			if (ret)
				dev_err(info->dev, "start charge failed\n");
		} else if (val->intval == false) {
			cps5601x_check_wireless_charge(info, false);
			cps5601x_charger_stop_charge(info, bat_present);
		}
		break;
	case POWER_SUPPLY_PROP_TYPE:
		if (val->intval == POWER_SUPPLY_WIRELESS_CHARGER_TYPE_BPP) {
			info->is_wireless_charge = true;
			ret = cps5601x_charger_set_ovp(info, CPS5601X_FCHG_OVP_6V);
		} else if (val->intval == POWER_SUPPLY_WIRELESS_CHARGER_TYPE_EPP) {
			info->is_wireless_charge = true;
			ret = cps5601x_charger_set_ovp(info, CPS5601X_FCHG_OVP_14V);
		} else if (val->intval == CM_CHARGER_TYPE_PUMP) {
			info->is_wireless_charge = false;
			ret = cps5601x_charger_set_ovp(info, CPS5601X_FCHG_OVP_9V);
		} else {
			info->is_wireless_charge = false;
			ret = cps5601x_charger_set_ovp(info, CPS5601X_FCHG_OVP_6V);
		}
		if (ret)
			dev_err(info->dev, "failed to set fast charge ovp\n");

		break;
	case POWER_SUPPLY_PROP_PRESENT:
		info->is_charger_online = val->intval;
		if (val->intval == true) {
			schedule_delayed_work(&info->wdt_work, 0);
		} else {
			info->actual_limit_cur = 0;
			cancel_delayed_work_sync(&info->wdt_work);
		}
		break;
	default:
		ret = -EINVAL;
	}

	mutex_unlock(&info->lock);
	return ret;
}

static int cps5601x_charger_property_is_writeable(struct power_supply *psy,
						 enum power_supply_property psp)
{
	int ret;

	switch (psp) {
	case POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT:
	case POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT:
	case POWER_SUPPLY_PROP_CALIBRATE:
	case POWER_SUPPLY_PROP_TYPE:
	case POWER_SUPPLY_PROP_STATUS:
	case POWER_SUPPLY_PROP_PRESENT:
		ret = 1;
		break;

	default:
		ret = 0;
	}

	return ret;
}

static enum power_supply_property cps5601x_usb_props[] = {
	POWER_SUPPLY_PROP_STATUS,
	POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT,
	POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT,
	POWER_SUPPLY_PROP_HEALTH,
	POWER_SUPPLY_PROP_CALIBRATE,
	POWER_SUPPLY_PROP_TYPE,
};

static const struct power_supply_desc cps5601x_charger_desc = {
	.name			= "cps5601x_charger",
	.type			= POWER_SUPPLY_TYPE_UNKNOWN,
	.properties		= cps5601x_usb_props,
	.num_properties		= ARRAY_SIZE(cps5601x_usb_props),
	.get_property		= cps5601x_charger_usb_get_property,
	.set_property		= cps5601x_charger_usb_set_property,
	.property_is_writeable	= cps5601x_charger_property_is_writeable,
};

static const struct power_supply_desc cps5601x_slave_charger_desc = {
	.name			= "cps5601x_slave_charger",
	.type			= POWER_SUPPLY_TYPE_UNKNOWN,
	.properties		= cps5601x_usb_props,
	.num_properties		= ARRAY_SIZE(cps5601x_usb_props),
	.get_property		= cps5601x_charger_usb_get_property,
	.set_property		= cps5601x_charger_usb_set_property,
	.property_is_writeable	= cps5601x_charger_property_is_writeable,
};

static ssize_t cps5601x_register_value_show(struct device *dev,
					   struct device_attribute *attr,
					   char *buf)
{
	struct cps5601x_charger_sysfs *cps5601x_sysfs =
		container_of(attr, struct cps5601x_charger_sysfs,
			     attr_cps5601x_reg_val);
	struct cps5601x_charger_info *info =  cps5601x_sysfs->info;
	u8 val;
	int ret;

	if (!info)
		return snprintf(buf, PAGE_SIZE, "%s  cps5601x_sysfs->info is null\n", __func__);

	ret = cps5601x_read(info, reg_tab[info->reg_id].addr, &val);
	if (ret) {
		dev_err(info->dev, "fail to get  CPS5601X_REG_0x%.2x value, ret = %d\n",
			reg_tab[info->reg_id].addr, ret);
		return snprintf(buf, PAGE_SIZE, "fail to get CPS5601X_REG_0x%.2x value\n",
			        reg_tab[info->reg_id].addr);
	}

	return snprintf(buf, PAGE_SIZE, "CPS5601X_REG_0x%.2x = 0x%.2x\n",
			reg_tab[info->reg_id].addr, val);
}

static ssize_t cps5601x_register_value_store(struct device *dev,
					    struct device_attribute *attr,
					    const char *buf, size_t count)
{
	struct cps5601x_charger_sysfs *cps5601x_sysfs =
		container_of(attr, struct cps5601x_charger_sysfs,
			     attr_cps5601x_reg_val);
	struct cps5601x_charger_info *info = cps5601x_sysfs->info;
	u8 val;
	int ret;

	if (!info) {
		dev_err(dev, "%s cps5601x_sysfs->info is null\n", __func__);
		return count;
	}

	ret =  kstrtou8(buf, 16, &val);
	if (ret) {
		dev_err(info->dev, "fail to get addr, ret = %d\n", ret);
		return count;
	}

	ret = cps5601x_write(info, reg_tab[info->reg_id].addr, val);
	if (ret) {
		dev_err(info->dev, "fail to wite 0x%.2x to REG_0x%.2x, ret = %d\n",
				val, reg_tab[info->reg_id].addr, ret);
		return count;
	}

	dev_info(info->dev, "wite 0x%.2x to REG_0x%.2x success\n", val, reg_tab[info->reg_id].addr);
	return count;
}

static ssize_t cps5601x_register_id_store(struct device *dev,
					 struct device_attribute *attr,
					 const char *buf, size_t count)
{
	struct cps5601x_charger_sysfs *cps5601x_sysfs =
		container_of(attr, struct cps5601x_charger_sysfs,
			     attr_cps5601x_sel_reg_id);
	struct cps5601x_charger_info *info = cps5601x_sysfs->info;
	int ret, id;

	if (!info) {
		dev_err(dev, "%s cps5601x_sysfs->info is null\n", __func__);
		return count;
	}

	ret =  kstrtoint(buf, 10, &id);
	if (ret) {
		dev_err(info->dev, "%s store register id fail\n", cps5601x_sysfs->name);
		return count;
	}

	if (id < 0 || id >= CPS5601X_REG_NUM) {
		dev_err(info->dev, "%s store register id fail, id = %d is out of range\n",
			cps5601x_sysfs->name, id);
		return count;
	}

	info->reg_id = id;

	dev_info(info->dev, "%s store register id = %d success\n", cps5601x_sysfs->name, id);
	return count;
}

static ssize_t cps5601x_register_id_show(struct device *dev,
					struct device_attribute *attr,
					char *buf)
{
	struct cps5601x_charger_sysfs *cps5601x_sysfs =
		container_of(attr, struct cps5601x_charger_sysfs,
			     attr_cps5601x_sel_reg_id);
	struct cps5601x_charger_info *info = cps5601x_sysfs->info;

	if (!info)
		return snprintf(buf, PAGE_SIZE, "%s cps5601x_sysfs->info is null\n", __func__);

	return snprintf(buf, PAGE_SIZE, "Curent register id = %d\n", info->reg_id);
}

static ssize_t cps5601x_register_table_show(struct device *dev,
					   struct device_attribute *attr,
					   char *buf)
{
	struct cps5601x_charger_sysfs *cps5601x_sysfs =
		container_of(attr, struct cps5601x_charger_sysfs,
			     attr_cps5601x_lookup_reg);
	struct cps5601x_charger_info *info = cps5601x_sysfs->info;
	int i, len, idx = 0;
	char reg_tab_buf[1024];

	if (!info)
		return snprintf(buf, PAGE_SIZE, "%s cps5601x_sysfs->info is null\n", __func__);

	memset(reg_tab_buf, '\0', sizeof(reg_tab_buf));
	len = snprintf(reg_tab_buf + idx, sizeof(reg_tab_buf) - idx,
		       "Format: [id] [addr] [desc]\n");
	idx += len;

	for (i = 0; i < CPS5601X_REG_NUM; i++) {
		len = snprintf(reg_tab_buf + idx, sizeof(reg_tab_buf) - idx,
			       "[%d] [REG_0x%.2x] [%s];\n",
			       reg_tab[i].id, reg_tab[i].addr, reg_tab[i].name);
		idx += len;
	}

	return snprintf(buf, PAGE_SIZE, "%s\n", reg_tab_buf);
}

static ssize_t cps5601x_dump_register_show(struct device *dev,
					  struct device_attribute *attr,
					  char *buf)
{
	struct cps5601x_charger_sysfs *cps5601x_sysfs =
		container_of(attr, struct cps5601x_charger_sysfs,
			     attr_cps5601x_dump_reg);
	struct cps5601x_charger_info *info = cps5601x_sysfs->info;

	if (!info)
		return snprintf(buf, PAGE_SIZE, "%s cps5601x_sysfs->info is null\n", __func__);

	cps5601x_dump_register(info);

	return snprintf(buf, PAGE_SIZE, "%s\n", cps5601x_sysfs->name);
}

static int cps5601x_register_sysfs(struct cps5601x_charger_info *info)
{
	struct cps5601x_charger_sysfs *cps5601x_sysfs;
	int ret;

	cps5601x_sysfs = devm_kzalloc(info->dev, sizeof(*cps5601x_sysfs), GFP_KERNEL);
	if (!cps5601x_sysfs)
		return -ENOMEM;

	info->sysfs = cps5601x_sysfs;
	cps5601x_sysfs->name = "cps5601x_sysfs";
	cps5601x_sysfs->info = info;
	cps5601x_sysfs->attrs[0] = &cps5601x_sysfs->attr_cps5601x_dump_reg.attr;
	cps5601x_sysfs->attrs[1] = &cps5601x_sysfs->attr_cps5601x_lookup_reg.attr;
	cps5601x_sysfs->attrs[2] = &cps5601x_sysfs->attr_cps5601x_sel_reg_id.attr;
	cps5601x_sysfs->attrs[3] = &cps5601x_sysfs->attr_cps5601x_reg_val.attr;
	cps5601x_sysfs->attrs[4] = NULL;
	cps5601x_sysfs->attr_g.name = "debug";
	cps5601x_sysfs->attr_g.attrs = cps5601x_sysfs->attrs;

	sysfs_attr_init(&cps5601x_sysfs->attr_cps5601x_dump_reg.attr);
	cps5601x_sysfs->attr_cps5601x_dump_reg.attr.name = "cps5601x_dump_reg";
	cps5601x_sysfs->attr_cps5601x_dump_reg.attr.mode = 0444;
	cps5601x_sysfs->attr_cps5601x_dump_reg.show = cps5601x_dump_register_show;

	sysfs_attr_init(&cps5601x_sysfs->attr_cps5601x_lookup_reg.attr);
	cps5601x_sysfs->attr_cps5601x_lookup_reg.attr.name = "cps5601x_lookup_reg";
	cps5601x_sysfs->attr_cps5601x_lookup_reg.attr.mode = 0444;
	cps5601x_sysfs->attr_cps5601x_lookup_reg.show = cps5601x_register_table_show;

	sysfs_attr_init(&cps5601x_sysfs->attr_cps5601x_sel_reg_id.attr);
	cps5601x_sysfs->attr_cps5601x_sel_reg_id.attr.name = "cps5601x_sel_reg_id";
	cps5601x_sysfs->attr_cps5601x_sel_reg_id.attr.mode = 0644;
	cps5601x_sysfs->attr_cps5601x_sel_reg_id.show = cps5601x_register_id_show;
	cps5601x_sysfs->attr_cps5601x_sel_reg_id.store = cps5601x_register_id_store;

	sysfs_attr_init(&cps5601x_sysfs->attr_cps5601x_reg_val.attr);
	cps5601x_sysfs->attr_cps5601x_reg_val.attr.name = "cps5601x_reg_val";
	cps5601x_sysfs->attr_cps5601x_reg_val.attr.mode = 0644;
	cps5601x_sysfs->attr_cps5601x_reg_val.show = cps5601x_register_value_show;
	cps5601x_sysfs->attr_cps5601x_reg_val.store = cps5601x_register_value_store;

	ret = sysfs_create_group(&info->psy_usb->dev.kobj, &cps5601x_sysfs->attr_g);
	if (ret < 0)
		dev_err(info->dev, "Cannot create sysfs , ret = %d\n", ret);

	return ret;
}

static void
cps5601x_charger_feed_watchdog_work(struct work_struct *work)
{
	struct delayed_work *dwork = to_delayed_work(work);
	struct cps5601x_charger_info *info = container_of(dwork,
							 struct cps5601x_charger_info,
							 wdt_work);
	int ret;

	ret = cps5601x_charger_feed_watchdog(info);
	if (ret)
		schedule_delayed_work(&info->wdt_work, HZ * 5);
	else
		schedule_delayed_work(&info->wdt_work, HZ * 15);
}


#if IS_ENABLED(CONFIG_REGULATOR)
static bool cps5601x_charger_check_otg_valid(struct cps5601x_charger_info *info)
{
	int ret;
	u8 value = 0;
	bool status = false;

	ret = cps5601x_read(info, CPS5601X_REG_0C, &value);
	if (ret) {
		dev_err(info->dev, "get cps5601x charger otg valid status failed\n");
		return status;
	}

	if (value & CPS5601X_EN_OTG_MASK)
		status = true;
	else
		dev_err(info->dev, "otg is not valid, REG_1 = 0x%x\n", value);

	return status;
}

static bool cps5601x_charger_check_otg_fault(struct cps5601x_charger_info *info)
{
	int ret;
	u8 value = 0;
	bool status = true;
	bool ovp_stat = false;
	bool uvp_stat = false;
	bool scp_stat = false;

	ret = cps5601x_read(info, CPS5601X_REG_12, &value);
	if (ret) {
		dev_err(info->dev, "get cps5601x charger otg fault status on reg12 failed\n");
		return status;
	}

	if (!(value & CPS5601X_OTG_OVP_STAT_MASK))
		ovp_stat = false;
	else
		dev_err(info->dev, "boost ovp_fault occurs, REG_12 = 0x%x\n", value);

	if (!(value & CPS5601X_OTG_UVP_STAT_MASK))
		uvp_stat = false;
	else
		dev_err(info->dev, "boost uvp_fault occurs, REG_12 = 0x%x\n", value);

	ret = cps5601x_read(info, CPS5601X_REG_13, &value);
	if (ret) {
		dev_err(info->dev, "get cps5601x charger otg fault status on reg13 failed\n");
		return status;
	}

	if (!(value & CPS5601X_OTG_SCP_STAT_MASK))
		scp_stat = false;
	else
		dev_err(info->dev, "boost scp_fault occurs, REG_13 = 0x%x\n", value);

	if (!(ovp_stat || uvp_stat || scp_stat))
		status = false;

	return status;
}

static void cps5601x_charger_otg_work(struct work_struct *work)
{
	struct delayed_work *dwork = to_delayed_work(work);
	struct cps5601x_charger_info *info = container_of(dwork,
			struct cps5601x_charger_info, otg_work);
	bool otg_valid = cps5601x_charger_check_otg_valid(info);
	bool otg_fault;
	int ret, retry = 0;

	if (otg_valid)
		goto out;

	do {
		otg_fault = cps5601x_charger_check_otg_fault(info);
		if (!otg_fault) {
			dev_dbg(info->dev, "%s:line%d:restart charger otg\n", __func__, __LINE__);
			ret = cps5601x_update_bits(info, CPS5601X_REG_0C,
						   CPS5601X_EN_OTG_MASK,
						   CPS5601X_EN_OTG_ENABLE << CPS5601X_EN_OTG_SHIFT);
			if (ret)
				dev_err(info->dev, "restart cps5601x charger otg failed\n");
		}

		otg_valid = cps5601x_charger_check_otg_valid(info);
	} while (!otg_valid && retry++ < CPS5601X_OTG_RETRY_TIMES);

	if (retry >= CPS5601X_OTG_RETRY_TIMES) {
		dev_err(info->dev, "Restart OTG failed\n");
		return;
	}

out:
	dev_dbg(info->dev, "%s:line%d:schedule_work\n", __func__, __LINE__);
	schedule_delayed_work(&info->otg_work, msecs_to_jiffies(1500));
}

static int cps5601x_charger_enable_otg(struct regulator_dev *dev)
{
	struct cps5601x_charger_info *info = rdev_get_drvdata(dev);
	int ret = 0;

	if (!info) {
		pr_err("%s:line%d: NULL pointer!!!\n", __func__, __LINE__);
		return -EINVAL;
	}

	mutex_lock(&info->lock);

	/*
	 * Disable charger detection function in case
	 * affecting the OTG timing sequence.
	 */
	if (!info->use_typec_extcon) {
		ret = regmap_update_bits(info->pmic, info->charger_detect,
					 BIT_DP_DM_BC_ENB, BIT_DP_DM_BC_ENB);
		if (ret) {
			dev_err(info->dev, "failed to disable bc1.2 detect function.\n");
			goto out;
		}
	}

	ret = cps5601x_update_bits(info, CPS5601X_REG_0C,
				   CPS5601X_EN_OTG_MASK,
				   CPS5601X_EN_OTG_ENABLE << CPS5601X_EN_OTG_SHIFT);
	if (ret) {
		dev_err(info->dev, "enable cps5601x otg failed\n");
		regmap_update_bits(info->pmic, info->charger_detect,
				   BIT_DP_DM_BC_ENB, 0);
		goto out;
	}

	ret = cps5601x_charger_set_power_path_status(info, true);
	if (ret)
		dev_err(info->dev, "Failed to enable power path\n");

	info->otg_enable = true;
	schedule_delayed_work(&info->wdt_work,
			      msecs_to_jiffies(CPS5601X_FEED_WATCHDOG_VALID_MS));
	schedule_delayed_work(&info->otg_work,
			      msecs_to_jiffies(CPS5601X_OTG_VALID_MS));
out:
	mutex_unlock(&info->lock);
	dev_info(info->dev, "%s:line%d:enable_otg\n", __func__, __LINE__);

	return ret;
}

static int cps5601x_charger_disable_otg(struct regulator_dev *dev)
{
	struct cps5601x_charger_info *info = rdev_get_drvdata(dev);
	int ret = 0;

	if (!info) {
		pr_err("%s:line%d: NULL pointer!!!\n", __func__, __LINE__);
		return -EINVAL;
	}

	mutex_lock(&info->lock);

	info->otg_enable = false;
	cancel_delayed_work_sync(&info->wdt_work);
	cancel_delayed_work_sync(&info->otg_work);
	ret = cps5601x_update_bits(info, CPS5601X_REG_0C,
				   CPS5601X_EN_OTG_MASK,
				   CPS5601X_EN_OTG_DISABLE << CPS5601X_EN_OTG_SHIFT);
	if (ret) {
		dev_err(info->dev, "disable cps5601x otg failed\n");
		goto out;
	}

	/* Enable charger detection function to identify the charger type */
	if (!info->use_typec_extcon) {
		ret = regmap_update_bits(info->pmic, info->charger_detect, BIT_DP_DM_BC_ENB, 0);
		if (ret)
			dev_err(info->dev, "enable BC1.2 failed\n");
	}

out:
	mutex_unlock(&info->lock);
	dev_info(info->dev, "%s:line%d:disable_otg\n", __func__, __LINE__);

	return ret;
}

static int cps5601x_charger_vbus_is_enabled(struct regulator_dev *dev)
{
	struct cps5601x_charger_info *info = rdev_get_drvdata(dev);
	int ret;
	u8 val;

	if (!info) {
		pr_err("%s:line%d: NULL pointer!!!\n", __func__, __LINE__);
		return -EINVAL;
	}

	mutex_lock(&info->lock);

	ret = cps5601x_read(info, CPS5601X_REG_0C, &val);
	if (ret) {
		dev_err(info->dev, "failed to get cps5601x otg status\n");
		mutex_unlock(&info->lock);
		return ret;
	}

	val &= CPS5601X_EN_OTG_MASK;

	mutex_unlock(&info->lock);
	dev_dbg(info->dev, "%s:line%d: vbus_is_enabled %d\n",
		__func__, __LINE__, val);

	return val;
}

static const struct regulator_ops cps5601x_charger_vbus_ops = {
	.enable = cps5601x_charger_enable_otg,
	.disable = cps5601x_charger_disable_otg,
	.is_enabled = cps5601x_charger_vbus_is_enabled,
};

static const struct regulator_desc cps5601x_charger_vbus_desc = {
	.name = "otg-vbus",
	.of_match = "otg-vbus",
	.type = REGULATOR_VOLTAGE,
	.owner = THIS_MODULE,
	.ops = &cps5601x_charger_vbus_ops,
	.fixed_uV = 5000000,
	.n_voltages = 1,
};

static int
cps5601x_charger_register_vbus_regulator(struct cps5601x_charger_info *info)
{
	struct regulator_config cfg = { };
	struct regulator_dev *reg;
	int ret = 0;

	/*
	 * only master to support otg
	 */
	if (info->role != CPS5601X_ROLE_MASTER_DEFAULT)
		return 0;

	cfg.dev = info->dev;
	cfg.driver_data = info;
	reg = devm_regulator_register(info->dev,
				      &cps5601x_charger_vbus_desc, &cfg);
	if (IS_ERR(reg)) {
		ret = PTR_ERR(reg);
		dev_err(info->dev, "Can't register regulator:%d\n", ret);
	}

	return ret;
}

static int cps5601x_charger_register_external_vbus_regulator(struct cps5601x_charger_info *info)
{
	struct regulator_config cfg = { };
	struct regulator_dev *reg;
	int ret = 0;
	struct device_node *otg_nd;
	struct device_node *otg_parent_nd;
	struct platform_device *otg_parent_nd_pdev;

	/*
	 * only master to support otg
	 */
	if (info->role != CPS5601X_ROLE_MASTER_DEFAULT)
		return 0;

	otg_nd = of_find_node_by_name(NULL, "otg-vbus");
	if (!otg_nd) {
		dev_warn(info->dev, "%s, unable to get otg node\n", __func__);
		return -EPROBE_DEFER;
	}

	otg_parent_nd = of_get_parent(otg_nd);
	of_node_put(otg_nd);
	if (!otg_parent_nd) {
		dev_warn(info->dev, "%s, unable to get otg parent node\n", __func__);
		return -EPROBE_DEFER;
	}

	otg_parent_nd_pdev = of_find_device_by_node(otg_parent_nd);
	of_node_put(otg_parent_nd);
	if (!otg_parent_nd_pdev) {
		dev_warn(info->dev, "%s, unable to get otg parent node device\n", __func__);
		return -EPROBE_DEFER;
	}

	cfg.dev = &otg_parent_nd_pdev->dev;
	platform_device_put(otg_parent_nd_pdev);
	cfg.driver_data = info;
	reg = devm_regulator_register(cfg.dev, &cps5601x_charger_vbus_desc, &cfg);
	if (IS_ERR(reg)) {
		ret = PTR_ERR(reg);
		dev_warn(info->dev, "%s, failed to register vddvbus regulator:%d\n",
			 __func__, ret);
	}

	return 0;
}

#else
static int
cps5601x_charger_register_vbus_regulator(struct cps5601x_charger_info *info)
{
	return 0;
}

static int cps5601x_charger_register_external_vbus_regulator(struct cps5601x_charger_info *info)
{
	return 0;
}
#endif

/**
 * add register node for set or dump registers.
 **/
static ssize_t registers_show(struct device *dev,
			      struct device_attribute *attr,
			      char *buf) {
	struct cps5601x_charger_info *info = dev_get_drvdata(dev);
	unsigned char tmpbuf[30];
	unsigned char addr = 0, val = 0;
	int idx = 0;
	int len = 0;
	int ret = 0;

	for (addr = CPS5601X_REG_00; addr <= CPS5601X_REG_1B; addr++) {
		ret = cps5601x_read(info, addr, &val);
		if (ret >= 0) {
			len = snprintf(tmpbuf, 30, "Reg[%.2X] = 0x%.2x\n",
				addr, val);
			memcpy((void *)&buf[idx], tmpbuf, len);
			idx += len;
		}
	}

	return idx;
}

static ssize_t registers_store(struct device *dev,
			       struct device_attribute *attr,
			       const char *buf, size_t count) {
	struct cps5601x_charger_info *info = dev_get_drvdata(dev);
	unsigned char reg;
	unsigned char val;
	int ret;

	ret = sscanf(buf, "%x %x", &reg, &val);
	if ((ret == 2) && (reg >= CPS5601X_REG_00) && (reg <= CPS5601X_REG_1B))
		ret = cps5601x_write(info, reg, val);
	else {
		dev_err(info->dev, "invalid parameter written\n");
		return -EINVAL;
	}

	return count;
}

static DEVICE_ATTR_RW(registers);

static void cps5601x_create_device_node(struct device *dev) {
	int ret = 0;

	ret = device_create_file(dev, &dev_attr_registers);
	if (ret) {
		dev_err(dev, "fail to create resigters sysfs\n");
	}
}

static int cps5601x_charger_detect_device(struct cps5601x_charger_info *info)
{
	int ret = 0, part_id = -EINVAL;
	u8 reg_val;

	ret = cps5601x_read(info, CPS5601X_REG_00, &reg_val);
	if (ret < 0) {
		dev_err(info->dev, "%s, failed to get device id, ret = %d\n", __func__, ret);
		return ret;
	}

	part_id = (reg_val & CPS5601X_PRODUCT_ID_MASK) >> CPS5601X_PRODUCT_ID_SHIFT;
	if (part_id != CPS5601X_PRODUCT_ID_CPS5601) {
		dev_err(info->dev, "%s, the device id is 0x%x\n", __func__, part_id);
		return -EINVAL;
	}

	return ret;
}

static int cps5601x_charger_probe(struct i2c_client *client,
		const struct i2c_device_id *id)
{
	struct i2c_adapter *adapter = to_i2c_adapter(client->dev.parent);
	struct device *dev = &client->dev;
	struct power_supply_config charger_cfg = { };
	struct cps5601x_charger_info *info;
	struct device_node *regmap_np;
	struct platform_device *regmap_pdev;
	int ret;
	bool bat_present;

	if (!adapter) {
		pr_err("%s:line%d: NULL pointer!!!\n", __func__, __LINE__);
		return -EINVAL;
	}

	if (!i2c_check_functionality(adapter, I2C_FUNC_SMBUS_BYTE_DATA)) {
		dev_err(dev, "No support for SMBUS_BYTE_DATA\n");
		return -ENODEV;
	}

	info = devm_kzalloc(dev, sizeof(*info), GFP_KERNEL);
	if (!info)
		return -ENOMEM;

	info->client = client;
	info->dev = dev;

	i2c_set_clientdata(client, info);

	ret = cps5601x_charger_detect_device(info);
	if (ret) {
		dev_err(dev, "%s, failed to detect device, ret = %d\n", __func__, ret);
		return -ENODEV;
	}

	power_path_control(info);

	ret = cps5601x_charger_is_fgu_present(info);
	if (ret) {
		dev_err(dev, "sc27xx_fgu not ready.\n");
		return -EPROBE_DEFER;
	}

	info->use_typec_extcon = device_property_read_bool(dev, "use-typec-extcon");

	ret = device_property_read_bool(dev, "role-slave");
	if (ret)
		info->role = CPS5601X_ROLE_SLAVE;
	else
		info->role = CPS5601X_ROLE_MASTER_DEFAULT;

	if (info->role == CPS5601X_ROLE_SLAVE) {
		info->gpiod = devm_gpiod_get(dev, "enable", GPIOD_OUT_HIGH);
		if (IS_ERR(info->gpiod)) {
			dev_err(dev, "failed to get enable gpio\n");
			return PTR_ERR(info->gpiod);
		}
	}

	regmap_np = of_find_compatible_node(NULL, NULL, "sprd,sc27xx-syscon");
	if (!regmap_np)
		regmap_np = of_find_compatible_node(NULL, NULL, "sprd,ump962x-syscon");

	if (regmap_np) {
		if (of_device_is_compatible(regmap_np->parent, "sprd,sc2721"))
			info->charger_pd_mask = CPS5601X_DISABLE_PIN_MASK_2721;
		else
			info->charger_pd_mask = CPS5601X_DISABLE_PIN_MASK;
	} else {
		dev_err(dev, "unable to get syscon node\n");
		return -ENODEV;
	}

	ret = of_property_read_u32_index(regmap_np, "reg", 1,
					 &info->charger_detect);
	if (ret) {
		dev_err(dev, "failed to get charger_detect\n");
		return -EINVAL;
	}

	ret = of_property_read_u32_index(regmap_np, "reg", 2,
					 &info->charger_pd);
	if (ret) {
		dev_err(dev, "failed to get charger_pd reg\n");
		return ret;
	}

	regmap_pdev = of_find_device_by_node(regmap_np);
	if (!regmap_pdev) {
		of_node_put(regmap_np);
		dev_err(dev, "unable to get syscon device\n");
		return -ENODEV;
	}

	of_node_put(regmap_np);
	info->pmic = dev_get_regmap(regmap_pdev->dev.parent, NULL);
	if (!info->pmic) {
		dev_err(dev, "unable to get pmic regmap device\n");
		return -ENODEV;
	}

	bat_present = cps5601x_charger_is_bat_present(info);

	mutex_init(&info->lock);
	mutex_init(&info->input_limit_cur_lock);
	mutex_lock(&info->lock);

	charger_cfg.drv_data = info;
	charger_cfg.of_node = dev->of_node;
	if (info->role == CPS5601X_ROLE_MASTER_DEFAULT) {
		info->psy_usb = devm_power_supply_register(dev,
							   &cps5601x_charger_desc,
							   &charger_cfg);
	} else if (info->role == CPS5601X_ROLE_SLAVE) {
		info->psy_usb = devm_power_supply_register(dev,
							   &cps5601x_slave_charger_desc,
							   &charger_cfg);
	}

	if (IS_ERR(info->psy_usb)) {
		dev_err(dev, "failed to register power supply\n");
		ret = PTR_ERR(info->psy_usb);
		goto err_regmap_exit;
	}

	ret = cps5601x_charger_hw_init(info);
	if (ret) {
		dev_err(dev, "failed to cps5601x_charger_hw_init\n");
		goto err_psy_usb;
	}

	cps5601x_charger_stop_charge(info, bat_present);
	cps5601x_charger_check_power_path_status(info);

	device_init_wakeup(info->dev, true);

	alarm_init(&info->otg_timer, ALARM_BOOTTIME, NULL);
	INIT_DELAYED_WORK(&info->otg_work, cps5601x_charger_otg_work);
	INIT_DELAYED_WORK(&info->wdt_work, cps5601x_charger_feed_watchdog_work);

	if (device_property_read_bool(dev, "otg-vbus-node-external"))
		ret = cps5601x_charger_register_external_vbus_regulator(info);
	else
		ret = cps5601x_charger_register_vbus_regulator(info);

	if (ret) {
		dev_err(dev, "failed to register vbus regulator.\n");
		goto err_psy_usb;
	}


	INIT_DELAYED_WORK(&info->cur_work, cps5601x_current_work);

	ret = cps5601x_register_sysfs(info);
	if (ret) {
		dev_err(info->dev, "register sysfs fail, ret = %d\n", ret);
		goto error_sysfs;
	}

	info->irq_gpio = of_get_named_gpio(info->dev->of_node, "irq-gpio", 0);
	if (gpio_is_valid(info->irq_gpio)) {
		ret = devm_gpio_request_one(info->dev, info->irq_gpio,
					    GPIOF_DIR_IN, "cps5601x_int");
		if (!ret)
			info->client->irq = gpio_to_irq(info->irq_gpio);
		else
			dev_err(dev, "int request failed, ret = %d\n", ret);

		if (info->client->irq < 0) {
			dev_err(dev, "failed to get irq no\n");
			gpio_free(info->irq_gpio);
		} else {
			ret = devm_request_threaded_irq(&info->client->dev, info->client->irq,
							NULL, cps5601x_int_handler,
							IRQF_TRIGGER_FALLING | IRQF_ONESHOT,
							"cps5601x interrupt", info);
			if (ret)
				dev_err(info->dev, "Failed irq = %d ret = %d\n",
					info->client->irq, ret);
			else
				enable_irq_wake(client->irq);
		}
	} else {
		dev_err(dev, "failed to get irq gpio\n");
	}

	mutex_unlock(&info->lock);

	//cps5601x_dump_register(info);
	cps5601x_create_device_node(info->dev);

	dev_info(dev, "use_typec_extcon = %d\n", info->use_typec_extcon);

	return 0;

error_sysfs:
	sysfs_remove_group(&info->psy_usb->dev.kobj, &info->sysfs->attr_g);
err_psy_usb:
	if (info->irq_gpio)
		gpio_free(info->irq_gpio);
err_regmap_exit:
	mutex_unlock(&info->lock);
	mutex_destroy(&info->lock);
	return ret;
}

static void cps5601x_charger_shutdown(struct i2c_client *client)
{
	struct cps5601x_charger_info *info = i2c_get_clientdata(client);
	int ret = 0;

	cancel_delayed_work_sync(&info->wdt_work);
	if (info->otg_enable) {
		info->otg_enable = false;
		cancel_delayed_work_sync(&info->otg_work);

		ret = cps5601x_update_bits(info, CPS5601X_REG_0C,
					   CPS5601X_EN_OTG_MASK,
					   CPS5601X_EN_OTG_DISABLE << CPS5601X_EN_OTG_SHIFT);
		if (ret)
			dev_err(info->dev, "disable cps5601x otg failed ret = %d\n", ret);

		ret = cps5601x_charger_set_power_path_status(info, false);
		if (ret)
			dev_err(info->dev, "Failed to disable power path\n");

		/* Enable charger detection function to identify the charger type */
		ret = regmap_update_bits(info->pmic, info->charger_detect,
					 BIT_DP_DM_BC_ENB, 0);
		if (ret)
			dev_err(info->dev,
				"enable charger detection function failed ret = %d\n", ret);
	}
}

static int cps5601x_charger_remove(struct i2c_client *client)
{
	struct cps5601x_charger_info *info = i2c_get_clientdata(client);

	cancel_delayed_work_sync(&info->wdt_work);
	cancel_delayed_work_sync(&info->otg_work);

	return 0;
}

#if IS_ENABLED(CONFIG_PM_SLEEP)
static int cps5601x_charger_suspend(struct device *dev)
{
	struct cps5601x_charger_info *info = dev_get_drvdata(dev);
	ktime_t now, add;

	if (!info) {
		pr_err("%s:line%d: NULL pointer!!!\n", __func__, __LINE__);
		return -EINVAL;
	}
	if (info->otg_enable || info->is_charger_online)
		cps5601x_charger_feed_watchdog(info);

	if (!info->otg_enable)
		return 0;

	cancel_delayed_work_sync(&info->wdt_work);
	cancel_delayed_work_sync(&info->cur_work);

	now = ktime_get_boottime();
	add = ktime_set(CPS5601X_OTG_ALARM_TIMER_S, 0);
	alarm_start(&info->otg_timer, ktime_add(now, add));

	return 0;
}

static int cps5601x_charger_resume(struct device *dev)
{
	struct cps5601x_charger_info *info = dev_get_drvdata(dev);

	if (!info) {
		pr_err("%s:line%d: NULL pointer!!!\n", __func__, __LINE__);
		return -EINVAL;
	}

	if (info->otg_enable || info->is_charger_online)
		cps5601x_charger_feed_watchdog(info);

	if (!info->otg_enable)
		return 0;

	alarm_cancel(&info->otg_timer);

	schedule_delayed_work(&info->wdt_work, HZ * 15);
	schedule_delayed_work(&info->cur_work, 0);

	return 0;
}
#endif

static const struct dev_pm_ops cps5601x_charger_pm_ops = {
	SET_SYSTEM_SLEEP_PM_OPS(cps5601x_charger_suspend,
				cps5601x_charger_resume)
};

static const struct i2c_device_id cps5601x_i2c_id[] = {
	{"cps5601x_chg", 0},
	{"cps5601x_slave_chg", 0},
	{}
};

static const struct of_device_id cps5601x_charger_of_match[] = {
	{ .compatible = "cps,cps5601x_chg", },
	{ .compatible = "cps,cps5601x_slave_chg", },
	{ }
};

MODULE_DEVICE_TABLE(of, cps5601x_charger_of_match);

static struct i2c_driver cps5601x_charger_driver = {
	.driver = {
		.name = "cps5601x_chg",
		.of_match_table = cps5601x_charger_of_match,
		.pm = &cps5601x_charger_pm_ops,
	},
	.probe = cps5601x_charger_probe,
	.shutdown = cps5601x_charger_shutdown,
	.remove = cps5601x_charger_remove,
	.id_table = cps5601x_i2c_id,
};

module_i2c_driver(cps5601x_charger_driver);
MODULE_DESCRIPTION("CPS5601X Charger Driver");
MODULE_LICENSE("GPL v2");
