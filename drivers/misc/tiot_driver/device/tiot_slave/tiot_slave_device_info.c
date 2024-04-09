/**
 * Copyright (c) @CompanyNameMagicTag 2024-2024. All rights reserved. \n
 *
 * Description: tiot slave device info. \n
 * Author: @CompanyNameTag \n
 * History: \n
 * 2024-01-10, Create file. \n
 */

#include "tiot_slave_device_info.h"
#include "tiot_slave_board_port.h"
#include "tiot_pm_default.h"
#include "tiot_board_uart_port.h"
#include "tiot_board_log.h"
#include "tiot_controller.h"

static const tiot_pm_event_entry g_slave_pm_event_map[TIOT_PM_EVENT_MAX] = { 0 };

static int tiot_slave_rx_wait_func(const void *param)
{
    /* 通过UART上报数据，不需要拉高管脚来通知读取 */
    (void)param;
    return 0;
}

static int32_t tiot_slave_cmd_handle_stub(tiot_fw *fw, uint16_t ext_cmd, const uint8_t *cmd, uint16_t len)
{
    tiot_unused(fw);
    tiot_unused(ext_cmd);
    tiot_unused(cmd);
    tiot_unused(len);
    return 0;
}

static tiot_device_info g_tiot_slave_device_info = {
    .pm_event_map = (tiot_pm_event_entry *)g_slave_pm_event_map,
    .pm_event_map_size = sizeof(g_slave_pm_event_map) / sizeof(tiot_pm_event_entry),
    .exec_cbs = { NULL, NULL, tiot_slave_cmd_handle_stub },
    .fw_path = NULL,
    .xfer_info = { TIOT_XMIT_TYPE_UART, tiot_slave_rx_wait_func },
    .timings = { 0 }
};

const tiot_device_info *tiot_slave_device_get_info(void)
{
    return &g_tiot_slave_device_info;
}
