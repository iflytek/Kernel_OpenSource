/**
 * Copyright (c) @CompanyNameMagicTag 2023-2023. All rights reserved. \n
 *
 * Description:  \n
 * Author: @CompanyNameTag \n
 * History: \n
 * 2023-12-26, Create file. \n
 */
#include <linux/device.h>
#include <linux/of_gpio.h>
#include <linux/module.h>
#include <linux/fs.h>
#include <linux/init.h>
#include <linux/cdev.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <linux/miscdevice.h>

#include "tiot_service_interface.h"
#include "tiot_service_interface_ext.h"
#include "tiot_dts_node.h"

#define DTS_NODE_COMPATIBLE    "tiot,bsxx"

#define READ_TIMEOUT   0xFFFFFFF
#define TRX_DATA_MAX   9300   /* 按实际单包数据大小最大值修改. */

#define SUBSYS_SLE   0
#define SUBSYS_OM    1

struct tiot_dev {
    struct miscdevice misc;
    tiot_handle handle;
};

static struct tiot_dev *g_misc_devp;
static struct tiot_dev *g_misc_om_devp;
static struct tiot_dev *g_misc_at_devp;
static const char *g_device_node_name = NULL;
static const char *g_misc_dev_name = NULL;
static const char *g_misc_om_dev_name = NULL;
static const char *g_misc_at_dev_name = NULL;

static char g_misc_tx_data[TRX_DATA_MAX] = { 0 };
static char g_misc_rx_data[TRX_DATA_MAX] = { 0 };
static char g_misc_om_rx_data[TRX_DATA_MAX] = { 0 };

volatile bool g_if_download_at_factory_firmware = false;

static struct device_node *misc_find_device_node(void)
{
    struct device_node *np = NULL;
    struct device_node *dev_np = NULL;
    /* 获取 top dts节点 */
    np = of_find_compatible_node(NULL, NULL, DTS_NODE_TIOT);
    if (np == NULL) {
        printk("no compatible node.\r\n");
        return NULL;
    }
    /* 获取子dts节点 */
    dev_np = of_find_compatible_node(np, NULL, DTS_NODE_COMPATIBLE);
    if (dev_np == NULL) {
        printk("no device compatible node.\r\n");
        return NULL;
    }
    return dev_np;
}

static int misc_dev_open(struct inode *inode, struct file *filp)
{
    struct tiot_dev *dev = container_of(filp->private_data, struct tiot_dev, misc);
    g_if_download_at_factory_firmware = false;
    tiot_handle handle = tiot_service_open(g_device_node_name, NULL);
    if (handle == 0) {
        return -1;
    }
    dev->handle = handle;
    filp->private_data = dev;
    return 0;
}

static int misc_dev_close(struct inode *inode, struct file *filp)
{
    struct tiot_dev *dev = filp->private_data;
    tiot_service_close(dev->handle);
    dev->handle = 0;
    return 0;
}

static ssize_t misc_dev_read(struct file *filp, char __user *buf, size_t count, loff_t *ppos)
{
    int read_count;
    struct tiot_dev *dev = filp->private_data;
    if (count > sizeof(g_misc_rx_data)) {
        return -ERANGE;
    }
    read_count = tiot_service_read(dev->handle, g_misc_rx_data,
                                   sizeof(g_misc_rx_data), READ_TIMEOUT);

	if (read_count < 0)
		return -EIO;

    if (copy_to_user(buf, g_misc_rx_data, read_count)) {
        return -ERANGE;
    }
    return read_count;
}

static ssize_t misc_dev_write(struct file *filp, const char __user *buf, size_t count, loff_t *ppos)
{
    struct tiot_dev *dev = filp->private_data;
    if (count > sizeof(g_misc_tx_data)) {
        return -ERANGE;
    }
    if (copy_from_user(g_misc_tx_data, buf, count)) {
        return -ERANGE;
    }
    return tiot_service_write(dev->handle, g_misc_tx_data, count);
}

static int misc_dev_om_open(struct inode *inode, struct file *filp)
{
    struct tiot_dev *dev = container_of(filp->private_data, struct tiot_dev, misc);
    g_if_download_at_factory_firmware = false;
    tiot_handle handle = tiot_service_open(g_device_node_name, NULL);
    if (handle == 0) {
        return -1;
    }
    dev->handle = handle;
    filp->private_data = dev;
    return 0;
}

static int misc_dev_om_close(struct inode *inode, struct file *filp)
{
    struct tiot_dev *dev = filp->private_data;
    tiot_service_close(dev->handle);
    dev->handle = 0;
    return 0;
}

static ssize_t misc_dev_om_read(struct file *filp, char __user *buf, size_t count, loff_t *ppos)
{
    int read_count;
    struct tiot_dev *dev = filp->private_data;
    if (count > sizeof(g_misc_om_rx_data)) {
        return -ERANGE;
    }
    const tiot_service_rx_param param = { READ_TIMEOUT, SUBSYS_OM };
    read_count = tiot_service_read_ext(dev->handle, g_misc_om_rx_data, sizeof(g_misc_om_rx_data), &param);
    if (copy_to_user(buf, g_misc_om_rx_data, read_count)) {
        return -ERANGE;
    }
    return read_count;
}

static ssize_t misc_dev_om_write(struct file *filp, const char __user *buf, size_t count, loff_t *ppos)
{
    /* OM is for read only. */
    return 0;
}

static int misc_dev_at_open(struct inode *inode, struct file *filp)
{
    struct tiot_dev *dev = container_of(filp->private_data, struct tiot_dev, misc);
    g_if_download_at_factory_firmware = true;
    tiot_handle handle = tiot_service_open(g_device_node_name, NULL);
    if (handle == 0) {
        return -1;
    }
    dev->handle = handle;
    filp->private_data = dev;
    return 0;
}

static int misc_dev_at_close(struct inode *inode, struct file *filp)
{
    g_if_download_at_factory_firmware = false;
    return misc_dev_close(inode, filp);
}

static ssize_t misc_dev_at_read(struct file *filp, char __user *buf, size_t count, loff_t *ppos)
{
    /* at is for factory test only. */
    return misc_dev_read(filp, buf, count, ppos);
}

static ssize_t misc_dev_at_write(struct file *filp, const char __user *buf, size_t count, loff_t *ppos)
{
    /* at is for factory test only. */
    return misc_dev_write(filp, buf, count, ppos);
}

static const struct file_operations misc_fops = {
    .owner = THIS_MODULE,
    .read = misc_dev_read,
    .write = misc_dev_write,
    .open = misc_dev_open,
    .release = misc_dev_close
};

static const struct file_operations misc_om_fops = {
    .owner = THIS_MODULE,
    .read = misc_dev_om_read,
    .write = misc_dev_om_write,
    .open = misc_dev_om_open,
    .release = misc_dev_om_close
};

static const struct file_operations misc_at_fops = {
    .owner = THIS_MODULE,
    .read = misc_dev_at_read,
    .write = misc_dev_at_write,
    .open = misc_dev_at_open,
    .release = misc_dev_at_close
};

static int __init tiot_module_init(void)
{
    int ret;
    struct device_node *dev_node = NULL;
    dev_node = misc_find_device_node();
    if (dev_node == NULL) {
        return -1;
    }
    g_device_node_name = dev_node->name;
    ret = of_property_read_string(dev_node, DTS_PROP_MISC_DEV_NAME, &g_misc_dev_name);
    ret = of_property_read_string(dev_node, DTS_PROP_OM_MISC_DEV_NAME, &g_misc_om_dev_name);
    ret = of_property_read_string(dev_node, DTS_PROP_AT_MISC_DEV_NAME, &g_misc_at_dev_name);

    ret = tiot_service_init();
    if (ret != 0) {
        return -1;
    }
    if (g_misc_dev_name) {
        g_misc_devp = kzalloc(sizeof(struct tiot_dev), GFP_KERNEL);
        if (!g_misc_devp)
            return -ENOMEM;
    }
    if (g_misc_om_dev_name) {
        g_misc_om_devp = kzalloc(sizeof(struct tiot_dev), GFP_KERNEL);
        if (!g_misc_om_devp)
            return -ENOMEM;
    }
    if (g_misc_at_dev_name) {
        g_misc_at_devp = kzalloc(sizeof(struct tiot_dev), GFP_KERNEL);
        if (!g_misc_at_devp)
            return -ENOMEM;
    }
    if (g_misc_dev_name) {
        g_misc_devp->misc.minor = MISC_DYNAMIC_MINOR;
        g_misc_devp->misc.name = g_misc_dev_name;  /* 可以自己修改名字 */
        g_misc_devp->misc.fops = &misc_fops;
        ret = misc_register(&g_misc_devp->misc);
        if (ret != 0) {
            return -1;
        }
    }
    if (g_misc_om_dev_name) {
        g_misc_om_devp->misc.minor = MISC_DYNAMIC_MINOR;
        g_misc_om_devp->misc.name = g_misc_om_dev_name;
        g_misc_om_devp->misc.fops = &misc_om_fops;
        ret = misc_register(&g_misc_om_devp->misc);
        if (ret != 0) {
            return -1;
        }
    }
    if (g_misc_at_dev_name) {
        g_misc_at_devp->misc.minor = MISC_DYNAMIC_MINOR;
        g_misc_at_devp->misc.name = g_misc_at_dev_name;
        g_misc_at_devp->misc.fops = &misc_at_fops;
        ret = misc_register(&g_misc_at_devp->misc);
        if (ret != 0) {
            return -1;
        }
    }
    return 0;
}

module_init(tiot_module_init);

static void __exit tiot_module_exit(void)
{
    if (g_misc_dev_name) {
        misc_deregister(&g_misc_devp->misc);
    }
    if (g_misc_om_dev_name) {
        misc_deregister(&g_misc_om_devp->misc);
    }
    tiot_service_deinit();
    if (g_misc_dev_name) {
        kfree(g_misc_devp);
        g_misc_devp = NULL;
    }
    if (g_misc_om_dev_name) {
        kfree(g_misc_om_devp);
        g_misc_om_devp = NULL;
    }
}

module_exit(tiot_module_exit);
MODULE_LICENSE("GPL v2");
