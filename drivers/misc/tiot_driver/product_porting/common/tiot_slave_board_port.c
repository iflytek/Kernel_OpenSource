/**
 * Copyright (c) @CompanyNameMagicTag 2024-2024. All rights reserved. \n
 *
 * Description:  \n
 * Author: @CompanyNameTag \n
 * History: \n
 * 2024-01-13, Create file. \n
 */

#include "tiot_slave_board_port.h"
#include "gpio.h"
#include "uart.h"
#include "pinctrl.h"
#include "soc_osal.h"
#include "slave_board_port_config.h"

int32_t tiot_slave_board_init(void *param)
{
    tiot_unused(param);
    return 0;
}

void tiot_slave_board_deinit(void *param)
{
    tiot_unused(param);
}

const tiot_slave_board_info *tiot_slave_board_get_info(void)
{
    return &g_slave_board_info;
}
