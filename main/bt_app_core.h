/*
 * SPDX-FileCopyrightText: 2021-2026 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Unlicense OR CC0-1.0
 */

#ifndef __BT_APP_CORE_H__
#define __BT_APP_CORE_H__

#include "sdkconfig.h"
#ifndef CONFIG_EXAMPLE_BUILD_FACTORY_IMAGE

#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>

/* log tag */
#define BT_APP_CORE_TAG    "BT_APP_CORE"

/* signal for `bt_app_work_dispatch` */
#define BT_APP_SIG_WORK_DISPATCH    (0x01)

/**
 * @brief  handler for the dispatched work
 *
 * @param [in] event  event id
 * @param [in] param  handler parameter
 */
typedef void (* bt_app_cb_t) (uint16_t event, void *param);

/**
 * @brief  parameter deep-free function
 *
 * @param [in] p_param  pointer to parameter data
 */
typedef void (* bt_app_free_cb_t) (void *p_param);

/* message to be sent */
typedef struct {
    uint16_t       sig;      /*!< signal to bt_app_task */
    uint16_t       event;    /*!< message event id */
    bt_app_cb_t    cb;       /*!< context switch callback */
    bt_app_free_cb_t free_cb;/*!< parameter deep-free function */
    void           *param;   /*!< parameter area needs to be last */
} bt_app_msg_t;

/**
 * @brief  parameter deep-copy function to be customized
 *
 * @param [out] p_dest  pointer to destination data
 * @param [in]  p_src   pointer to source data
 * @param [in]  len     data length in byte
 */
typedef void (* bt_app_copy_cb_t) (void *p_dest, void *p_src, int len);

/**
 * @brief  work dispatcher for the application task
 *
 * @param [in] p_cback       callback function
 * @param [in] event         event id
 * @param [in] p_params      callback paramters
 * @param [in] param_len     parameter length in byte
 * @param [in] p_copy_cback  parameter deep-copy function
 * @param [in] p_free_cback  parameter deep-free function
 *
 * @return  true if work dispatch successfully, false otherwise
 */
bool bt_app_work_dispatch(bt_app_cb_t p_cback, uint16_t event, void *p_params, int param_len,
                          bt_app_copy_cb_t p_copy_cback, bt_app_free_cb_t p_free_cback);

/**
 * @brief  start up the application task
 */
void bt_app_task_start_up(void);

/**
 * @brief  shut down the application task
 */
void bt_app_task_shut_down(void);

/**
 * @brief  set up the audio output channel (I2S or internal DAC)
 */
void bt_audio_open(void);

/**
 * @brief  enable the audio output and start the writer task
 */
void bt_audio_start(void);

/**
 * @brief  stop the writer task and release the audio output
 */
void bt_audio_close(void);

/**
 * @brief  adapt the audio output to the negotiated stream format
 *
 * @param [in] sample_rate  sample rate in Hz
 * @param [in] ch_count     number of channels (1 or 2)
 */
void bt_audio_set_format(int sample_rate, int ch_count);

/**
 * @brief  write data to ringbuffer
 *
 * @param [in] data  pointer to data stream
 * @param [in] size  data length in byte
 *
 * @return size if writteen ringbuffer successfully, 0 others
 */
size_t write_ringbuf(const uint8_t *data, size_t size);

#endif /* CONFIG_EXAMPLE_BUILD_FACTORY_IMAGE */
#endif /* __BT_APP_CORE_H__ */
