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

typedef enum {
	CHIP_ID_L_REG   = 0x0000,
	CHIP_ID_H_REG,
	FW_VER_L_REG,
	FW_VER_H_REG,
	INT_FLAG_L_REG  = 0x0007,
	INT_FLAG_H_REG,
	INT_CLR_L_REG,
	INT_CLR_H_REG,
	CMD1_REG,
	PPP_HEADER      = 0x0040,
	PPP_COMMAND,
	PPP_DATA0,
	PPP_DATA1,
	PPP_DATA2,
	PPP_DATA3,
	PPP_DATA4,
	PPP_DATA5,
	PPP_DATA6,
	BC_HEADER       = 0x0049,
	BC_COMMAND,
	BC_DATA0,
	BC_DATA1,
	BC_DATA2,
	BC_DATA3,
	BC_DATA4,
	BC_DATA5,
	BC_DATA6,
} reg_t;

enum stat_t {
	STAT_POWER_OFF,
	STAT_POWER_IDLE,
	STAT_LOW_POWER,
	STAT_TX_MODE,
	STAT_CALIBRATING,
	STAT_CALIBRATE_FINISH,
} cps8601_stat;

#define MAX_NUM_REG PPP_DATA6
#define UEVENT_STR_LEN 22
char uevent_str[3][UEVENT_STR_LEN];

/* bits of the CMD1 register */
#define CMD1_LP_EN  			BIT(0)	/* Enables low power mode */
#define CMD1_TX_EN  			BIT(1)	/* Start do digital ping */
#define CMD1_CRC_CHECK			BIT(2)	/* CRC check */
#define CMD1_SEND_FSK			BIT(4)	/* Send FSK PKT */
#define CMD1_ST_Q_CALI			BIT(6)	/* Start Q calibration */

struct rx_pen_info {
	bool attach;	/* Is rx attaching */
	u8 bt_mac[6];	/* Bluetooth MAC address */
	u8 sl_mac[6];	/* SparkLink MAC address */
	u8 capacity;	/* Rx battery capacity */
} rx_info;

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
int enable_32bit_register(struct i2c_client *client, bool enable);
int read_calibrate_data(struct i2c_client *client, u32 *data);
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

static void cps8601_hw_reset(struct cps8601_data *data)
{
	gpio_direction_output(data->boost_gpio, 0);
	msleep(300); //后端电容的放电时间需要200ms+/-50ms, 确保无线充能正常掉电复位
	gpio_direction_output(data->boost_gpio, 1);
	msleep(100);
}

static int cps8601_send_fsk(struct i2c_client *client)
{
	u8 value;
	cps8601_read_byte(client, CMD1_REG, &value);
	return cps8601_write_byte(client, CMD1_REG, value | CMD1_SEND_FSK);
}

static int cps8601_crc_check(struct i2c_client *client)
{
	u8 value;
	cps8601_read_byte(client, CMD1_REG, &value);
	return cps8601_write_byte(client, CMD1_REG, value | CMD1_CRC_CHECK);
}

static int cps8601_enter_tx(struct i2c_client *client)
{
	u8 value;
	cps8601_stat = STAT_TX_MODE;
	cps8601_read_byte(client, CMD1_REG, &value);
	return cps8601_write_byte(client, CMD1_REG, value | CMD1_TX_EN);
}

static int cps8601_qvalue_verify(struct i2c_client *client)
{
	u8 value;
	cps8601_stat = STAT_CALIBRATING;
	cps8601_read_byte(client, CMD1_REG, &value);
	return cps8601_write_byte(client, CMD1_REG, value | CMD1_ST_Q_CALI);
}

static int cps8601_enter_lpm(struct i2c_client *client)
{
	u8 value;
	cps8601_stat = STAT_LOW_POWER;
	cps8601_read_byte(client, CMD1_REG, &value);
	return cps8601_write_byte(client, CMD1_REG, value | CMD1_LP_EN);
}

static ssize_t cps8601_show_id(struct device *dev,
		struct device_attribute *attr, char *buf)
{
	ssize_t sz = 0;
	struct i2c_client *client = to_i2c_client(dev);
	struct cps8601_data *data = i2c_get_clientdata(client);

	sz += snprintf(buf+sz, PAGE_SIZE-sz, "0x%02x%02x\n", data->chip_id[1], data->chip_id[0]);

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
	struct cps8601_data *data = i2c_get_clientdata(client);

	sscanf(buf, "%d", &cmd);

	switch(cmd) {
		case 0:
			cps8601_crc_check(client);
			break;
		case 1:
			//从lpm模式进入tx模式，需要先把此IO口拉低
			gpio_direction_output(data->wake_gpio, 0);
			//enter tx命令基本无用，因为lpm模式I2C不通。完全靠Rx检测自动进入，此代码暂时保留
			cps8601_enter_tx(client);
			break;
		case 2:
			gpio_direction_output(data->boost_gpio, 0);
			mdelay(500);
			gpio_direction_output(data->boost_gpio, 1);
			mdelay(500);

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

static ssize_t cps8601_store_reset(struct device *dev,
		struct device_attribute *attr,const char *buf, size_t size)
{
	int reset;
	struct i2c_client *client = to_i2c_client(dev);
	struct cps8601_data *data = i2c_get_clientdata(client);

	sscanf(buf, "%d", &reset);

	if (reset) {
		gpio_direction_output(data->boost_gpio, 1);
	} else {
		gpio_direction_output(data->boost_gpio, 0);
	}

	return size;
}

static ssize_t cps8601_show_reset(struct device *dev,
		struct device_attribute *attr, char *buf)
{
	ssize_t sz = 0;

	sz += snprintf(buf+sz, PAGE_SIZE-sz, "0: power off\n");
	sz += snprintf(buf+sz, PAGE_SIZE-sz, "1: power on\n");

	return sz;
}

static ssize_t cps8601_show_stat(struct device *dev,
		struct device_attribute *attr, char *buf)
{
	ssize_t sz = 0;

	switch(cps8601_stat) {
		case STAT_LOW_POWER:
			sz += snprintf(buf+sz, PAGE_SIZE-sz, "low power mode\n");
			break;
		case STAT_TX_MODE:
			sz += snprintf(buf+sz, PAGE_SIZE-sz, "tx mode\n");
			break;
		case STAT_CALIBRATING:
			sz += snprintf(buf+sz, PAGE_SIZE-sz, "calibrating mode\n");
			break;
		case STAT_CALIBRATE_FINISH:
			sz += snprintf(buf+sz, PAGE_SIZE-sz, "calibrate finish\n");
			break;
		default:
			sz += snprintf(buf+sz, PAGE_SIZE-sz, "unknown mode\n");
	}

	return sz;
}

static ssize_t cps8601_show_update(struct device *dev,
		struct device_attribute *attr, char *buf)
{
	ssize_t sz = 0;

	sz += snprintf(buf+sz, PAGE_SIZE-sz, "echo 1 to trigger fw update.\n");

	return sz;
}

static ssize_t cps8601_store_update(struct device *dev,
		struct device_attribute *attr,const char *buf, size_t size)
{
	int update;
	struct i2c_client *client = to_i2c_client(dev);

	sscanf(buf, "%d", &update);

	if (update) {
		reset_cps8601(client);
		download_fw(client);
	}

	return size;
}

static ssize_t cps8601_store_enable32bit(struct device *dev,
		struct device_attribute *attr,const char *buf, size_t size)
{
	int enable;
	struct i2c_client *client = to_i2c_client(dev);

	sscanf(buf, "%d", &enable);

	enable_32bit_register(client, !!enable);

	return size;
}

static ssize_t cps8601_show_cali_data(struct device *dev,
		struct device_attribute *attr, char *buf)
{
	u32 cali_data;
	ssize_t sz = 0;
	struct i2c_client *client = to_i2c_client(dev);
	struct cps8601_data *data = i2c_get_clientdata(client);

	if (cps8601_stat == STAT_LOW_POWER) {
		cps8601_hw_reset(data);
	}

	if (cps8601_stat == STAT_CALIBRATING)
		sz += snprintf(buf+sz, PAGE_SIZE-sz, "In calibrating mode. pls read later.\n");
	else if (read_calibrate_data(client, &cali_data) < 0)
		sz += snprintf(buf+sz, PAGE_SIZE-sz, "unknown calibrate data. maybe in low power mode.\n");
	else
		sz += snprintf(buf+sz, PAGE_SIZE-sz, "calibrate data <cnt:%d width:%d>.\n", cali_data&0xFF, cali_data>>8);

	return sz;
}

static ssize_t cps8601_show_rx_info(struct device *dev,
		struct device_attribute *attr, char *buf)
{
	ssize_t sz = 0;

	sz += snprintf(buf+sz, PAGE_SIZE-sz, "ATTACH=%d\n", rx_info.attach ? 1 : 0);
	sz += snprintf(buf+sz, PAGE_SIZE-sz, "CAPACITY=%d\n", rx_info.capacity);
	sz += snprintf(buf+sz, PAGE_SIZE-sz, "MAC=%02x:%02x:%02x:%02x:%02x:%02x\n",
			rx_info.sl_mac[0], rx_info.sl_mac[1], rx_info.sl_mac[2],
			rx_info.sl_mac[3], rx_info.sl_mac[4], rx_info.sl_mac[5]);

	return sz;
}

static DEVICE_ATTR(id, 0444, cps8601_show_id, NULL);
static DEVICE_ATTR(reg, 0664, cps8601_show_reg, cps8601_store_reg);
static DEVICE_ATTR(cmd, 0664, cps8601_show_cmd, cps8601_store_cmd);
static DEVICE_ATTR(reset, 0664, cps8601_show_reset, cps8601_store_reset);
static DEVICE_ATTR(stat, 0444, cps8601_show_stat, NULL);
static DEVICE_ATTR(update, 0664, cps8601_show_update, cps8601_store_update);
static DEVICE_ATTR(enable32bit, 0220, NULL, cps8601_store_enable32bit);
static DEVICE_ATTR(cali_data, 0444, cps8601_show_cali_data, NULL);
static DEVICE_ATTR(rx_info, 0444, cps8601_show_rx_info, NULL);

static struct attribute *cps8601_attributes[] = {
	&dev_attr_id.attr,
	&dev_attr_reg.attr,
	&dev_attr_cmd.attr,
	&dev_attr_reset.attr,
	&dev_attr_stat.attr,
	&dev_attr_update.attr,
	&dev_attr_enable32bit.attr,
	&dev_attr_cali_data.attr,
	&dev_attr_rx_info.attr,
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

	if (data->chip_id[1] != 0x86 && data->chip_id[0] != 0x01) {
		dev_err(&client->dev, "error chip id. maybe not in valid status, force upgrade fw.");
		data->ver_num[0] = 0;
		data->ver_num[1] = 0;
		return -1;
	}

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
	reset_cps8601(data->client);

	/* STEP 2. download the firmware */
	download_fw(data->client);
}

static bool download_fw_if_need(struct cps8601_data *data)
{
	dev_info(&(data->client->dev), "fw version check. current version: 0x%02x%02x, new version: 0x%02x%02x.",
					data->ver_num[1], data->ver_num[0], CPS8601_MTP[0xC4], CPS8601_MTP[0xC5]);

	if (CPS8601_MTP[0xC4] < data->ver_num[1]) //Major version
		return false;

	if ((CPS8601_MTP[0xC4] == data->ver_num[1]) && (CPS8601_MTP[0xC5] <= data->ver_num[0])) //Minor version
		return false;

	INIT_WORK(&(data->download_work), download_work_func);
	download_wq = create_workqueue("download wq");

	queue_work(download_wq, &(data->download_work));

	return true;
}

static void read_mac_addr(struct i2c_client* client, u8 *mac)
{
	cps8601_read_byte(client, PPP_DATA0, mac);
	cps8601_read_byte(client, PPP_DATA1, mac+1);
	cps8601_read_byte(client, PPP_DATA2, mac+2);
	cps8601_read_byte(client, PPP_DATA3, mac+3);
	cps8601_read_byte(client, PPP_DATA4, mac+4);
	cps8601_read_byte(client, PPP_DATA5, mac+5);
}

static u8 rx_pkt_check_sum(u8 *data, u16 data_len)
{
	u8 sum = 0;
	u16 i = 0;

	if (NULL == data || 0 == data_len)
		return 0;

	for (i=0; i<data_len; i++)
		sum += data[i];

	return sum;
}

static void cps8601_recv_pkt(struct i2c_client* client)
{
	u8 header;

	cps8601_read_byte(client, PPP_HEADER, &header);

	if (0x78 == header) {
		cps8601_read_byte(client, PPP_COMMAND, &(rx_info.capacity));
		read_mac_addr(client, rx_info.sl_mac);
	}
}

static void cps8601_send_pkt(struct i2c_client* client)
{
	u8 header;
	u8 check_sum;

	check_sum = rx_pkt_check_sum(rx_info.sl_mac, sizeof(rx_info.sl_mac));
	cps8601_write_byte(client, BC_HEADER, 0x18);
	cps8601_write_byte(client, BC_COMMAND, check_sum);

	cps8601_send_fsk(client);
}

static irqreturn_t cps8601_interrupt_handler(int irq, void *priv)
{
	u8 value = 0;
	int ret;
	struct cps8601_data *data = priv;
	struct i2c_client *client = data->client;
	char *envp[4] = {uevent_str[0], NULL, NULL, NULL};

	//disable_irq(irq);
	//msleep(10);

	ret = cps8601_read_byte(client, INT_FLAG_L_REG, &value);
	if (value & 0x10) {//CFGP bit 1
		cps8601_stat = STAT_TX_MODE;
		ret = cps8601_write_byte(client, INT_CLR_L_REG, 0xFF);
		gpio_direction_output(data->wake_gpio, 1);
		dev_info(&client->dev, "chimay pen exist, start charging");

		rx_info.attach = true;
		memset(uevent_str[0], '\0', UEVENT_STR_LEN);
		sprintf(uevent_str[0], "ATTACH=1");
		kobject_uevent_env(&client->dev.kobj, KOBJ_ADD, envp);

		input_report_switch(data->hall_input, SW_PEN_INSERTED, 1);
		input_sync(data->hall_input);
	} else if (value & 0x20) {//ASK_PKT bit 1
		ret = cps8601_write_byte(client, INT_CLR_L_REG, 0xFF);

		dev_info(&client->dev, "ASK_PKT bit 1 ");
		cps8601_recv_pkt(client);
		cps8601_send_pkt(client);

		envp[1] = uevent_str[1];
		memset(uevent_str[0], '\0', UEVENT_STR_LEN);
		memset(uevent_str[1], '\0', UEVENT_STR_LEN);
		sprintf(uevent_str[0], "CAPACITY=%d", rx_info.capacity);
		sprintf(uevent_str[1], "MAC=%02x:%02x:%02x:%02x:%02x:%02x",
				rx_info.sl_mac[0], rx_info.sl_mac[1], rx_info.sl_mac[2],
				rx_info.sl_mac[3], rx_info.sl_mac[4], rx_info.sl_mac[5]);
		kobject_uevent_env(&client->dev.kobj, KOBJ_CHANGE, envp);
	} else {
		ret = cps8601_read_byte(client, INT_FLAG_H_REG, &value);
		//if (value & 0x01) {//CEP_TO bit 1
		if (value & 0x04) {//RX_REMOVE bit 1
			ret = cps8601_write_byte(client, INT_CLR_H_REG, 0xFF);
			gpio_direction_output(data->wake_gpio, 0);
			cps8601_enter_lpm(client);
			dev_info(&client->dev, "chimay pen no exist, stop charging and enter lpm");

			rx_info.attach = false;
			memset(uevent_str[0], '\0', UEVENT_STR_LEN);
			sprintf(uevent_str[0], "ATTACH=0");
			kobject_uevent_env(&client->dev.kobj, KOBJ_REMOVE, envp);
			input_report_switch(data->hall_input, SW_PEN_INSERTED, 0);
			input_sync(data->hall_input);
		} else if (value & 0x10) {//Q_CALI finish
			cps8601_stat = STAT_CALIBRATE_FINISH;
			dev_info(&client->dev, "calibrating finish.");
			ret = cps8601_write_byte(client, INT_CLR_H_REG, 0xFF);
			cps8601_enter_lpm(client);
		}
	}

	//enable_irq(irq);

	return IRQ_HANDLED;
}

static int cps8601_request_io_port(struct cps8601_data *data)
{
	int ret = 0;

	ret = gpio_request(data->wake_gpio, "wake_cps8601");
	if (ret < 0) {
		ret = -ENODEV;
		return ret;
	}

	gpio_direction_output(data->wake_gpio, 0);

	ret = gpio_request(data->boost_gpio, "boost_chg_en");
	if (ret < 0) {
		ret = -ENODEV;
		return ret;
	}

	cps8601_hw_reset(data);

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
	if (!i2c_check_functionality(client->adapter, I2C_FUNC_SMBUS_BYTE_DATA)) {
		dev_err(&client->dev, "Failed check I2C functionality\n");
		return -ENODEV;
	}

	memset(&rx_info, 0, sizeof(rx_info));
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

	if (!download_fw_if_need(data))
		cps8601_enter_lpm(client); //enter lpm only when no need download fw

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
		.owner = THIS_MODULE,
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
