#ifndef __NDS03_H
#define __NDS03_H
#include <linux/module.h>
#include <linux/i2c.h>
#include <linux/mutex.h>
#include <linux/delay.h>
#include <linux/irq.h>
#include <linux/gpio.h>
#include <linux/input.h>
#include <linux/version.h>
#include <linux/platform_device.h>
#include <linux/atomic.h>
#include <linux/uaccess.h>
#include <linux/interrupt.h>
#include <linux/of_irq.h>
#include <linux/of_gpio.h>
#include <linux/device.h>
#include <linux/of_platform.h>

/* nds03 sdk  */
#include "nds03_comm.h"
#include "nds03_dev.h"
#include "nds03_data.h"
#include "nds03_calib.h"
#include "nds03_def.h"

#define TOF_NDS03_DRV_NAME	"nds03"
#define DRIVER_VERSION		"v1.0.2"
#define TOF_NDS03_MAJOR		255
#define MAX_POS_BITS		16

/*! use debug */
extern int enable_debug;

#define NDS_LOGD(dev, format, arg...) \
		dev_info(dev, \
			"[bsp][sensor][nds03][%d] "format"\n", __LINE__, ##arg)

#define NDS_LOGE(dev, format, arg...) \
		 dev_err(dev, \
			"[bsp][sensor][nds03][%d] "format"\n", __LINE__, ##arg)

struct nds03_context {
	/*!< multiple device id 0 based*/
	int id;
	/*!< misc device name */
	char name[64];
	struct i2c_client * client;
	/*!< nds03 device info */
	NDS03_Dev_t g_nds03_device;
	/*!< main dev mutex/lock */
	struct mutex work_mutex;
	// /*!< work for pseudo irq polling check  */
	struct delayed_work	dwork;
	struct work_struct irq_work;
	// /*!< input device used for sending event */
	struct input_dev *idev;
	/*!<  intr gpio number  */
	int irq;
	bool remove_flag;
	/// /* user control configuration parameter */
	/*!< measure mode irq or poll*/
	atomic_t meas_mode;
	/*!< rescheduled time use in poll mode  */
	atomic_t poll_delay_ms;
	/*!< use ctrl measure state  */
	atomic_t  is_meas;
	/*!< calibtion result of the deivce */
	int calib_result;
	/*!< open input file descriptor count*/
	int fd_open_count;
};

int nds03_common_probe(struct nds03_context * ctx);
int nds03_common_remove(struct nds03_context * ctx);

#endif
