/**
 * @file mongoose_tls.h
 * @brief Custom TLS connection flow implementation for the Mongoose library.
 *
 * This module replaces the implementation for the @p mg_tls_init function
 * extending it with hardware crypto-based mTLS capability.
 */
#pragma once

#include <mongoose.h>

#include <toolbox/tls_config.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Initialise the TLS layer for the given Mongoose connection.
 *
 * @param[in,out] conn pointer to the Mongoose connection to be acted upon
 * @param[in] url pointer to a zero-terminated string containing the remote server URL
 * @param[in] tls_config pointer to a TLS configuration structure
 *
 * @returns @c true on success, @c false otherwise
 */
bool mongoose_tls_init(struct mg_connection* conn, const char* url, const TlsConfig* tls_config);

/**
 * @brief Offer a cached TLS 1.3 ticket for a verified fetch without a client certificate.
 *
 * Call after @ref mongoose_tls_init and before the handshake starts.
 * An offered ticket is removed from the cache.
 *
 * @param[in,out] conn the initialised Mongoose connection
 * @param[in] url the remote server URL
 * @param[in] tls_config the connection's TLS configuration
 * @param[in] scope application ID, borrowed for the duration of the call
 */
void mongoose_tls_resume_fetch_session(
    struct mg_connection* conn,
    const char* url,
    const TlsConfig* tls_config,
    const char* scope);

/**
 * @brief Cache an available ticket from a verified TLS 1.3 fetch.
 *
 * @param[in] conn closing Mongoose connection with its TLS context still allocated
 * @param[in] url the remote server URL
 * @param[in] tls_config the connection's TLS configuration
 * @param[in] scope application ID, borrowed for the duration of the call
 */
void mongoose_tls_store_fetch_session(
    const struct mg_connection* conn,
    const char* url,
    const TlsConfig* tls_config,
    const char* scope);

#ifdef __cplusplus
}
#endif
