/**
 * Copyright (c) @CompanyNameMagicTag 2023-2023. All rights reserved. \n
 *
 * Description: BSXX service interface. \n
 * Author: @CompanyNameTag \n
 * History: \n
 * 2023-03-31, Create file. \n
 */
#include "bsxx_service.h"
#include "bsxx_device_info.h"
#include "bsxx_board_port.h"
#include "tiot_board_log.h"
#include "tiot_controller.h"
#include "tiot_packet.h"
#include "tiot_board_pin_port.h"
#include "tiot_board_uart_port.h"
#include "tiot_board_misc_port.h"
#include "tiot_board.h"
#include "tiot_service_interface.h"
#include <linux/kthread.h>

#ifndef CONFIG_BOARD_DYNAMIC_ALLOC
/* 加载 & 数据收发复用，不同时使用 */
/* 数据收发暂定5K用于缓存数据. */
/* 固件加载时 ~3K用于保存解析后命令, ~128字节用于加载回复接收. */
#define BSXX_FW_LOAD_REUSE_BUFF_START 0U
#define BSXX_FW_LOAD_RX_BUFF_START    BSXX_FW_LOAD_REUSE_BUFF_START
#define BSXX_FW_LOAD_RX_BUFF_SIZE     128U

#define BSXX_FW_LOAD_REUSE_BUFF_END   (BSXX_FW_LOAD_RX_BUFF_START + BSXX_FW_LOAD_RX_BUFF_SIZE)

#define BSXX_COMMON_BUFF_MAX    ((CONFIG_BSXX_PACKET_BUFF_MAX > BSXX_FW_LOAD_REUSE_BUFF_END) ? \
                                 CONFIG_BSXX_PACKET_BUFF_MAX : BSXX_FW_LOAD_REUSE_BUFF_END)
#endif

#define BSXX_PACKET_QUEUE_NODES    8

typedef enum {
    BSXX_RX_SUBSYS_0 = 0,
    BSXX_RX_SUBSYS_1 = 1,
    BSXX_RX_SUBSYS_MAX
} bsxx_rx_subsys_id;

static struct task_struct *test_kthread = NULL;
struct mutex open_lock;
static tiot_controller g_bsxx_controllers[CONFIG_BSXX_DEV_NUM] = { 0 };
/* 仅UART需要，使用SPI可优化. */
static tiot_packet_context g_bsxx_pkt_ctx[CONFIG_BSXX_DEV_NUM];
static tiot_packet g_bsxx_pkt_queue_nodes[CONFIG_BSXX_DEV_NUM][BSXX_PACKET_QUEUE_NODES];
static tiot_packet g_bsxx_oml_pkt_queue_nodes[CONFIG_BSXX_DEV_NUM][BSXX_PACKET_QUEUE_NODES];
static tiot_packet_queue g_bsxx_pkt_queues[CONFIG_BSXX_DEV_NUM][BSXX_RX_SUBSYS_MAX];
#ifndef CONFIG_BOARD_DYNAMIC_ALLOC
static uint8_t g_bsxx_common_buff_mem[CONFIG_BSXX_DEV_NUM][BSXX_COMMON_BUFF_MAX];
#endif

void bsxx_service_close_ext(uint8_t dev_id);

static uint16_t bsxx_packet_manager_match_func(uint32_t subsys_code)
{
    if ((subsys_code == GNSS_FIRST_MSG) || (subsys_code == GNSS_COMMON_MSG) || (subsys_code == GNSS_LAST_MSG)) {
        return BSXX_RX_SUBSYS_0;
    }
    if (subsys_code == OML_MSG) {
        return BSXX_RX_SUBSYS_1;
    }
    return BSXX_RX_SUBSYS_MAX;
}

static void bsxx_device_wakeup_host_cb(uint32_t pin)
{
    tiot_controller *cur_ctrl;
    (void)tiot_board_pin_enable_int(pin, TIOT_PIN_INT_DISABLE);
    cur_ctrl = tiot_find_controller_by_pin(g_bsxx_controllers, CONFIG_BSXX_DEV_NUM,
                                           pin, BSXX_PIN_DEVICE_WAKEUP_HOST);
    if (cur_ctrl != NULL) {
        tiot_pm_set_event(&cur_ctrl->pm, TIOT_PM_EVENT_WAKEUP_ACK);
    }
    (void)tiot_board_pin_enable_int(pin, TIOT_PIN_INT_ENABLE);
}

static inline int32_t bsxx_send_host_need_wakeup(tiot_controller *ctrl)
{
    int32_t ret;
    const uint8_t host_need_wakeup_cmd = 0x30;
    const tiot_xfer_tx_param param = { SUBSYS_SYS };
    ret = tiot_xfer_send(&ctrl->transfer, &host_need_wakeup_cmd, sizeof(uint8_t), &param);
    if (ret != sizeof(uint8_t)) {
        tiot_print_err("[TIOT]set host need wakeup cmd fail.\r\n");
        return -1;
    }
    return 0;
}

static int32_t bsxx_service_packet_init(tiot_controller *ctrl, uint8_t dev_id)
{
    int32_t ret;
#ifndef CONFIG_BOARD_DYNAMIC_ALLOC
    tiot_packet_buffer pkt_buff = { g_bsxx_common_buff_mem[dev_id], CONFIG_BSXX_PACKET_BUFF_MAX, 0 };
#endif
    tiot_packet_context_param param = {
        .flags = 0,
        .rx_manager_info = { g_bsxx_pkt_queues[dev_id], BSXX_RX_SUBSYS_MAX, bsxx_packet_manager_match_func },
        .buff = NULL
    };
#ifndef CONFIG_BOARD_DYNAMIC_ALLOC
    param.buff = &pkt_buff;
#endif
    g_bsxx_pkt_queues[dev_id][BSXX_RX_SUBSYS_0].queue_nodes = g_bsxx_pkt_queue_nodes[dev_id];
    g_bsxx_pkt_queues[dev_id][BSXX_RX_SUBSYS_0].queue_size = BSXX_PACKET_QUEUE_NODES;
    g_bsxx_pkt_queues[dev_id][BSXX_RX_SUBSYS_1].queue_nodes = g_bsxx_oml_pkt_queue_nodes[dev_id];
    g_bsxx_pkt_queues[dev_id][BSXX_RX_SUBSYS_1].queue_size = BSXX_PACKET_QUEUE_NODES;
    tiot_packet_context *pkt_ctx = &g_bsxx_pkt_ctx[dev_id];
    ret = tiot_packet_init(pkt_ctx, &ctrl->transfer, &param);
    if (ret != 0) {
        tiot_print_err("[TIOT]packet init fail.\r\n");
    }
    return ret;
}

static int32_t bsxx_service_install_packet(tiot_controller *ctrl, uint8_t dev_id)
{
    tiot_xfer_packet_ops bsxx_packet_ops = {
        .read_out = tiot_packet_read_out,
        .rx_data_store = tiot_packet_rx_data_store,
        .tx_push = tiot_packet_tx_push,
    };
    const tiot_device_timings *timings = &ctrl->dev_info->timings;
    /* 收发模块注册包格式 */
    if (tiot_xfer_install_packet(&ctrl->transfer, (tiot_xfer_packet_ops *)&bsxx_packet_ops,
                                 (uintptr_t)&g_bsxx_pkt_ctx[dev_id]) != 0) {
        tiot_print_err("[TIOT]packet install fail.\r\n");
        return -1;
    }
    /* 必须等待device UART初始化后才能接收消息, 待确认时间. */
    osal_msleep(timings->init_time_ms);
    return 0;
}

static inline int32_t bsxx_service_custom_msg_send(tiot_controller *ctrl, uint32_t dev_wkup_host_pin)
{
    /* 通过管脚有无判断host是否需要唤醒 */
    if (dev_wkup_host_pin == TIOT_PIN_NONE) {
        return 0;
    }
    if (bsxx_send_host_need_wakeup(ctrl) != 0) {
        return -1;
    }
    /* 暂不支持切换波特率 */
    return 0;
}

static inline void bsxx_enable_device_wakeup_host_int(uint32_t dev_wkup_host_pin)
{
    if (dev_wkup_host_pin != TIOT_PIN_NONE) {
        (void)tiot_board_pin_register_int_callback(dev_wkup_host_pin, bsxx_device_wakeup_host_cb);
        (void)tiot_board_pin_enable_int(dev_wkup_host_pin, TIOT_PIN_INT_ENABLE);
    }
}

static inline int32_t bsxx_get_dev_id(tiot_controller *ctrl, uint8_t *dev_id)
{
    uint8_t i;
    for (i = 0; i < CONFIG_BSXX_DEV_NUM; i++) {
        if (ctrl == &g_bsxx_controllers[i]) {
            *dev_id = i;
            return 0;
        }
    }
    tiot_print_err("[TIoT]invalid device\n");
    return -1;
}

static inline void bsxx_set_open_param(tiot_xfer_open_param *xfer_open_param, tiot_service_open_param *param)
{
    if (param == NULL) {
        return;
    }
    xfer_open_param->rx_cbk_param.buff = param->buff;
    xfer_open_param->rx_cbk_param.buff_len = param->buff_len;
    xfer_open_param->rx_cbk_param.rx_callback = param->rx_callback;
}

static int kthread_firmware_load_func(void *data)
{
    int ret = -1;
    uint8_t dev_id;
    uint32_t dev_wkup_host_pin;
    tiot_controller *ctrl = (tiot_controller *)data;

    if (bsxx_get_dev_id(ctrl, &dev_id) != 0) {
        ctrl->if_downloading = false;
        mutex_unlock(&open_lock);
        return -1;
    }

    /* 使能中断 */
    dev_wkup_host_pin = ctrl->pm.pm_info[TIOT_PIN_DEVICE_WAKEUP_HOST];
    bsxx_enable_device_wakeup_host_int(dev_wkup_host_pin);
    /* 上电 */
    if (tiot_pm_set_event(&ctrl->pm, TIOT_PM_EVENT_POWERON) != 0) {
        /* 上电失败 */
        tiot_print_err("[TIoT]Power on fail\n");
        goto kthread_power_on_fail;
    }

    /* 加载固件 */
    ret = tiot_firmware_load(&ctrl->firmware);
    if (ret != 0) {
        tiot_print_err("[TIoT]Firmware load fail\n");
        goto kthread_fw_load_fail;
    }

    ret = bsxx_service_packet_init(ctrl, dev_id);
    if (ret != 0) {
        goto kthread_fw_load_fail;
    }

    ret = bsxx_service_install_packet(ctrl, dev_id);
    if (ret != 0) {
        goto kthread_pkt_install_fail;
    }
    ret = bsxx_service_custom_msg_send(ctrl, dev_wkup_host_pin);
    if (ret != 0) {
        goto kthread_pkt_install_fail;
    }

    /* 打开OK */
    tiot_print_suc("[TIoT]success...\n");
    ctrl->if_downloading = false;
    mutex_unlock(&open_lock);
    return 0;
kthread_pkt_install_fail:
    tiot_packet_deinit(&g_bsxx_pkt_ctx[dev_id]);
kthread_fw_load_fail:
    (void)tiot_pm_set_event(&ctrl->pm, TIOT_PM_EVENT_POWEROFF);
kthread_power_on_fail:
    (void)tiot_board_pin_enable_int(dev_wkup_host_pin, TIOT_PIN_INT_DISABLE);
    tiot_xfer_close(&ctrl->transfer);
    ctrl->if_downloading = false;
    mutex_unlock(&open_lock);
    return ret;
}

static int32_t bsxx_service_open(tiot_controller *ctrl, void *param)
{
    tiot_xfer_open_param xfer_open_param = { 0 };

    bsxx_set_open_param(&xfer_open_param, param);
    /* 传输启动 */
    if (tiot_xfer_open(&ctrl->transfer, &xfer_open_param) != 0) {
        /* 通信接口打开失败 */
        goto xfer_open_fail;
    }

    mutex_lock(&open_lock);
    ctrl->if_downloading = true;
    test_kthread = kthread_run(kthread_firmware_load_func, (void *)ctrl, "kthread-tiot");  //创建线程kthread-tiot，并且运行
    if (!test_kthread) {
        ctrl->if_downloading = false;
        mutex_unlock(&open_lock);
        tiot_print_err("[TIoT]kthread_run fail");
        goto xfer_open_fail;
    }

    /* 打开OK */
    tiot_print_suc("[TIoT]Controller open succ.\n");
    return 0;

xfer_open_fail:
    return -1;
}

static void bsxx_service_close(tiot_controller *ctrl)
{
    uint8_t dev_id;
    if (bsxx_get_dev_id(ctrl, &dev_id) != 0) {
        return;
    }
    (void)tiot_pm_set_event(&ctrl->pm, TIOT_PM_EVENT_POWEROFF);
    tiot_xfer_close(&ctrl->transfer);
    tiot_xfer_uninstall_packet(&ctrl->transfer);
    tiot_packet_deinit(&g_bsxx_pkt_ctx[dev_id]);
}

static int32_t bsxx_service_write(tiot_controller *ctrl, const uint8_t *data,
                                  uint32_t len, const tiot_xfer_tx_param *param)
{
    tiot_unused(param);
    uint8_t dev_id;
    const tiot_xfer_tx_param tx_param = { SUBSYS_GNSS };

    if (true == ctrl->if_downloading) {
        mutex_lock(&open_lock);
        mutex_unlock(&open_lock);
    }

    if (bsxx_get_dev_id(ctrl, &dev_id) != 0) {
        return -1;
    }
    tiot_pm *pm = &ctrl->pm;
    (void)tiot_pm_set_event(pm, TIOT_PM_EVENT_WORK_VOTE_UP);
    /* 尝试唤醒device */
    int32_t ret = tiot_pm_set_event(pm, TIOT_PM_EVENT_WAKEUP);
    if (ret != 0) {
        tiot_print_err("[TIoT]wake up error\n");
        goto vote_down;
    }
    ret = tiot_xfer_send(&ctrl->transfer, data, len, &tx_param);
vote_down:
    (void)tiot_pm_set_event(pm, TIOT_PM_EVENT_WORK_VOTE_DOWN);
    return ret;
}

static int32_t bsxx_service_read(tiot_controller *ctrl, uint8_t *buff, uint32_t buff_len,
                                 const tiot_xfer_rx_param *param)
{
    uint8_t dev_id;

    if (true == ctrl->if_downloading) {
        mutex_lock(&open_lock);
        mutex_unlock(&open_lock);
    }

    if (bsxx_get_dev_id(ctrl, &dev_id) != 0) {
        return -1;
    }
    return tiot_xfer_recv(&ctrl->transfer, buff, buff_len, param);
}

int32_t bsxx_service_init(void)
{
    uint8_t i;
    int32_t ret;
    tiot_board_info per_board_info;
    tiot_controller_info ctrl_info;
    const bsxx_board_info *board_info;
    for (i = 0; i < CONFIG_BSXX_DEV_NUM; i++) {
        if (bsxx_board_init(&i) != 0) {
            tiot_print_err("[TIoT]board init fail\n");
            return -1;
        }
    }
    board_info = bsxx_board_get_info();
    if (board_info == NULL) {
        tiot_print_err("[TIoT]no board info.\n");
        goto deinit;
    }
    for (i = 0; i < CONFIG_BSXX_DEV_NUM; i++) {
        per_board_info.fw_info.cfg_path = board_info->cfg_path;
        per_board_info.hw_info.xmit_id = board_info->hw_infos[i].xmit_id;
        per_board_info.hw_info.pm_info = board_info->hw_infos[i].pm_info;
        ctrl_info.board_info = &per_board_info;
        ctrl_info.dev_info = bsxx_device_get_info();
        ret = tiot_controller_init(&g_bsxx_controllers[i], &ctrl_info);
        if (ret != 0) {
            tiot_print_err("[TIoT]controller init fail\n");
            goto deinit;
        }
        g_bsxx_controllers[i].if_downloading = false;
    }
    for (i = 0; i < CONFIG_BSXX_DEV_NUM; i++) {
        g_bsxx_controllers[i].ops.open = bsxx_service_open;
        g_bsxx_controllers[i].ops.close = bsxx_service_close;
        g_bsxx_controllers[i].ops.write = bsxx_service_write;
        g_bsxx_controllers[i].ops.read = bsxx_service_read;
    }
    mutex_init(&open_lock);
    return 0;
deinit:
    bsxx_service_deinit();
    return -1;
}

void bsxx_service_deinit(void)
{
    uint8_t i;
    for (i = 0; i < CONFIG_BSXX_DEV_NUM; i++) {
        tiot_controller_deinit(&g_bsxx_controllers[i]);
    }
    for (i = 0; i < CONFIG_BSXX_DEV_NUM; i++) {
        bsxx_board_deinit(&i);
    }
    mutex_destroy(&open_lock);
}

uintptr_t bsxx_service_get_ctrl(uint8_t dev_id)
{
    return (uintptr_t)&g_bsxx_controllers[dev_id];
}
