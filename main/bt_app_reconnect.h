/*
 * SPDX-License-Identifier: Unlicense OR CC0-1.0
 */

#ifndef __BT_APP_RECONNECT_H__
#define __BT_APP_RECONNECT_H__

#include <stdint.h>

/**
 * @brief  Attempt to reconnect to the last successfully connected A2DP peer.
 *
 * This should be called once the A2DP sink profile has been initialized.
 * The attempt is made only once per boot.
 */
void bt_app_reconnect_start(void);

/**
 * @brief  Remember the peer of a successfully connected A2DP stream.
 *
 * @param [in] bda  remote Bluetooth device address
 */
void bt_app_reconnect_save_peer(const uint8_t *bda);

/**
 * @brief  Forget a saved peer after a normal A2DP disconnection.
 *
 * The address is cleared only if it matches the saved peer. Call this for
 * normal disconnections, but not for abnormal disconnections such as signal loss.
 *
 * @param [in] bda  remote Bluetooth device address from the disconnect event
 */
void bt_app_reconnect_clear_peer(const uint8_t *bda);

#endif /* __BT_APP_RECONNECT_H__ */
