/*
 * SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2023 Anhui Yunshu Zhihui Technology Co., Ltd.
 */
#include <linux/delay.h>
#include <linux/i2c.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/types.h>
#include <linux/stat.h>
#include <linux/notifier.h>

#define READ_BUF_MAX_SIZE 64
#define WRITE_BUF_MAX_SIZE 64

struct lt8911_i2c {
	struct i2c_client *i2c_client;
	struct gpio_desc* lt_8911_rst;
	u8 i2c_wbuf[WRITE_BUF_MAX_SIZE];
	u8 i2c_rbuf[READ_BUF_MAX_SIZE];
};

struct lt8911_i2c lt8911_g;
static DEFINE_MUTEX(lt8911_lock);

/***************************LT8911 Config**********************/
//#define _1920x1200_eDP_Panel_
#define _1080P_eDP_Panel_
//#define _1366x768_eDP_Panel_
//#define _1280x800_eDP_Panel_
//#define _1600x900_eDP_Panel_

#ifdef CONFIG_LCD_TV133WUM_NW0_MIPI_HD
#define SCRAMBLE_MODE 0x00 //0x80: edp, 0x00: dp
#else
#define SCRAMBLE_MODE 0x80 //0x80: edp, 0x00: dp
#endif

//#define sync_polarity 0x00 //0x00: no_adj; 0x20: vs_adj; 0x10: hs_adj; 0x30: H/Vs adj;

//#define _6bit_

//#define _dither_enable_

#define _link_train_enable_

//////////option for debug///////////
//#define _read_edid_
//#define _EDP_Pattern_
//#define _Msa_Active_Only_
//#define _pcr_mk_pr_debug_
//#define _htotal_stable_check_

//#define _gpio_sync_output_
//#define sync_source 0x01 //gpio output lvds Rx sync
#define sync_source 0x02 //gpio output lvds portA sync
//#define sync_source 0x03 //gpio output lvds portB sync
//gpio2: de, gpio3: vs, gpio4: hs.

struct video_timing{
	u16 hfp;
	u16 hs;
	u16 hbp;
	u16 hact;
	u16 htotal;
	u16 vfp;
	u16 vs;
	u16 vbp;
	u16 vact;
	u16 vtotal;
	u32 pclk_khz;
};

struct Lane_No{
	u8	swing_high_byte;
	u8	swing_low_byte;
	u8	emph_high_byte;
	u8	emph_low_byte;
};
/****************************config end******************************/


#ifdef _1080P_eDP_Panel_
#define LANE_CNT 2
#define PCR_PLL_PREDIV 0x40
#define PCR_M 0x17 //148.5M
//hfp, hs, hbp,hact,htotal,vfp, vs, vbp, vact,vtotal,

#ifdef CONFIG_LCD_TV133WUM_NW0_MIPI_HD
static struct video_timing lt8911_video ={36, 36, 40, 1920, 2032, 3, 4, 53, 1200, 1260, 155360};
#else
static struct video_timing lt8911_video ={48, 90, 32,1920,  2090,  3,  31,  6, 1200, 1240, 155360};
#endif

#endif

#ifdef _1366x768_eDP_Panel_
#define LANE_CNT 1
#define PCR_PLL_PREDIV 0x44
#define PCR_M 0x17   //74M
//hfp, hs, hbp,hact,htotal,vfp, vs, vbp, vact,vtotal,
static struct video_timing lt8911_video = {14, 56,  64,1366,  1500,  1,  3,  28, 768,   800, 74000};
#endif

u8 EDID_DATA[128] = {0};
static bool edp_idle_flag = 1;

#define MSA_SW_MODE 0x80 //MSA from register
#define MSA_HW_MODE 0x00 //MSA from video check

#define EDP_IDLE_PTN_ON 0x04
#define EDP_IDLE_PTN_OFF 0x00

static int lt8911_write_byte(struct lt8911_i2c* pdata, const u8 reg, u8 value)
{
	struct i2c_client *client = pdata->i2c_client;
	struct i2c_msg msg = {
		.addr = client->addr,
		.flags = 0,
		.len = 2,
		.buf = pdata->i2c_wbuf,
	};

	memset(pdata->i2c_wbuf, 0,  sizeof(pdata->i2c_wbuf));

	pdata->i2c_wbuf[0] = reg;
	pdata->i2c_wbuf[1] = value;

	if (i2c_transfer(client->adapter, &msg, 1) < 1) {
		pr_debug("i2c write failed\n");
		return -EIO;
	}

	return 0;
}

static int lt8911_read(struct lt8911_i2c* pdata, u8 reg, char *buf, u32 size)
{
	struct i2c_client *client = pdata->i2c_client;
	struct i2c_msg msg[2] = {
		{
			.addr = client->addr,
			.flags = 0,//Ð´
			.len = 1,
			.buf = pdata->i2c_wbuf,
		},
		{
			.addr = client->addr,
			.flags = I2C_M_RD,//¶Á
			.len = size,
			.buf = pdata->i2c_rbuf,
		}
	};

	memset(pdata->i2c_wbuf, 0x0, WRITE_BUF_MAX_SIZE);//Çå¿Õ
	memset(pdata->i2c_rbuf, 0x0, READ_BUF_MAX_SIZE);//Çå¿Õ

	pdata->i2c_wbuf[0] = reg;

	if (i2c_transfer(client->adapter, msg, 2) != 2) {
		pr_debug("i2c read failed\n");
		return -EIO;
	}

	memcpy(buf, pdata->i2c_rbuf, size);

	return 0;
}

void LT8911EXB_IIC_Write_byte( u8 RegAddr, u8 data )
{
	mutex_lock(&lt8911_lock);
	lt8911_write_byte(&lt8911_g, RegAddr, data);
	mutex_unlock(&lt8911_lock);
};

u8 LT8911EXB_IIC_Read_byte( u8 RegAddr )
{
	u8 val = 0;
	mutex_lock(&lt8911_lock);
	lt8911_read(&lt8911_g, RegAddr, &val, 1);
	mutex_unlock(&lt8911_lock);
	return val;
};

void LT8911_ChipID(void)
{
	LT8911EXB_IIC_Write_byte(0xff,0x81);//register bank
	LT8911EXB_IIC_Write_byte(0x08,0x7f);
	pr_debug("\r\nLT8911EX chip ID:%x,",LT8911EXB_IIC_Read_byte(0x00));
	pr_debug("%x, ",LT8911EXB_IIC_Read_byte(0x01));
	pr_debug("%x, ",LT8911EXB_IIC_Read_byte(0x02));
}

void LT8911_SetVideoTiming(struct video_timing *video_format)
{

	u32 pclk_khz;
	u8 dessc_m;

	//edp msa
	LT8911EXB_IIC_Write_byte(0xff,0xa8);
	LT8911EXB_IIC_Write_byte(0x2d,0x88); //bit[7]£º1 = register msa, 0 = hardware msa

	pr_debug("LT8911_SetVideoTiming 1\n");

#ifdef _Msa_Active_Only_
	LT8911EXB_IIC_Write_byte(0x05,0x00);
	LT8911EXB_IIC_Write_byte(0x06,0x00);//htotal
	LT8911EXB_IIC_Write_byte(0x07,0x00);
	LT8911EXB_IIC_Write_byte(0x08,0x00);//h_start
	LT8911EXB_IIC_Write_byte(0x09,0x00);
	LT8911EXB_IIC_Write_byte(0x0a,0x00);  //hsa
	LT8911EXB_IIC_Write_byte(0x0b,(u8)(video_format->hact/256));
	LT8911EXB_IIC_Write_byte(0x0c,(u8)(video_format->hact%256)); //hactive
	LT8911EXB_IIC_Write_byte(0x0d,0x00);
	LT8911EXB_IIC_Write_byte(0x0e,0x00);//vtotal
	LT8911EXB_IIC_Write_byte(0x11,0x00);
	LT8911EXB_IIC_Write_byte(0x12,0x00);
	LT8911EXB_IIC_Write_byte(0x14,0x00);
	LT8911EXB_IIC_Write_byte(0x15,(u8)(video_format->vact/256));
	LT8911EXB_IIC_Write_byte(0x16,(u8)(video_format->vact%256));  //vactive
#else
	LT8911EXB_IIC_Write_byte(0x05,(u8)(video_format->htotal/256));
	LT8911EXB_IIC_Write_byte(0x06,(u8)(video_format->htotal%256));//htotal
	LT8911EXB_IIC_Write_byte(0x07,(u8)((video_format->hs+video_format->hbp)/256));
	LT8911EXB_IIC_Write_byte(0x08,(u8)((video_format->hs+video_format->hbp)%256));//h_start
	LT8911EXB_IIC_Write_byte(0x09,(u8)(video_format->hs/256));
	LT8911EXB_IIC_Write_byte(0x0a,(u8)(video_format->hs%256));   //hsa
	LT8911EXB_IIC_Write_byte(0x0b,(u8)(video_format->hact/256));
	LT8911EXB_IIC_Write_byte(0x0c,(u8)(video_format->hact%256)); //hactive
	LT8911EXB_IIC_Write_byte(0x0d,(u8)(video_format->vtotal/256));
	LT8911EXB_IIC_Write_byte(0x0e,(u8)(video_format->vtotal%256));//vtotal
	LT8911EXB_IIC_Write_byte(0x11,(u8)((video_format->vs+video_format->vbp)/256));
	LT8911EXB_IIC_Write_byte(0x12,(u8)((video_format->vs+video_format->vbp)%256));//v_start
	LT8911EXB_IIC_Write_byte(0x14,(u8)(video_format->vs%256));    //vsa
	LT8911EXB_IIC_Write_byte(0x15,(u8)(video_format->vact/256));
	LT8911EXB_IIC_Write_byte(0x16,(u8)(video_format->vact%256));  //vactive
#endif

	// ldvd de only mode to regenerate h/v sync.
	LT8911EXB_IIC_Write_byte(0xff,0xd8);
	LT8911EXB_IIC_Write_byte(0x20,(u8)(video_format->hfp/256));
	LT8911EXB_IIC_Write_byte(0x21,(u8)(video_format->hfp%256));

	LT8911EXB_IIC_Write_byte(0x22,(u8)(video_format->hs/256));
	LT8911EXB_IIC_Write_byte(0x23,(u8)(video_format->hs%256));

	LT8911EXB_IIC_Write_byte(0x24,(u8)(video_format->htotal/256));
	LT8911EXB_IIC_Write_byte(0x25,(u8)(video_format->htotal%256));

	LT8911EXB_IIC_Write_byte(0x26,(u8)(video_format->vfp%256));
	LT8911EXB_IIC_Write_byte(0x27,(u8)(video_format->vs%256));


	//de-sscpll to gererate pixel clock for pattern
	pclk_khz = video_format->pclk_khz;
	dessc_m =  (pclk_khz * 4) /(25*1000);
	LT8911EXB_IIC_Write_byte(0xff,0x85);
	LT8911EXB_IIC_Write_byte(0xaa,dessc_m);	//MK[30:24]
	pr_debug("end\n");
}



void LT8911_MIPI_Video_Timing(struct video_timing *video_format)
{
	LT8911EXB_IIC_Write_byte(0xff,0xd0);
	LT8911EXB_IIC_Write_byte(0x0d,(u8)(video_format->vtotal/256));
	LT8911EXB_IIC_Write_byte(0x0e,(u8)(video_format->vtotal%256));//vtotal
	LT8911EXB_IIC_Write_byte(0x0f,(u8)(video_format->vact/256));
	LT8911EXB_IIC_Write_byte(0x10,(u8)(video_format->vact%256));  //vactive
	LT8911EXB_IIC_Write_byte(0x11,(u8)(video_format->htotal/256));
	LT8911EXB_IIC_Write_byte(0x12,(u8)(video_format->htotal%256));//htotal
	LT8911EXB_IIC_Write_byte(0x13,(u8)(video_format->hact/256));
	LT8911EXB_IIC_Write_byte(0x14,(u8)(video_format->hact%256)); //hactive
	LT8911EXB_IIC_Write_byte(0x15,(u8)(video_format->vs%256));   //vsa
	LT8911EXB_IIC_Write_byte(0x16,(u8)(video_format->hs%256));   //hsa
	LT8911EXB_IIC_Write_byte(0x17,(u8)(video_format->vfp/256));
	LT8911EXB_IIC_Write_byte(0x18,(u8)(video_format->vfp%256));  //vfp
	LT8911EXB_IIC_Write_byte(0x19,(u8)(video_format->hfp/256));
	LT8911EXB_IIC_Write_byte(0x1a,(u8)(video_format->hfp%256));  //hfp
}

void LT8911_Init(void)
{
	u8 i;
	/* init */
	LT8911EXB_IIC_Write_byte(0xff,0x81);
	LT8911EXB_IIC_Write_byte(0x08,0x7f); //i2c over aux issue
	LT8911EXB_IIC_Write_byte(0x49,0xff); //enable 0x87xx

	LT8911EXB_IIC_Write_byte(0xff,0x82); //GPIO test output
	LT8911EXB_IIC_Write_byte(0x5a,0x0e);

	//for power consumption//
	LT8911EXB_IIC_Write_byte(0xff,0x81);
	LT8911EXB_IIC_Write_byte(0x05,0x06);
	LT8911EXB_IIC_Write_byte(0x43,0x00);
	LT8911EXB_IIC_Write_byte(0x44,0x1f);
	LT8911EXB_IIC_Write_byte(0x45,0xf7);
	LT8911EXB_IIC_Write_byte(0x46,0xf6);
	LT8911EXB_IIC_Write_byte(0x49,0x7f);

	LT8911EXB_IIC_Write_byte(0xff,0x82);
	LT8911EXB_IIC_Write_byte(0x12,0x33);

	/* mipi Rx analog */
	LT8911EXB_IIC_Write_byte(0xff,0x82);
	LT8911EXB_IIC_Write_byte(0x32,0x51);
	LT8911EXB_IIC_Write_byte(0x35,0x62); //EQ current 0x42
	LT8911EXB_IIC_Write_byte(0x3a,0x77); //EQ 12.5db
	LT8911EXB_IIC_Write_byte(0x3b,0x77); //EQ 12.5db
	LT8911EXB_IIC_Write_byte(0x4c,0x0c);
	LT8911EXB_IIC_Write_byte(0x4d,0x00);

	/* dessc_pcr  pll analog */
	LT8911EXB_IIC_Write_byte(0xff,0x82);
	LT8911EXB_IIC_Write_byte(0x6a,0x43); //final setting: 0x40
	LT8911EXB_IIC_Write_byte(0x6b,PCR_PLL_PREDIV); //0x44:pre-div = 2
	//LT8911EXB_IIC_Write_byte(0x6b,0x44);
	LT8911EXB_IIC_Write_byte(0x6e,0x81);

	/* dessc pll digital */
	LT8911EXB_IIC_Write_byte(0xff,0x85);
	LT8911EXB_IIC_Write_byte(0xa9,0x31);
	LT8911EXB_IIC_Write_byte(0xaa,0x17);
	LT8911EXB_IIC_Write_byte(0xab,0xba);
	LT8911EXB_IIC_Write_byte(0xac,0xe1);
	LT8911EXB_IIC_Write_byte(0xad,0x47);
	LT8911EXB_IIC_Write_byte(0xae,0x01);
	LT8911EXB_IIC_Write_byte(0xae,0x11);

	/* Digital Top */
	LT8911EXB_IIC_Write_byte(0xff,0x85);
	LT8911EXB_IIC_Write_byte(0xc0,0x01); //select mipi Rx
#ifdef _6bit_
	LT8911EXB_IIC_Write_byte(0xb0,0xd0); //enable dither
#endif

	/* mipi Rx Digital */
	LT8911EXB_IIC_Write_byte(0xff, 0xd0);
	//LT8911EXB_IIC_Write_byte(0x00, 0x00); //0x03: 3lanes, 0x00: 4lanes
	LT8911EXB_IIC_Write_byte(0x02, 0x08);   //settle
	LT8911EXB_IIC_Write_byte(0x08, 0x00);

	LT8911EXB_IIC_Write_byte(0x0c, 0x20);  //fifo position
	LT8911EXB_IIC_Write_byte(0x1c, 0x20);  //fifo position
	LT8911EXB_IIC_Write_byte(0x24, 0x70);  //pcr mode( de hs vs)

	//LT8911EXB_IIC_Write_byte(0x2d, 0x1f); //M up limit
	LT8911EXB_IIC_Write_byte(0x31, 0x0a);   //M down limit

	/*stage1 hs mode*/
	LT8911EXB_IIC_Write_byte(0x25, 0x90);  //line limit
	LT8911EXB_IIC_Write_byte(0x2a, 0x3a);  //step in limit
	LT8911EXB_IIC_Write_byte(0x21, 0x4f);  //hs_step
	LT8911EXB_IIC_Write_byte(0x22, 0xff);

	/*stage2 de mode*/
	LT8911EXB_IIC_Write_byte(0x0a, 0x02); //de adjust pre line
	LT8911EXB_IIC_Write_byte(0x38, 0x02); //de_threshold 1
	LT8911EXB_IIC_Write_byte(0x39, 0x04); //de_threshold 2
	LT8911EXB_IIC_Write_byte(0x3a, 0x08); //de_threshold 3
	LT8911EXB_IIC_Write_byte(0x3b, 0x10); //de_threshold 4

	LT8911EXB_IIC_Write_byte(0x3f, 0x02); //de_step 1
	LT8911EXB_IIC_Write_byte(0x40, 0x04); //de_step 2
	LT8911EXB_IIC_Write_byte(0x41, 0x08); //de_step 3
	LT8911EXB_IIC_Write_byte(0x42, 0x10); //de_step 4

	/*stage2 hs mode*/
	LT8911EXB_IIC_Write_byte(0x1e, 0x01); // hs threshold
	LT8911EXB_IIC_Write_byte(0x23, 0xf0); // hs step

	LT8911EXB_IIC_Write_byte(0x2b, 0x80); //stable out // V1.8 20200417

#ifdef _EDP_Pattern_
	LT8911EXB_IIC_Write_byte(0x26,(PCR_M|0x80));
#else
	LT8911EXB_IIC_Write_byte(0x26,PCR_M);
#endif

	LT8911_MIPI_Video_Timing((struct video_timing *)&lt8911_video); //defualt setting is 1080P

	LT8911EXB_IIC_Write_byte(0xff,0x81); //PCR reset
	LT8911EXB_IIC_Write_byte(0x03,0x7b);
	LT8911EXB_IIC_Write_byte(0x03,0xff);

	/* Txpll 2.7G*/
	LT8911EXB_IIC_Write_byte(0xff,0x87);
	LT8911EXB_IIC_Write_byte(0x19,0x31);
	LT8911EXB_IIC_Write_byte(0xff,0x82);
	LT8911EXB_IIC_Write_byte(0x02,0x42);
	LT8911EXB_IIC_Write_byte(0x03,0x00);
	LT8911EXB_IIC_Write_byte(0x03,0x01);
	LT8911EXB_IIC_Write_byte(0xff,0x81);
	LT8911EXB_IIC_Write_byte(0x09,0xfc);
	LT8911EXB_IIC_Write_byte(0x09,0xfd);
	LT8911EXB_IIC_Write_byte(0xff,0x87);
	LT8911EXB_IIC_Write_byte(0x0c,0x11);

	for(i=0;i<5;i++) //Check Tx PLL
	{
		mdelay(5);
		if (LT8911EXB_IIC_Read_byte(0x37)&0x02)
		{
			pr_debug("\r\nLT8911 tx pll locked");
			break;
		}
		else
		{
			pr_debug("\r\nLT8911 tx pll unlocked");
			LT8911EXB_IIC_Write_byte(0xff,0x81);
			LT8911EXB_IIC_Write_byte(0x09,0xfc);
			LT8911EXB_IIC_Write_byte(0x09,0xfd);
			LT8911EXB_IIC_Write_byte(0xff,0x87);
			LT8911EXB_IIC_Write_byte(0x0c,0x10);
			LT8911EXB_IIC_Write_byte(0x0c,0x11);
		}
	}

	/* tx phy */
	LT8911EXB_IIC_Write_byte(0xff,0x82);
	LT8911EXB_IIC_Write_byte(0x11,0x00);
	LT8911EXB_IIC_Write_byte(0x13,0x10);
	LT8911EXB_IIC_Write_byte(0x14,0x0c);
	LT8911EXB_IIC_Write_byte(0x14,0x08);
	LT8911EXB_IIC_Write_byte(0x13,0x20);
	LT8911EXB_IIC_Write_byte(0xff,0x82);
	LT8911EXB_IIC_Write_byte(0x0e,0x25);
	LT8911EXB_IIC_Write_byte(0xff,0x80);
	LT8911EXB_IIC_Write_byte(0x40,0x22);

	/*eDP Tx Digital */
	LT8911EXB_IIC_Write_byte(0xff,0xa8);
#ifdef _EDP_Pattern_
	LT8911EXB_IIC_Write_byte(0x24,0x52);
	LT8911EXB_IIC_Write_byte(0x27,0x50); //0x50:Pattern; 0x10:mipi video
#else
	LT8911EXB_IIC_Write_byte(0x27,0x10); //0x50:Pattern; 0x10:mipi video
#endif

#ifdef _6bit_
	LT8911EXB_IIC_Write_byte(0x17,0x00);
	LT8911EXB_IIC_Write_byte(0x18,0x00);
#endif

	LT8911EXB_IIC_Write_byte(0xff,0xa0); //nvid = 0x080000;
	LT8911EXB_IIC_Write_byte(0x00,0x00);
	LT8911EXB_IIC_Write_byte(0x01,0x80);
}

void LT8911_InterruptEnable(void)
{
	LT8911EXB_IIC_Write_byte(0xff,0x85);
	LT8911EXB_IIC_Write_byte(0x08,0x3f); //fm clr

	LT8911EXB_IIC_Write_byte(0x65,0x7f); //vid chk hact clr
	LT8911EXB_IIC_Write_byte(0x07,0x7f); //vid chk clr
}

u8 DpcdRead(u32 Address)
{
	u8 DpcdValue = 0x00;
	u8 AddressH = 0x0f & (Address>>16);
	u8 AddressM = 0xff & (Address>>8);
	u8 AddressL = 0xff &  Address;
	u8 reg;

	LT8911EXB_IIC_Write_byte(0xff,0xac);
	LT8911EXB_IIC_Write_byte(0x00,0x00); //Soft Link train
	LT8911EXB_IIC_Write_byte(0xff,0xa6);
	LT8911EXB_IIC_Write_byte(0x2a,0x01);

	LT8911EXB_IIC_Write_byte(0xff,0xa6);
	LT8911EXB_IIC_Write_byte(0x2a,0x01);
	LT8911EXB_IIC_Write_byte(0x2b,(0x90|AddressH)); //CMD
	LT8911EXB_IIC_Write_byte(0x2b,AddressM); //addr[15:8]
	LT8911EXB_IIC_Write_byte(0x2b,AddressL); //addr[7:0]
	LT8911EXB_IIC_Write_byte(0x2b,0x00); //data lenth
	LT8911EXB_IIC_Write_byte(0x2c,0x00); //start Aux read edid

	mdelay(10); //more than 10ms
	reg = LT8911EXB_IIC_Read_byte(0x25);
	if((reg&0x0f)== 0x0c)
	{
		if(LT8911EXB_IIC_Read_byte(0x39) == 0x22)
		{
			LT8911EXB_IIC_Read_byte(0x2b);
			DpcdValue = LT8911EXB_IIC_Read_byte(0x2b);
		}
		else
			goto no_reply;
	}
	else if((reg&0x0f)== 0x0a)
		goto reply_nack;
	else if((reg&0x0f)== 0x09)
		goto reply_defer;
	else
		goto no_reply;

	pr_debug("\r\nDpcdRead: 0x%x%x%x= 0x%x ",AddressH,AddressM,AddressL,DpcdValue);


	return DpcdValue;
	/*error handle*/
no_reply:
	pr_debug("\r\nDpcdRead error: no_reply ");
	return 0;
reply_nack:
	pr_debug("\r\nDpcdRead error: reply_nack ");
	return 0;
reply_defer:
	pr_debug("\r\nDpcdRead error: reply_nack ");
	return 0;
}


bool DpcdWrite(u32 Address,u8 value )
{
	u8 AddressH = 0x0f & (Address>>16);
	u8 AddressM = 0xff & (Address>>8);
	u8 AddressL = 0xff &  Address    ;
	u8 reg;
	pr_debug("\r\nDpcdWrite: 0x%x,0x%x,0x%x= 0x%x ",AddressH,AddressM,AddressL,value);

	LT8911EXB_IIC_Write_byte(0xff,0xac);
	LT8911EXB_IIC_Write_byte(0x00,0x00); //Soft Link train
	LT8911EXB_IIC_Write_byte(0xff,0xa6);
	LT8911EXB_IIC_Write_byte(0x2a,0x01);

	LT8911EXB_IIC_Write_byte(0xff,0xa6);
	LT8911EXB_IIC_Write_byte(0x2a,0x01);
	LT8911EXB_IIC_Write_byte(0x2b,(0x80|AddressH)); //CMD
	LT8911EXB_IIC_Write_byte(0x2b,AddressM); //addr[15:8]
	LT8911EXB_IIC_Write_byte(0x2b,AddressL); //addr[7:0]
	LT8911EXB_IIC_Write_byte(0x2b,0x00); //data lenth
	LT8911EXB_IIC_Write_byte(0x2b,value); //data lenth
	LT8911EXB_IIC_Write_byte(0x2c,0x00); //start Aux read edid

	mdelay(10); //more than 10ms
	reg = LT8911EXB_IIC_Read_byte(0x25);
	if((reg&0x0f)== 0x0c)
	{
		return 0;
	}
	else if((reg&0x0f)== 0x0a)
		goto reply_nack;
	else if((reg&0x0f)== 0x09)
		goto reply_defer;
	else
		goto no_reply;

	/*error handle*/
no_reply:
	pr_debug("\r\nDpcdRead error: no_reply ");
	return 1;
reply_nack:
	pr_debug("\r\nDpcdRead error: reply_nack ");
	return 1;
reply_defer:
	pr_debug("\r\nDpcdRead error: reply_nack ");
	return 1;
}

void LT8911_LinkTrain(void)
{
	if(SCRAMBLE_MODE == 0x80)
	{
		DpcdWrite(0x10a,0x01);
	}else if(SCRAMBLE_MODE == 0x00){
		DpcdWrite(0x10a,0x00);
	}

	LT8911EXB_IIC_Write_byte(0xff,0xa6);
	LT8911EXB_IIC_Write_byte(0x2a,0x00);

	LT8911EXB_IIC_Write_byte(0xff,0x81);
	LT8911EXB_IIC_Write_byte(0x07,0xfe);
	LT8911EXB_IIC_Write_byte(0x07,0xff);
	LT8911EXB_IIC_Write_byte(0x0a,0xfc);
	LT8911EXB_IIC_Write_byte(0x0a,0xfe);

	/* link train */
	LT8911EXB_IIC_Write_byte(0xff,0xa8);
	LT8911EXB_IIC_Write_byte(0x2d,MSA_SW_MODE|EDP_IDLE_PTN_OFF); //edp output video ;

	LT8911EXB_IIC_Write_byte(0xff,0x85);
	LT8911EXB_IIC_Write_byte(0x17,0xc0);
	LT8911EXB_IIC_Write_byte(0x1a,LANE_CNT);
	LT8911EXB_IIC_Write_byte(0xa1,(SCRAMBLE_MODE|0x03)); //scramble mode

#ifdef _link_train_enable_
	LT8911EXB_IIC_Write_byte(0xff,0xac);
	LT8911EXB_IIC_Write_byte(0x00,0x60);
	LT8911EXB_IIC_Write_byte(0x01,0x0a);
	LT8911EXB_IIC_Write_byte(0x0c,0x05);
	LT8911EXB_IIC_Write_byte(0x0c,0x45);
	pr_debug("\r\n\33[35mLT8911 link trian: hardware linktrain start...\033[37m");
#else
	LT8911EXB_IIC_Write_byte(0xff,0xac);
	LT8911EXB_IIC_Write_byte(0x00,0x00);
	LT8911EXB_IIC_Write_byte(0x01,0x0a);
	LT8911EXB_IIC_Write_byte(0x14,0x80);
	LT8911EXB_IIC_Write_byte(0x14,0x81);
	mdelay(20);
	LT8911EXB_IIC_Write_byte(0x14,0x84);
	mdelay(20);
	LT8911EXB_IIC_Write_byte(0x14,0xc0);
	pr_debug("\r\n\33[35mLT8911 link trian: no handshake linktrain\033[37m");
#endif

	edp_idle_flag = 0;
}



void LT8911_LinkTrainResultCheck(void)
{
#ifdef _link_train_enable_
	u8 i;
	u8 val;
	//int ret;

	LT8911EXB_IIC_Write_byte(0xff,0xac);
	for(i = 0; i< 10; i++)
	{
		val = LT8911EXB_IIC_Read_byte(0x82);
		if(val & 0x20)
		{
			if((val & 0x1f)==0x1e){
				pr_debug("\r\nLT8911_LinkTrainResultCheck: edp link train successed: 0x%x", val);
			}
			else{
				pr_debug("\r\nLT8911_LinkTrainResultCheck: edp link train failed: 0x%x", val);
				//while(1);
				LT8911EXB_IIC_Write_byte(0xff,0xac);
				LT8911EXB_IIC_Write_byte(0x00,0x00);
				LT8911EXB_IIC_Write_byte(0x01,0x0a);
				LT8911EXB_IIC_Write_byte(0x14,0x80);
				LT8911EXB_IIC_Write_byte(0x14,0x81);
				mdelay(50);
				LT8911EXB_IIC_Write_byte(0x14,0x84);
				mdelay(50);
				LT8911EXB_IIC_Write_byte(0x14,0xc0);
				pr_debug("\r\nLT8911_LinkTrainResultCheck: Enable eDP video output while linktrian fail");
				//while(1);
			}

			val = LT8911EXB_IIC_Read_byte(0x83);
			pr_debug("\r\nLT8911_LinkTrainResultCheck: panel link rate: 0x%x",val);
			val = LT8911EXB_IIC_Read_byte(0x84);
			pr_debug("\r\nLT8911_LinkTrainResultCheck: panel link count: 0x%x",val);
			return;
		}
		else
			pr_debug("\r\nLT8911_LinkTrainResultCheck: link trian on going...");
		mdelay(100);
	}
#endif
}


/* mipi should be ready before configuring below video check setting*/
void LT8911_video_check(void)
{
	//u8 temp;
	u32 reg=0x00;
	pr_debug("\r\n----------------------------------------------------------------------");
	/* mipi byte clk check*/
	LT8911EXB_IIC_Write_byte(0xff,0x85);
	LT8911EXB_IIC_Write_byte(0x1d,0x00); //FM select byte clk
	LT8911EXB_IIC_Write_byte(0x40,0xf7);
	LT8911EXB_IIC_Write_byte(0x41,0x30);
	LT8911EXB_IIC_Write_byte(0xa1,(SCRAMBLE_MODE | 0x02)); //video chech from mipi

	LT8911EXB_IIC_Write_byte(0xff,0x81); //video check rst
	LT8911EXB_IIC_Write_byte(0x09,0x7d);
	LT8911EXB_IIC_Write_byte(0x09,0xfd);

	LT8911EXB_IIC_Write_byte(0xff,0x85);
	mdelay(30);
	if(LT8911EXB_IIC_Read_byte(0x50)== 0x03)
	{
		reg = LT8911EXB_IIC_Read_byte(0x4d);
		reg = reg*256 + LT8911EXB_IIC_Read_byte(0x4e);
		reg = reg*256 + LT8911EXB_IIC_Read_byte(0x4f);

		pr_debug("\r\nvideo check: mipi clk = %d",reg);
	}
	else
		pr_debug("\r\nvideo check: mipi clk unstable");

	/* mipi vtotal check*/
	reg = LT8911EXB_IIC_Read_byte(0x76);
	reg = reg*256 + LT8911EXB_IIC_Read_byte(0x77);

	pr_debug("\r\nvideo check: Vtotal = %d",reg);

	/* mipi word count check*/
	LT8911EXB_IIC_Write_byte(0xff,0xd0);
	reg = LT8911EXB_IIC_Read_byte(0x82);
	reg = reg*256 + LT8911EXB_IIC_Read_byte(0x83);
	reg = reg/3;

	pr_debug("\r\nvideo check: Hact(word counter) = %d",reg);

	/* mipi Vact check*/
	reg = LT8911EXB_IIC_Read_byte(0x85);
	reg = reg*256 + LT8911EXB_IIC_Read_byte(0x86);

	pr_debug("\r\nvideo check: Vact = %d",reg);

	pr_debug("\r\nlane0 settle: 0x%x ",LT8911EXB_IIC_Read_byte(0x88));
	pr_debug("\r\nlane1 settle: 0x%x ",LT8911EXB_IIC_Read_byte(0x8a));
	pr_debug("\r\nlane2 settle: 0x%x ",LT8911EXB_IIC_Read_byte(0x8c));
	pr_debug("\r\nlane3 settle: 0x%x ",LT8911EXB_IIC_Read_byte(0x8e));

	pr_debug("\r\nlane0 sot: 0x%x ",LT8911EXB_IIC_Read_byte(0x89));
	pr_debug("\r\nlane1 sot: 0x%x ",LT8911EXB_IIC_Read_byte(0x8b));
	pr_debug("\r\nlane2 sot: 0x%x ",LT8911EXB_IIC_Read_byte(0x8d));
	pr_debug("\r\nlane3 sot: 0x%x ",LT8911EXB_IIC_Read_byte(0x8f));
	pr_debug("\r\n----------------------------------------------------------------------");
}

void LT8911_MainLoop(struct video_timing *video_format)
{
	u16 reg;
	u16 vtotal;
	static int flag_mipi_on = 1;

	vtotal = video_format->vtotal;
	LT8911EXB_IIC_Write_byte(0xff,0x85);
	LT8911EXB_IIC_Write_byte(0xa1,(SCRAMBLE_MODE | 0x02)); //video chech from mipi

	LT8911EXB_IIC_Write_byte(0xff,0x81); //video check rst
	LT8911EXB_IIC_Write_byte(0x09,0x7d);
	LT8911EXB_IIC_Write_byte(0x09,0xfd);
	mdelay(50);

	LT8911EXB_IIC_Write_byte(0xff,0x85);
	reg = LT8911EXB_IIC_Read_byte(0x76);
	reg = reg*256 + LT8911EXB_IIC_Read_byte(0x77);

	pr_debug("\r\nPCR reset: %d",reg);
	pr_debug("\r\nvtotal: %d",vtotal);
	if((reg <= (vtotal + 3))&&(reg >= (vtotal - 3)))
	{
		if(!flag_mipi_on)
		{
			mdelay(1000);
			LT8911EXB_IIC_Write_byte(0xff,0x81); //PCR reset
			LT8911EXB_IIC_Write_byte(0x03,0x7b);
			LT8911EXB_IIC_Write_byte(0x03,0xff);
			mdelay(100);
			LT8911EXB_IIC_Write_byte(0xff,0xa8);
			LT8911EXB_IIC_Write_byte(0x2d,0x88);  //edp disable idle pattern;
			flag_mipi_on = 1;
			pr_debug("\r\nPCR reset0");
		}

		LT8911EXB_IIC_Write_byte(0xff,0xd0);
		if((LT8911EXB_IIC_Read_byte(0x84) & 0x40) == 0x00)
		{
			LT8911EXB_IIC_Write_byte(0xff,0x81); //PCR reset
			LT8911EXB_IIC_Write_byte(0x03,0x7b);
			LT8911EXB_IIC_Write_byte(0x03,0xff);
			mdelay(10);
			pr_debug("\r\nPCR reset1");
		}
	}
	else
	{
		LT8911EXB_IIC_Write_byte(0xff,0xa8);
		LT8911EXB_IIC_Write_byte(0x2d,0x8c);  //edp enable idle pattern;
		flag_mipi_on = 0;
	}
}


void LT8911_pcr_mk_print(void)
{
#ifdef _pcr_mk_pr_debug_
	u8 loopx = 0;

	for(loopx = 0; loopx < 30; loopx++)
	{
		LT8911EXB_IIC_Write_byte(0xff,0xd0);
		pr_debug("\r\npcr stable bit[4]:%x, mk: %x, %x, %x, %x",
				LT8911EXB_IIC_Read_byte(0x84),
				LT8911EXB_IIC_Read_byte(0x94),
				LT8911EXB_IIC_Read_byte(0x95),
				LT8911EXB_IIC_Read_byte(0x96),
				LT8911EXB_IIC_Read_byte(0x97));
		mdelay(50);
	}
#endif
}

void LT8911_htotal_stable_print(void)
{
#ifdef _htotal_stable_check_
	u8 loopx = 0;
	u32 val;

	for(loopx = 0; loopx < 30; loopx++)
	{
		LT8911EXB_IIC_Write_byte(0xff,0x85);
		val = LT8911EXB_IIC_Read_byte(0x90);
		val = val*256 + LT8911EXB_IIC_Read_byte(0x91);
		pr_debug("\r\nmipi htotal: ");
		mdelay(10);
	}
#endif
}

void LT8911_TxSwingPreSet(void)
{

	LT8911EXB_IIC_Write_byte(0xFF,0x82);
	LT8911EXB_IIC_Write_byte(0x22,0x80); //lane 0 tap0
	LT8911EXB_IIC_Write_byte(0x23,0xf0);
	LT8911EXB_IIC_Write_byte(0x24,0x80); //lane 0 tap1
	LT8911EXB_IIC_Write_byte(0x25,0x38);
	LT8911EXB_IIC_Write_byte(0x26,0x80); //lane 1 tap0
	LT8911EXB_IIC_Write_byte(0x27,0xf0);
	LT8911EXB_IIC_Write_byte(0x28,0x80); //lane 1 tap1
	LT8911EXB_IIC_Write_byte(0x29,0x38);

}

void LT8911_Config(void)
{
	printk("LT8911_Config\n");
	LT8911_ChipID();
	LT8911_SetVideoTiming((struct video_timing *)&lt8911_video);
	LT8911_Init();
	LT8911_TxSwingPreSet();
	LT8911_LinkTrain();

	//LT8911_LinkTrainResultCheck();

	// use to debug
	//LT8911_video_check() ;
	//LT8911_pcr_mk_print();

	LT8911_htotal_stable_print();

	printk("LT8911_Config end\n");
}
EXPORT_SYMBOL(LT8911_Config);

static int lt8911_i2c_probe(struct i2c_client *client,
		const struct i2c_device_id *id)
{
	pr_debug("lt_slave_addr:0x%x\n", client->addr);
	lt8911_g.i2c_client = client;

	return 0;
}

static int lt8911_i2c_remove(struct i2c_client *client)
{
	i2c_set_clientdata(client, NULL);
	lt8911_g.i2c_client = NULL;

	return 0;
}

static const struct i2c_device_id lt8911_i2c_ids[] = {
	{ "lt8911_i2c_drv", 0 },
	{ }
};

static const struct of_device_id lt8911_i2c_matchs[] = {
	{ .compatible = "lt8911,i2c", },
	{ }
};

static struct i2c_driver lt8911_i2c_driver = {
	.probe		= lt8911_i2c_probe,
	.remove		= lt8911_i2c_remove,
	.id_table	= lt8911_i2c_ids,
	.driver	= {
		.name	= "lt8911_i2c_drv",
		.owner	= THIS_MODULE,
		.bus = &i2c_bus_type,
		.of_match_table = lt8911_i2c_matchs,
	},
};

static int __init lt8911_i2c_init(void)
{
	return i2c_add_driver(&lt8911_i2c_driver);
}

static void lt8911_i2c_exit(void)
{
	i2c_del_driver(&lt8911_i2c_driver);
}

module_init(lt8911_i2c_init);
module_exit(lt8911_i2c_exit);

MODULE_AUTHOR("Zhao Sheng");
MODULE_LICENSE("GPL");
