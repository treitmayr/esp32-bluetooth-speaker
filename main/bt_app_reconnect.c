/*
 * SPDX-License-Identifier: Unlicense OR CC0-1.0
 */

#include "sdkconfig.h"
#ifndef CONFIG_EXAMPLE_BUILD_FACTORY_IMAGE

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "nvs.h"
#include "esp_log.h"
#include "esp_a2dp_api.h"
#include "esp_bt_device.h"
#include "bt_app_reconnect.h"

#define BT_RECONNECT_NVS_NAMESPACE    "bt_reconnect"
#define BT_RECONNECT_NVS_KEY          "last_bda"
#define BT_RECONNECT_TAG              "BT_RECONNECT"

static bool s_reconnect_attempted = false;

static bool bt_reconnect_load_peer(uint8_t *bda)
{
    nvs_handle_t handle;
    esp_err_t err = nvs_open(BT_RECONNECT_NVS_NAMESPACE, NVS_READONLY, &handle);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        return false;
    }
    if (err != ESP_OK) {
        ESP_LOGW(BT_RECONNECT_TAG, "Cannot open reconnect NVS namespace: %s", esp_err_to_name(err));
        return false;
    }

    size_t blob_len = ESP_BD_ADDR_LEN;
    err = nvs_get_blob(handle, BT_RECONNECT_NVS_KEY, bda, &blob_len);
    nvs_close(handle);

    if (err == ESP_ERR_NVS_NOT_FOUND) {
        return false;
    }
    if (err != ESP_OK || blob_len != ESP_BD_ADDR_LEN) {
        ESP_LOGW(BT_RECONNECT_TAG, "Invalid saved A2DP peer: %s (length %u)",
                 esp_err_to_name(err), (unsigned int)blob_len);
        return false;
    }
    return true;
}

static bool bt_reconnect_peer_matches(const uint8_t *bda)
{
    uint8_t saved_bda[ESP_BD_ADDR_LEN];
    return bt_reconnect_load_peer(saved_bda) &&
           memcmp(saved_bda, bda, ESP_BD_ADDR_LEN) == 0;
}

void bt_app_reconnect_save_peer(const uint8_t *bda)
{
    if (bda == NULL) {
        return;
    }
    if (bt_reconnect_peer_matches(bda)) {
        ESP_LOGD(BT_RECONNECT_TAG, "Saved A2DP peer is unchanged");
        return;
    }

    nvs_handle_t handle;
    esp_err_t err = nvs_open(BT_RECONNECT_NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        ESP_LOGW(BT_RECONNECT_TAG, "Cannot open reconnect NVS namespace: %s", esp_err_to_name(err));
        return;
    }

    err = nvs_set_blob(handle, BT_RECONNECT_NVS_KEY, bda, ESP_BD_ADDR_LEN);
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);

    if (err != ESP_OK) {
        ESP_LOGW(BT_RECONNECT_TAG, "Cannot save A2DP peer: %s", esp_err_to_name(err));
    }
}

void bt_app_reconnect_clear_peer(const uint8_t *bda)
{
    if (bda == NULL || !bt_reconnect_peer_matches(bda)) {
        return;
    }

    nvs_handle_t handle;
    esp_err_t err = nvs_open(BT_RECONNECT_NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        ESP_LOGW(BT_RECONNECT_TAG, "Cannot open reconnect NVS namespace: %s", esp_err_to_name(err));
        return;
    }

    err = nvs_erase_key(handle, BT_RECONNECT_NVS_KEY);
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);

    if (err != ESP_OK) {
        ESP_LOGW(BT_RECONNECT_TAG, "Cannot clear A2DP peer: %s", esp_err_to_name(err));
    } else {
        ESP_LOGI(BT_RECONNECT_TAG, "Cleared saved A2DP peer");
    }
}

void bt_app_reconnect_start(void)
{
    if (s_reconnect_attempted) {
        return;
    }
    s_reconnect_attempted = true;

    uint8_t bda[ESP_BD_ADDR_LEN];
    if (!bt_reconnect_load_peer(bda)) {
        ESP_LOGI(BT_RECONNECT_TAG, "No saved A2DP peer; waiting for an incoming connection");
        return;
    }

    ESP_LOGI(BT_RECONNECT_TAG, "Reconnecting to last A2DP peer [%02x:%02x:%02x:%02x:%02x:%02x]",
             bda[0], bda[1], bda[2], bda[3], bda[4], bda[5]);
    esp_err_t err = esp_a2d_sink_connect(bda);
    if (err != ESP_OK) {
        ESP_LOGW(BT_RECONNECT_TAG, "A2DP reconnect request failed: %s", esp_err_to_name(err));
    }
}

#endif /* CONFIG_EXAMPLE_BUILD_FACTORY_IMAGE */
