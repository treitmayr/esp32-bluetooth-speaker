/*
 * SPDX-FileCopyrightText: 2021-2026 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Unlicense OR CC0-1.0
 */

#include "sdkconfig.h"
#ifndef CONFIG_EXAMPLE_BUILD_FACTORY_IMAGE

#include <stdint.h>
#include <string.h>
#include <stdbool.h>
#include "freertos/FreeRTOSConfig.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "bt_app_core.h"
#ifdef CONFIG_EXAMPLE_A2DP_SINK_OUTPUT_INTERNAL_DAC
#include "driver/dac_continuous.h"
#else
#include "driver/i2s_std.h"
#endif
#include "freertos/ringbuf.h"
#include "bt_app_volume_control.h"

#define RINGBUF_HIGHEST_WATER_LEVEL    (32 * 1024)
#define RINGBUF_PREFETCH_WATER_LEVEL   (20 * 1024)
/* must be a multiple of the frame size to keep samples aligned */
#define RINGBUF_READ_CHUNK_SIZE        (240 * 6)

typedef enum {
    RINGBUFFER_MODE_PROCESSING,    /* ringbuffer is buffering incoming audio data */
    RINGBUFFER_MODE_PREFETCHING,   /* ringbuffer is filling up before playback */
    RINGBUFFER_MODE_DROPPING       /* ringbuffer is not buffering (dropping) incoming audio data */
} ringbuffer_mode_t;

typedef enum {
    CHANNEL_STATUS_IDLE,
    CHANNEL_STATUS_OPENED,
    CHANNEL_STATUS_ENABLED
} channel_status_t;

/*******************************
 * STATIC FUNCTION DECLARATIONS
 ******************************/

/* handler for application task */
static void bt_app_task_handler(void *arg);
/* handler for I2S task */
static void bt_i2s_task_handler(void *arg);
/* message sender */
static bool bt_app_send_msg(bt_app_msg_t *msg);
/* handle dispatched messages */
static void bt_app_work_dispatched(bt_app_msg_t *msg);

/*******************************
 * STATIC VARIABLE DEFINITIONS
 ******************************/

static QueueHandle_t s_bt_app_task_queue = NULL;  /* handle of work queue */
static TaskHandle_t s_bt_app_task_handle = NULL;  /* handle of application task  */
static TaskHandle_t s_bt_i2s_task_handle = NULL;  /* handle of I2S task */
static RingbufHandle_t s_ringbuf_i2s = NULL;     /* handle of ringbuffer for I2S */
static SemaphoreHandle_t s_write_semaphore = NULL; /* signals that enough data was prefetched */
static ringbuffer_mode_t s_ringbuffer_mode;
static channel_status_t s_chan_status = CHANNEL_STATUS_IDLE;
#ifdef CONFIG_EXAMPLE_A2DP_SINK_OUTPUT_INTERNAL_DAC
static dac_continuous_handle_t s_tx_chan = NULL;
#else
static i2s_chan_handle_t s_tx_chan = NULL;
#endif

/*******************************
 * STATIC FUNCTION DEFINITIONS
 ******************************/

static bool bt_app_send_msg(bt_app_msg_t *msg)
{
    if (msg == NULL || s_bt_app_task_queue == NULL) {
        ESP_LOGE(BT_APP_CORE_TAG, "%s failed: msg=%p, queue=%p", __func__, msg, s_bt_app_task_queue);
        return false;
    }

    /* send the message to work queue */
    if (xQueueSend(s_bt_app_task_queue, msg, 10 / portTICK_PERIOD_MS) != pdTRUE) {
        ESP_LOGE(BT_APP_CORE_TAG, "%s xQueue send failed", __func__);
        return false;
    }
    return true;
}

static void bt_app_work_dispatched(bt_app_msg_t *msg)
{
    if (msg->cb) {
        msg->cb(msg->event, msg->param);
    }
}

static void bt_app_msg_free(bt_app_msg_t *msg)
{
    if (msg->param) {
        if (msg->free_cb) {
            msg->free_cb(msg->param);
        }
        free(msg->param);
    }
}

static void bt_app_task_handler(void *arg)
{
    bt_app_msg_t msg;

    for (;;) {
        /* receive message from work queue and handle it */
        if (pdTRUE == xQueueReceive(s_bt_app_task_queue, &msg, (TickType_t)portMAX_DELAY)) {
            ESP_LOGD(BT_APP_CORE_TAG, "%s, signal: 0x%x, event: 0x%x", __func__, msg.sig, msg.event);

            switch (msg.sig) {
            case BT_APP_SIG_WORK_DISPATCH:
                bt_app_work_dispatched(&msg);
                break;
            default:
                ESP_LOGW(BT_APP_CORE_TAG, "%s, unhandled signal: %d", __func__, msg.sig);
                break;
            } /* switch (msg.sig) */

            bt_app_msg_free(&msg);
        }
    }
}

#ifdef CONFIG_EXAMPLE_A2DP_SINK_OUTPUT_INTERNAL_DAC
/* the DAC expects unsigned samples */
static void bt_i2s_convert_for_internal_dac(int16_t *data, size_t len)
{
    uint16_t *dt = (uint16_t *)data;
    size_t count = len / 2;
    while (count)
    {
        *dt += 0x8000U;
        dt++;
        count--;
    }
}
#endif

static void bt_i2s_task_handler(void *arg)
{
    uint8_t *data = NULL;
    size_t item_size = 0;
    size_t bytes_written = 0;

    for (;;) {
        if (pdTRUE != xSemaphoreTake(s_write_semaphore, portMAX_DELAY)) {
            continue;
        }
        for (;;) {
            item_size = 0;
            /* receive data from ringbuffer and write it to I2S DMA transmit buffer */
            data = (uint8_t *)xRingbufferReceiveUpTo(s_ringbuf_i2s, &item_size,
                                                     pdMS_TO_TICKS(20), RINGBUF_READ_CHUNK_SIZE);
            if (data == NULL) {
                ESP_LOGD(BT_APP_CORE_TAG, "ringbuffer underflowed, prefetching");
                s_ringbuffer_mode = RINGBUFFER_MODE_PREFETCHING;
                break;
            }
            if (s_chan_status == CHANNEL_STATUS_ENABLED) {
                bt_app_adjust_volume(data, item_size);
#ifdef CONFIG_EXAMPLE_A2DP_SINK_OUTPUT_INTERNAL_DAC
                bt_i2s_convert_for_internal_dac((int16_t *)data, item_size);
                dac_continuous_write(s_tx_chan, data, item_size, &bytes_written, -1);
#else
                i2s_channel_write(s_tx_chan, data, item_size, &bytes_written, portMAX_DELAY);
#endif
            }
            vRingbufferReturnItem(s_ringbuf_i2s, (void *)data);
        }
    }
}

static void audio_channel_enable(void)
{
#ifdef CONFIG_EXAMPLE_A2DP_SINK_OUTPUT_INTERNAL_DAC
    ESP_ERROR_CHECK(dac_continuous_enable(s_tx_chan));
#else
    ESP_ERROR_CHECK(i2s_channel_enable(s_tx_chan));
#endif
    s_chan_status = CHANNEL_STATUS_ENABLED;
}

static void audio_channel_disable(void)
{
    s_chan_status = CHANNEL_STATUS_OPENED;
#ifdef CONFIG_EXAMPLE_A2DP_SINK_OUTPUT_INTERNAL_DAC
    ESP_ERROR_CHECK(dac_continuous_disable(s_tx_chan));
#else
    ESP_ERROR_CHECK(i2s_channel_disable(s_tx_chan));
#endif
}

#ifdef CONFIG_EXAMPLE_A2DP_SINK_OUTPUT_INTERNAL_DAC
static void dac_channel_create(int sample_rate, int ch_count)
{
    dac_continuous_config_t cont_cfg = {
        .chan_mask = DAC_CHANNEL_MASK_ALL,
        .desc_num = 8,
        .buf_size = 2048,
        .freq_hz = sample_rate,
        .offset = 127,
        .clk_src = DAC_DIGI_CLK_SRC_DEFAULT,
        .chan_mode = (ch_count == 1) ? DAC_CHANNEL_MODE_SIMUL : DAC_CHANNEL_MODE_ALTER,
    };
    ESP_ERROR_CHECK(dac_continuous_new_channels(&cont_cfg, &s_tx_chan));
}
#endif

/********************************
 * EXTERNAL FUNCTION DEFINITIONS
 *******************************/

bool bt_app_work_dispatch(bt_app_cb_t p_cback, uint16_t event, void *p_params, int param_len,
                          bt_app_copy_cb_t p_copy_cback, bt_app_free_cb_t p_free_cback)
{
    ESP_LOGD(BT_APP_CORE_TAG, "%s event: 0x%x, param len: %d", __func__, event, param_len);

    bt_app_msg_t msg;
    memset(&msg, 0, sizeof(bt_app_msg_t));

    msg.sig = BT_APP_SIG_WORK_DISPATCH;
    msg.event = event;
    msg.cb = p_cback;
    msg.free_cb = p_free_cback;

    if (param_len == 0) {
        return bt_app_send_msg(&msg);
    } else if (p_params && param_len > 0) {
        if ((msg.param = malloc(param_len)) != NULL) {
            memcpy(msg.param, p_params, param_len);
            /* check if caller has provided a copy callback to do the deep copy */
            if (p_copy_cback) {
                p_copy_cback(msg.param, p_params, param_len);
            }
            if (!bt_app_send_msg(&msg)) {
                bt_app_msg_free(&msg);
                return false;
            }
            return true;
        }
        ESP_LOGE(BT_APP_CORE_TAG, "%s malloc failed, event: 0x%x, param_len: %d", __func__, event, param_len);
    } else {
        ESP_LOGE(BT_APP_CORE_TAG, "%s invalid args, event: 0x%x, p_params: %p, param_len: %d",
                 __func__, event, p_params, param_len);
    }

    return false;
}

void bt_app_task_start_up(void)
{
    s_bt_app_task_queue = xQueueCreate(10, sizeof(bt_app_msg_t));
    xTaskCreate(bt_app_task_handler, "BtAppTask", 4096, NULL, 10, &s_bt_app_task_handle);
}

void bt_app_task_shut_down(void)
{
    if (s_bt_app_task_handle) {
        vTaskDelete(s_bt_app_task_handle);
        s_bt_app_task_handle = NULL;
    }
    if (s_bt_app_task_queue) {
        bt_app_msg_t msg;
        while (xQueueReceive(s_bt_app_task_queue, &msg, 0) == pdTRUE) {
            bt_app_msg_free(&msg);
        }
        vQueueDelete(s_bt_app_task_queue);
        s_bt_app_task_queue = NULL;
    }
}

void bt_audio_open(void)
{
    if (s_chan_status != CHANNEL_STATUS_IDLE) {
        return;
    }
#ifdef CONFIG_EXAMPLE_A2DP_SINK_OUTPUT_INTERNAL_DAC
    dac_channel_create(44100, 2);
#else
    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    chan_cfg.auto_clear = true;
    i2s_std_config_t std_cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(44100),
        .slot_cfg = I2S_STD_MSB_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = I2S_GPIO_UNUSED,
            .bclk = CONFIG_EXAMPLE_I2S_BCK_PIN,
            .ws = CONFIG_EXAMPLE_I2S_LRCK_PIN,
            .dout = CONFIG_EXAMPLE_I2S_DATA_PIN,
            .din = I2S_GPIO_UNUSED,
            .invert_flags = {
                .mclk_inv = false,
                .bclk_inv = false,
                .ws_inv = false,
            },
        },
    };
#ifdef CONFIG_SOC_I2S_SUPPORTS_APLL
    /* use APLL for high precision clock */
    std_cfg.clk_cfg.clk_src = I2S_CLK_SRC_APLL;
#endif
    ESP_ERROR_CHECK(i2s_new_channel(&chan_cfg, &s_tx_chan, NULL));
    ESP_ERROR_CHECK(i2s_channel_init_std_mode(s_tx_chan, &std_cfg));
#endif
    s_chan_status = CHANNEL_STATUS_OPENED;
}

void bt_audio_start(void)
{
    bt_audio_open();
    if (s_chan_status == CHANNEL_STATUS_ENABLED) {
        return;
    }
    /*status_led_playing(true);*/

    s_ringbuffer_mode = RINGBUFFER_MODE_PREFETCHING;
    if (s_write_semaphore == NULL && (s_write_semaphore = xSemaphoreCreateBinary()) == NULL) {
        ESP_LOGE(BT_APP_CORE_TAG, "%s semaphore create failed", __func__);
        return;
    }
    if (s_ringbuf_i2s == NULL &&
        (s_ringbuf_i2s = xRingbufferCreate(RINGBUF_HIGHEST_WATER_LEVEL, RINGBUF_TYPE_BYTEBUF)) == NULL) {
        ESP_LOGE(BT_APP_CORE_TAG, "%s ringbuffer create failed", __func__);
        return;
    }
    audio_channel_enable();
    if (s_bt_i2s_task_handle == NULL &&
        xTaskCreate(bt_i2s_task_handler, "BtI2STask", 4 * 1024, NULL,
                    configMAX_PRIORITIES - 3, &s_bt_i2s_task_handle) != pdPASS) {
        ESP_LOGE(BT_APP_CORE_TAG, "%s task create failed", __func__);
        audio_channel_disable();
    }
}

void bt_audio_close(void)
{
    /* disabling first waits for a pending write to finish */
    if (s_chan_status == CHANNEL_STATUS_ENABLED) {
        audio_channel_disable();
    }
    if (s_bt_i2s_task_handle) {
        vTaskDelete(s_bt_i2s_task_handle);
        s_bt_i2s_task_handle = NULL;
    }
    if (s_ringbuf_i2s) {
        vRingbufferDelete(s_ringbuf_i2s);
        s_ringbuf_i2s = NULL;
    }
    if (s_write_semaphore) {
        vSemaphoreDelete(s_write_semaphore);
        s_write_semaphore = NULL;
    }
    if (s_chan_status == CHANNEL_STATUS_OPENED) {
#ifdef CONFIG_EXAMPLE_A2DP_SINK_OUTPUT_INTERNAL_DAC
        ESP_ERROR_CHECK(dac_continuous_del_channels(s_tx_chan));
#else
        ESP_ERROR_CHECK(i2s_del_channel(s_tx_chan));
#endif
        s_tx_chan = NULL;
        s_chan_status = CHANNEL_STATUS_IDLE;
    }

    /*status_led_playing(false);*/
}

void bt_audio_set_format(int sample_rate, int ch_count)
{
    bt_audio_open();
    /* the codec may be reconfigured while connected, so restore the state afterwards */
    const bool was_enabled = (s_chan_status == CHANNEL_STATUS_ENABLED);
    if (was_enabled) {
        audio_channel_disable();
    }
#ifdef CONFIG_EXAMPLE_A2DP_SINK_OUTPUT_INTERNAL_DAC
    ESP_ERROR_CHECK(dac_continuous_del_channels(s_tx_chan));
    dac_channel_create(sample_rate, ch_count);
#else
    i2s_std_clk_config_t clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(sample_rate);
#ifdef CONFIG_SOC_I2S_SUPPORTS_APLL
    clk_cfg.clk_src = I2S_CLK_SRC_APLL;
#endif
    i2s_std_slot_config_t slot_cfg = I2S_STD_MSB_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, ch_count);
    ESP_ERROR_CHECK(i2s_channel_reconfig_std_clock(s_tx_chan, &clk_cfg));
    ESP_ERROR_CHECK(i2s_channel_reconfig_std_slot(s_tx_chan, &slot_cfg));
#endif
    if (was_enabled) {
        audio_channel_enable();
    }
}

size_t write_ringbuf(const uint8_t *data, size_t size)
{
    size_t item_size = 0;

    if (s_ringbuf_i2s == NULL) {
        return 0;
    }

    if (s_ringbuffer_mode == RINGBUFFER_MODE_DROPPING) {
        vRingbufferGetInfo(s_ringbuf_i2s, NULL, NULL, NULL, NULL, &item_size);
        if (item_size <= RINGBUF_PREFETCH_WATER_LEVEL) {
            s_ringbuffer_mode = RINGBUFFER_MODE_PROCESSING;
        }
        return 0;
    }

    BaseType_t done = xRingbufferSend(s_ringbuf_i2s, (void *)data, size, 0);
    if (!done) {
        ESP_LOGW(BT_APP_CORE_TAG, "ringbuffer overflowed, dropping data");
        s_ringbuffer_mode = RINGBUFFER_MODE_DROPPING;
    }

    if (s_ringbuffer_mode == RINGBUFFER_MODE_PREFETCHING) {
        vRingbufferGetInfo(s_ringbuf_i2s, NULL, NULL, NULL, NULL, &item_size);
        if (item_size >= RINGBUF_PREFETCH_WATER_LEVEL) {
            s_ringbuffer_mode = RINGBUFFER_MODE_PROCESSING;
            xSemaphoreGive(s_write_semaphore);
        }
    }

    return done ? size : 0;
}

#endif /* CONFIG_EXAMPLE_BUILD_FACTORY_IMAGE */
