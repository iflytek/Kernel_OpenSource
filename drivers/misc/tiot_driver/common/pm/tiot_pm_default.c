/**
 * Copyright (c) @CompanyNameMagicTag 2023-2023. All rights reserved. \n
 *
 * Description: TIoT pm default. \n
 * Author: @CompanyNameTag \n
 * History: \n
 * 2023-06-09, Create file. \n
 */

#include "tiot_pm_default.h"
#include "tiot_board_pin_port.h"
#include "tiot_board_log.h"
#include "tiot_controller.h"
#include "tiot_board.h"

#ifdef CONFIG_PM_WAKEUP_BY_UART
#include "tiot_board_uart_port.h"
#endif

tiot_pm_retcode tiot_pm_default_power_off(tiot_pm *pm)
{
    if (tiot_board_pin_set_level(pm->pm_info[TIOT_PIN_POWER_CTRL], TIOT_PIN_LEVEL_LOW) != 0) {
        return TIOT_PM_EVTRET_FAIL;
    }
    return TIOT_PM_EVTRET_NEXT_STATE;
}

tiot_pm_retcode tiot_pm_default_power_on(tiot_pm *pm)
{
    tiot_controller *ctrl = tiot_container_of(pm, tiot_controller, pm);
    const tiot_device_timings *timings = &ctrl->dev_info->timings;
    uint32_t power_ctrl_pin = pm->pm_info[TIOT_PIN_POWER_CTRL];
    int32_t ret = 0;
    do {
        ret = tiot_board_pin_set_level(power_ctrl_pin, TIOT_PIN_LEVEL_LOW);
        if (ret != 0) {
            tiot_print_err("[TIoT][pm]set pwr pin level low fail.\n");
            break;
        }
        osal_msleep(timings->power_on_wait_ms);
        ret = tiot_board_pin_set_level(power_ctrl_pin, TIOT_PIN_LEVEL_HIGH);
        if (ret != 0) {
            tiot_print_err("[TIoT][pm]set pwr pin level high fail.\n");
            break;
        }
        osal_msleep(timings->boot_time_ms);
    } while (0);

    if (ret != 0) {
        return TIOT_PM_EVTRET_FAIL;
    }
    return TIOT_PM_EVTRET_NEXT_STATE;
}

#ifdef CONFIG_PM_WAKEUP_BY_UART
tiot_pm_retcode tiot_pm_default_wakeup_device_by_uart(tiot_pm *pm)
{
    tiot_controller *ctrl = tiot_container_of(pm, tiot_controller, pm);
    const tiot_device_timings *timings = &ctrl->dev_info->timings;
    int32_t ret;

    const uint32_t wakeup_baudrate = 115200;    /* UART唤醒时设为115200波特率. */
    const uint8_t wakeup_cmd = 0x00;
    tiot_xfer_manager *xfer = &ctrl->transfer;

    tiot_uart_config old_config = { 0 };
    tiot_uart_config wakeup_config = { wakeup_baudrate,
        { .data_bits = TIOT_UART_ATTR_DATABIT_8, .parity = TIOT_UART_ATTR_PARITY_NONE,
          .stop_bits = TIOT_UART_ATTR_STOPBIT_1, .flow_ctrl = TIOT_UART_ATTR_FLOW_CTRL_DISABLE } };
    (void)tiot_xfer_get_config(xfer, &old_config);
    (void)tiot_xfer_set_config(xfer, &wakeup_config);
    ret = xfer->xmit_ops->write(&xfer->xmit, &wakeup_cmd, sizeof(uint8_t));
    (void)tiot_xfer_set_config(xfer, &old_config);
    if (ret != sizeof(uint8_t)) {
        return TIOT_PM_EVTRET_FAIL;
    }
    /* 等待唤醒 */
    osal_msleep(timings->wakeup_wait_ms);
    return TIOT_PM_EVTRET_NEXT_STATE;
}
#endif

tiot_pm_retcode tiot_pm_default_wakeup_device_by_gpio(tiot_pm *pm)
{
    int32_t ret;
    tiot_controller *ctrl = tiot_container_of(pm, tiot_controller, pm);
    const tiot_device_timings *timings = &ctrl->dev_info->timings;
    uint32_t wakeup_device_pin = pm->pm_info[TIOT_PIN_HOST_WAKEUP_DEVICE];

    if (wakeup_device_pin == TIOT_PIN_NONE) {
        tiot_print_err("[TIoT][pm]wakeup pin not set.\n");
        return TIOT_PM_EVTRET_FAIL;
    }

    do {
        ret = tiot_board_pin_set_level(wakeup_device_pin, TIOT_PIN_LEVEL_LOW);
        if (ret != 0) {
            tiot_print_err("[TIoT][pm]set wakeup pin level low fail.\n");
            break;
        }
        osal_msleep(timings->wakeup_pulse_ms);
        ret = tiot_board_pin_set_level(wakeup_device_pin, TIOT_PIN_LEVEL_HIGH);
        if (ret != 0) {
            tiot_print_err("[TIoT][pm]set wakeup pin level high fail.\n");
            break;
        }
        osal_msleep(timings->wakeup_pulse_ms);
        ret = tiot_board_pin_set_level(wakeup_device_pin, TIOT_PIN_LEVEL_LOW);
        if (ret != 0) {
            tiot_print_err("[TIoT][pm]set wakeup pin level low fail.\n");
            break;
        }
        /* 等待唤醒 */
        osal_msleep(timings->wakeup_wait_ms);
    } while (0);

    if (ret != 0) {
        return TIOT_PM_EVTRET_FAIL;
    }
    return TIOT_PM_EVTRET_NEXT_STATE;
}

#ifdef CONFIG_PM_MANAGE_LOWPOWER
tiot_pm_retcode tiot_pm_default_request_sleep_handle(tiot_pm *pm)
{
    const uint8_t allow_sleep_command[] = { 0x7e, 0x00, 0x06, 0x00, 0x0e, 0x7e };
    if (pm->work_vote == 1) {
        return TIOT_PM_EVTRET_KEEP_STATE;
    }
    tiot_controller *ctrl = tiot_container_of(pm, tiot_controller, pm);
    tiot_xfer_manager *xfer = &ctrl->transfer;
    int32_t ret = xfer->xmit_ops->write(&xfer->xmit, allow_sleep_command, sizeof(allow_sleep_command));
    if (ret != sizeof(allow_sleep_command)) {
        return TIOT_PM_EVTRET_FAIL;
    }
    return TIOT_PM_EVTRET_NEXT_STATE;
}

tiot_pm_retcode tiot_pm_default_wakeup_ack_handle(tiot_pm *pm)
{
    const uint8_t disallow_sleep_command[] = { 0x7e, 0x00, 0x06, 0x00, 0x0f, 0x7e };
    int32_t ret;
    uint8_t input_level = TIOT_PIN_LEVEL_LOW;
    tiot_controller *ctrl = tiot_container_of(pm, tiot_controller, pm);
    tiot_xfer_manager *xfer = &ctrl->transfer;
    uint32_t wakeup_host_pin = pm->pm_info[TIOT_PIN_DEVICE_WAKEUP_HOST];

    if (wakeup_host_pin == TIOT_PIN_NONE) {
        tiot_print_err("[TIoT][pm]wakeup ack event called but dev_wk_host pin is none.\n");
        return TIOT_PM_EVTRET_KEEP_STATE;
    }
    /* check wakeup_ack */
    ret = tiot_board_pin_get_level(wakeup_host_pin, &input_level);
    if ((ret != 0) || (input_level == TIOT_PIN_LEVEL_LOW)) {
        tiot_print_err("[TIoT][pm]get dev_wk_host pin level fail or false positive.\n");
        return TIOT_PM_EVTRET_KEEP_STATE;
    }

    ret = xfer->xmit_ops->write(&xfer->xmit, disallow_sleep_command, sizeof(disallow_sleep_command));
    if (ret != sizeof(disallow_sleep_command)) {
        return TIOT_PM_EVTRET_FAIL;
    }
    return TIOT_PM_EVTRET_NEXT_STATE;
}

tiot_pm_retcode tiot_pm_default_work_vote_up(tiot_pm *pm)
{
    pm->work_vote = 1;
    return TIOT_PM_EVTRET_KEEP_STATE;
}

tiot_pm_retcode tiot_pm_default_work_vote_down(tiot_pm *pm)
{
    pm->work_vote = 0;
    return TIOT_PM_EVTRET_KEEP_STATE;
}
#endif
