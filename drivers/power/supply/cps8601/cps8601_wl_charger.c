#include <linux/module.h>
#include <linux/mod_devicetable.h>
#include <linux/i2c.h>
#include <linux/mutex.h>
#include <linux/err.h>
#include <linux/of.h>
#include <linux/delay.h>
#include <linux/input.h>
#include <linux/util_macros.h>
#include <linux/iio/iio.h>
#include <linux/iio/sysfs.h>
#include <linux/gpio.h>
#include <linux/of_gpio.h>
#include <linux/interrupt.h>
#include <linux/workqueue.h>

#include "cps8601_fw_code.h"

#define CHIP_ID_L_REG 0x0000
#define CHIP_ID_H_REG 0x0001
#define FW_VER_L_REG 0x0002
#define FW_VER_H_REG 0x0003
#define INT_FLAG_L_REG 0x0007
#define INT_FLAG_H_REG 0x0008
#define INT_CLR_L_REG 0x0009
#define INT_CLR_H_REG 0x000A
#define CMD1_REG 0x000B

#define MAX_NUM_REG 0x3F


/* bits of the CMD1 register */
#define CMD1_LP_EN 		BIT(0)	/* Enables low power mode */
#define CMD1_TX_EN 		BIT(1)	/* Start do digital ping */
#define CMD1_CRC_CHECK 	BIT(2)	/* CRC check */

struct cps8601_data {
	int boost_gpio;
	int wake_gpio;
	u8 chip_id[2];
	u8 ver_num[2];
	struct i2c_client *client;
	struct input_dev *hall_input;
	struct work_struct download_work;
};

struct workqueue_struct *download_wq = NULL;
int download_fw(struct i2c_client *client);
int reset_cps8601(struct i2c_client *client);
static int cps8601_init(struct cps8601_data *data);

static int cps8601_read(struct i2c_client *client, u16 cmd, void *databuf,
		       u8 len)
{
	int ret = 0;
	u8 regaddr[] = {cmd >> 8, cmd & 0xFF};

	struct i2c_msg msgs[2] = {
		{
			.addr = client->addr,
			.len = sizeof(cmd),
			.buf = regaddr,
		}, {
			.addr = client->addr,
			.len = len,
			.buf = databuf,
			.flags = I2C_M_RD
		}
	};

	ret = i2c_transfer(client->adapter, msgs, ARRAY_SIZE(msgs));
	if (ret < 0)
		dev_err(&client->dev, "failed reading register 0x%04x\n", cmd);

	return ret;
}

static int cps8601_read_byte(struct i2c_client *client, u16 cmd, u8 *value)
{
	int ret;

	ret = cps8601_read(client, cmd, value, 1);
	return ret;
}

static int cps8601_write_byte(struct i2c_client *client, u16 cmd, u8 val)
{
	int ret;
	u8 buf[3];

	struct i2c_msg msgs[1] = {
		{
			.addr = client->addr,
			.len = sizeof(buf),
			.buf = (u8 *) &buf
		}
	};

	buf[0] = cmd >> 8;
	buf[1] = cmd & 0xff;
	buf[2] = val;

	ret = i2c_transfer(client->adapter, msgs, ARRAY_SIZE(msgs));
	if (ret < 0) {
		dev_err(&client->dev, "failed writing register 0x%04x\n", cmd);
		return ret;
	}

	return 0;
}

static int cps8601_crc_check(struct i2c_client *client)
{
	u8 value;
	cps8601_read_byte(client, CMD1_REG, &value);
	return cps8601_write_byte(client, CMD1_REG, value&0x04);
}

static int cps8601_enter_tx(struct i2c_client *client)
{
	u8 value;
	cps8601_read_byte(client, CMD1_REG, &value);
	return cps8601_write_byte(client, CMD1_REG, value&0x02);
}

static int cps8601_qvalue_verify(struct i2c_client *client)
{
	u8 value;
	cps8601_read_byte(client, CMD1_REG, &value);
	return cps8601_write_byte(client, CMD1_REG, value&0x40);
}

static int cps8601_enter_lpm(struct i2c_client *client)
{
	u8 value;
	cps8601_read_byte(client, CMD1_REG, &value);
	return cps8601_write_byte(client, CMD1_REG, value&0x01);
}

static ssize_t cps8601_show_id(struct device *dev,
		struct device_attribute *attr, char *buf)
{
	ssize_t sz = 0;
	struct i2c_client *client = to_i2c_client(dev);
	struct cps8601_data *data = i2c_get_clientdata(client);

	sz += snprintf(buf+sz, PAGE_SIZE-sz, "0x%02x%02x", data->chip_id[1], data->chip_id[0]);

	return sz;
}

static ssize_t cps8601_store_reg(struct device *dev,
		struct device_attribute *attr,const char *buf, size_t size)
{
	u8 value;
	u16 reg;
	struct i2c_client *client = to_i2c_client(dev);
	//struct cps8601_data *data = i2c_get_clientdata(client);

	sscanf(buf, "%x %x", &reg, &value);

	cps8601_write_byte(client, reg, value);

	return size;
}

static ssize_t cps8601_show_reg(struct device *dev,
		struct device_attribute *attr, char *buf)
{
	u8 value;
	u16 reg;
	ssize_t sz = 0;
	struct i2c_client *client = to_i2c_client(dev);

	for (reg=CHIP_ID_L_REG; reg<=MAX_NUM_REG; reg++) {
		cps8601_read_byte(client, reg, &value);
		sz += snprintf(buf+sz, PAGE_SIZE-sz, "0x%04x=0x%02x\n", reg, value);
	}

	return sz;
}

static ssize_t cps8601_store_cmd(struct device *dev,
		struct device_attribute *attr,const char *buf, size_t size)
{
	int cmd;
	struct i2c_client *client = to_i2c_client(dev);

	sscanf(buf, "%d", &cmd);

	switch(cmd) {
		case 0:
			cps8601_crc_check(client);
			break;
		case 1:
			cps8601_enter_tx(client);
			break;
		case 2:
			cps8601_qvalue_verify(client);
			break;
		case 3:
			cps8601_enter_lpm(client);
			break;
		default:
			dev_err(&client->dev, "command invalid!");
	}

	return size;
}

static ssize_t cps8601_show_cmd(struct device *dev,
		struct device_attribute *attr, char *buf)
{
	ssize_t sz = 0;

	sz += snprintf(buf+sz, PAGE_SIZE-sz, "valid command is:\n");
	sz += snprintf(buf+sz, PAGE_SIZE-sz, "0:crc\n");
	sz += snprintf(buf+sz, PAGE_SIZE-sz, "1:tx\n");
	sz += snprintf(buf+sz, PAGE_SIZE-sz, "2:q-verify\n");
	sz += snprintf(buf+sz, PAGE_SIZE-sz, "3:lpm\n");

	return sz;
}

static DEVICE_ATTR(id, 0444, cps8601_show_id, NULL);
static DEVICE_ATTR(reg, 0664, cps8601_show_reg, cps8601_store_reg);
static DEVICE_ATTR(cmd, 0664, cps8601_show_cmd, cps8601_store_cmd);

static struct attribute *cps8601_attributes[] = {
	&dev_attr_id.attr,
	&dev_attr_reg.attr,
	&dev_attr_cmd.attr,
	NULL
};

static const struct attribute_group cps8601_attr_group = {
	.attrs = cps8601_attributes,
};

static int cps8601_create_attr(struct i2c_client *client)
{
	int err = 0;
	err = sysfs_create_group(&client->dev.kobj, &cps8601_attr_group);
	return err;
}

static int cps8601_init(struct cps8601_data *data)
{
	int ret;
	struct i2c_client *client = data->client;

	cps8601_read_byte(client, CHIP_ID_L_REG, data->chip_id);
	ret = cps8601_read_byte(client, CHIP_ID_H_REG, data->chip_id+1);
	if (ret <= 0)
		dev_err(&client->dev, "read chip id error.");
	else
		dev_info(&client->dev, "read chip id 0x%02x%02x.", data->chip_id[1], data->chip_id[0]);

	cps8601_read_byte(client, FW_VER_L_REG, data->ver_num);
	ret = cps8601_read_byte(client, FW_VER_H_REG, data->ver_num+1);
	if (ret <= 0) {
		dev_err(&client->dev, "read version number error.");
		data->ver_num[0] = 0;
		data->ver_num[1] = 0;
	}

	return  ret;
}

void download_work_func(struct work_struct *work)
{
	struct cps8601_data *data = container_of(work, struct cps8601_data, download_work);

	/* STEP 1. Public fw version require below action */
	gpio_direction_output(data->boost_gpio, 0);
	mdelay(500);
	gpio_direction_output(data->boost_gpio, 1);

	reset_cps8601(data->client);

	/* STEP 2. download the firmware */
	download_fw(data->client);
}

static void download_fw_if_need(struct cps8601_data *data)
{
	dev_info(&(data->client->dev), "fw version check.");
	if (CPS8601_MTP[0xC4] < data->ver_num[1]) //Major version
		return;

	if ((CPS8601_MTP[0xC4] == data->ver_num[1]) && (CPS8601_MTP[0xC5] <= data->ver_num[0])) //Minor version
		return;

	INIT_WORK(&(data->download_work), download_work_func);
	download_wq = create_workqueue("download wq");

	queue_work(download_wq, &(data->download_work));
}

static irqreturn_t cps8601_interrupt_handler(int irq, void *priv)
{
	u8 value = 0;
	int ret;
	struct cps8601_data *data = priv;
	struct i2c_client *client = data->client;
	char *envp[2] = {"CPS8601 uevents report MAC", NULL};

	//disable_irq(irq);
	//msleep(10);

	ret = cps8601_read_byte(client, INT_FLAG_L_REG, &value);
	if (value & 0x10) {//CFGP bit 1
		ret = cps8601_write_byte(client, INT_CLR_L_REG, 0xFF);
		gpio_direction_output(data->wake_gpio, 1);
		dev_info(&client->dev, "chimay pen exist, start charging");

		input_report_switch(data->hall_input, SW_PEN_INSERTED, 1);
		input_sync(data->hall_input);
	} else {
		ret = cps8601_read_byte(client, INT_FLAG_H_REG, &value);
		if (value & 0x01) {//CEP_TO bit 1
			ret = cps8601_write_byte(client, INT_CLR_H_REG, 0xFF);
			gpio_direction_output(data->wake_gpio, 0);
			cps8601_enter_lpm(client);
			dev_info(&client->dev, "chimay pen no exist, stop charging and enter lpm");

			input_report_switch(data->hall_input, SW_PEN_INSERTED, 0);
			input_sync(data->hall_input);
		}
	}

	kobject_uevent_env(&client->dev.kobj, KOBJ_ADD, envp);
	//enable_irq(irq);

	return IRQ_HANDLED;
}

static int cps8601_request_io_port(struct cps8601_data *data)
{
	int ret = 0;

	ret = gpio_request(data->boost_gpio, "boost_chg_en");
	if (ret < 0) {
		ret = -ENODEV;
		return ret;
	}

	gpio_direction_output(data->boost_gpio, 1);

	ret = gpio_request(data->wake_gpio, "wake_cps8601");
	if (ret < 0) {
		ret = -ENODEV;
		return ret;
	}

	gpio_direction_output(data->wake_gpio, 1);

	return ret;
}

#ifdef CONFIG_OF
static int cps8601_parse_dt(struct device *dev, struct cps8601_data *data)
{
	struct device_node *node = dev->of_node;
	int r;

	if (!node)
		return -ENODEV;

	r = of_get_named_gpio(node, "boost-gpios", 0);
	if (r < 0) {
		return -EINVAL;
	}

	data->boost_gpio = r;

	r = of_get_named_gpio(node, "wake-gpios", 0);
	if (r < 0) {
		return -EINVAL;
	}

	data->wake_gpio = r;

	return 0;
}

static const struct of_device_id cps8601_of_match[] = {
	{ .compatible = "cps8601" },
	{}
};
MODULE_DEVICE_TABLE(of, cps8601_of_match);

#else
static int cps8601_parse_dt(struct device *dev, struct cps8601_data *data)
{
	return -ENODEV;
}
#endif


static int cps8601_probe(struct i2c_client *client,
			  const struct i2c_device_id *id)
{
	struct cps8601_data *data;
	u32 type;
	int ret;

	dev_info(&client->dev, "enter %s", __func__);
	if (!i2c_check_functionality(client->adapter, I2C_FUNC_SMBUS_BYTE_DATA)) {  //检查 adapter 是否支持某个i2c协议的传输
		dev_err(&client->dev, "Failed check I2C functionality\n");
		return -ENODEV;
	}

	data = kzalloc(sizeof(struct cps8601_data), GFP_KERNEL);
	if (!data)
		return -ENOMEM;

	i2c_set_clientdata(client, data);
	data->client = client;

	ret = cps8601_parse_dt(&client->dev, data);
	if (ret < 0) {
		pr_err("%s: failed to parse devicetree", __func__, ret);
		goto err;
	}

	cps8601_request_io_port(data);
	ret = cps8601_init(data);
	/*
	if (ret < 0)
		goto err;
	*/

	download_fw_if_need(data);

	if (client->irq <= 0) {
		dev_err(&client->dev, "no valid irq defined\n");
		goto err;
	}

	type = irqd_get_trigger_type(irq_get_irq_data(client->irq));
	if (type != IRQF_TRIGGER_LOW && type != IRQF_TRIGGER_FALLING) {
		dev_err(&client->dev,
			"unsupported IRQ trigger specified (%x)\n", type);
		goto err;
	}

	ret = devm_request_threaded_irq(&client->dev, client->irq,
					NULL, cps8601_interrupt_handler,
					type | IRQF_ONESHOT, "cps8601_irq",
					data);
	if (ret) {
		dev_err(&client->dev, "request irq (%d) failed\n", client->irq);
		goto err;
	}

	data->hall_input = devm_input_allocate_device(&client->dev);
	if (!data->hall_input) {
		dev_err(&client->dev, "Can't allocate hall input dev\n");
		goto err;
	}
	data->hall_input->name = "pen insert event";
	input_set_capability(data->hall_input, EV_SW, SW_PEN_INSERTED);

	ret = input_register_device(data->hall_input);
	if (ret) {
		dev_err(&client->dev, "Unable to register input device, error: %d\n", ret);
		goto err;
	}

	ret = cps8601_create_attr(client);
	if (ret) {
		goto err;
	}

	return 0;

err:
	kfree(data);
	return ret;
}

static int cps8601_remove(struct i2c_client *client)
{
	struct cps8601_data *data = i2c_get_clientdata(client);

	sysfs_remove_group(&client->dev.kobj, &cps8601_attr_group);

	if (download_wq)
		destroy_workqueue(download_wq);

	if (data)
		kfree(data);

	return 0;
}

static const struct i2c_device_id cps8601_id[] = {
	{ "cps8601", 0 },
	{ }
};
MODULE_DEVICE_TABLE(i2c, cps8601_id);

static int cps8601_suspend(struct device *dev)
{
	return 0;
}

static int cps8601_resume(struct device *dev)
{
	struct i2c_client *client = to_i2c_client(dev);
	struct cps8601_data *data = i2c_get_clientdata(client);
	int ret;

	ret = cps8601_init(data);
	if (ret < 0)
		return ret;

	return 0;
}

const struct dev_pm_ops cps8601_pm_ops = {
	.suspend = cps8601_suspend,
	.resume  = cps8601_resume,
};

static struct i2c_driver cps8601_driver = {
	.driver = {
		.name = "cps8601",
#ifdef CONFIG_OF
		.of_match_table = cps8601_of_match,
#endif
		.pm = &cps8601_pm_ops,
	},
	.probe  = cps8601_probe,
	.remove = cps8601_remove,
	.id_table = cps8601_id,
};

module_i2c_driver(cps8601_driver);

MODULE_AUTHOR("zqlin4@iflytek.com");
MODULE_DESCRIPTION("CPS8601 wireless charger driver");
MODULE_LICENSE("GPL");
