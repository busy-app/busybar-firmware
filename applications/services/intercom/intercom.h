/**
 * @file intercom.h
 * @brief Chip-to-chip intercommunication via U(S)ART service
 */
#pragma once

#include <furi.h>

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Intercom FURI record identifier.
 */
#define RECORD_INTERCOM "intercom"

/**
 * @brief Opaque Intercom type declaration.
 */
typedef struct Intercom Intercom;

/**
 * @brief Enumeration of possible Intercom statuses.
 */
typedef enum {
    IntercomStatusOk, /**< Other side in sync, normal operation */
    IntercomStatusUnknown, /**< Default status on startup before sync */
    IntercomStatusDisconnected, /**< Disconnected by request (e.g. before sleep) */
    IntercomStatusErrorSync, /**< Sync failed (other side not responding) */
    IntercomStatusErrorFraming, /**< Corrupted frame received from other side */
    IntercomStatusErrorTimeout, /**< Transmission timed out (no ack from other side) */
} IntercomStatus;

/**
 * @brief Enumeration of available channel identifiers.
 */
typedef enum {
    IntercomChannelIdInput, /**< Input handling */
    IntercomChannelIdWifiControl, /**< Wireless network control handling */
    IntercomChannelIdWifiData, /**< Wireless network data handling */
    IntercomChannelIdStatusLights, /**< Status lights handling */
    IntercomChannelIdCli, /**< Command line interface handling */
    IntercomChannelIdBle, /**< BLE handling */
    IntercomChannelIdCryptoBackup, /**< Crypto backup handling */
    IntercomChannelIdTlsCrypto, /**< TLS Crypto handling */
    IntercomChannelIdMatter, /**< Matter smart home protocol */
    IntercomChannelIdSlInfo, /**< Wireless co-processor info channel */
    IntercomChannelIdPower, /**< Power management */
    /* Add more channels here as needed */
    IntercomChannelIdDebug, /**< Testing, debugging, etc */
    IntercomChannelIdMax, /**< Special value for internal use */
} IntercomChannelId;

/**
 * @brief Get the intercom version string.
 *
 * Returns the version string used for the chip-to-chip handshake.
 * By default this is the firmware git hash; if INTERCOM_FORCE_VERSION
 * is defined at build time, it is that value; if INTERCOM_DISABLE_VERSION_CHECK
 * is defined, it is "intercom".
 *
 * @returns Version string.
 */
const char* intercom_get_version_string(void);

/**
 * @brief Get the state object that supports change notifications
 *
 * The received FuriState object will have an underlying type of IntercomStatus.
 * Use furi_state_subscribe() to get notifications about changes in the current state.
 *
 * This function never blocks.
 *
 * @param[in,out] instance pointer to the Intercom instance
 * @returns pointer to the FuriState object
 */
FuriState* intercom_get_state(const Intercom* instance);

/**
 * @brief Opaque channel handle
 */
typedef struct IntercomChannel IntercomChannel;

/**
 * @brief Receive callback function type.
 *
 * @param[in] data Pointer to the received data
 * @param[in] data_size Number of bytes received
 * @param[in,out] context Pointer to a user-specified context object
 */
typedef void (*IntercomRxCallback)(const void* data, size_t data_size, void* context);

/**
 * @brief Open an Intercom channel
 * 
 * Signals to the other chip that you are ready to accept messages on the
 * specified channel.
 * 
 * You may pass @c NULL as @p rx_callback, meaning you don't expect any data to
 * arrive from the other side. If the other side does end up sending data to
 * you, the system will crash with a clear message.
 *
 * Blocks until the Intercom status becomes @c IntercomStatusOk.
 * 
 * @warning You must not call this function from multiple threads on the
 *          same chip.
 * 
 * @param[in] instance Intercom instance
 * @param[in] channel_id Channel identifier from @ref IntercomChannelId
 * @param[in] rx_callback Data reception callback. May be @c NULL.
 * @param[in] context Context for provided callback. May be @c NULL.
 * 
 * @returns Pointer to the respective IntercomChannel instance
 */
IntercomChannel* intercom_channel_open(
    Intercom* instance,
    IntercomChannelId channel_id,
    IntercomRxCallback rx_callback,
    void* context);

/**
 * @brief Transmit data through Intercom.
 * @pre @p intercom_channel_open() needs to be called first.
 * 
 * The data will be automatically split into frames and sent asynchronously.
 * 
 * Blocks until the other chip signals that it's ready to accept messages on
 * this channel.
 * 
 * @param[in] channel Pointer to the acquired IntercomChannel instance
 * @param[in] data Pointer to the data to send
 * @param[in] data_size Number of bytes to send
 * @param[in] timeout Time to wait for the transmission to complete, in milliseconds
 * @returns number of bytes that were actually transmitted before timeout
 */
size_t intercom_tx(IntercomChannel* channel, const void* data, size_t data_size, uint32_t timeout);

/**
 * @brief Stop all communications with the other side.
 *
 * After calling this function, `intercom_tx()` will always
 * report success, but no data will be actually sent.
 * Additionally, no receive events will be emitted.
 *
 * @warning Once disconnected, a full reset is necessary
 *          to restore the intercom link.
 *
 * @param[in,out] instance pointer to the Intercom instance
 */
void intercom_disconnect(Intercom* instance);

#ifdef __cplusplus
}
#endif
