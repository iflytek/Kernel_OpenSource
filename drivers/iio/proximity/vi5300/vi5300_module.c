/*
 *  vi5300_module.c - Linux kernel modules for VI5300 FlightSense TOF
 *						 sensor
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *  version: VI5300_Linux_M05_R03 2022/5/08
 */

#include <linux/uaccess.h>
#include <linux/module.h>
#include <linux/init.h>
#include <linux/slab.h>
#include <linux/i2c.h>
#include <linux/mutex.h>
#include <linux/atomic.h>
#include <linux/interrupt.h>
#include <linux/irq.h>
#include <linux/gpio.h>
#include <linux/miscdevice.h>
#include <linux/input.h>
#include <linux/kernel.h>
#include <linux/fs.h>
#include <linux/time.h>
#include <linux/of_gpio.h>
#include <linux/kobject.h>
#include <linux/kthread.h>
#include <linux/types.h>
#include <linux/err.h>
#include <linux/sched.h>
#include <linux/delay.h>
#include <linux/of.h>
#include <linux/of_gpio.h>
#include <linux/of_device.h>
#include <linux/compat.h>
#include <linux/iio/events.h>
#include <linux/iio/buffer.h>
#include <linux/iio/iio.h>
#include <linux/iio/sysfs.h>
#include <linux/iio/kfifo_buf.h>

#include "vi5300.h"
#include "vi5300_platform.h"
#include "vi5300_firmware.h"
#include "vi5300_api.h"

#define VI5300_DRV_NAME "vi5300"
#define VI5300_IOCTL_XTALK_CALIB _IOR('p', 0x02, struct VI5300_XTALK_Calib_Data)
#define VI5300_IOCTL_XTALK_CONFIG _IOW('p', 0x03, int8_t)
#define VI5300_IOCTL_POWER_ON _IO('p', 0x04)
#define VI5300_IOCTL_CHIP_INIT _IO('p', 0x05)
#define VI5300_IOCTL_CONTINUOUS_START _IO('p', 0x06)
#define VI5300_IOCTL_CONTINUOUS_STOP _IO('p', 0x07)
#define VI5300_IOCTL_POWER_OFF _IO('p', 0x08)
#define VI5300_IOCTL_SINGLE_RANGE _IO('p', 0x0b)
#define VI5300_IOCTL_GET_DATAS _IOR('p', 0x0c, struct VI5300_Measurement_Data)
#define VI5300_IOCTL_OFFSET_CONFIG _IOW('p', 0x0d, int16_t)
#define VI5300_IOCTL_OFFSET_CALIB _IOR('p', 0x09, struct VI5300_OFFSET_Calib_Data)
#define VI5300_IOCTL_REFTOF_CONFIG _IOW('p', 0x0e, int16_t)

// #define VI5300_INPUT 1
#define VI5300_IIO 1

static int xtalk_mark;
static int offset_mark;

struct vi5300_api_fn_t {
	int32_t (*Power_ON)(VI5300_DEV dev);
	int32_t (*Power_OFF)(VI5300_DEV dev);
	void (*Chip_Register_Init)(VI5300_DEV dev);
	int32_t (*Single_Measure)(VI5300_DEV dev);
	int32_t (*Start_Continuous_Measure)(VI5300_DEV dev);
	int32_t (*Stop_Continuous_Measure)(VI5300_DEV dev);
	int32_t (*Get_Measure_Data)(VI5300_DEV dev);
	int32_t (*Chip_Init)(VI5300_DEV dev);
	int32_t (*Start_XTalk_Calibration)(VI5300_DEV dev);
	int32_t (*Start_Offset_Calibration)(VI5300_DEV dev);
	int32_t (*Get_XTalk_Parameter)(VI5300_DEV dev);
	int32_t (*Config_XTalk_Parameter)(VI5300_DEV dev);
	int32_t (*Config_RefTof_Parameter)(VI5300_DEV dev);
};

static struct vi5300_api_fn_t vi5300_api_func_tbl = {
	.Power_ON = VI5300_Chip_PowerON,
	.Power_OFF = VI5300_Chip_PowerOFF,
	.Chip_Register_Init = VI5300_Chip_Register_Init,
	.Single_Measure = VI5300_Single_Measure,
	.Start_Continuous_Measure = VI5300_Start_Continuous_Measure,
	.Stop_Continuous_Measure = VI5300_Stop_Continuous_Measure,
	.Get_Measure_Data = VI5300_Get_Measure_Data,
	.Chip_Init = VI5300_Chip_Init,
	.Start_XTalk_Calibration = VI5300_Start_XTalk_Calibration,
	.Start_Offset_Calibration = VI5300_Start_Offset_Calibration,
	.Get_XTalk_Parameter = VI5300_Get_XTalk_Parameter,
	.Config_XTalk_Parameter = VI5300_Config_XTalk_Parameter,
	.Config_RefTof_Parameter = VI5300_Config_RefTof_Parameter,
};

struct vi5300_api_fn_t *vi5300_func_tbl;

static void vi5300_setupAPIFunctions(void)
{
	vi5300_func_tbl->Power_ON = VI5300_Chip_PowerON;
	vi5300_func_tbl->Power_OFF = VI5300_Chip_PowerOFF;
	vi5300_func_tbl->Chip_Register_Init = VI5300_Chip_Register_Init;
	vi5300_func_tbl->Single_Measure = VI5300_Single_Measure;
	vi5300_func_tbl->Start_Continuous_Measure = VI5300_Start_Continuous_Measure;
	vi5300_func_tbl->Stop_Continuous_Measure = VI5300_Stop_Continuous_Measure;
	vi5300_func_tbl->Get_Measure_Data = VI5300_Get_Measure_Data;
	vi5300_func_tbl->Chip_Init = VI5300_Chip_Init;
	vi5300_func_tbl->Start_XTalk_Calibration = VI5300_Start_XTalk_Calibration;
	vi5300_func_tbl->Start_Offset_Calibration = VI5300_Start_Offset_Calibration;
	vi5300_func_tbl->Get_XTalk_Parameter = VI5300_Get_XTalk_Parameter;
	vi5300_func_tbl->Config_XTalk_Parameter = VI5300_Config_XTalk_Parameter;
	vi5300_func_tbl->Config_RefTof_Parameter = VI5300_Config_RefTof_Parameter;
}

static void vi5300_enable_irq(struct  vi5300_data *data)
{
	if (!data)
		return;

	if (data->intr_state == VI5300_INTR_DISABLED) {
		data->intr_state = VI5300_INTR_ENABLED;
		enable_irq(data->irq);
	}
}

static void vi5300_disable_irq(struct  vi5300_data *data)
{
	if (!data)
		return;

	if (data->intr_state == VI5300_INTR_ENABLED) {
		data->intr_state = VI5300_INTR_DISABLED;
		disable_irq(data->irq);
	}
}

static void vi5300_read_config_calibration_file(struct  vi5300_data *data)
{
	struct file *pfile = NULL;
	char buf[8];
	mm_segment_t fs;
	loff_t pos;
	VI5300_Error Status = VI5300_ERROR_NONE;

	int8_t xtalk = 0;
	int16_t offset = 0;
	int16_t reftof = 0;
	int i, is_sign = 0;
	int ret = -1;

	if (!data)
		return;

	/* Read Xtalk */
	memset((char *)buf, 0, 8);
	pfile = filp_open("/mnt/vendor/productinfo/sensor_calibration_data/tof_xtalk", O_RDONLY, 0);
	if (pfile != NULL && !IS_ERR(pfile)) {
		fs = get_fs();
		set_fs(KERNEL_DS);
		pos = 0;
		/* Read file to get data */
		ret = vfs_read(pfile, buf, 8, &pos);
		if (ret == 8) {
			vi5300_infomsg("ret: %d, vfs read success, xtalk buf as: %s\n", ret, buf);
			/* data processing */
			for (i = 0; i < 8; i++) {
				vi5300_infomsg("buf[%d]: %c\n", i, buf[i]);
				if (i == 0 && buf[0] == '-')
					is_sign = 1;
				else if (buf[i] >= '0' && buf[i] <= '9')
					xtalk = xtalk * 10 + (buf[i] - '0');
				else
					break;
			}
			if (is_sign == 1)
				xtalk = -xtalk;
			vi5300_infomsg("Get xtalk as: %d\n", xtalk);
		} else {
			vi5300_errmsg("ret: %d, vfs read fail. \n", ret);
		}
		filp_close(pfile, NULL);
		set_fs(fs);
	} else {
		vi5300_errmsg("no xtalk calibration file exist!\n");
	}

	/* SetXtalkCalibration */
	if (xtalk != 0) {
		data->xtalk_config = xtalk;
		Status = vi5300_func_tbl->Config_XTalk_Parameter(data);
		if (Status) {
			vi5300_errmsg("config xtalk calibration data fail %d\n", Status);
		}
		vi5300_infomsg("Xtalk parameter config success. \n");
	}

	/* Read Offset */
	is_sign = 0;
	memset((char *)buf, 0, 8);
	pfile = filp_open("/mnt/vendor/productinfo/sensor_calibration_data/tof_offset", O_RDONLY, 0);
	if (pfile != NULL && !IS_ERR(pfile)) {
		fs = get_fs();
		set_fs(KERNEL_DS);
		pos = 0;
		/* Read file to get data */
		ret = vfs_read(pfile, buf, 8, &pos);
		if (ret == 8) {
			vi5300_infomsg("ret: %d, vfs read success, offset buf as: %s\n", ret, buf);
			/* data processing */
			for (i = 0; i < 8; i++) {
				vi5300_infomsg("buf[%d]: %c\n", i, buf[i]);
				if (i == 0 && buf[0] == '-')
					is_sign = 1;
				else if (buf[i] >= '0' && buf[i] <= '9')
					offset = offset * 10 + (buf[i] - '0');
				else
					break;
			}
			if (is_sign == 1)
				offset = -offset;
			vi5300_infomsg("Get offset as: %d\n", offset);
		} else {
			vi5300_errmsg("ret: %d, vfs read fail. \n", ret);
		}
		filp_close(pfile, NULL);
		set_fs(fs);
	} else {
		vi5300_errmsg("no offset calibration file exist!\n");
	}

	/* SetOffsetCalibration */
	if (offset != 0)
		data->offset_config = offset;

	/* Read Reftof */
	is_sign = 0;
	memset((char *)buf, 0, 8);
	pfile = filp_open("/mnt/vendor/productinfo/sensor_calibration_data/tof_reftof", O_RDONLY, 0);
	if (pfile != NULL && !IS_ERR(pfile)) {
		fs = get_fs();
		set_fs(KERNEL_DS);
		pos = 0;
		/* Read file to get data */
		ret = vfs_read(pfile, buf, 8, &pos);
		if (ret == 8) {
			vi5300_infomsg("ret: %d, vfs read success, reftof buf as: %s\n", ret, buf);
			/* data processing */
			for (i = 0; i < 8; i++) {
				vi5300_infomsg("buf[%d]: %c\n", i, buf[i]);
				if (i == 0 && buf[0] == '-')
					is_sign = 1;
				else if (buf[i] >= '0' && buf[i] <= '9')
					reftof = reftof * 10 + (buf[i] - '0');
				else
					break;
			}
			if (is_sign == 1)
				reftof = -reftof;
			vi5300_infomsg("Get reftof as: %d\n", reftof);
		} else {
			vi5300_errmsg("ret: %d, vfs read fail. \n", ret);
		}
		filp_close(pfile, NULL);
		set_fs(fs);
	} else {
		vi5300_errmsg("no reftof calibration file exist!\n");
	}

	/* SetReftofCalibration */
	if (reftof != 0) {
		data->reftof_config = reftof;
		Status = vi5300_func_tbl->Config_RefTof_Parameter(data);
		if (Status) {
			vi5300_errmsg("config reftof calibration data fail %d\n", Status);
		}
		vi5300_infomsg("Reftof parameter config success. \n");
	}
}

static void vi5300_write_calibration_file(struct  vi5300_data *data, int calib_flag)
{
	struct file *pfile = NULL;
	char buf[8];
	mm_segment_t fs;
	struct inode *inode;

	if (!data)
		return;

	if (calib_flag == 0) {
		memset((char *)buf, 0, 8);
		pfile = filp_open("/mnt/vendor/productinfo/sensor_calibration_data/tof_xtalk",O_WRONLY | O_CREAT | O_TRUNC, 0644);
		if (pfile != NULL ) {
			inode = pfile->f_inode;
			pfile->f_pos=inode->i_size;
			fs = get_fs();
			set_fs(KERNEL_DS);
			snprintf(buf, 4, "%d", data->XtalkData.xtalk_cal);
			vfs_write(pfile, buf, 8, &pfile->f_pos);
			vi5300_infomsg("Save xtalk to file : %s\n", buf);
			set_fs(fs);
		}
		filp_close(pfile, NULL);
	}

	if (calib_flag == 1) {
		memset((char *)buf, 0, 8);
		pfile = filp_open("/mnt/vendor/productinfo/sensor_calibration_data/tof_offset", O_WRONLY | O_CREAT | O_TRUNC, 0644);
		if (pfile != NULL) {
			inode = pfile->f_inode;
			pfile->f_pos=inode->i_size;
			fs = get_fs();
			set_fs(KERNEL_DS);
			snprintf(buf, 5, "%d\n", data->OffsetData.offset_cal);
			vfs_write(pfile, buf, 8, &pfile->f_pos);
			vi5300_infomsg("Save offset to file : %s\n", buf);
			set_fs(fs);
		}
		filp_close(pfile, NULL);

		memset((char *)buf, 0, 8);
		pfile = filp_open("/mnt/vendor/productinfo/sensor_calibration_data/tof_reftof", O_WRONLY | O_CREAT | O_TRUNC, 0644);
		if (pfile != NULL) {
			inode = pfile->f_inode;
			pfile->f_pos=inode->i_size;
			fs = get_fs();
			set_fs(KERNEL_DS);
			snprintf(buf, 5, "%d\n", data->OffsetData.ref_tof);
			vfs_write(pfile, buf, 8, &pfile->f_pos);
			vi5300_infomsg("Save reftof to file : %s\n", buf);
			set_fs(fs);
		}
		filp_close(pfile, NULL);
	}
}

static ssize_t vi5300_chip_enable_show(struct device *dev,
				struct device_attribute *attr, char *buf)
{
	struct vi5300_data *data = dev_get_drvdata(dev);

	if (NULL != data)
		return scnprintf(buf, PAGE_SIZE, "%u\n", data->chip_enable);

	return -EINVAL;
}

static ssize_t vi5300_chip_enable_store(struct device *dev,
				struct device_attribute *attr, const char *buf, size_t count)
{
	struct vi5300_data *data = dev_get_drvdata(dev);
	VI5300_Error Status = VI5300_ERROR_NONE;
	unsigned int val = 0;

	if (NULL != data) {
		mutex_lock(&data->work_mutex);
		if (sscanf(buf, "%u\n", &val) != 1) {
			mutex_unlock(&data->work_mutex);
			return -1;
		}

		if (val !=0 && val !=1) {
			vi5300_errmsg("enable store unvalid value=%u\n", val);
			mutex_unlock(&data->work_mutex);
			return count;
		}

		if (val == 1) {
			if (data->chip_enable == 0) {
				data->chip_enable = 1;
				vi5300_enable_irq(data);
				Status = vi5300_func_tbl->Power_ON(data);
				vi5300_errmsg("Power_ON return status : %d\n", Status);
			} else {
				vi5300_errmsg("already enabled!!\n");
			}
		} else {
			if (data->chip_enable == 1) {
				data->chip_enable = 0;
				vi5300_disable_irq(data);
				data->fwdl_status = 0;
				Status = vi5300_func_tbl->Power_OFF(data);
			} else {
				vi5300_errmsg("already disabled!!\n");
			}
		}
		mutex_unlock(&data->work_mutex);
		return Status ? -1 : count;
	}

	return -EPERM;
}

static DEVICE_ATTR(chip_enable, 0664, vi5300_chip_enable_show, vi5300_chip_enable_store);

/* for debug */
static ssize_t vi5300_enable_debug_show(struct device *dev,
				struct device_attribute *attr, char *buf)
{
	struct vi5300_data *data = dev_get_drvdata(dev);

	if (NULL != data)
		return snprintf(buf, PAGE_SIZE, "%u\n", data->enable_debug);

	return -EINVAL;
}

static ssize_t vi5300_enable_debug_store(struct device *dev,
					struct device_attribute *attr, const
					char *buf, size_t count)
{
	struct vi5300_data *data = dev_get_drvdata(dev);
	unsigned int on = 0;

	if (NULL != data) {
		mutex_lock(&data->work_mutex);
		if(sscanf(buf, "%u\n", &on) != 1) {
			mutex_unlock(&data->work_mutex);
			return -1;
		}

		if ((on != 0) &&  (on != 1)) {
			vi5300_errmsg("set debug=%d\n", on);
			mutex_unlock(&data->work_mutex);
			return count;
		}
		mutex_unlock(&data->work_mutex);
		data->enable_debug = on;
		return count;
	}

	return -EINVAL;
}

static DEVICE_ATTR(enable_debug, 0664, vi5300_enable_debug_show, vi5300_enable_debug_store);

static ssize_t vi5300_chip_init_store(struct device *dev,
				struct device_attribute *attr, const char *buf, size_t count)
{
	struct vi5300_data *data = dev_get_drvdata(dev);
	VI5300_Error Status = VI5300_ERROR_NONE;
	unsigned int val = 0;

	if (NULL != data) {
		mutex_lock(&data->work_mutex);
		if (sscanf(buf, "%u\n", &val) != 1) {
			mutex_unlock(&data->work_mutex);
			return -1;
		}

		if (val) {
			Status = vi5300_func_tbl->Chip_Init(data);
			data->fwdl_status = 1;
			vi5300_errmsg("Chip_Init return status : %d\n", Status);
		} else {
			mutex_unlock(&data->work_mutex);
			return -EINVAL;
		}
		mutex_unlock(&data->work_mutex);
		return Status ? -1 : count;
	}

	return -EPERM;
}

static DEVICE_ATTR(chip_init, 0220, NULL, vi5300_chip_init_store);

static ssize_t vi5300_capture_store(struct device *dev,
				struct device_attribute *attr, const char *buf, size_t count)
{
	struct vi5300_data *data = dev_get_drvdata(dev);
	VI5300_Error Status = VI5300_ERROR_NONE;
	unsigned int val = 0;

	if (NULL != data) {
		mutex_lock(&data->work_mutex);
		if (sscanf(buf, "%u\n", &val) != 1) {
			mutex_unlock(&data->work_mutex);
			return -1;
		}

		if (val !=0 && val !=1) {
			vi5300_errmsg("capture store unvalid value=%u\n", val);
			mutex_unlock(&data->work_mutex);
			return count;
		}

		if (val == 1) {
			Status = vi5300_func_tbl->Start_Continuous_Measure(data);
			vi5300_errmsg("Chip Capture return status : %d\n", Status);
		} else {
			Status = vi5300_func_tbl->Stop_Continuous_Measure(data);
		}
		mutex_unlock(&data->work_mutex);
		return Status ? -1 : count;
	}

	return -EPERM;
}

static DEVICE_ATTR(capture, 0220, NULL, vi5300_capture_store);

static ssize_t vi5300_xtalk_calib_show(struct device *dev,
				struct device_attribute *attr, char *buf)
{
	struct vi5300_data *data = dev_get_drvdata(dev);

	if (data != NULL)
		return scnprintf(buf, PAGE_SIZE, "%d.%u\n", data->XtalkData.xtalk_cal, data->XtalkData.xtalk_peak);

	return -EPERM;
}

static ssize_t vi5300_xtalk_calib_store(struct device *dev,
				struct device_attribute *attr, const char *buf, size_t count)
{
	struct vi5300_data *data = dev_get_drvdata(dev);
	VI5300_Error Status = VI5300_ERROR_NONE;
	unsigned int val = 0;

	if (NULL != data) {
		mutex_lock(&data->work_mutex);
		if (sscanf(buf, "%u\n", &val) != 1) {
			mutex_unlock(&data->work_mutex);
			return -1;
		}

		if (val !=1) {
			vi5300_errmsg("xtalk calibration store unvalid value=%u\n", val);
			mutex_unlock(&data->work_mutex);
			return count;
		}
		xtalk_mark = 1;
		Status = vi5300_func_tbl->Start_XTalk_Calibration(data);
		mdelay(600);
		xtalk_mark = 0;
		mutex_unlock(&data->work_mutex);
		return Status ? -1 : count;
	}

	return -EPERM;
}

static DEVICE_ATTR(xtalk_calib, 0664, vi5300_xtalk_calib_show, vi5300_xtalk_calib_store);

static ssize_t vi5300_offset_calib_show(struct device *dev,
				struct device_attribute *attr, char *buf)
{
	struct vi5300_data *data = dev_get_drvdata(dev);

	if (data != NULL)
		return scnprintf(buf, PAGE_SIZE, "%d\n", data->OffsetData.offset_cal);

	return -EPERM;
}

static ssize_t vi5300_offset_calib_store(struct device *dev,
				struct device_attribute *attr, const char *buf, size_t count)
{
	struct vi5300_data *data = dev_get_drvdata(dev);
	VI5300_Error Status = VI5300_ERROR_NONE;
	unsigned int val = 0;

	if (NULL != data) {
		mutex_lock(&data->work_mutex);
		if (sscanf(buf, "%u\n", &val) != 1) {
			mutex_unlock(&data->work_mutex);
			return -1;
		}
		if (val !=1) {
			vi5300_errmsg("offset calibration store unvalid value=%u\n", val);
			mutex_unlock(&data->work_mutex);
			return count;
		}
		offset_mark = 1;
		Status = vi5300_func_tbl->Start_Offset_Calibration(data);
		offset_mark = 0;
		mutex_unlock(&data->work_mutex);
		return Status ? -1 : count;
	}

	return -EPERM;
}

static DEVICE_ATTR(offset_calib, 0664, vi5300_offset_calib_show, vi5300_offset_calib_store);

static ssize_t vi5300_xtalk_config_store(struct device *dev,
				struct device_attribute *attr, const char *buf, size_t count)
{
	struct vi5300_data *data = dev_get_drvdata(dev);
	VI5300_Error Status = VI5300_ERROR_NONE;
	int val = 0;

	if (NULL != data) {
		mutex_lock(&data->work_mutex);
		if (sscanf(buf, "%x\n", &val) != 1) {
			mutex_unlock(&data->work_mutex);
			return -1;
		}
		data->xtalk_config = (int8_t)val;
		Status = vi5300_func_tbl->Config_XTalk_Parameter(data);
		mutex_unlock(&data->work_mutex);
		return Status ? -1 : count;
	}

	return -EPERM;
}

static DEVICE_ATTR(xtalk_config, 0220, NULL, vi5300_xtalk_config_store);

static ssize_t vi5300_offset_config_store(struct device *dev,
				struct device_attribute *attr, const char *buf, size_t count)
{
	struct vi5300_data *data = dev_get_drvdata(dev);
	int val = 0;

	if (NULL != data) {
		mutex_lock(&data->work_mutex);
		if (sscanf(buf, "%x\n", &val) != 1) {
			mutex_unlock(&data->work_mutex);
			return -1;
		}
		data->offset_config = (int16_t)val;
		mutex_unlock(&data->work_mutex);
		return count;
	}

	return -EPERM;
}

static DEVICE_ATTR(offset_config, 0220, NULL, vi5300_offset_config_store);

static ssize_t vi5300_reftof_config_store(struct device *dev,
				struct device_attribute *attr, const char *buf, size_t count)
{
	struct vi5300_data *data = dev_get_drvdata(dev);
	int val = 0;

	if (NULL != data) {
		mutex_lock(&data->work_mutex);
		if (sscanf(buf, "%x\n", &val) != 1) {
			mutex_unlock(&data->work_mutex);
			return -1;
		}
		data->reftof_config = (int16_t)val;
		mutex_unlock(&data->work_mutex);
		return count;
	}

	return -EPERM;
}

static DEVICE_ATTR(reftof_config, 0220, NULL, vi5300_reftof_config_store);

static ssize_t vi5300_enable_show(struct device *dev,
				struct device_attribute *attr, char *buf)
{
	struct vi5300_data *data = dev_get_drvdata(dev);

	if(NULL != data)
		return scnprintf(buf, PAGE_SIZE, "%u\n", data->enable);

	return -EINVAL;
}

static ssize_t vi5300_enable_store(struct device *dev,
				struct device_attribute *attr, const char *buf, size_t count)
{
	struct vi5300_data *data = dev_get_drvdata(dev);
	VI5300_Error Status = VI5300_ERROR_NONE;
	unsigned int handle;
	unsigned int val = 0;

	vi5300_infomsg("Access sensor control .\n");
	if (NULL != data) {
		/*
		 * 1. chip_enable
		 * 2. chip_init
		 * 3. capture
		 */
		mutex_lock(&data->work_mutex);
		if (sscanf(buf, "%d %d\n", &handle, &val) != 2) {
			mutex_unlock(&data->work_mutex);
			return -1;
		}

		if (val != 0 && val != 1) {
			vi5300_errmsg("sensor enable store unvalid value = %u\n", val);
			mutex_unlock(&data->work_mutex);
			return count;
		}

		if (val == 1) {
			vi5300_infomsg("sensor enable ++++++++++++ \n");
			if (data->enable == 0) {
				data->enable = 1;
				// chip_enable
				if (data->chip_enable == 0) {
					data->chip_enable = 1;
					vi5300_enable_irq(data);
					Status = vi5300_func_tbl->Power_ON(data);
					if (Status) {
						vi5300_errmsg("sensor power on error .\n");
						mutex_unlock(&data->work_mutex);
						return Status;
					}
				} else {
					vi5300_errmsg("already chip enabled!!\n");
				}

				// chip_init
				Status = vi5300_func_tbl->Chip_Init(data);
				if (Status) {
					vi5300_errmsg("sensor chip init error .\n");
					mutex_unlock(&data->work_mutex);
					return Status;
				}
				data->fwdl_status = 1;

				// config calibration
				vi5300_read_config_calibration_file(data);
				vi5300_infomsg("calibration file load success .\n");

				// capture
				Status = vi5300_func_tbl->Start_Continuous_Measure(data);
				if (Status) {
					vi5300_errmsg("sensor start continuous measure error .\n");
					mutex_unlock(&data->work_mutex);
					return Status;
				}
			} else {
				vi5300_errmsg("sensor already enabled!!\n");
			}
		} else {
			vi5300_infomsg("sensor disable ----------- \n");
			if (data->enable == 1) {
				data->enable = 0;
				// chip_disable
				if (data->enable == 1) {
					data->chip_enable = 0;
					vi5300_disable_irq(data);
					data->fwdl_status = 0;
					Status = vi5300_func_tbl->Power_OFF(data);
					if (Status) {
						vi5300_errmsg("sensor power off error .\n");
						mutex_unlock(&data->work_mutex);
						return Status;
					}
				} else {
					vi5300_errmsg("sensor chip already disabled!!\n");
				}

				// stop capture
				Status = vi5300_func_tbl->Stop_Continuous_Measure(data);
				if (Status) {
					vi5300_errmsg("sensor stop continuous measure error .\n");
					mutex_unlock(&data->work_mutex);
					return Status;
				}
			} else {
				vi5300_errmsg("sensor already disabled!!\n");
			}
		}
		mutex_unlock(&data->work_mutex);
		return Status ? -1 : count;
	}

	return -EPERM;
}

static DEVICE_ATTR(enable, 0644, vi5300_enable_show, vi5300_enable_store);

static ssize_t vi5300_batch_show(struct device *dev,
				struct device_attribute *attr, char *buf)
{
	return 1;
}

static ssize_t vi5300_batch_store(struct device *dev,
				struct device_attribute *attr, const char *buf, size_t count)
{
	return 1;
}

static DEVICE_ATTR(batch, 0644, vi5300_batch_show, vi5300_batch_store);

static ssize_t vi5300_in_distance_caliboffset_store(struct device *dev,
				struct device_attribute *attr, const char *buf, size_t count)
{
	struct vi5300_data *data = dev_get_drvdata(dev);
	VI5300_Error Status = VI5300_ERROR_NONE;
	int val = 0;

	if (kstrtoint(buf, 10, &val))
		return -EINVAL;

	if (NULL != data) {
		/*
		 * chip_enable
		 * chip_init
		 * offset_calibration
		 */
		mutex_lock(&data->work_mutex);

		/* Check offset calibration test environment : distance 100mm */
		if (val != 100) {
			vi5300_errmsg("sensor caliboffset unvalid value = %d", val);
			mutex_unlock(&data->work_mutex);
			return count;
		}

		vi5300_infomsg("sensor offset calibration \n");
		/* chip_enable */
		if (data->chip_enable == 0) {
			data->chip_enable = 1;
			vi5300_enable_irq(data);
			Status = vi5300_func_tbl->Power_ON(data);
			if (Status) {
				vi5300_errmsg("sensor power on error .\n");
				mutex_unlock(&data->work_mutex);
				return Status;
			}
		} else {
			vi5300_errmsg("already chip enabled!!\n");
		}

		/* chip_init */
		Status = vi5300_func_tbl->Chip_Init(data);
		if (Status) {
			vi5300_errmsg("sensor chip init error .\n");
			mutex_unlock(&data->work_mutex);
			return Status;
		}
		data->fwdl_status = 1;

		/* offset_calibration */
		offset_mark = 1;
		Status = vi5300_func_tbl->Start_Offset_Calibration(data);
		if (Status) {
			vi5300_errmsg("sensor offset calib error .\n");
			mutex_unlock(&data->work_mutex);
			return Status;
		}
		offset_mark = 0;
		vi5300_infomsg("Offset calibration : cal(%d), ref_tof(%d) \n", data->OffsetData.offset_cal, data->OffsetData.ref_tof);

		/* offset save file */
		vi5300_write_calibration_file(data, 1);

		/* offset config */
		vi5300_infomsg("Offset config: %d\n", data->OffsetData.offset_cal);
		data->offset_config = data->OffsetData.offset_cal;

		/* refTof config */
		vi5300_infomsg("reftof config: %d\n", data->OffsetData.ref_tof);
		data->reftof_config = data->OffsetData.ref_tof;
		Status = vi5300_func_tbl->Config_RefTof_Parameter(data);
		if (Status) {
			vi5300_errmsg("config reftof calibration data fail %d\n", Status);
			mutex_unlock(&data->work_mutex);
			return Status;
		}
		mutex_unlock(&data->work_mutex);
	}

	return -EPERM;
}

static DEVICE_ATTR(in_distance_caliboffset, 0220, NULL, vi5300_in_distance_caliboffset_store);

static ssize_t vi5300_in_distance_calibxtalk_store(struct device *dev,
				struct device_attribute *attr, const char *buf, size_t count)
{
	struct vi5300_data *data = dev_get_drvdata(dev);
	VI5300_Error Status = VI5300_ERROR_NONE;
	int val = 0;

	if (kstrtoint(buf, 10, &val))
		return -EINVAL;

	if (NULL != data) {
		/*
		 * chip_enable
		 * chip_init
		 * xtalk_calibration
		 */
		mutex_lock(&data->work_mutex);

		/* Check xtalk calibration test environment : distance 600mm */
		if (val != 600) {
			vi5300_errmsg("sensor calibxtalk unvalid value = %d", val);
			mutex_unlock(&data->work_mutex);
			return count;
		}

		vi5300_infomsg("sensor xtalk calibration \n");
		/* chip_enable */
		if (data->chip_enable == 0) {
			data->chip_enable = 1;
			vi5300_enable_irq(data);
			Status = vi5300_func_tbl->Power_ON(data);
			if (Status) {
				vi5300_errmsg("sensor power on error %d.\n", Status);
				mutex_unlock(&data->work_mutex);
				return Status;
			}
		} else {
			vi5300_errmsg("already chip enabled!!\n");
		}

		/* chip_init */
		Status = vi5300_func_tbl->Chip_Init(data);
		if (Status) {
			vi5300_errmsg("sensor chip init error %d.\n", Status);
			mutex_unlock(&data->work_mutex);
			return Status;
		}
		data->fwdl_status = 1;

		/* xtalk calibration */
		xtalk_mark = 1;
		Status = vi5300_func_tbl->Start_XTalk_Calibration(data);
		mdelay(600);
		if (Status) {
			vi5300_errmsg("sensor xtalk calib error %d.\n", Status);
			mutex_unlock(&data->work_mutex);
			return Status;
		}
		xtalk_mark = 0;
		vi5300_errmsg("Xtalk calibration : cal(%d), peak(%u), tof(%d) \n", data->XtalkData.xtalk_cal, data->XtalkData.xtalk_peak, data->XtalkData.xtalk_tof);
		if (data->XtalkData.xtalk_peak == 0 || data->XtalkData.xtalk_tof == 0 || data->XtalkData.xtalk_peak >2500) {
			vi5300_errmsg("sensor xtalk calib error, exit.\n");
			mutex_unlock(&data->work_mutex);
			return -EPERM;
		}

		/* xtalk save file */
		vi5300_write_calibration_file(data, 0);

		/* xtalk config */
		vi5300_infomsg("Xtalk config: %d\n", data->XtalkData.xtalk_cal);
		data->xtalk_config = data->XtalkData.xtalk_cal;
		Status = vi5300_func_tbl->Config_XTalk_Parameter(data);
		if (Status) {
			vi5300_errmsg("config xtalk calibration data fail %d\n", Status);
			mutex_unlock(&data->work_mutex);
			return Status;
		}

		mutex_unlock(&data->work_mutex);
	}

	return -EPERM;
}

static DEVICE_ATTR(in_distance_calibxtalk, 0220, NULL, vi5300_in_distance_calibxtalk_store);

static ssize_t vi5300_xtalk_data_read(struct file *filp,
	struct kobject *kobj, struct bin_attribute *attr,
	char *buf, loff_t off, size_t count)
{
	struct device *dev = container_of(kobj, struct device, kobj);
	struct vi5300_data *data = dev_get_drvdata(dev);
	void *src = (void *) &(data->XtalkData);

	mutex_lock(&data->work_mutex);
	if (!data->chip_enable) {
		vi5300_errmsg("can't set calib data while disable sensor\n");
		mutex_unlock(&data->work_mutex);
		return -EBUSY;
	}

	if (count > sizeof(struct VI5300_XTALK_Calib_Data))
		count = sizeof(struct VI5300_XTALK_Calib_Data);
	memcpy(buf, src, count);
	mutex_unlock(&data->work_mutex);

	return count;
}

static ssize_t vi5300_xtalk_data_write(struct file *filp,
	struct kobject *kobj, struct bin_attribute *attr,
	char *buf, loff_t off, size_t count)
{
	struct device *dev = container_of(kobj, struct device, kobj);
	struct vi5300_data *data = dev_get_drvdata(dev);
	struct VI5300_XTALK_Calib_Data *xtalk_data =
				(struct VI5300_XTALK_Calib_Data *)buf;
	int rc = 0;

	mutex_lock(&data->work_mutex);

	if (!data->chip_enable) {
		rc = -EBUSY;
		vi5300_errmsg("can't set calib data while disable sensor\n");
		goto error;
	}

	if (count != sizeof(struct VI5300_XTALK_Calib_Data))
		goto invalid;

	if(data->enable_debug)
		vi5300_errmsg("xtalk config: %d\n", xtalk_data->xtalk_cal);

	data->xtalk_config = xtalk_data->xtalk_cal;
	rc = vi5300_func_tbl->Config_XTalk_Parameter(data);
	if (rc) {
		vi5300_errmsg("config xtalk calibration data fail %d", rc);
		goto error;
	}
	mutex_unlock(&data->work_mutex);

	return count;

invalid:
	vi5300_errmsg("invalid syntax");
	rc = -EINVAL;
	goto error;

error:
	mutex_unlock(&data->work_mutex);

	return rc;
}

static ssize_t vi5300_offset_data_read(struct file *filp,
	struct kobject *kobj, struct bin_attribute *attr,
	char *buf, loff_t off, size_t count)
{
	struct device *dev = container_of(kobj, struct device, kobj);
	struct vi5300_data *data = dev_get_drvdata(dev);
	void *src = (void *) &(data->OffsetData);

	mutex_lock(&data->work_mutex);
	if (!data->chip_enable) {
		vi5300_errmsg("can't set calib data while disable sensor\n");
		mutex_unlock(&data->work_mutex);
		return -EBUSY;
	}

	if (count > sizeof(struct VI5300_OFFSET_Calib_Data))
		count = sizeof(struct VI5300_OFFSET_Calib_Data);
	memcpy(buf, src, count);
	mutex_unlock(&data->work_mutex);

	return count;
}

static ssize_t vi5300_offset_data_write(struct file *filp,
	struct kobject *kobj, struct bin_attribute *attr,
	char *buf, loff_t off, size_t count)
{
	struct device *dev = container_of(kobj, struct device, kobj);
	struct vi5300_data *data = dev_get_drvdata(dev);
	struct VI5300_OFFSET_Calib_Data *offset_data =
				(struct VI5300_OFFSET_Calib_Data *)buf;
	int rc = 0;

	mutex_lock(&data->work_mutex);
	if (!data->chip_enable) {
		rc = -EBUSY;
		vi5300_errmsg("can't set calib data while disable sensor\n");
		goto error;
	}

	if (count != sizeof(struct VI5300_OFFSET_Calib_Data))
		goto invalid;

	if (data->enable_debug)
		vi5300_errmsg("offset config: %d\n", offset_data->offset_cal);

	data->offset_config = offset_data->offset_cal;
	mutex_unlock(&data->work_mutex);

	return count;

invalid:
	vi5300_errmsg("invalid syntax");
	rc = -EINVAL;
	goto error;

error:
	mutex_unlock(&data->work_mutex);
	return rc;
}

static ssize_t vi5300_reftof_data_write(struct file *filp,
	struct kobject *kobj, struct bin_attribute *attr,
	char *buf, loff_t off, size_t count)
{
	struct device *dev = container_of(kobj, struct device, kobj);
	struct vi5300_data *data = dev_get_drvdata(dev);
	struct VI5300_OFFSET_Calib_Data *offset_data =
				(struct VI5300_OFFSET_Calib_Data *)buf;
	int rc = 0;

	mutex_lock(&data->work_mutex);
	if (!data->chip_enable) {
		rc = -EBUSY;
		vi5300_errmsg("can't set calib data while disable sensor\n");
		goto error;
	}

	if (count != sizeof(struct VI5300_OFFSET_Calib_Data))
		goto invalid;

	if(data->enable_debug)
		vi5300_errmsg("reftof config: %d\n", offset_data->ref_tof);

	data->reftof_config = offset_data->ref_tof;
	rc = vi5300_func_tbl->Config_RefTof_Parameter(data);
	if (rc) {
		vi5300_errmsg("config reftof calibration data fail %d", rc);
		goto error;
	}
	mutex_unlock(&data->work_mutex);
	return count;

invalid:
	vi5300_errmsg("invalid syntax");
	rc = -EINVAL;
	goto error;

error:
	mutex_unlock(&data->work_mutex);

	return rc;
}

static struct attribute *vi5300_attributes[] = {
	&dev_attr_chip_enable.attr,
	&dev_attr_enable_debug.attr,
	&dev_attr_chip_init.attr,
	&dev_attr_capture.attr,
	&dev_attr_xtalk_calib.attr,
	&dev_attr_offset_calib.attr,
	&dev_attr_xtalk_config.attr,
	&dev_attr_offset_config.attr,
	&dev_attr_reftof_config.attr,
	&dev_attr_enable.attr,
	&dev_attr_batch.attr,
	&dev_attr_in_distance_caliboffset.attr,
	&dev_attr_in_distance_calibxtalk.attr,
	NULL,
};

static const struct attribute_group vi5300_attr_group = {
	.name = NULL,
	.attrs = vi5300_attributes,
};

static struct bin_attribute vi5300_xtalk_data_attr = {
	.attr = {
		.name = "xtalk_calib_data",
		.mode = 0664/*S_IWUGO | S_IRUGO*/,
	},
	.size = sizeof(struct VI5300_XTALK_Calib_Data),
	.read = vi5300_xtalk_data_read,
	.write = vi5300_xtalk_data_write,
};

static struct bin_attribute vi5300_offset_data_attr = {
	.attr = {
		.name = "offset_calib_data",
		.mode = 0664/*S_IWUGO | S_IRUGO*/,
	},
	.size = sizeof(struct VI5300_OFFSET_Calib_Data),
	.read = vi5300_offset_data_read,
	.write = vi5300_offset_data_write,
};

static struct bin_attribute vi5300_reftof_data_attr = {
	.attr = {
		.name = "reftof_calib_data",
		.mode = 0222/*S_IWUGO*/,
	},
	.size = sizeof(struct VI5300_OFFSET_Calib_Data),
	.write = vi5300_reftof_data_write,
};
int Gflag = 0;
static irqreturn_t vi5300_irq_handler(int vec, void *info)
{
	struct vi5300_data *data = (struct vi5300_data *)info;
	VI5300_Error Status = VI5300_ERROR_NONE;
#ifdef VI5300_IIO
	/* Ensure timestamp is naturally aligned */
	struct {
		__le16 chan;
		s64 timestamp __aligned(8);
	} scan;
#endif

	if (!data || !data->fwdl_status)
		return IRQ_HANDLED;

	if (data->irq == vec) {
		if (xtalk_mark) {
			Status = vi5300_func_tbl->Get_XTalk_Parameter(data);
			if (Status != VI5300_ERROR_NONE) {
				vi5300_errmsg("%d : Status = %d\n" , __LINE__, Status);
			}
		}

		if (!xtalk_mark && !offset_mark) {
			Status = vi5300_func_tbl->Get_Measure_Data(data);
			if (Status != VI5300_ERROR_NONE) {
				vi5300_errmsg("%d : Status = %d\n" , __LINE__, Status);
				return IRQ_HANDLED;
			}
			Gflag =! Gflag;
#ifdef VI5300_INPUT
			input_report_abs(data->input_dev, ABS_HAT1X, data->Rangedata.millimeter);
			input_report_abs(data->input_dev, ABS_HAT1Y, data->Rangedata.confidence);
			input_report_abs(data->input_dev, ABS_HAT2Y, Gflag);
			input_report_abs(data->input_dev, ABS_BRAKE, data->Rangedata.status);
			input_sync(data->input_dev);
#elif defined VI5300_IIO
			if (iio_buffer_enabled(data->indio_dev)) {
				scan.chan = data->Rangedata.millimeter;
				iio_push_to_buffers_with_timestamp(data->indio_dev,
								   &scan,
								   ktime_get_boottime_ns());
			}
#endif
		}
		if(xtalk_mark)
		{
			xtalk_mark = 0;
		}

	}
	return IRQ_HANDLED;
}

static int vi5300_open(struct inode *inode, struct file *file)
{
	return 0;
}

static long vi5300_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	long rc=0;
	void __user *argp = (void __user *)arg;
	struct vi5300_data *data = container_of(file->private_data,
		struct vi5300_data, miscdev);

	if (!data)
		return -EFAULT;

	switch (cmd) {
		case VI5300_IOCTL_POWER_ON:
			mutex_lock(&data->work_mutex);
			vi5300_enable_irq(data);
			rc = vi5300_func_tbl->Power_ON(data);
			if (rc != VI5300_ERROR_NONE) {
				vi5300_errmsg("%d, CHIP POWER ON FAILED\n", __LINE__);
				mutex_unlock(&data->work_mutex);
				return -EIO;
			}
			mutex_unlock(&data->work_mutex);
			break;
		case VI5300_IOCTL_CHIP_INIT:
			mutex_lock(&data->work_mutex);
			rc = vi5300_func_tbl->Chip_Init(data);
			if (rc != VI5300_ERROR_NONE) {
				vi5300_errmsg("%d, CHIP INIT FAILED\n", __LINE__);
				mutex_unlock(&data->work_mutex);
				return -EIO;
			}
			data->fwdl_status = 1;
			mutex_unlock(&data->work_mutex);
			break;
		case VI5300_IOCTL_XTALK_CALIB:
			mutex_lock(&data->work_mutex);
			xtalk_mark = 1;
			rc = vi5300_func_tbl->Start_XTalk_Calibration(data);
			if (rc != VI5300_ERROR_NONE) {
				vi5300_errmsg("%d, PERFORM XTALK CALIB FAILED\n", __LINE__);
				mutex_unlock(&data->work_mutex);
				return -EINVAL;
			}
			msleep(600);
			if (copy_to_user(( struct VI5300_XTALK_Calib_Data *)argp, &(data->XtalkData),
				sizeof( struct VI5300_XTALK_Calib_Data))) {
				vi5300_errmsg("%d, COPY XTALK CALIB DATA FAILED\n", __LINE__);
				mutex_unlock(&data->work_mutex);
				return -EFAULT;
			}
			xtalk_mark = 0;
			mutex_unlock(&data->work_mutex);
			break;
		case VI5300_IOCTL_XTALK_CONFIG:
			mutex_lock(&data->work_mutex);
			if (copy_from_user(&(data->xtalk_config), (int8_t *)argp, sizeof(int8_t))) {
				vi5300_errmsg("%d, GET XTALK CALIB DATA FAILED\n", __LINE__);
				mutex_unlock(&data->work_mutex);
				return -EFAULT;
			}
			vi5300_dbgmsg("xtalk config: %d\n", data->xtalk_config);
			rc = vi5300_func_tbl->Config_XTalk_Parameter(data);
			if (rc != VI5300_ERROR_NONE) {
				vi5300_errmsg("%d, CONFIG XTALK PARAMETER FAILED\n", __LINE__);
				mutex_unlock(&data->work_mutex);
				return -EINVAL;
			}
			mutex_unlock(&data->work_mutex);
			break;
		case VI5300_IOCTL_OFFSET_CALIB:
			mutex_lock(&data->work_mutex);
			offset_mark = 1;
			rc = vi5300_func_tbl->Start_Offset_Calibration(data);
			if (rc != VI5300_ERROR_NONE) {
				vi5300_errmsg("%d, PERFORM OFFSET CALIB FAILED\n", __LINE__);
				mutex_unlock(&data->work_mutex);
				return -EINVAL;
			}
			if (copy_to_user(( struct VI5300_OFFSET_Calib_Data *)argp, &(data->OffsetData),
				sizeof( struct VI5300_OFFSET_Calib_Data))) {
				vi5300_errmsg("%d, COPY OFFSET CALIB DATA FAILED\n", __LINE__);
				mutex_unlock(&data->work_mutex);
				return -EFAULT;
			}
			offset_mark = 0;
			mutex_unlock(&data->work_mutex);
			break;
		case VI5300_IOCTL_OFFSET_CONFIG:
			mutex_lock(&data->work_mutex);
			if (copy_from_user(&(data->offset_config), (int16_t *)argp, sizeof(int16_t))) {
				vi5300_errmsg("%d, GET OFFSET CALIB DATA FAILED\n", __LINE__);
				mutex_unlock(&data->work_mutex);
				return -EFAULT;
			}
			vi5300_dbgmsg("offset config: %d\n", data->offset_config);
			mutex_unlock(&data->work_mutex);
			break;
		case VI5300_IOCTL_REFTOF_CONFIG:
			mutex_lock(&data->work_mutex);
			if (copy_from_user(&(data->reftof_config), (int16_t *)argp, sizeof(int16_t))) {
				vi5300_errmsg("%d, GET REFTOF CALIB DATA FAIL\n", __LINE__);
				mutex_unlock(&data->work_mutex);
				return -EINVAL;
			}
			vi5300_dbgmsg("reftof config: %d\n", data->reftof_config);
			rc = vi5300_func_tbl->Config_RefTof_Parameter(data);
			if (rc != VI5300_ERROR_NONE) {
				vi5300_errmsg("%d, CONFIG REFTOF DATA FAILED\n", __LINE__);
				mutex_unlock(&data->work_mutex);
				return -EFAULT;
			}
			mutex_unlock(&data->work_mutex);
			break;
		case VI5300_IOCTL_SINGLE_RANGE:
			mutex_lock(&data->work_mutex);
			rc = vi5300_func_tbl->Single_Measure(data);
			if (rc != VI5300_ERROR_NONE) {
				vi5300_errmsg("%d, CHIP SINGLE RANGE FAILED\n", __LINE__);
				mutex_unlock(&data->work_mutex);
				return -EIO;
			}
			mutex_unlock(&data->work_mutex);
			break;
		case VI5300_IOCTL_CONTINUOUS_START:
			mutex_lock(&data->work_mutex);
			rc = vi5300_func_tbl->Start_Continuous_Measure(data);
			if (rc != VI5300_ERROR_NONE) {
				vi5300_errmsg("%d, CHIP START RANGE FAILED\n", __LINE__);
				mutex_unlock(&data->work_mutex);
				return -EIO;
			}
			mutex_unlock(&data->work_mutex);
			break;
		case VI5300_IOCTL_GET_DATAS:
			mutex_lock(&data->work_mutex);
			if (copy_to_user((struct VI5300_Measurement_Data *)argp, &(data->Rangedata),
				sizeof(struct VI5300_Measurement_Data))) {
				vi5300_errmsg("%d, COPY CONTINUOUS DATA FAIL\n", __LINE__);
				mutex_unlock(&data->work_mutex);
				return -EFAULT;
			}
			mutex_unlock(&data->work_mutex);
			break;
		case VI5300_IOCTL_CONTINUOUS_STOP:
			mutex_lock(&data->work_mutex);
			rc = vi5300_func_tbl->Stop_Continuous_Measure(data);
			if (rc != VI5300_ERROR_NONE) {
				vi5300_errmsg("%d, CHIP STOP RANGE FAILED\n", __LINE__);
				mutex_unlock(&data->work_mutex);
				return -EIO;
			}
			mutex_unlock(&data->work_mutex);
			break;
		case VI5300_IOCTL_POWER_OFF:
			mutex_lock(&data->work_mutex);
			vi5300_disable_irq(data);
			data->fwdl_status = 0;
			rc = vi5300_func_tbl->Power_OFF(data);
			if (rc != VI5300_ERROR_NONE) {
				vi5300_errmsg("%d, CHIP POWER OFF FAILED\n", __LINE__);
				mutex_unlock(&data->work_mutex);
				return -EIO;
			}
			mutex_unlock(&data->work_mutex);
			break;
		default:
			rc = -EFAULT;
	}

	return rc;

}

static int vi5300_flush(struct file *file, fl_owner_t id)
{
	return 0;
}

#ifdef CONFIG_COMPAT
static long vi5300_compat_ioctl(struct file *filp, unsigned int cmd,
                unsigned long arg)
{
	return vi5300_ioctl(filp, cmd, (unsigned long)compat_ptr(arg));
}
#endif

static const struct file_operations vi5300_fops = {
	.owner = THIS_MODULE,
	.unlocked_ioctl = vi5300_ioctl,
#ifdef CONFIG_COMPAT
	.compat_ioctl = vi5300_compat_ioctl,
#endif
	.open = vi5300_open,
	.flush = vi5300_flush,
};

#ifdef VI5300_IIO

#define VI5300_CHANNEL \
{ \
	.type = IIO_PROXIMITY, \
	.scan_index = 0, \
	.scan_type = { \
		.sign = 'u', \
		.realbits = 16, \
		.storagebits = 16, \
		.endianness = IIO_LE, \
	}, \
	.info_mask_separate = BIT(IIO_CHAN_INFO_RAW) | \
			      BIT(IIO_CHAN_INFO_SCALE) | \
			      BIT(IIO_CHAN_INFO_ENABLE), \
	.info_mask_separate_available = BIT(IIO_CHAN_INFO_SCALE), \
}

static const struct iio_chan_spec vi5300_channels[] = {
	VI5300_CHANNEL,
	IIO_CHAN_SOFT_TIMESTAMP(1),
};

static const int vi5300_scales[] = { 1 };

static int vi5300_read_raw(struct iio_dev *indio_dev,
			   struct iio_chan_spec const *chan,
			   int *val, int *val2, long mask)
{
	struct vi5300_data *data = iio_device_get_drvdata(indio_dev);

	switch (mask) {
	case IIO_CHAN_INFO_RAW:
		*val = data->Rangedata.millimeter;
		return IIO_VAL_INT;

	case IIO_CHAN_INFO_SCALE:
		*val = vi5300_scales[0];
		return IIO_VAL_INT;

	case IIO_CHAN_INFO_ENABLE:
		*val = data->fwdl_status;
		return IIO_VAL_INT;

	default:
		return -EINVAL;
	}
}

static int vi5300_read_avail(struct iio_dev *indio_dev,
			     struct iio_chan_spec const *chan,
			     const int **vals, int *type, int *length,
			     long mask)
{
	switch (mask) {
	case IIO_CHAN_INFO_SCALE:
		*type = IIO_VAL_INT;
		*vals = vi5300_scales;
		*length = ARRAY_SIZE(vi5300_scales);
		return IIO_AVAIL_LIST;
	default:
		return -EINVAL;
	}
}

static int vi5300_write_raw(struct iio_dev *indio_dev,
			    struct iio_chan_spec const *chan,
			    int val, int val2, long mask)
{
	switch (mask) {
	case IIO_CHAN_INFO_RAW:
		return -EINVAL;
	case IIO_CHAN_INFO_SCALE:
		/* NOTE: Default to 1 */
		return 0;
	case IIO_CHAN_INFO_ENABLE:
		return -EINVAL;
	default:
		return -EINVAL;
	}
}

static const struct iio_info vi5300_info = {
	.read_raw = vi5300_read_raw,
	.read_avail = vi5300_read_avail,
	.write_raw = vi5300_write_raw,
};

static void vi5300_enable_work(struct work_struct *work)
{
	struct vi5300_data *data = container_of(work, struct vi5300_data,
						enable_work);
	int ret;

	mutex_lock(&data->work_mutex);
	vi5300_enable_irq(data);
	ret = vi5300_func_tbl->Power_ON(data);
	if (ret != VI5300_ERROR_NONE) {
		vi5300_errmsg("%d, CHIP POWER ON FAILED\n", __LINE__);
		mutex_unlock(&data->work_mutex);
		return;
	}

	ret = vi5300_func_tbl->Chip_Init(data);
	if (ret != VI5300_ERROR_NONE) {
		vi5300_errmsg("%d, CHIP INIT FAILED\n", __LINE__);
		mutex_unlock(&data->work_mutex);
		return;
	}
	data->fwdl_status = 1;

	ret = vi5300_func_tbl->Start_Continuous_Measure(data);
	if (ret != VI5300_ERROR_NONE) {
		vi5300_errmsg("%d, CHIP START RANGE FAILED\n", __LINE__);
		mutex_unlock(&data->work_mutex);
		return;
	}
	mutex_unlock(&data->work_mutex);
}

static void vi5300_disable_work(struct work_struct *work)
{
	struct vi5300_data *data = container_of(work, struct vi5300_data,
						disable_work);
	int ret;

	mutex_lock(&data->work_mutex);
	ret = vi5300_func_tbl->Stop_Continuous_Measure(data);
	if (ret != VI5300_ERROR_NONE) {
		vi5300_errmsg("%d, CHIP STOP RANGE FAILED\n", __LINE__);
		mutex_unlock(&data->work_mutex);
		return;
	}

	vi5300_disable_irq(data);
	data->fwdl_status = 0;
	ret = vi5300_func_tbl->Power_OFF(data);
	if (ret != VI5300_ERROR_NONE) {
		vi5300_errmsg("%d, CHIP POWER OFF FAILED\n", __LINE__);
		mutex_unlock(&data->work_mutex);
		return;
	}
	mutex_unlock(&data->work_mutex);
}

static int vi5300_buffer_postenable(struct iio_dev *indio_dev)
{
	struct vi5300_data *data = iio_device_get_drvdata(indio_dev);

	schedule_work(&data->enable_work);

	return 0;
}

static int vi5300_buffer_predisable(struct iio_dev *indio_dev)
{
	struct vi5300_data *data = iio_device_get_drvdata(indio_dev);

	schedule_work(&data->disable_work);

	return 0;
}

static const struct iio_buffer_setup_ops vi5300_buffer_setup_ops = {
	.postenable = vi5300_buffer_postenable,
	.predisable = vi5300_buffer_predisable,
};

#endif

static int vi5300_parse_dt(struct device_node *np, struct  vi5300_data *data)
{
	enum of_gpio_flags flags;
	const char *version;
	uint32_t inte_counts;
	uint8_t frame_counts;

	if (!data || !np)
		return -EINVAL;

	data->irq_gpio = of_get_named_gpio_flags(np, "vi5300,irq-gpio", 0, &flags);
	if (data->irq_gpio < 0) {
		vi5300_errmsg("get irq gpio: %d error\n", data->irq_gpio);
		return -ENODEV;
	}
	vi5300_dbgmsg("INT GPIO: %d\n", data->irq_gpio);

	data->xshut_gpio = of_get_named_gpio_flags(np, "vi5300,xshut-gpio", 0, &flags);
	if (data->xshut_gpio < 0) {
		vi5300_errmsg("get xshut gpio: %d error\n",data->xshut_gpio);
		return -ENODEV;
	}
	vi5300_dbgmsg("XSHUT GPIO: %d\n", data->xshut_gpio);

	if (!of_property_read_string(np, "vi5300,program-version", &version))
		data->program_version = version;

	if (!of_property_read_u32(np, "vi5300,integral-counts", &inte_counts))
		data->integral_counts = inte_counts;
	else
		data->integral_counts = DEFAULT_INTEGRAL_COUNTS;
	if (!of_property_read_u8(np, "vi5300,frame-counts", &frame_counts))
		data->frame_counts = frame_counts;
	else
		data->frame_counts = DEFAULT_FRAME_COUNTS;

	return  0;
}

static int vi5300_setup(struct  vi5300_data *data)
{
	int rc=0;
	int irq = 0;
	uint8_t buf;
#ifdef VI5300_IIO
	struct iio_buffer *buffer;
#endif

	if (!data)
		return -EINVAL;

	if (!gpio_is_valid(data->irq_gpio) || !gpio_is_valid(data->xshut_gpio))
		return -ENODEV;

	gpio_request(data->xshut_gpio, "vi5300 xshut gpio");
	gpio_request(data->irq_gpio, "vi5300 irq gpio");
	gpio_direction_input(data->irq_gpio);
	irq = gpio_to_irq(data->irq_gpio);
	if (irq < 0) {
		vi5300_errmsg("fail to map GPIO: %d to INT: %d\n", data->irq_gpio, irq);
		rc = -EINVAL;
		goto exit_free_gpio;
	} else {
		vi5300_dbgmsg("request irq: %d\n", irq);
		rc = request_threaded_irq(irq,  NULL, vi5300_irq_handler,
			IRQF_TRIGGER_FALLING |IRQF_ONESHOT, "vi5300_interrupt", (void *)data);
		if (rc) {
			vi5300_errmsg("%s(%d), Could not allocate VI5300_INT ! result:%d\n",__FUNCTION__, __LINE__, rc);
			goto exit_free_irq;
		}
	}

	data->irq = irq;
	data->intr_state = VI5300_INTR_DISABLED;
	disable_irq(data->irq);
	data->fwdl_status = 0;
	vi5300_func_tbl = &vi5300_api_func_tbl;
	vi5300_setupAPIFunctions();
	vi5300_func_tbl->Power_ON(data);
	vi5300_func_tbl->Chip_Register_Init(data);
	vi5300_read_byte(data, VI5300_REG_DEV_ADDR, &buf);
	vi5300_func_tbl->Power_OFF(data);
	if (buf != VI5300_CHIP_ADDR) {
		vi5300_errmsg("VI5300 I2C Transfer Failed\n");
		rc = -EFAULT;
		goto exit_free_irq;
	}
	vi5300_infomsg("VI5300 I2C Transfer Successfully\n");

#ifdef VI5300_INPUT
	data->input_dev = input_allocate_device();
	if (data->input_dev == NULL) {
		vi5300_errmsg("Error allocating input_dev.\n");
		goto input_dev_alloc_err;
	}

	data->input_dev->name = "vi5300";
	data->input_dev->id.bustype = BUS_I2C;
	input_set_drvdata(data->input_dev, data);
	set_bit(EV_ABS, data->input_dev->evbit);
	input_set_abs_params(data->input_dev, ABS_HAT1X, 0, 0xffffffff, 0, 0);
	input_set_abs_params(data->input_dev, ABS_HAT1Y, 0, 0xffffffff, 0, 0);
	input_set_abs_params(data->input_dev, ABS_HAT2X, 0, 0xffffffff, 0, 0);
	input_set_abs_params(data->input_dev, ABS_BRAKE, 0, 0xffff, 0, 0);
	rc = input_register_device(data->input_dev);
	if (rc) {
		vi5300_errmsg("Error registering input_dev.\n");
		goto input_reg_err;
	}
#elif defined VI5300_IIO
	data->indio_dev = devm_iio_device_alloc(data->dev, 0);
	if (!data->indio_dev) {
		rc = -ENOMEM;
		vi5300_errmsg("Error allocating indio_dev.\n");
		goto iio_alloc_err;
	}

	buffer = devm_iio_kfifo_allocate(data->dev);
	if (!buffer) {
		rc = -ENOMEM;
		vi5300_errmsg("Error allocating iio buffer.\n");
		goto iio_buffer_alloc_err;
	}

	iio_device_attach_buffer(data->indio_dev, buffer);

	data->indio_dev->info = &vi5300_info;
	data->indio_dev->channels = vi5300_channels;
	data->indio_dev->num_channels = ARRAY_SIZE(vi5300_channels);
	data->indio_dev->name = "vi5300";
	data->indio_dev->modes = (INDIO_DIRECT_MODE | INDIO_BUFFER_SOFTWARE);
	data->indio_dev->setup_ops = &vi5300_buffer_setup_ops;

	iio_device_set_drvdata(data->indio_dev, data);
	rc = devm_iio_device_register(data->dev, data->indio_dev);
	if (rc) {
		vi5300_errmsg("Failed to register indio dev.");
		goto iio_reg_err;
	}

	INIT_WORK(&data->enable_work, vi5300_enable_work);
	INIT_WORK(&data->disable_work, vi5300_disable_work);
#endif

	rc = sysfs_create_group(&data->client->dev.kobj, &vi5300_attr_group);
	if (rc) {
		vi5300_errmsg("Error creating sysfs attribute group.\n");
		goto sysfs_create_group_err;
	}

	rc = sysfs_create_bin_file(&data->client->dev.kobj, &vi5300_xtalk_data_attr);
	if (rc) {
		rc = -ENOMEM;
		vi5300_errmsg("%d error:%d\n", __LINE__, rc);
		goto sysfs_create_bin_err1;
	}

	rc = sysfs_create_bin_file(&data->client->dev.kobj, &vi5300_offset_data_attr);
	if (rc) {
		rc = -ENOMEM;
		vi5300_errmsg("%d error:%d\n", __LINE__, rc);
		goto sysfs_create_bin_err2;
	}

	rc = sysfs_create_bin_file(&data->client->dev.kobj, &vi5300_reftof_data_attr);
	if (rc) {
		rc = -ENOMEM;
		vi5300_errmsg("%d error:%d\n", __LINE__, rc);
		goto sysfs_create_bin_err3;
	}

	data->miscdev.minor = MISC_DYNAMIC_MINOR;
	data->miscdev.name = "vi5300";
	data->miscdev.fops = &vi5300_fops;
	if (misc_register(&data->miscdev) != 0){
		vi5300_errmsg("Could not register misc. dev for VI5300 Sensor\n");
		rc = -ENOMEM;
		goto misc_register_err;
	}
	data->Rangedata.status = 255;
	data->xtalk_config = 0;
	data->offset_config = 0;
	data->reftof_config = 0;
	data->enable_debug = 0;

	return 0;

misc_register_err:
	sysfs_remove_bin_file(&data->client->dev.kobj,
		&vi5300_reftof_data_attr);
sysfs_create_bin_err3:
	sysfs_remove_bin_file(&data->client->dev.kobj,
		&vi5300_offset_data_attr);
sysfs_create_bin_err2:
	sysfs_remove_bin_file(&data->client->dev.kobj,
		&vi5300_xtalk_data_attr);
sysfs_create_bin_err1:
	sysfs_remove_group(&data->client->dev.kobj,
		&vi5300_attr_group);
sysfs_create_group_err:
#ifdef VI5300_INPUT
	input_unregister_device(data->input_dev);
input_reg_err:
	input_free_device(data->input_dev);
input_dev_alloc_err:
#elif defined VI5300_IIO
iio_reg_err:
iio_buffer_alloc_err:
iio_alloc_err:
#endif
exit_free_irq:
	free_irq(irq, data);
exit_free_gpio:
	gpio_free(data->xshut_gpio);
	gpio_free(data->irq_gpio);
	return rc;
}

static int vi5300_probe(struct i2c_client *client, const struct i2c_device_id *id)
{
	struct vi5300_data *vi5300_data = NULL;
	struct device *dev = &client->dev;
	struct device_node *node;
	int ret  = 0;

	vi5300_infomsg("Enter!!\n");
	vi5300_data = kzalloc(sizeof(struct vi5300_data), GFP_KERNEL);
	if (!vi5300_data) {
		vi5300_errmsg("devm_kzalloc error\n");
		return -ENOMEM;
	}

	if (!dev->of_node) {
		kfree(vi5300_data);
		return -EINVAL;
	}

	/* setup device data */
	vi5300_data->dev_name = dev_name(&client->dev);
	vi5300_data->client = client;
	vi5300_data->dev = dev;
	node = dev->of_node;
	i2c_set_clientdata(client, vi5300_data);
	mutex_init(&vi5300_data->work_mutex);
	ret = vi5300_parse_dt(node, vi5300_data);
	if (ret) {
		vi5300_errmsg("VI5300 Parse DT Failed\n");
		goto exit_error;
	}

	ret = vi5300_setup(vi5300_data);
	if (ret) {
		vi5300_errmsg("VI5300 Setup Failed\n");
		goto exit_error;
	}

	vi5300_infomsg("%s !\n", vi5300_data->program_version);
	return 0;

exit_error:
	mutex_destroy(&vi5300_data->work_mutex);
	i2c_set_clientdata(client, NULL);
	kfree(vi5300_data);
	return ret;
}

static int vi5300_remove(struct i2c_client *client)
{
	struct vi5300_data *data = i2c_get_clientdata(client);

	if (data->client) {
		vi5300_dbgmsg("to unregister sysfs dev\n");
		sysfs_remove_group(&data->client->dev.kobj,
			&vi5300_attr_group);
		sysfs_remove_bin_file(&data->client->dev.kobj,
			&vi5300_xtalk_data_attr);
		sysfs_remove_bin_file(&data->client->dev.kobj,
			&vi5300_offset_data_attr);
		sysfs_remove_bin_file(&data->client->dev.kobj,
			&vi5300_reftof_data_attr);
	}

#ifdef VI5300_INPUT
	if (data->input_dev) {
		vi5300_dbgmsg("to unregister input dev\n");
		input_unregister_device(data->input_dev);
	}
#endif

	if (!IS_ERR(data->miscdev.this_device) &&
			data->miscdev.this_device != NULL) {
		vi5300_dbgmsg("to unregister misc dev\n");
		misc_deregister(&data->miscdev);
	}

	if (data->xshut_gpio) {
		gpio_direction_output(data->xshut_gpio, 0);
		gpio_free(data->xshut_gpio);
	}

	if (data->irq_gpio) {
		free_irq(data->irq, data);
		gpio_free(data->irq_gpio);
	}
	i2c_set_clientdata(client, NULL);
	mutex_destroy(&data->work_mutex);
	kfree(data);
	return 0;
}

static const struct i2c_device_id vi5300_id[] = {
	{ VI5300_DRV_NAME, 0 },
	{ },
};
MODULE_DEVICE_TABLE(i2c, vi5300_id);

static const struct of_device_id vi5300_dt_match[] = {
	{.compatible = "evisionics,vi5300",},
	{},
};
MODULE_DEVICE_TABLE(of, vi5300_dt_match);

struct i2c_driver vi5300_driver = {
	.driver  = {
		.name = VI5300_DRV_NAME,
		.owner = THIS_MODULE,
		.of_match_table = vi5300_dt_match,
	},
	.probe = vi5300_probe,
	.remove = vi5300_remove,
	.id_table = vi5300_id,
};

static int __init vi5300_init(void)
{
	return i2c_add_driver(&vi5300_driver);
}

static void  __exit vi5300_exit(void)
{
	i2c_del_driver(&vi5300_driver);
}

module_init(vi5300_init);
module_exit(vi5300_exit);

MODULE_AUTHOR("William.li<william.li@vidar.ai>");
MODULE_DESCRIPTION("VI5300 FlightSense TOF  sensor Driver");
MODULE_LICENSE("GPL");
