/**
 * Copyright (c) @CompanyNameMagicTag 2023-2023. All rights reserved. \n
 *
 * Description:  \n
 * Author: @CompanyNameTag \n
 * History: \n
 * 2023-07-21, Create file. \n
 */
#ifndef TIOT_PACKET_H
#define TIOT_PACKET_H

#include "tiot_types.h"
#include "tiot_xfer.h"
#include "tiot_list.h"
#include "tiot_packet_manager.h"

#ifdef __cplusplus
#if __cplusplus
extern "C" {
#endif /* __cplusplus */
#endif /* __cplusplus */

/**
 * @defgroup tiot_common_transfer_packet_handle_tiot_packet Packet Handle
 * @ingroup  tiot_common_transfer_packet_handle
 * @{
 */

#define TIOT_PKT_FLAGS_SUPPORT_ASCII       0x1U

#define TIOT_PKT_RX_QUEUE_SIZE    8     /* 暂时只缓存8包数据. */

#define TIOT_PKT_PAYLOAD_MAX_SIZE 4095U
#define TIOT_PKT_HEAD_SIZE 4
#define TIOT_PKT_TAIL_SIZE 1
#define TIOT_PKT_PKG_SIZE  (TIOT_PKT_HEAD_SIZE + TIOT_PKT_TAIL_SIZE)

#define TIOT_PKT_HEAD  0x7e
#define TIOT_PKT_TAIL  0x7e

/* 重新定义, 暂时只需要这些 */
typedef enum {
    SUBSYS_GNSS = 0x00,
    SUBSYS_OM  = 0x01,
    SUBSYS_SYS  = 0x02,
    SUBSYS_BUTT
} subsys_type_enum;

typedef enum {
    TIOT_PKT_TAG_BINARY,
    TIOT_PKT_TAG_ASCII
} tiot_pkt_rx_tag;

typedef enum {
    PKG_NOT_SEPRETED = 0,
    PKG_SEPRETED = 1,
} pkg_sepreted_state;

enum TIOT_PKT_DATA_MSG_TYPE_ENUM {
    SYS_MSG = 0x00,         /* 系统串口消息 */
    BT_MSG = 0x01,          /* BT串口消息 */
    GNSS_FIRST_MSG = 0x02,  /* GNSS串口消息，第一个分段消息 */
    GNSS_COMMON_MSG = 0x03, /* GNSS串口消息，中间分段消息 */
    GNSS_LAST_MSG = 0x04,   /* GNSS串口消息，最后一个分段消息 */
    FM_FIRST_MSG = 0x05,    /* FM串口消息，第一个分段消息 */
    FM_COMMON_MSG = 0x06,   /* FM串口消息，中间分段消息 */
    FM_LAST_MSG = 0x07,     /* FM串口消息，最后一个分段消息 */
    IR_FIRST_MSG = 0x08,    /* 红外串口消息，第一个分段消息 */
    IR_COMMON_MSG = 0x09,   /* 红外串口消息，中间分段消息 */
    IR_LAST_MSG = 0x0A,     /* 红外串口消息，最后一个分段消息 */
    NFC_FIRST_MSG = 0x0B,   /* NFC串口消息，第一个分段消息 */
    NFC_COMMON_MSG = 0x0C,  /* NFC串口消息，中间分段消息 */
    NFC_LAST_MSG = 0x0D,    /* NFC串口消息，最后一个分段消息 */
    OML_MSG = 0x0E,         /* 可维可测消息 */
    MEM_DUMP_SIZE = 0x0f,   /* bfgx异常时，要dump的mem长度消息 */
    MEM_DUMP = 0x10,        /* bfgx异常时，内存dump消息 */
    WIFI_MEM_DUMP = 0x11,   /* UART READ WIFI MEM，内存dump消息 */
    BFGX_CALI_MSG = 0x12,   /* BFGX 校准数据上报 */

    /* GF_CPU消息 */
    GF_SYS_MSG = 0x13,      /* GF系统串口消息 */
    GF_OML_MSG = 0x14,      /* GF可维可测消息 */

    SLE_MSG = 0x15,         /* SLE串口消息 */

    MSG_BUTT,
};

enum SYS_INF_MSG_VALUE_ENUM {
    SYS_INF_PF_INIT = 0x00,                /* 平台软件初始化完成 */
    SYS_INF_BT_INIT = 0x01,                /* BT软件初始化完成 */
    SYS_INF_GNSS_INIT = 0x02,              /* GNSS软件初始化完成 */
    SYS_INF_FM_INIT = 0x03,                /* FM软件初始化完成 */
    SYS_INF_BT_DISABLE = 0x04,             /* BT禁能 */
    SYS_INF_GNSS_DISABLE = 0x05,           /* GNSS禁能 */
    SYS_INF_FM_DISABLE = 0x06,             /* FM禁能 */
    SYS_INF_BT_EXIT = 0x07,                /* BT退出 */
    SYS_INF_GNSS_EXIT = 0x08,              /* GNSS退出 */
    SYS_INF_FM_EXIT = 0x09,                /* FM退出 */
    SYS_INF_GNSS_WAIT_DOWNLOAD = 0x0A,     /* 等待GNSS代码下载 */
    SYS_INF_GNSS_DOWNLOAD_COMPLETE = 0x0B, /* GNSS代码下载完毕 */
    SYS_INF_BFG_HEART_BEAT = 0x0C,         /* 心跳信号 */
    SYS_INF_DEV_AGREE_HOST_SLP = 0x0D,     /* device回复host可睡 */
    SYS_INF_DEV_NOAGREE_HOST_SLP = 0x0E,   /* device回复host不可睡 */
    SYS_INF_WIFI_OPEN = 0x0F,              /* WCPU上电完成 */
    SYS_INF_IR_INIT = 0x10,                /* IR软件初始化完成 */
    SYS_INF_IR_EXIT = 0x11,                /* IR退出 */
    SYS_INF_NFC_INIT = 0x12,               /* NFC软件初始化完成 */
    SYS_INF_NFC_EXIT = 0x13,               /* NFC退出 */
    SYS_INF_WIFI_CLOSE = 0x14,             /* WCPU下电完成 */
    SYS_INF_RF_TEMP_NORMAL = 0x15,         /* RF温度正常 */
    SYS_INF_RF_TEMP_OVERHEAT = 0x16,       /* RF温度过热 */
    SYS_INF_MEM_DUMP_COMPLETE = 0x17,      /* bfgx异常时，MEM DUMP已完成 */
    SYS_INF_WIFI_MEM_DUMP_COMPLETE = 0X18, /* bfgx异常时，MEM DUMP已完成 */
    SYS_INF_UART_HALT_WCPU = 0x19,         /* uart halt wcpu ok */
    SYS_INF_UART_LOOP_SET_DONE = 0x1a,     /* device 设置uart环回ok */
    SYS_INF_CHR_ERRNO_REPORT = 0x1b,       /* device向host上报CHR异常码 */

    SYS_INF_FAKE_CLOSE_BT =  0x1c,         /* FAKE CLOSE BT的ACK */
    SYS_INF_RSV1 = 0x1d,                   /* rsv */
    SYS_INF_RSV2 = 0x1e,                   /* rsv */

    SYS_INF_GNSS_LPPE_INIT = 0x1F,         /* MP13 GNSS 新增的线程初始化完成 */
    SYS_INF_GNSS_LPPE_EXIT = 0x20,         /* MP13 GNSS 新增的线程退出 */
    SYS_INF_GNSS_TRICKLE_SLEEP = 0x21,     /* MP13 GNSS_TRICKLE_SLEEP */
    SYS_INF_ENABLE_GPIO_WKUP_BFG_RSP = 0x22, /* 配置uart or gpio唤醒 */
    SYS_INF_BOOT_UP_ACK = 0x23,             /* device启动时通过消息回复ack的场景（通常是通过GPIO回复ack） */
    SYS_INF_WAKE_UP_ACK = 0x24,             /* device被唤醒时通过消息回复ack的场景（通常是通过GPIO回复ack） */
    SYS_INF_SLE_INIT = 0x25,                /* SLE软件初始化完成 */
    SYS_INF_SLE_EXIT = 0x26,                /* SLE退出 */
    SYS_INF_REQUEST_SLEEP = 0x27,           /* device请求睡眠 */

    SYS_INF_BUTT /* 枚举定义最大不能超过127，因为128~255被用来当做心跳的时间戳 */
};

typedef struct {
    uint8_t seperated;
    uint8_t first;
    uint8_t common;
    uint8_t last;
} tiot_packet_subsys_info;

typedef struct {
    uint8_t head;
    uint8_t subsys_code;
    uint16_t len;
} tiot_packet_head;

typedef struct {
    uint8_t *start;
    uint32_t size;
    uint32_t recv_cnt;
} tiot_packet_buffer;

#ifndef CONFIG_BOARD_DYNAMIC_ALLOC
typedef struct {
    tiot_circ_buf buf;
    uint32_t buff_write;
    uint32_t buff_read;
} tiot_packet_circ_buffer;
#endif

typedef struct {
    uint32_t flags;              /*!< Control behave. */
    tiot_packet_manager rx_manager_info;
    tiot_packet_buffer *buff;
} tiot_packet_context_param;

/**
 * @brief  Packet parser context.
 */
typedef struct {
    tiot_packet_manager rx_manager;
    tiot_packet *packet;
    uint32_t flags;              /*!< Control behave. */
    osal_mutex tx_packet_mutex;
#ifndef CONFIG_BOARD_DYNAMIC_ALLOC
    tiot_packet_circ_buffer rx_buff;
#endif
    /* Rx State machine. */
    uint8_t *pos;
    tiot_packet_head head;
    uint8_t tail;
    uint8_t sys_msg;
    uint8_t frame_error;
    uint16_t frame_cnt;
    uint16_t current_frame;
    uint16_t frame_need_read;
    uint16_t rx_queue_id;

    tiot_xfer_manager *xfer;  /*!< Connect transfer manager. */
} tiot_packet_context;

typedef struct {
    tiot_xfer_tx_data data;
    uint16_t subsys;
} tiot_packet_tx_data;

/**
 * @brief  Packet context init.
 * @param  [in]  ctx   packet context.
 * @param  [in]  xfer  Transfer manager.
 * @param  [in]  flags control flags.
 * @return if OK, return 0, else return -1.
 */
int32_t tiot_packet_init(tiot_packet_context *ctx, tiot_xfer_manager *xfer, const tiot_packet_context_param *param);

/**
 * @brief  Packet context deinit.
 * @param  [in]  ctx packet context.
 */
void tiot_packet_deinit(tiot_packet_context *ctx);

/**
 * @brief  tx packet push.
 * @param  [in]  xfer Transfer manager.
 * @param  [out] data Caller send data.
 * @param  [in]  len  Caller data len.
 * @param  [in]  param Caller send param, must.
 * @return if OK, return sent data, else return -1.
 */
int32_t tiot_packet_tx_push(tiot_xfer_manager *xfer, const uint8_t *data, uint32_t len,
                            const tiot_xfer_tx_param *param);

/**
 * @brief  rx data store.
 * @param  [in]  xfer Transfer manager.
 * @param  [in]  data Received data.
 * @param  [in]  len  Received data length.
 */
void tiot_packet_rx_data_store(tiot_xfer_manager *xfer, uint8_t *data, uint32_t len);

/**
 * @brief  rx data read out, copy uint16_t data_tag and single complete packet into user buffer.
 * @param  [in]  xfer Transfer manager.
 * @param  [out] buff User buffer.
 * @param  [in]  len  Max read length.
 * @param  [in]  param Caller receive param.
 * @return int32_t if OK, return readout length;if wait timeout, return 0; if err, return -1.
 * @note   First two bytes copyed to buff indicate data type, ASCII or BINARY.
 */
int32_t tiot_packet_read_out(tiot_xfer_manager *xfer, uint8_t *buff, uint32_t len, const tiot_xfer_rx_param *param);

/**
 * @}
 */

#ifdef __cplusplus
#if __cplusplus
}
#endif /* __cplusplus */
#endif /* __cplusplus */

#endif
