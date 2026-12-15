#include "nds03.h"

int enable_debug = 0;
extern struct nds03_context *nds03_context_obj;

static inline NDS03_Platform_t *to_nds03_platform(struct nds03_context *ctx)
{
    return &ctx->g_nds03_device.platform;
}
static inline NDS03_Dev_t * to_nds03_dev(struct nds03_context *ctx)
{
    return &ctx->g_nds03_device;
}

int nds03_interrupt_config(NDS03_Dev_t *pNxDevice, uint8_t is_open)
{
    int8_t retval = 0;
    if (is_open) {
        retval |= NDS03_SetGpio1Config(pNxDevice, NDS03_GPIO1_NEW_MEASURE_READY, NDS03_GPIO1_POLARITY_LOW);
        /* 连续模式开启测量 */
        retval |= NDS03_StartContinuousMeasurement(pNxDevice);
    } else {
        /* 连续模式关闭测量 */
        retval |= NDS03_StopContinuousMeasurement(pNxDevice);
        /* 关闭测距中断 */
        retval |= NDS03_SetGpio1Config(pNxDevice, NDS03_GPIO1_FUNCTIONALITY_OFF, NDS03_GPIO1_POLARITY_LOW);
    }
    return retval;
}

int nds03_sensor_init(struct nds03_context *ctx)
{
    NDS03_Dev_t *pNxDevice = to_nds03_dev(ctx);

    NDS03_Platform_t *pdev = to_nds03_platform(ctx);
    /* 函数指针结构体 */

    if (nds03_platform_init(pdev, ctx->client) != NDS03_ERROR_NONE) {
        NDS_LOGE(&ctx->client->dev, "platform init error\n");
        return -1;
    }
    /* 循环等待设备启动, 若模组或者IIC读写函数有问题则会报错 */
    if (NDS03_WaitDeviceBootUp(pNxDevice) != NDS03_ERROR_NONE) {
        NDS_LOGE(&ctx->client->dev, "WaitDeviceBootUp error");
        return -1;
    }

    /* 初始化模组设备 */
    if (NDS03_InitDevice(pNxDevice) != NDS03_ERROR_NONE) {
        NDS_LOGE(&ctx->client->dev, "InitDevice error");
        return -2;
    }
    /* 单帧时间 100ms */
    if (NDS03_SetFrameTime(pNxDevice, 100000) != NDS03_ERROR_NONE) {
        NDS_LOGE(&ctx->client->dev, "SetFrameTime error");
        return -2;
    }
    if (atomic_read(&ctx->meas_mode) == 0) {
        nds03_interrupt_config(pNxDevice, 1);
    } else {
        nds03_interrupt_config(pNxDevice, 0);
    }

    return 0;
}


int32_t nds03_make_measure(struct nds03_context * ctx)
{
    int32_t ret = 0;
    NDS03_Dev_t *pNxDevice = &ctx->g_nds03_device;

    mutex_lock(&ctx->work_mutex);
    /* 获取测量数据 */
    if (atomic_read(&ctx->meas_mode))
        NDS03_GetSingleRangingData(pNxDevice);
    else
        NDS03_GetInterruptRangingData(pNxDevice);
    mutex_unlock(&ctx->work_mutex);
    return ret;
}

static int __ctrl_tof_start(struct nds03_context * ctx)
{
    schedule_delayed_work(&ctx->dwork, msecs_to_jiffies(atomic_read(&ctx->poll_delay_ms)));
    atomic_set(&ctx->is_meas, 1);
    return 0;
}

static int __ctrl_tof_stop(struct nds03_context * ctx)
{
    atomic_set(&ctx->is_meas, 0);
    return 0;
}

static int __ctrl_tof_reset(struct nds03_context * ctx)
{
    int ret = 0;

    __ctrl_tof_stop(ctx);
    mutex_lock(&ctx->work_mutex);
    ret = nds03_sensor_init(ctx);
    if (ret != 0) {
        NDS_LOGE(&ctx->client->dev, "init failed\n");
    }
    mutex_unlock(&ctx->work_mutex);
    return ret;
}

static int32_t tof_offset_calib(struct nds03_context *ctx, uint16_t calib_dist)
{
    int32_t i, ret = -1, cnt = 20;
    int32_t depth_sum, depth_aver, depth;
    NDS03_Dev_t *pNxDevice = to_nds03_dev(ctx);

    /* 将设备处于500mm处，停止测量 */
    atomic_set(&ctx->is_meas, 0);
    cancel_delayed_work(&ctx->dwork);
    msleep(300);//wait for work stop

    /* 串扰标定 */
    ctx->calib_result = NDS03_XtalkCalibration(pNxDevice);
    if (ctx->calib_result != NDS03_ERROR_NONE) {
        NDS_LOGE(&ctx->client->dev, "Xtalk calib error: %d", ctx->calib_result);
        ret= -1;
        goto tof_offset_calib_out;
    }
    /* Offset标定 */
    ctx->calib_result = NDS03_OffsetCalibrationAtDepth(pNxDevice, calib_dist);
    if (ctx->calib_result != NDS03_ERROR_NONE) {
        NDS_LOGE(&ctx->client->dev, "Offset calib error: %d", ctx->calib_result);
        ret = -2;
        goto tof_offset_calib_out;
    }
    msleep(100);

    /* 获取平均值 */
    NDS03_GetSingleRangingData(pNxDevice);
    NDS03_GetSingleRangingData(pNxDevice);

    depth_sum = 0;
    for (i = 0; i < cnt; i++) {
        if (NDS03_GetSingleRangingData(pNxDevice) != NDS03_ERROR_NONE) {
            NDS_LOGE(&ctx->client->dev, "GetSingleRangingData calib error");
            ret = -3;
            goto tof_offset_calib_out;
        }
        depth = (int32_t)(uint32_t)pNxDevice->ranging_data[0].depth;
        depth_sum = depth_sum + depth;
        NDS_LOGD(&ctx->client->dev, "calibration depth[%d] = %d", i, depth);
    }
    depth_aver = depth_sum / cnt;
    if (depth_aver < 540 || depth_aver > 660) {
        ctx->calib_result = NDS03_ERROR_RANGING;
        NDS_LOGE(&ctx->client->dev, "calibration fail!, depth_aver = %d", depth_aver);
        ret = -4;
        goto tof_offset_calib_out;
    }
    NDS_LOGD(&ctx->client->dev, "calib_result = %d", ctx->calib_result);
    ret = 0;

tof_offset_calib_out:
    atomic_set(&ctx->is_meas, 1);
    schedule_delayed_work(&ctx->dwork,
            msecs_to_jiffies(atomic_read(&ctx->poll_delay_ms)));
    NDS_LOGE(&ctx->client->dev, "calib func ret = %d", ret);
    return ret;
}

static void report_meas_event(struct nds03_context * ctx)
{
    int retval = 0;
    int depth_mm;

    NDS03_Dev_t *pNxDevice = to_nds03_dev(ctx);
    retval = nds03_make_measure(ctx);
    depth_mm = (int)pNxDevice->ranging_data[0].depth;
    input_report_abs(ctx->idev, ABS_HAT1X, depth_mm);
    input_report_abs(ctx->idev, ABS_HAT1Y, (int)pNxDevice->ranging_data[0].confi);
    input_report_abs(ctx->idev, ABS_HAT2Y, (int)pNxDevice->ranging_data[0].count);
    input_report_abs(ctx->idev, ABS_BRAKE, 0);
    input_sync(ctx->idev);

    if (enable_debug) {
        NDS_LOGD(&ctx->client->dev,
            "depth=%dmm, confi=%d, count=%d",
            pNxDevice->ranging_data[0].depth,
            pNxDevice->ranging_data[0].confi,
            pNxDevice->ranging_data[0].count);
    }
}

static irqreturn_t tof_irq_handler_i2c(int vec, void *info)
{
    struct nds03_context *ctx = (struct nds03_context *)info;
    bool is_meas = atomic_read(&ctx->is_meas);

    if (ctx->irq == vec && is_meas) {
        schedule_work(&ctx->irq_work);
    } else {
    }
    return IRQ_HANDLED;
}

static void nds03_work_handler(struct work_struct *work)
{
    struct nds03_context *ctx = container_of(work, struct nds03_context, dwork.work);

    if (atomic_read(&ctx->meas_mode) && atomic_read(&ctx->is_meas)) {
        schedule_delayed_work(&ctx->dwork,
            msecs_to_jiffies(atomic_read(&ctx->poll_delay_ms)));
        report_meas_event(ctx);
    }
}

static void nds03_measure_irq_work(struct work_struct *work)
{
    struct nds03_context *ctx = container_of(work, struct nds03_context, irq_work);

    report_meas_event(ctx);
}

static ssize_t nds03_enable_show(struct device *dev,
        struct device_attribute *attr, char *buf)
{
    int ret = 1;

    return snprintf(buf, PAGE_SIZE, "%d\n", ret);
}

static ssize_t nds03_enable_store(struct device *dev,
        struct device_attribute *attr,const char *buf, size_t size)
{
    int handle = 0, enabled = 0;
    struct nds03_context *ctx = dev_get_drvdata(dev);
    NDS03_Dev_t *pNxDevice = to_nds03_dev(ctx);

    if (sscanf(buf, "%d %d\n", &handle, &enabled) != 2) {
        NDS_LOGE(&ctx->client->dev, "invalid value");
        return -EINVAL;
    }

    if (enabled == 1) {
        NDS03_Wakeup(pNxDevice);
        mdelay(10);
        if (nds03_sensor_init(ctx) == 0) {
            atomic_set(&ctx->is_meas, 1);
            schedule_delayed_work(&ctx->dwork, msecs_to_jiffies(atomic_read(&ctx->poll_delay_ms)));
            NDS_LOGD(&ctx->client->dev, "enable measure");
        }
    } else if (enabled == 0) {
        cancel_delayed_work(&ctx->dwork);
        atomic_set(&ctx->is_meas, 0);
        NDS03_Sleep(pNxDevice);
        NDS_LOGD(&ctx->client->dev, "disable measure");
    } else {
        NDS_LOGE(&ctx->client->dev, "unknow value");
    }
    return 1;
}

static DEVICE_ATTR(enable, 0664, nds03_enable_show, nds03_enable_store);

static ssize_t nds03_batch_show(struct device *dev,
        struct device_attribute *attr, char *buf)
{
    int len = 0;

    len += scnprintf(buf + len, PAGE_SIZE - len, "1\n");
    return len;
}

static ssize_t nds03_batch_store(struct device *dev,
        struct device_attribute *attr, const char *buf, size_t size)
{
    int para1 = 0, para2;

    sscanf(buf, "%d %d\n", &para1, &para2);
    para1 = para2;
    para2 = para1;
    return size;
}

static DEVICE_ATTR(batch, 0664, nds03_batch_show, nds03_batch_store);

static ssize_t nds03_show_is_meas(struct device *dev,
    struct device_attribute *attr, char *buf)
{
    struct nds03_context *ctx = dev_get_drvdata(dev);

    return snprintf(buf, 10, "%d\n", atomic_read(&ctx->is_meas));
}

static ssize_t nds03_store_is_meas(struct device *dev,
                struct device_attribute *attr, const char *buf,size_t count)
{
    struct nds03_context *ctx = dev_get_drvdata(dev);
    int ret = count;

    switch (buf[0]) {
    case '0':
        __ctrl_tof_stop(ctx);
        break;
    case '1':
        __ctrl_tof_start(ctx);
        break;
    default:
        NDS_LOGE(&ctx->client->dev, "Invalid value");
        ret = -EINVAL;
        break;
    }
    return ret ;
}


static DEVICE_ATTR(is_meas, 0660, nds03_show_is_meas, nds03_store_is_meas);

static ssize_t nds03_show_poll_delay_ms(struct device *dev,
    struct device_attribute *attr, char *buf)
{
    uint32_t poll_ms;
    struct nds03_context *ctx = dev_get_drvdata(dev);

    poll_ms = atomic_read(&ctx->poll_delay_ms);
    return snprintf(buf, 10, "%d\n", poll_ms);
}

static ssize_t nds03_store_poll_delay_ms(struct device *dev,
                struct device_attribute *attr, const char *buf,size_t count)
{
    struct nds03_context *ctx = dev_get_drvdata(dev);
    int ret;
    unsigned long delay_ms;

    ret = kstrtoul(buf, 10, &delay_ms);
    if (ret < 0) {
        NDS_LOGE(&ctx->client->dev, "Invalid input ctx");
        goto store_err;
    }
    atomic_set(&ctx->poll_delay_ms, delay_ms);
    NDS_LOGD(&ctx->client->dev, "Poll delay %d ms", delay_ms);
store_err:
    return ret < 0 ?-EINVAL:count;
}

static DEVICE_ATTR(meas_delay_ms, 0660, nds03_show_poll_delay_ms, nds03_store_poll_delay_ms);

static ssize_t nds03_show_meas_mode(struct device *dev,
    struct device_attribute *attr, char *buf)
{
    struct nds03_context *ctx = dev_get_drvdata(dev);

    return snprintf(buf, 10, "%d\n",atomic_read(&ctx->meas_mode));
}

static ssize_t nds03_store_meas_mode(struct device *dev,
                struct device_attribute *attr, const char *buf,size_t count)
{
    struct nds03_context *ctx = dev_get_drvdata(dev);
    NDS03_Dev_t *pNxDevice = to_nds03_dev(ctx);
    int ret = count;

    mutex_lock(&ctx->work_mutex);
    switch (buf[0]) {
    case '0':
        if (ctx->irq < 0){
            NDS_LOGE(&ctx->client->dev, "No support Interrupt");
            ret = -EINVAL;
        } else {
            atomic_set(&ctx->meas_mode, 0);
            nds03_interrupt_config(pNxDevice, 1);
            NDS_LOGD(&ctx->client->dev, "Enter Interrupt Mode");
        }
        break;
    case '1':
        atomic_set(&ctx->meas_mode, 1);
        nds03_interrupt_config(pNxDevice, 0);
        NDS_LOGD(&ctx->client->dev, "Enter Poll Mode");
        break;
    default:
        NDS_LOGE(&ctx->client->dev, "Invalid value");
        ret = -EINVAL;
        break;
    }
    mutex_unlock(&ctx->work_mutex);
    return ret ;
}
static DEVICE_ATTR(meas_mode, 0660, nds03_show_meas_mode, nds03_store_meas_mode);

static ssize_t nds03_store_tof_reset(struct device *dev,
                struct device_attribute *attr, const char *buf,size_t count)
{
    struct nds03_context *ctx = dev_get_drvdata(dev);
    int ret = -1;

    if (buf[0] == '1') {
        ret = __ctrl_tof_reset(ctx);
    }
    return ret < 0 ? ret : count;
}
static DEVICE_ATTR(tof_reset, 0660, NULL, nds03_store_tof_reset);

static ssize_t nds03_show_tof_calib(struct device *dev,
    struct device_attribute *attr, char *buf)
{
    struct nds03_context *ctx = dev_get_drvdata(dev);

    return snprintf(buf, 10, "%d\n",ctx->calib_result);
}

static ssize_t nds03_store_tof_calib(struct device *dev,
                struct device_attribute *attr, const char *buf,size_t count)
{
    struct nds03_context *ctx = dev_get_drvdata(dev);
    int ret;
    unsigned long calib_dis;

    mutex_lock(&ctx->work_mutex);
    ret = kstrtoul(buf, 10, &calib_dis);
    if (ret < 0) {
        NDS_LOGE(&ctx->client->dev, "calib Invalid input ctx");
        ret = -EPERM;
        goto store_err;
    }
    NDS_LOGD(&ctx->client->dev, "offset calib distance: %d mm", calib_dis);
    ret = tof_offset_calib(ctx, calib_dis);
    if (nds03_sensor_init(ctx)!= 0) {
        NDS_LOGE(&ctx->client->dev, "init for calib failed");
    }
store_err:
    mutex_unlock(&ctx->work_mutex);
    return ret < 0 ? ret : count;
}

static DEVICE_ATTR(tof_calib, 0660, nds03_show_tof_calib, nds03_store_tof_calib);

static ssize_t nds03_show_enable_debug(struct device *dev,
    struct device_attribute *attr, char *buf)
{
    return snprintf(buf, 10, "%d\n",enable_debug);
}

static ssize_t nds03_store_enable_debug(struct device *dev,
                struct device_attribute *attr, const char *buf,size_t count)
{
    struct nds03_context *ctx = dev_get_drvdata(dev);
    int32_t ret = -1;

    mutex_lock(&ctx->work_mutex);
    switch (buf[0]) {
    case '0':
        enable_debug = 0;
        NDS_LOGD(&ctx->client->dev, "close debug");
        break;
    case '1':
        enable_debug = 1;
        NDS_LOGD(&ctx->client->dev, "open debug");
        break;
    default:
        NDS_LOGE(&ctx->client->dev, "Invalid value");
        ret = -EINVAL;
        break;
    }
    mutex_unlock(&ctx->work_mutex);
    return ret < 0 ? ret : count;
}

static DEVICE_ATTR(enable_debug, 0660, nds03_show_enable_debug, nds03_store_enable_debug);

static ssize_t nds03_show_xtalk(struct device *dev,
    struct device_attribute *attr, char *buf)
{
    uint16_t xtalk_value = 0;
    struct nds03_context *ctx = dev_get_drvdata(dev);
    NDS03_Dev_t *pNxDevice = to_nds03_dev(ctx);

    NDS03_GetXTalkValue(pNxDevice, &xtalk_value);
    return snprintf(buf, 10, "%d\n",xtalk_value);
}

static DEVICE_ATTR(xtalk, 0660, nds03_show_xtalk, NULL);

static struct attribute *nds03_attributes[] = {
    &dev_attr_enable.attr,
    &dev_attr_batch.attr,
    &dev_attr_is_meas.attr,
    &dev_attr_meas_delay_ms.attr,
    &dev_attr_meas_mode.attr,
    &dev_attr_enable_debug.attr,
    &dev_attr_xtalk.attr,
    &dev_attr_tof_reset.attr,
    &dev_attr_tof_calib.attr,
    NULL
};

static const struct attribute_group nds03_sysfs_groups = {
    .attrs = nds03_attributes,
};

static void nds03_parse_device_tree(struct nds03_context *ctx)
{
    int32_t ret, mean_mode = -1;
    NDS03_Platform_t *pdev = to_nds03_platform(ctx);
    void *mean_mode_dt = NULL;

    /* get polling mode */
    mean_mode_dt = (void *)of_get_property(ctx->client->dev.of_node, "meas-mode", NULL);
    mean_mode = mean_mode_dt ? be32_to_cpup(mean_mode_dt) : 0;

    /* Initialize xshut gpio */
    pdev->xshut_gpio = devm_gpiod_get_optional(&ctx->client->dev, "xshut", GPIOD_OUT_HIGH);
    if (pdev->xshut_gpio == NULL) {
        ret = PTR_ERR(pdev->xshut_gpio);
        NDS_LOGE(&ctx->client->dev, "no xshut pin available, error = %d", ret);
    } else {
        NDS_LOGD(&ctx->client->dev, "get xshut pin success");
    }

    /* Initialize irq gpio*/
    atomic_set(&ctx->meas_mode, 1);//Default to polling mode
    ctx->irq = -1;

    if (mean_mode == 1) {
        pdev->intr_gpio = devm_gpiod_get_optional(&ctx->client->dev, "intr", GPIOD_OUT_LOW);
    } else {
        pdev->intr_gpio = devm_gpiod_get_optional(&ctx->client->dev, "intr", GPIOD_IN);
    }

    if (pdev->intr_gpio == NULL) {
        ret = PTR_ERR(pdev->intr_gpio);
        NDS_LOGE(&ctx->client->dev, "no intr pin available, error = %d", ret);
        return;
    }
    NDS_LOGD(&ctx->client->dev, "get intr pin struct success");

    ctx->irq = ctx->client->irq;
    NDS_LOGD(&ctx->client->dev, "do gpio to irq[%d]", ctx->irq);

    if ((ctx->irq) && (mean_mode != 1)) {
        unsigned long default_trigger = irqd_get_trigger_type(irq_get_irq_data(ctx->irq));
        ret = devm_request_threaded_irq(&ctx->client->dev,
                    ctx->irq, NULL,
                    tof_irq_handler_i2c,
                    default_trigger|IRQF_ONESHOT,
                    "nds03_interrupt",
                    (void *)ctx);
        if (ret) {
            NDS_LOGE(&ctx->client->dev, "fail to req threaded irq rc=%d", ret);
        } else {
            NDS_LOGD(&ctx->client->dev, "request irq success, irq mode is used ,irq num: %d , type: %lu", ctx->irq, default_trigger);
            atomic_set(&ctx->meas_mode, 0);  //Configure in interrupt mode
        }
    } else {
        NDS_LOGD(&ctx->client->dev, "no irq number specified, polling mode is used");
    }
}

static int nds03_idev_open(struct input_dev *input)
{
    return 0;
}

static void nds03_idev_close(struct input_dev *input)
{
}

int nds03_common_probe(struct nds03_context * ctx)
{
    int ret = 0;
    /* Initialize the input subsystem. */
    struct input_dev *input;
    void *poll_interval_dt = NULL;
    uint32_t delay_ms;
    NDS03_Dev_t *pNxDevice;

    /* Initialize mutex */
    mutex_init(&ctx->work_mutex);

    /* init work handler */
    INIT_DELAYED_WORK(&ctx->dwork, nds03_work_handler);

    INIT_WORK(&ctx->irq_work, nds03_measure_irq_work);

    atomic_set(&ctx->is_meas, 0);

    /* Parse the device tree for NDS03 sensor configuration. */
    nds03_parse_device_tree(ctx);

    /* get polling time */
    poll_interval_dt = (void *)of_get_property(ctx->client->dev.of_node,
                                    "nds03_poll_interval",
                                    NULL);
    delay_ms = poll_interval_dt ? be32_to_cpup(poll_interval_dt) : 0;

    NDS_LOGD(&ctx->client->dev, "poll delay ms:%d",delay_ms);
    atomic_set(&ctx->poll_delay_ms, delay_ms);

    /* Initialize nds03 sensor */
    ret = nds03_sensor_init(ctx);
    if (ret != 0 ) {
        NDS_LOGE(&ctx->client->dev, "Failed to init, error:%d", ret);
        goto exit_err;
    }
    NDS_LOGD(&ctx->client->dev, "init successfully");

    /* init input */
    input = input_allocate_device();
    if (input == NULL) {
        ret = -ENOMEM;
        NDS_LOGE(&ctx->client->dev, "%d input_allocate error:%d", ret);
        goto exit_err;
    }
    __set_bit(EV_ABS, input->evbit);
    input_set_abs_params(input, ABS_HAT1X, 0, 0xffffffff, 0, 0);
    input_set_abs_params(input, ABS_HAT1Y, 0, 0xffffffff, 0, 0);
    input_set_abs_params(input, ABS_HAT2X, 0, 0xffffffff, 0, 0);
    input_set_abs_params(input, ABS_BRAKE, 0, 0xffff, 0, 0);
    input_set_abs_params(input, ABS_DISTANCE, -1, 5000, 0, 0);
    input->name = ctx->client->name;
    input->id.bustype = BUS_I2C;
    input->open = nds03_idev_open;
    input->close = nds03_idev_close;
    ret = input_register_device(input);
    if (ret) {
        NDS_LOGE(&ctx->client->dev, "Failed to register input device error:%d", ret);
        ret = -ENOMEM;
        goto exit_err;
    }
    NDS_LOGD(&ctx->client->dev, "input register device successfully");
    input_set_drvdata(input, ctx);
    ctx->idev = input;
    ctx->fd_open_count = 0;

    /* create sysfs group */
    ret = sysfs_create_group(&(ctx->client->dev.kobj), &nds03_sysfs_groups);
    if (ret) {
        NDS_LOGE(&ctx->client->dev, "Failed to create sysfs group error:%d", ret);
        goto exit_free_input_dev;
    }
    NDS_LOGD(&ctx->client->dev, "create sysfs group successfully");
    ctx->remove_flag = false;
    NDS_LOGD(&ctx->client->dev, "register chardev successfully");
    NDS_LOGD(&ctx->client->dev, "registered successfully");
    NDS_LOGD(&ctx->client->dev, "driver version: %s", DRIVER_VERSION);

    atomic_set(&ctx->is_meas, 0);
    pNxDevice = to_nds03_dev(ctx);
    NDS03_Sleep(pNxDevice);

    return 0;

exit_free_input_dev:
    input_unregister_device(ctx->idev);

exit_err:
    return ret;
}

int nds03_common_remove(struct nds03_context * ctx)
{
    NDS_LOGD(&ctx->client->dev, "Enter %s", __func__);
    cancel_delayed_work(&ctx->dwork);
    ctx->remove_flag = true;
    if (ctx->idev){
        NDS_LOGD(&ctx->client->dev, "remove sysfs groups");
        sysfs_remove_group(&ctx->idev->dev.kobj, &nds03_sysfs_groups);
        NDS_LOGD(&ctx->client->dev, "unregister input dev");
        input_unregister_device(ctx->idev);
    }
    return 0;
}
