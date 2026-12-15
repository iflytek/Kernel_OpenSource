/*
 * Copyright (C) 2015 MediaTek Inc.
 * Copyright (C) 2022-2025 Anhui Yunshu Zhihui Technology Co., Ltd.
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * Author: yucong xiong <yucong.xion@mediatek.com>
 */

#include <linux/delay.h>
#include <linux/hrtimer.h>
#include <linux/i2c.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of_gpio.h>
#include <linux/slab.h>
#include <linux/debugfs.h>
#include <linux/types.h>
#include <linux/pm.h>
#include <linux/ctype.h>
#include <linux/workqueue.h>
#include <linux/gpio.h>
#include <linux/irq.h>
#include <linux/kernel.h>
#include <linux/errno.h>
#include <linux/string.h>
#include <linux/unistd.h>
#include <linux/interrupt.h>
#include <linux/platform_device.h>
#include <linux/input.h>
#include <linux/device.h>
#include <linux/of_platform.h>

#define CONFIG_OF 1
#define CONFIG_UCS12CM0_PM_SLEEP   0

#define UCS_LOGE(fmt, args...)     pr_err("[bsp][sensor][ucs12cm0][%d] "fmt"\n", __LINE__, ##args)
#define UCS_LOGD(fmt, args...)     pr_info("[bsp][sensor][ucs12cm0][%d] "fmt"\n", __LINE__, ##args)

#define C_CUST_I2C_ADDR_NUM  4
#define C_CUST_ALS_LEVEL    16

struct ucs12cm0_cls_config {
	u8 hz;
	u8 gain;
	u8 time;
	u8 wait;
	u8 gadv;/* dev  factory */
	u8 gafa;/* gain factory */
	u8 sfrqo;/* soft freq offset  */
};

struct ucs12cm0_data_summation {
	u16 count;
	u32 r_sum;
	u32 g_sum;
	u32 b_sum;
	u32 w_sum;
};

struct alsps_hw {
	int i2c_num;                                           /*!< the i2c bus used by ALS/PS */
	int power_id;                                          /*!< the VDD power id of the als chip */
	int power_vol;                                         /*!< the VDD power voltage of the als chip */
	int polling_mode;                                      /*!< 1: polling mode ; 0:interrupt mode*/
	//int polling_mode_ps;                                 /*!< 1: polling mode ; 0:interrupt mode*/
	int polling_mode_als;                                  /*!< 1: polling mode ; 0:interrupt mode*/
	unsigned char   i2c_addr[C_CUST_I2C_ADDR_NUM];         /*!< i2c address list, some chip will have multiple address */
	/*!< (C_CUST_ALS_LEVEL-1) levels divides all range into C_CUST_ALS_LEVEL levels*/
	unsigned int    als_level[C_CUST_ALS_LEVEL-1];
	unsigned int    als_value[C_CUST_ALS_LEVEL];           /*!< the value reported in each level */
	//unsigned int    ps_threshold;                        /*!< the threshold of proximity sensor */
	unsigned int    als_window_loss;                       /*!< the window loss  */
	//unsigned int    ps_threshold_high;
	//unsigned int    ps_threshold_low;
	unsigned int    als_threshold_high;
	unsigned int    als_threshold_low;
	int als_power_vio_id;                                  /*!< the VIO power id of the als chip */
	int als_power_vio_vol;                                 /*!< the VIO power voltage of the als chip */
	//int ps_power_vdd_id;                                 /*!< the VDD power id of the ps chip */
	//int ps_power_vdd_vol;                                /*!< the VDD power voltage of the ps chip */
	//int ps_power_vio_id;                                 /*!< the VIO power id of the ps chip */
	//int ps_power_vio_vol;                                /*!< the VIO power voltage of the ps chip */
	int power_lp_mode_ctrl;                                /*!< 1: disable ldo low power mode when p sensor enabled ; 0: no action*/
	//bool is_batch_supported_ps;
	bool is_batch_supported_als;
};

struct UCS12CM0_priv {
	struct alsps_hw hw;
	struct i2c_client *client;
	struct work_struct eint_work;
	struct input_dev *a_idev;
	/*misc */
	u16 als_modulus;
	atomic_t i2c_retry;
	atomic_t als_suspend;
	atomic_t als_debounce;                                 /*debounce time after enabling als */
	atomic_t als_deb_on;                                   /*indicates if the debounce is on */
	atomic_t als_deb_end;                                  /*the jiffies representing the end of debounce */
	//atomic_t ps_mask;                                    /*mask ps: always return far away */
	//atomic_t ps_debounce;                                /*debounce time after enabling ps */
	//atomic_t ps_deb_on;                                  /*indicates if the debounce is on */
	//atomic_t ps_deb_end;                                 /*the jiffies representing the end of debounce */
	//atomic_t ps_suspend;
	atomic_t trace;
	atomic_t init_done;
	struct device_node *irq_node;
	int irq;
	int irq_flag;
	struct mutex enable_mutex;
	/* regs config */
	struct ucs12cm0_cls_config config;

	/*data */
	u16 als;//上报cct值
	u16 r_als;//上报r值
	u16 g_als;//上报g值
	u16 b_als;//上报b值
	u16 w_als;//上报b值

	u16 ps;
	u8 _align;
	u16 als_level_num;
	u16 als_value_num;
	u32 als_level[C_CUST_ALS_LEVEL - 1];
	u32 als_value[C_CUST_ALS_LEVEL];
	int ps_cali;

	atomic_t als_cmd_val;                                  /* the cmd value can't be read, stored in ram */
	//atomic_t ps_cmd_val;                                 /* the cmd value can't be read, stored in ram */
	//atomic_t ps_thd_val_high;                            /* the cmd value can't be read, stored in ram */
	//atomic_t ps_thd_val_low;                             /* the cmd value can't be read, stored in ram */
	atomic_t als_thd_val_high;                             /* the cmd value can't be read, stored in ram */
	atomic_t als_thd_val_low;                              /* the cmd value can't be read, stored in ram */
	//atomic_t ps_thd_val;
	ulong enable;                                          /* enable mask */
	ulong pending_intr;                                    /* pending interrupt */
};

#define X_A  -0.121714589
#define X_B  6.266768206
#define X_C  -4.368804016
#define Y_A  -2.360768324
#define Y_B  8.38127456
#define Y_C  -4.476796103
#define Z_A  -5.097694084
#define Z_B  -1.42651259
#define Z_C  10.32534666

enum {
	CMC_BIT_ALS = 1,
	CMC_BIT_PS = 2,
} CMC_BIT;

enum {
	CMC_TRC_ALS_DATA = 0x0001,
	CMC_TRC_PS_DATA = 0x0002,
	CMC_TRC_EINT = 0x0004,
	CMC_TRC_IOCTL = 0x0008,
	CMC_TRC_I2C = 0x0010,
	CMC_TRC_CVT_ALS = 0x0020,
	CMC_TRC_CVT_PS = 0x0040,
	CMC_TRC_CVT_AAL = 0x0080,
	CMC_TRC_DEBUG = 0x8000,
} CMC_TRC;

/*UCS12CM0 als/ps sensor register related macro*/
#define UCS12CM0_REG_SYSM_CTRL		0X00
#define UCS12CM0_REG_INT_CTRL		0X01
#define UCS12CM0_REG_INT_FLAG		0X02
#define UCS12CM0_REG_WAIT			0X03
#define UCS12CM0_REG_ALS_GAIN		0X04
#define UCS12CM0_REG_ALS_TIME		0X05
#define UCS12CM0_REG_PS_LED			0X06
#define UCS12CM0_REG_PS_GAIN		0X07
#define UCS12CM0_REG_PS_PULSE		0X08
#define UCS12CM0_REG_PS_TIME		0X09
#define UCS12CM0_REG_PS_AVERAGE		0X0A
#define UCS12CM0_REG_PS_PERSIST		0X0B
#define UCS12CM0_REG_ALS_THDLL		0X0C
#define UCS12CM0_REG_ALS_THDLH		0X0D
#define UCS12CM0_REG_ALS_THDHL		0X0E
#define UCS12CM0_REG_ALS_THDHH		0X0F
#define UCS12CM0_REG_PS_THDLL		0X10
#define UCS12CM0_REG_PS_THDLH		0X11
#define UCS12CM0_REG_PS_THDHL		0X12
#define UCS12CM0_REG_PS_THDHH		0X13
#define UCS12CM0_REG_PS_OFFSET_L	0X14
#define UCS12CM0_REG_PS_OFFSET_H	0X15

#define UCS12CM0_REG_PS_DATA_L		0X18
#define UCS12CM0_REG_PS_DATA_H		0X19

#define UCS12CM0_REG_CLS_R_DATA_L	0X1C
#define UCS12CM0_REG_CLS_R_DATA_H	0X1D
#define UCS12CM0_REG_CLS_G_DATA_L	0X1E
#define UCS12CM0_REG_CLS_G_DATA_H	0X1F
#define UCS12CM0_REG_CLS_B_DATA_L	0X20
#define UCS12CM0_REG_CLS_B_DATA_H	0X21
#define UCS12CM0_REG_CLS_W_DATA_L	0X22
#define UCS12CM0_REG_CLS_W_DATA_H	0X23
#define UCS12CM0_REG_IR_DATA_L	    0X24
#define UCS12CM0_REG_IR_DATA_H	    0X25

#define UCS12CM0_REG_ID             0XBC
#define I2C_FLAG_WRITE				0
#define I2C_FLAG_READ				1

/*UCS12CM0 related driver tag macro*/
#define UCS12CM0_SUCCESS					 0
#define UCS12CM0_ERR_I2C					-1
#define UCS12CM0_ERR_STATUS					-3
#define UCS12CM0_ERR_SETUP_FAILURE			-4
#define UCS12CM0_ERR_GETGSENSORDATA			-5
#define UCS12CM0_ERR_IDENTIFICATION			-6

static const int ucs12cm0_sample_freqs[] = {1, 4, 10};

static const struct ucs12cm0_cls_config ucs12cm0_cls_configs[] = {
	{//此1Hz属于业务1Hz，为防止误差超标，寄存器仍4Hz采样
		.hz = 1,
		.gain = 0x88,//x32
		.time = 0xf1,//16INT_TIME x 8.2668 = 132.2668
		.gadv = 4,
		.gafa = 0x3,
		.sfrqo = 7,//7 * 136.10ms = 952.7ms
	}, {
		.hz = 4,//136.10ms
		.gain = 0x88,//x32
		.time = 0xf1,//16INT_TIME x 8.2668 = 132.2668
		.gadv = 4,
		.gafa = 0x3,
		.sfrqo = 2,//2 * 136.10ms = 272ms
	}, {
		.hz = 10,//36.89ms
		.gain = 0x88,//x32
		.time = 0xf0,//16INT_TIME x 2.0667ms = 33.0672
		.gadv = 1,
		.gafa = 0x3,
		.sfrqo = 3,//3 * 36.89ms = 110.67ms
	},
};

static struct UCS12CM0_priv *UCS12CM0_obj;
static struct ucs12cm0_data_summation g_hz_data_summation = { 0 };
static int ucs12cm0_debug_flag = 0;

/* functions declared */
int int_FLAG_zero(void);

static DEFINE_MUTEX(UCS12CM0_mutex);
int UCS12CM0_i2c_master_operate(struct i2c_client *client, char *buf, int count, int i2c_flag)
{
	int res = 0;
	struct i2c_msg msg[2];

	mutex_lock(&UCS12CM0_mutex);
	switch (i2c_flag) {
		case I2C_FLAG_WRITE:
			res = i2c_master_send(client, buf, count);
			break;

		case I2C_FLAG_READ:
			msg[0].addr = client->addr;
			msg[0].flags = 0;
			msg[0].len = 1;
			msg[0].buf = buf;

			msg[1].addr = client->addr;
			msg[1].flags = I2C_M_RD;
			msg[1].len = count;
			msg[1].buf = buf;
			res = i2c_transfer(client->adapter, msg, ARRAY_SIZE(msg));
			break;
		default:
			UCS_LOGE("i2c_flag command not supportd");
			break;
	}
	if (res < 0)
		goto EXIT_ERR;
	mutex_unlock(&UCS12CM0_mutex);
	return res;

EXIT_ERR:
	mutex_unlock(&UCS12CM0_mutex);
	return res;
}

static int UCS12CM0_init_client(struct i2c_client *client)
{
	struct UCS12CM0_priv *obj = i2c_get_clientdata(client);
	u8 databuf[3];
	int res = 0;

	//Reg 0x00
	databuf[0] = UCS12CM0_REG_SYSM_CTRL;
	databuf[1] = 0x00;
	res = UCS12CM0_i2c_master_operate(client, databuf, 0x2, I2C_FLAG_WRITE);
	if (res <= 0) {
		UCS_LOGE("i2c_master_send function errd");
		goto EXIT_ERR;
	}
	UCS_LOGD("REG_SYSM_CTRL command");

	//Reg 0x01
	databuf[0] = UCS12CM0_REG_INT_CTRL;
	databuf[1] = 0x13;
	res = UCS12CM0_i2c_master_operate(client, databuf, 0x2, I2C_FLAG_WRITE);
	if (res <= 0) {
		UCS_LOGE("i2c_master_send function err");
		goto EXIT_ERR;
	}
	UCS_LOGD("REG_INT_CTRL command");

	//Reg 0x02
	databuf[0] = UCS12CM0_REG_INT_FLAG;
	databuf[1] = 0x00;
	res = UCS12CM0_i2c_master_operate(client, databuf, 0x2, I2C_FLAG_WRITE);
	if (res <= 0) {
		UCS_LOGE("i2c_master_send function err");
		goto EXIT_ERR;
	}
	UCS_LOGD("REG_INT_FLAG command");

	//Reg 0x03
	databuf[0] = UCS12CM0_REG_WAIT;
	databuf[1] = 0x00;
	res = UCS12CM0_i2c_master_operate(client, databuf, 0x2, I2C_FLAG_WRITE);
	if (res <= 0) {
		UCS_LOGE("i2c_master_send function err");
		goto EXIT_ERR;
	}
	UCS_LOGD("REG_WAIT command");

	//Reg 0x04
	databuf[0] = UCS12CM0_REG_ALS_GAIN;
	databuf[1] = 0x88;
	res = UCS12CM0_i2c_master_operate(client, databuf, 0x2, I2C_FLAG_WRITE);
	if (res <= 0) {
		UCS_LOGE("i2c_master_send function err");
		goto EXIT_ERR;
	}
	UCS_LOGD("REG_ALS_GAIN command");

	//Reg 0x05
	databuf[0] = UCS12CM0_REG_ALS_TIME;
	databuf[1] = 0xF1;
	res = UCS12CM0_i2c_master_operate(client, databuf, 0x2, I2C_FLAG_WRITE);
	if (res <= 0) {
		UCS_LOGE("i2c_master_send function err");
		goto EXIT_ERR;
	}
	UCS_LOGD("REG_ALS_TIME command");

	//Reg 0x06
	databuf[0] = UCS12CM0_REG_PS_LED;
	databuf[1] = 0x00;
	res = UCS12CM0_i2c_master_operate(client, databuf, 0x2, I2C_FLAG_WRITE);
	if (res <= 0) {
		UCS_LOGE("i2c_master_send function err");
		goto EXIT_ERR;
	}
	UCS_LOGD("REG_PS_LED command");

	//Reg 0x07
	databuf[0] = UCS12CM0_REG_PS_GAIN;
	databuf[1] = 0x00;
	res = UCS12CM0_i2c_master_operate(client, databuf, 0x2, I2C_FLAG_WRITE);
	if (res <= 0) {
		UCS_LOGE("i2c_master_send function err");
		goto EXIT_ERR;
	}
	UCS_LOGD("REG_PS_GAIN command");

	//Reg 0x08
	databuf[0] = UCS12CM0_REG_PS_PULSE;
	databuf[1] = 0x00;
	res = UCS12CM0_i2c_master_operate(client, databuf, 0x2, I2C_FLAG_WRITE);
	if (res <= 0) {
		UCS_LOGE("i2c_master_send function err");
		goto EXIT_ERR;
	}
	UCS_LOGD("REG_PS_PULSE command");

	//Reg 0x09
	databuf[0] = UCS12CM0_REG_PS_TIME;
	databuf[1] = 0x0F;
	res = UCS12CM0_i2c_master_operate(client, databuf, 0x2, I2C_FLAG_WRITE);
	if (res <= 0) {
		UCS_LOGE("i2c_master_send function err");
		goto EXIT_ERR;
	}
	UCS_LOGD("REG_PS_PULSE command");

	//Reg 0X0A
	databuf[0] = UCS12CM0_REG_PS_AVERAGE;
	databuf[1] = 0x0F;
	res = UCS12CM0_i2c_master_operate(client, databuf, 0x2, I2C_FLAG_WRITE);
	if (res <= 0) {
		UCS_LOGE("i2c_master_send function err");
		goto EXIT_ERR;
	}
	UCS_LOGD("REG_PS_AVERAGE command");

	//Reg 0X0B   设置事件是何时上报  0x01 每个中断事件上报
	databuf[0] = UCS12CM0_REG_PS_PERSIST;
	databuf[1] = 0x00;
	res = UCS12CM0_i2c_master_operate(client, databuf, 0x2, I2C_FLAG_WRITE);
	if (res <= 0) {
		UCS_LOGE("i2c_master_send function err");
		goto EXIT_ERR;
	}
	UCS_LOGD("REG_PS_PERSIST command");

	//Reg 0x14,15
	databuf[0] = UCS12CM0_REG_PS_OFFSET_L;
	databuf[1] = 0x00;
	databuf[2] = 0x00;
	res = UCS12CM0_i2c_master_operate(client, databuf, 0x3, I2C_FLAG_WRITE);
	if (res <= 0) {
		UCS_LOGE("i2c_master_send function err");
		goto EXIT_ERR;
	}
	UCS_LOGD("REG_PS_CANC command");

	//因为不在设备树那边赋值,只能在这里赋值
	obj->hw.polling_mode_als = 0;
	atomic_set(&obj->als_thd_val_high, 0xFFFF);
	atomic_set(&obj->als_thd_val_low, 0x0000);

	if (obj->hw.polling_mode_als == 0) {
		//Reg 0x0E,0x0F
		databuf[0] = UCS12CM0_REG_ALS_THDHL;
		databuf[1] = (u8) (atomic_read(&obj->als_thd_val_high) & 0xFF);
		databuf[2] = (u8) (atomic_read(&obj->als_thd_val_high) >> 8);
		res = UCS12CM0_i2c_master_operate(client, databuf, 0x3, I2C_FLAG_WRITE);
		if (res <= 0) {
			UCS_LOGE("i2c_master_send function err");
			goto EXIT_ERR;
		}
		//Reg 0x0C,0x0D
		databuf[0] = UCS12CM0_REG_ALS_THDLL;
		databuf[1] = (u8) (atomic_read(&obj->als_thd_val_low) & 0xFF);
		databuf[2] = (u8) (atomic_read(&obj->als_thd_val_low) >> 8);
		res = UCS12CM0_i2c_master_operate(client, databuf, 0x3, I2C_FLAG_WRITE);
		if (res <= 0) {
			UCS_LOGE("i2c_master_send function err");
			goto EXIT_ERR;
		}
	}
	//default used 1Hz config setting
	memcpy(&obj->config, &ucs12cm0_cls_configs[0], sizeof(struct ucs12cm0_cls_config));
	memset(&g_hz_data_summation, 0, sizeof(g_hz_data_summation));
	return UCS12CM0_SUCCESS;

EXIT_ERR:
	UCS_LOGE("init dev: %d", res);
	return res;
}

/* incase when power err, the sensor has to be init again, otherwise it will be no irq */
static int ucs12cm0_power_err_reset_handle(struct i2c_client *client)
{
	int res = 0;
	u8 databuf[3] = {0};

	databuf[0] = UCS12CM0_REG_INT_CTRL;
	res = UCS12CM0_i2c_master_operate(client, databuf, 1, I2C_FLAG_READ);
	if (res < 0) {
		UCS_LOGE("i2c_master_send err");
		return res;
	}
	UCS_LOGD("INT_CTRL = 0x%02x\n", databuf[0]);
	/* if UCS12CM0_REG_INT_CTRL is not correct value, it mush be to init again all */
	if (databuf[0] != 0x13) {
		res = UCS12CM0_init_client(client);
		if (res) {
			UCS_LOGE("init again failed");
			return res;
		} else {
			UCS_LOGD("init again success");
		}
	}
	return res;
}

static int ucs12cm0_set_samp_freq(struct i2c_client *client, u32 hz)
{
	u8 databuf[2], enable_value = 0;
	int i, res = 0, config_index = -1;
	const struct ucs12cm0_cls_config *config;
	struct UCS12CM0_priv *obj = i2c_get_clientdata(client);

	for (i = 0; i < ARRAY_SIZE(ucs12cm0_cls_configs); i++) {
		if (ucs12cm0_cls_configs[i].hz == hz) {
			config_index = i;
			break;
		}
	}
	if (config_index < 0) {
		UCS_LOGE("err freq: hz=%d", hz);
		return -1;
	}
	config = &ucs12cm0_cls_configs[config_index];

	/* first read enable status, stop if running */
	databuf[0] = UCS12CM0_REG_SYSM_CTRL;
	res = UCS12CM0_i2c_master_operate(client, databuf, 1, I2C_FLAG_READ);
	if (res < 0) {
		goto set_samp_freq_err;
	}
	enable_value = databuf[0];
	if (enable_value) {
		databuf[0] = UCS12CM0_REG_SYSM_CTRL;
		databuf[1] = 0x00;
		res = UCS12CM0_i2c_master_operate(client, databuf, 0x2, I2C_FLAG_WRITE);
		if (res < 0) {
			goto set_samp_freq_err;
		}
	}

	/* gain */
	databuf[0] = UCS12CM0_REG_ALS_GAIN;
	databuf[1] = config->gain;
	res = UCS12CM0_i2c_master_operate(client, databuf, 0x2, I2C_FLAG_WRITE);
	if (res < 0) {
		goto set_samp_freq_err;
	}

	/* time */
	databuf[0] = UCS12CM0_REG_ALS_TIME;
	databuf[1] = config->time;
	res = UCS12CM0_i2c_master_operate(client, databuf, 0x2, I2C_FLAG_WRITE);
	if (res < 0) {
		goto set_samp_freq_err;
	}

	/* restart running */
	if (enable_value) {
		databuf[0] = UCS12CM0_REG_SYSM_CTRL;
		databuf[1] = enable_value;
		res = UCS12CM0_i2c_master_operate(client, databuf, 0x2, I2C_FLAG_WRITE);
		if (res < 0) {
			goto set_samp_freq_err;
		}
	}
	memset(&g_hz_data_summation, 0, sizeof(g_hz_data_summation));
	memcpy(&obj->config, config, sizeof(struct ucs12cm0_cls_config));
	UCS_LOGD("set freq success: hz=%d, inedx=%d", obj->config.hz, config_index);
	return 0;

set_samp_freq_err:
	UCS_LOGE("i2c_master_send function err");
	return -1;
}

int UCS12CM0_enable_als(struct i2c_client *client, int enable)
{
	struct UCS12CM0_priv *obj = i2c_get_clientdata(client);
	int res = 0;
	u8 databuf[3];

	if (enable == 1) {
		databuf[0] = UCS12CM0_REG_SYSM_CTRL;
		res = UCS12CM0_i2c_master_operate(client, databuf, 1, I2C_FLAG_READ);
		if (res < 0) {
			UCS_LOGE("i2c_master_send function err");
			goto ENABLE_ALS_EXIT_ERR;
		}
		UCS_LOGD("REG_SYSM_CTRL value value_low = %x, value_high = %x", databuf[0], databuf[1]);

		databuf[1] = databuf[0] | 0x01;
		databuf[0] = UCS12CM0_REG_SYSM_CTRL;

		res = UCS12CM0_i2c_master_operate(client, databuf, 0x2, I2C_FLAG_WRITE);
		if (res < 0) {
			UCS_LOGE("i2c_master_send function err");
			goto ENABLE_ALS_EXIT_ERR;
		}
		/* clear irq flag insures interrupt is not the olded */
		int_FLAG_zero();
		atomic_set(&obj->als_deb_on, 1);
		atomic_set(&obj->als_deb_end, jiffies + atomic_read(&obj->als_debounce) / (1000 / HZ));
		if (obj->irq_flag == 0) {
			enable_irq(obj->irq);
			obj->irq_flag = 1;
		}
		UCS_LOGD("enable_als");

	} else {
		databuf[0] = UCS12CM0_REG_SYSM_CTRL;
		res = UCS12CM0_i2c_master_operate(client, databuf, 1, I2C_FLAG_READ);
		if (res < 0) {
			UCS_LOGE("i2c_master_send function err");
			goto ENABLE_ALS_EXIT_ERR;
		}
		UCS_LOGD("REG_SYSM_CTRL value value_low = %x, value_high = %x\n", databuf[0], databuf[1]);

		databuf[1] = databuf[0] & 0xFE;
		databuf[0] = UCS12CM0_REG_SYSM_CTRL;

		res = UCS12CM0_i2c_master_operate(client, databuf, 0x2, I2C_FLAG_WRITE);
		if (res < 0) {
			UCS_LOGE("i2c_master_send function err");
			goto ENABLE_ALS_EXIT_ERR;
		}
		atomic_set(&obj->als_deb_on, 0);
		if (obj->irq_flag) {
			disable_irq(obj->irq);
			obj->irq_flag = 0;
		}
		UCS_LOGD("disable_als");
	}
	return 0;

ENABLE_ALS_EXIT_ERR:
	return res;
}

static int als_enable_nodata(int en)
{
	int res = 0;

	UCS_LOGD("als enable value = %d", en);

	mutex_lock(&UCS12CM0_obj->enable_mutex);
	if (en)
		set_bit(CMC_BIT_ALS, &UCS12CM0_obj->enable);
	else
		clear_bit(CMC_BIT_ALS, &UCS12CM0_obj->enable);

	if (!UCS12CM0_obj) {
		UCS_LOGE("obj is null");
		goto als_enable_nodata_err;
	}

	if (en) {
		ucs12cm0_power_err_reset_handle(UCS12CM0_obj->client);
	}

	res = UCS12CM0_enable_als(UCS12CM0_obj->client, en);
	if (res) {
		UCS_LOGE("als_enable_nodata is failed");
		goto als_enable_nodata_err;
	}
	mutex_unlock(&UCS12CM0_obj->enable_mutex);
	return 0;
als_enable_nodata_err:
	mutex_unlock(&UCS12CM0_obj->enable_mutex);
	return -1;
}

int UCS12CM0_read_als(struct i2c_client *client, u16 *data)
{
	int res = 0;
	u8 databuf[2];
	volatile u16 red_data;
	volatile u16 green_data;
	volatile u16 blue_data;
	volatile u16 white_data;
	volatile u16 ir_data;
	u32 r_data, g_data, b_data, w_data;
	struct UCS12CM0_priv *obj = i2c_get_clientdata(client);

	databuf[0] = UCS12CM0_REG_CLS_R_DATA_L;
	res = UCS12CM0_i2c_master_operate(client, databuf, 2, I2C_FLAG_READ);
	if (res < 0) {
		goto read_als_i2c_err;
	}

	red_data = ((databuf[1] << 8) | databuf[0]);

	databuf[0] = UCS12CM0_REG_CLS_G_DATA_L;
	res = UCS12CM0_i2c_master_operate(client, databuf, 2, I2C_FLAG_READ);
	if (res < 0) {
		goto read_als_i2c_err;
	}
	green_data = ((databuf[1] << 8) | databuf[0]);

	databuf[0] = UCS12CM0_REG_CLS_B_DATA_L;
	res = UCS12CM0_i2c_master_operate(client, databuf, 2, I2C_FLAG_READ);
	if (res < 0) {
		goto read_als_i2c_err;
	}
	blue_data = ((databuf[1] << 8) | databuf[0]);

	databuf[0] = UCS12CM0_REG_CLS_W_DATA_L;
	res = UCS12CM0_i2c_master_operate(client, databuf, 2, I2C_FLAG_READ);
	if (res < 0) {
		goto read_als_i2c_err;
	}
	white_data = ((databuf[1] << 8) | databuf[0]);

	databuf[0] = UCS12CM0_REG_IR_DATA_L;
	res = UCS12CM0_i2c_master_operate(client, databuf, 2, I2C_FLAG_READ);
	if (res < 0) {
		goto read_als_i2c_err;
	}
	ir_data = ((databuf[1] << 8) | databuf[0]);
	r_data = red_data;
	g_data = green_data;
	b_data = blue_data;
	w_data = white_data;

	if (obj->config.gadv) {
		r_data = r_data / obj->config.gadv;
		g_data = g_data / obj->config.gadv;
		b_data = b_data / obj->config.gadv;
		w_data = w_data / obj->config.gadv;
	}

	if (obj->config.gafa) {
		r_data = r_data * obj->config.gafa;
		g_data = g_data * obj->config.gafa;
		b_data = b_data * obj->config.gafa;
		w_data = w_data * obj->config.gafa;
	}

	g_hz_data_summation.r_sum += r_data;
	g_hz_data_summation.g_sum += g_data;
	g_hz_data_summation.b_sum += b_data;
	g_hz_data_summation.w_sum += w_data;
	g_hz_data_summation.count++;
	if (g_hz_data_summation.count >= obj->config.sfrqo) {
		r_data = g_hz_data_summation.r_sum / g_hz_data_summation.count;
		g_data = g_hz_data_summation.g_sum / g_hz_data_summation.count;
		b_data = g_hz_data_summation.b_sum / g_hz_data_summation.count;
		w_data = g_hz_data_summation.w_sum / g_hz_data_summation.count;
		memset(&g_hz_data_summation, 0, sizeof(g_hz_data_summation));
	} else {
		goto read_als_hz_skip;
	}

	UCS12CM0_obj->r_als = (u16)r_data;
	UCS12CM0_obj->g_als = (u16)g_data;
	UCS12CM0_obj->b_als = (u16)b_data;
	UCS12CM0_obj->w_als = (u16)w_data;

	if (ucs12cm0_debug_flag) {
		UCS_LOGD("r:%d g:%d b:%d w:%d",
			UCS12CM0_obj->r_als, UCS12CM0_obj->g_als, UCS12CM0_obj->b_als, UCS12CM0_obj->w_als);
	}
	*data = green_data;
	return 0;

read_als_hz_skip:
	return 1;

read_als_i2c_err:
	UCS_LOGE("i2c_master_send err");
	return res;
}

static ssize_t UCS12CM0_als_show(struct device *dev,
		struct device_attribute *attr, char *buf)
{
	int res = 0;

	if (!UCS12CM0_obj) {
		UCS_LOGE("obj is null");
		return 0;
	}

	res = UCS12CM0_read_als(UCS12CM0_obj->client, &UCS12CM0_obj->als);
	if (res)
		return snprintf(buf, PAGE_SIZE, "ERROR: %d", res);
	else
		return snprintf(buf, PAGE_SIZE, "0x%04X", UCS12CM0_obj->als);

	return 0;
}

static ssize_t UCS12CM0_device_enable_show(struct device *dev,
		struct device_attribute *attr, char *buf)
{
	int res = 0;

	if (!UCS12CM0_obj) {
		UCS_LOGE("obj is null");
		return 0;
	}

	if ( UCS12CM0_obj->enable !=0)
		res = 1;
	else
		res = 0;

	return snprintf(buf, PAGE_SIZE, "%d\n", res);
}

static ssize_t UCS12CM0_device_enable_store(struct device *dev,
		struct device_attribute *attr,const char *buf, size_t size)
{
	int handle, enabled;

	if (!UCS12CM0_obj) {
		UCS_LOGE("obj is null");
		return 0;
	}

	if (sscanf(buf, "%d %d\n", &handle, &enabled) != 2)
		return -EINVAL;

	als_enable_nodata(enabled);

	return 1;
}

static ssize_t UCS12CM0_enable_show(struct device *dev,
		struct device_attribute *attr, char *buf)
{
	int res = 0;

	if (!UCS12CM0_obj) {
		UCS_LOGE("obj is null");
		return 0;
	}

	if (UCS12CM0_obj->enable !=0)
		res = 1;
	else
		res = 0;

	return snprintf(buf, PAGE_SIZE, "%d\n", res);
}

static ssize_t UCS12CM0_enable_store(struct device *dev,
		struct device_attribute *attr,const char *buf, size_t size)
{
	bool value;

	if (!UCS12CM0_obj) {
		UCS_LOGE("obj is null");
		return 0;
	}

	if (strtobool(buf, &value))
		return -EINVAL;

	if (value)
		als_enable_nodata(1);
	else
		als_enable_nodata(0);

	return size;
}

static ssize_t UCS12CM0_show_status(struct device *dev,
		struct device_attribute *attr, char *buf)
{
	ssize_t len = 0;

	if (!UCS12CM0_obj) {
		UCS_LOGE("obj is null");
		return 0;
	}

	len += snprintf(buf + len, PAGE_SIZE - len, "MISC: als_suspend=%d\n", atomic_read(&UCS12CM0_obj->als_suspend));

	return len;
}

static ssize_t UCS12CM0_show_reg(struct device *dev,
		struct device_attribute *attr, char *buf)
{
	u8 _bIndex = 0;
	u8 databuf[2] = { 0 };
	ssize_t _tLength = 0;
	int res = 0;

	if (!UCS12CM0_obj) {
		UCS_LOGE("obj is null");
		return 0;
	}

	for (_bIndex = 0; _bIndex <= 0x1F; _bIndex++) {
		databuf[0] = _bIndex;
		res = UCS12CM0_i2c_master_operate(UCS12CM0_obj->client, databuf, 1, I2C_FLAG_READ);
		if (res < 0)
			UCS_LOGE("i2c_master_operate err res = %d", res);

		_tLength += snprintf((buf + _tLength), (PAGE_SIZE - _tLength), "Reg[0x%02X]: 0x%02X\n", _bIndex, databuf[0] );
	}

	return _tLength;
}
static ssize_t UCS12CM0_store_reg(struct device *dev,
		struct device_attribute *attr,const char *buf, size_t size)
{
	u8 databuf[2] = {0,0};
	int ret = 0;
	int err = 0;

	if (!UCS12CM0_obj) {
		UCS_LOGE("obj is null");
		return -1;
	}

	ret = sscanf(buf, "%hhx %hhx", &databuf[0], &databuf[1] );
	if (ret == 2) {
		err = UCS12CM0_i2c_master_operate(UCS12CM0_obj->client, databuf, 2, I2C_FLAG_WRITE);
	}

	if (err <= 0)
		UCS_LOGE("set reg fail");

	return size;
}

static ssize_t ucs12cm0_device_batch_show(struct device *dev,
		struct device_attribute *attr, char *buf)
{
	int i, len = 0;

	len += scnprintf(buf + len, PAGE_SIZE - len, "current freq = %d\n\n", UCS12CM0_obj->config.hz);
	len += scnprintf(buf + len, PAGE_SIZE - len, "freq option = ");

	for (i = 0; i < (sizeof(ucs12cm0_sample_freqs)/sizeof(int)); i++) {
		len += scnprintf(buf + len, PAGE_SIZE - len, "%d ", ucs12cm0_sample_freqs[i]);
	}
	len += scnprintf(buf + len, PAGE_SIZE - len, "\n");
	return len;
}

static ssize_t ucs12cm0_device_batch_store(struct device *dev,
		struct device_attribute *attr, const char *buf, size_t size)
{
	int hz = -1;
	int para1 = 0, para2 = 0, para3 = 0, para4 = 0;

	//63 0 1000000 0        1Hz
	//63 0 250000 0         5Hz
	//63 0 100000 0         10Hz
	UCS_LOGD("batch cmd:%s", buf);
	sscanf(buf, "%d %d %d %d\n", &para1, &para2, &para3, &para4);
	if (para1 != 63) {/* return if para1 is not cmd code */
		return size;
	}

	if (para3 == 100000) {
		hz = 10;
	} else if (para3 == 250000) {
		hz = 4;
	} else if (para3 == 1000000) {
		hz = 1;
	} else {
		hz = -1;
	}
	UCS_LOGD("batch get hz=%d", hz);
	if (hz > 0) {
		ucs12cm0_set_samp_freq(UCS12CM0_obj->client, hz);
	}
	return size;
}

static ssize_t UCS12CM0_calibration_show(struct device *dev,
		struct device_attribute *attr, char *buf)
{
	return 1;
}

static ssize_t UCS12CM0_calibration_store(struct device *dev,
		struct device_attribute *attr, const char *buf, size_t size)
{
	bool value;
	static int cct = 0;
	if (!UCS12CM0_obj) {
		UCS_LOGE("obj is null");
		return 0;
	}

	if (strtobool(buf, &value))
		return -EINVAL;

	if (value) {
		if (cct == 0) {
			cct = 1;
			input_report_abs(UCS12CM0_obj->a_idev, ABS_GAS, cct);//lux

		} else {
			cct = 0;
			input_report_abs(UCS12CM0_obj->a_idev, ABS_GAS, cct);//lux
		}
	}

	input_sync(UCS12CM0_obj->a_idev);
	return size;
}

static ssize_t UCS12CM0_debug_show(struct device *dev,
	struct device_attribute *attr, char *buf)
{
	int len = 0;

	len += scnprintf(buf, PAGE_SIZE, "debug flag = %d\n", ucs12cm0_debug_flag);
	return len;
}

static ssize_t UCS12CM0_debug_store(struct device *dev,
	struct device_attribute *attr, const char *buf, size_t size)
{
	bool value;

	if (strtobool(buf, &value))
		return -EINVAL;
	ucs12cm0_debug_flag = value;
	UCS_LOGD("debug flag set = %d", ucs12cm0_debug_flag);
	return size;
}

static DEVICE_ATTR(als, 0664, UCS12CM0_als_show, NULL);
static DEVICE_ATTR(enable, 0664, UCS12CM0_device_enable_show, UCS12CM0_device_enable_store);
static DEVICE_ATTR(batch, 0664, ucs12cm0_device_batch_show, ucs12cm0_device_batch_store);
static DEVICE_ATTR(UCS12CM0_enable, 0664, UCS12CM0_enable_show, UCS12CM0_enable_store);
static DEVICE_ATTR(status, 0664, UCS12CM0_show_status, NULL);
static DEVICE_ATTR(reg, 0664, UCS12CM0_show_reg, UCS12CM0_store_reg);
static DEVICE_ATTR(calibration, 0664, UCS12CM0_calibration_show, UCS12CM0_calibration_store);
static DEVICE_ATTR(debug, 0664, UCS12CM0_debug_show, UCS12CM0_debug_store);

static struct attribute *ucs12cm0_attributes[] = {
	&dev_attr_als.attr,
	&dev_attr_enable.attr,
	&dev_attr_batch.attr,
	&dev_attr_UCS12CM0_enable.attr,
	&dev_attr_status.attr,
	&dev_attr_reg.attr,
	&dev_attr_calibration.attr,
	&dev_attr_debug.attr,
	NULL
};

static const struct attribute_group ucs12cm0_attr_group = {
	.attrs = ucs12cm0_attributes,
};

static int UCS12CM0_create_attr(struct i2c_client *client)
{	int err = 0;
	err = sysfs_create_group(&client->dev.kobj, &ucs12cm0_attr_group);
	return err;
}

int get_alsps_dts_func(struct device_node *node, struct alsps_hw *hw)
{
	return 0;
}

int int_FLAG_zero(void)
{
	u8 databuf[2] = {0, 0};
	int ret = 0;

	databuf[1] = 0x00;
	databuf[0] = UCS12CM0_REG_INT_FLAG;

	ret = UCS12CM0_i2c_master_operate(UCS12CM0_obj->client, databuf, 0x2, I2C_FLAG_WRITE);
	if (ret < 0) {
		UCS_LOGE("i2c_master_send function err");
		return -1;
	}

	return 0;
}

static irqreturn_t ucs12cm0_irq(int irq, void *handle)
{
	int ret = 0;
	static u16 cct = 0;
	static uint32_t irq_cnt = 0, read_cnt = 0;

	irq_cnt++;
	if (UCS12CM0_obj->a_idev) {
		if (UCS12CM0_read_als(UCS12CM0_obj->client, &UCS12CM0_obj->als) == 0) {
			input_report_abs(UCS12CM0_obj->a_idev, ABS_X, UCS12CM0_obj->r_als);//r
			input_report_abs(UCS12CM0_obj->a_idev, ABS_Y, UCS12CM0_obj->g_als);//g
			input_report_abs(UCS12CM0_obj->a_idev, ABS_Z, UCS12CM0_obj->b_als);//b
			input_report_abs(UCS12CM0_obj->a_idev, ABS_THROTTLE,UCS12CM0_obj->w_als);//w
			read_cnt++;
			if (cct == 0) {
				cct=1;
				input_report_abs(UCS12CM0_obj->a_idev, ABS_MISC, cct);//lux
				input_report_abs(UCS12CM0_obj->a_idev, ABS_DISTANCE, cct);//cct

			} else {
				cct = 0;
				input_report_abs(UCS12CM0_obj->a_idev, ABS_MISC, cct);//lux
				input_report_abs(UCS12CM0_obj->a_idev, ABS_DISTANCE, cct);//cct
			}
			input_sync(UCS12CM0_obj->a_idev);
		}
	}

	/* 10Hz -> 100S logd once */
	if (irq_cnt % 1000 == 0) {
		UCS_LOGD("irqcnt=%d,readcnt=%d", irq_cnt, read_cnt);
	}

	ret = int_FLAG_zero();
	if (ret < 0) {
		UCS_LOGE("int_FLAG_zero function err");
		return -1;
	}

	return 0;
}

static int UCS12CM0_i2c_probe(struct i2c_client *client, const struct i2c_device_id *id)
{
	struct UCS12CM0_priv *obj = NULL;
	struct device *dev = &client->dev;
	int err = 0;
	int ret = 0;
	unsigned int irq_gpio;

	UCS_LOGD("i2c probe enter");
	if (!client || !client->dev.of_node) {
		UCS_LOGE("Invalid input");
		return -EINVAL;
	}
	//检查 adapter 是否支持某个i2c协议的传输
	if (!i2c_check_functionality(client->adapter, I2C_FUNC_SMBUS_BYTE_DATA)) {
		UCS_LOGE("Failed check I2C functionality");
		return -ENODEV;
	}

	/* get customization and power on */
	obj = kzalloc(sizeof(*obj), GFP_KERNEL);
	if (!obj) {
		UCS_LOGE("devm_kzalloc error");
		err = -ENOMEM;
		goto exit;
	}

	obj->client = client;
	i2c_set_clientdata(client, obj);
	UCS12CM0_obj = obj;
	mutex_init(&obj->enable_mutex);

	err = get_alsps_dts_func(client->dev.of_node, &obj->hw);
	if (err < 0) {
		UCS_LOGE("get customization info from dts failed");
		goto exit_init_failed;
	}

	atomic_set(&obj->als_debounce, 200);
	atomic_set(&obj->als_deb_on, 0);
	atomic_set(&obj->als_deb_end, 0);
	atomic_set(&obj->als_suspend, 0);
	obj->enable = 0;

	err = UCS12CM0_init_client(client);
	if (err) {
		UCS_LOGE("init client failed");
		goto exit_init_failed;
	}

	UCS12CM0_obj->a_idev = input_allocate_device();
	if (!UCS12CM0_obj->a_idev) {
		UCS_LOGE("allocate input device failed");
		ret = -ENODEV;
		goto input_a_alloc_failed;
	}

	UCS12CM0_obj->a_idev->name = "ucs12cm0";
	UCS12CM0_obj->a_idev->id.bustype = BUS_I2C;
	set_bit(EV_ABS, UCS12CM0_obj->a_idev->evbit);//绝对坐标事件
	set_bit(ABS_X, UCS12CM0_obj->a_idev->absbit);//杂项事件
	set_bit(ABS_Y, UCS12CM0_obj->a_idev->absbit);//杂项事件
	set_bit(ABS_Z, UCS12CM0_obj->a_idev->absbit);//杂项事件
	set_bit(ABS_MISC, UCS12CM0_obj->a_idev->absbit);//杂项事件
	set_bit(ABS_DISTANCE, UCS12CM0_obj->a_idev->absbit);//杂项事件
	set_bit(ABS_THROTTLE, UCS12CM0_obj->a_idev->absbit);//杂项事件
	set_bit(ABS_GAS, UCS12CM0_obj->a_idev->absbit);//杂项事件

	//参数 chip->a_idev 设备ABS_MISC 范围是0到 +65535，数据误差是0到0，中心平滑位置是0
	input_set_abs_params(UCS12CM0_obj->a_idev, ABS_MISC, 0, 65535, 0, 0);
	input_set_abs_params(UCS12CM0_obj->a_idev, ABS_DISTANCE, 0, 65535, 0, 0);
	input_set_abs_params(UCS12CM0_obj->a_idev, ABS_X, 0, 65535, 0, 0);
	input_set_abs_params(UCS12CM0_obj->a_idev, ABS_Y, 0, 65535, 0, 0);
	input_set_abs_params(UCS12CM0_obj->a_idev, ABS_Z, 0, 65535, 0, 0);
	input_set_abs_params(UCS12CM0_obj->a_idev, ABS_RUDDER, 0, 65535, 0, 0);
	input_set_abs_params(UCS12CM0_obj->a_idev, ABS_PRESSURE, 0, 65535, 0, 0);
	input_set_abs_params(UCS12CM0_obj->a_idev, ABS_THROTTLE, 0, 65535, 0, 0);
	input_set_abs_params(UCS12CM0_obj->a_idev, ABS_GAS, 0, 1, 0, 0);
	dev_set_drvdata(&UCS12CM0_obj->a_idev->dev, UCS12CM0_obj);
	ret = input_register_device(UCS12CM0_obj->a_idev);
	if (ret) {
		UCS_LOGE("register input device failed");
		input_free_device(UCS12CM0_obj->a_idev);
		goto input_a_alloc_failed;
	}

	irq_gpio = of_get_named_gpio(client->dev.of_node, "ucsintr-gpio", 0);
	if (irq_gpio < 0) {
		UCS_LOGE("invalid irq-gpio in dts: %d", irq_gpio);
		goto exit_init_failed;
	}

	client->irq = gpio_to_irq(irq_gpio);
	UCS12CM0_obj->irq = client->irq;
	ret = request_threaded_irq(client->irq, NULL, &ucs12cm0_irq,
			IRQF_TRIGGER_FALLING | IRQF_SHARED |IRQF_ONESHOT,
			dev_name(dev), obj);
	if (ret) {
		UCS_LOGE("Failed to request irq %d", client->irq);
		goto exit_init_failed;
	}
	disable_irq(UCS12CM0_obj->irq);
	UCS12CM0_obj->irq_flag = 0;

	err = UCS12CM0_create_attr(client);
	if (err) {
		UCS_LOGE("create attribute err = %d", err);
		goto exit_create_attr_failed;
	}

	UCS_LOGD("i2c probe success");
	return 0;

exit_create_attr_failed:
	input_unregister_device(UCS12CM0_obj->a_idev);
exit_init_failed:
input_a_alloc_failed:
	mutex_destroy(&obj->enable_mutex);
	kfree(obj);
exit:
	obj = NULL;
	UCS12CM0_obj = NULL;
	return err;
}

static int UCS12CM0_i2c_remove(struct i2c_client *client)
{
	return 0;
}

#if CONFIG_UCS12CM0_PM_SLEEP
static int UCS12CM0_i2c_suspend(struct device *dev)
{
	return 0;
}
static int UCS12CM0_i2c_resume(struct device *dev)
{
	return 0;
}
#endif 

#if CONFIG_UCS12CM0_PM_SLEEP
static const struct dev_pm_ops UCS12CM0_pm_ops = {
	SET_SYSTEM_SLEEP_PM_OPS(UCS12CM0_i2c_suspend, UCS12CM0_i2c_resume)
};
#endif

#ifdef CONFIG_OF
static const struct of_device_id alsps_of_match[] = {
	{.compatible = "ucs12cm0,alsps"},
	{},
};
#endif
static struct i2c_device_id UCS12CM0_i2c_id[] = {
	{ "ucs12cm0,alsps", 0 },
	{}
};
MODULE_DEVICE_TABLE(i2c, UCS12CM0_i2c_id);

static struct i2c_driver UCS12CM0_i2c_driver = {
	.probe = UCS12CM0_i2c_probe,
	.remove = UCS12CM0_i2c_remove,
	.id_table = UCS12CM0_i2c_id,
	.driver = {
		.name = "UCS12CM0",
		.owner = THIS_MODULE,
#if CONFIG_UCS12CM0_PM_SLEEP
		.pm   = &UCS12CM0_pm_ops,
#endif
#ifdef CONFIG_OF
		.of_match_table = alsps_of_match,
#endif
	},
};

static int __init UCS12CM0_init(void)
{
	return i2c_add_driver(&UCS12CM0_i2c_driver);
}

static void __exit UCS12CM0_exit(void)
{
	i2c_del_driver(&UCS12CM0_i2c_driver);
}

module_init(UCS12CM0_init);
module_exit(UCS12CM0_exit);

MODULE_AUTHOR("Jiawei Chen");
MODULE_DESCRIPTION("UCS12CM0 driver");
MODULE_LICENSE("GPL");
