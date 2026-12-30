/**
 * @file audio.h
 *
 * @brief APIs for playing audio (files from MMC storage and network streams).
 *
 * Supported formats, all at 44100 Hz:
 * - `.snd`: raw 16-bit LE mono samples without a header, files only
 * - `.wav`, `audio/wav`: 16-bit PCM, mono or stereo
 * - `.mp3`, `audio/mpeg`: MPEG-1 Layer III, mono or stereo
 *
 * Format selection: by extension for files, by content type, then by extension for streams.
 * Stereo is mixed down to mono.
 *
 * A new playback replaces the current one. Each accepted playback ends with exactly one
 * AudioEventTypePlayEnd event, even if it never started.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <core/pubsub.h>
#include <core/state.h>

/** Record key to access the Audio instance. */
#define RECORD_AUDIO "audio"

#ifdef __cplusplus
extern "C" {
#endif

/** Maximum length of a stream URL, in characters. */
#define AUDIO_URL_LEN_MAX (2048)

/** Audio opaque type declaration. */
typedef struct Audio Audio;

/**
 * @brief Identifier of a single playback, unique since the system start.
 */
typedef uint32_t AudioPlaybackId;

/**
 * @brief Playback errors.
 */
typedef enum {
    AudioErrorNone, /**< No error */
    AudioErrorUrl, /**< Invalid URL */
    AudioErrorFile, /**< File cannot be opened or is open for writing */
    AudioErrorConnection, /**< No connection or no valid response */
    AudioErrorRedirect, /**< Redirect received (not supported) */
    AudioErrorHttpStatus, /**< HTTP error status received */
    AudioErrorFormat, /**< Invalid, empty or unsupported data */
    AudioErrorInterrupted, /**< Connection lost before the end of the data */
    AudioErrorTimeout, /**< Stream did not start in time */
    AudioErrorBusy, /**< Notification skipped: other audio is playing */
    AudioErrorMax, /**< Number of errors */
} AudioError;

/**
 * @brief Result of a request to start a playback.
 */
typedef struct {
    AudioError error; /**< AudioErrorNone if accepted (can still fail later) */
    AudioPlaybackId playback_id; /**< New playback, only valid if accepted */
} AudioPlayResult;

/**
 * @brief Playback states.
 */
typedef enum {
    AudioStateIdle, /**< Nothing is playing */
    AudioStateConnecting, /**< Stream is starting or reconnecting */
    AudioStatePlaying, /**< File or stream is playing */
    AudioStateMax, /**< Number of states */
} AudioState;

/**
 * @brief Playback status.
 */
typedef struct {
    AudioState state; /**< Current state */
    AudioPlaybackId playback_id; /**< Newest playback, not valid in AudioStateIdle */
} AudioStatus;

/**
 * @brief The types of events that can occur.
 */
typedef enum {
    AudioEventTypeVolumeUpdate, /**< Volume has been changed */
    AudioEventTypePlayStart, /**< Playback has become audible */
    AudioEventTypePlayEnd, /**< Playback ended, was stopped or replaced before it started */
    AudioEventTypeMax, /**< Number of event types */
} AudioEventType;

/**
 * @brief Data of an AudioEventTypePlayStart event.
 */
typedef struct {
    AudioPlaybackId playback_id; /**< Playback that started */
} AudioEventPlayStart;

/**
 * @brief Data of an AudioEventTypePlayEnd event.
 */
typedef struct {
    AudioPlaybackId playback_id; /**< Playback that ended */
    AudioError error; /**< AudioErrorNone if completed, stopped or replaced */
} AudioEventPlayEnd;

/**
 * @brief Audio event structure emitted by the PubSub.
 */
typedef struct {
    AudioEventType type; /**< The event type, selects the valid union member */
    union {
        AudioEventPlayStart play_start; /**< Valid for AudioEventTypePlayStart */
        AudioEventPlayEnd play_end; /**< Valid for AudioEventTypePlayEnd */
    };
} AudioEvent;

/**
 * @brief Get the PubSub instance for events subscription.
 *
 * The received events will be of @ref AudioEvent underlying type.
 *
 * @param[in] instance pointer to the Audio instance
 * @returns pointer to the PubSub instance
 */
FuriPubSub* audio_get_pubsub(Audio* instance);

/**
 * @brief Play an audio file from storage.
 *
 * A rejected file does not affect the current playback.
 *
 * @param[in,out] instance pointer to the Audio instance
 * @param[in] file_name full path to the file location on the storage
 * @returns result with AudioErrorNone if accepted, AudioErrorFile or AudioErrorFormat otherwise
 */
AudioPlayResult audio_play_file(Audio* instance, const char* file_name);

/**
 * @brief Play an optional sound, e.g. volume change feedback.
 *
 * Same as audio_play_file(), but skipped if anything except a notification is playing or queued.
 *
 * @param[in,out] instance pointer to the Audio instance
 * @param[in] file_name full path to the file location on the storage
 * @returns same as audio_play_file(), or AudioErrorBusy if skipped
 */
AudioPlayResult audio_play_notification(Audio* instance, const char* file_name);

/**
 * @brief Play an audio stream (or a remote file) from an HTTP(S) server.
 *
 * Does not wait for the connection. Publishes AudioEventTypePlayStart on success,
 * AudioEventTypePlayEnd with an error on failure or timeout.
 *
 * Redirects are not followed. Interrupted live streams (`icy-*` response headers) are reconnected.
 *
 * @param[in,out] instance pointer to the Audio instance
 * @param[in] url zero-terminated HTTP(S) URL, up to AUDIO_URL_LEN_MAX characters (copied)
 * @returns result with AudioErrorNone if accepted, AudioErrorUrl otherwise
 */
AudioPlayResult audio_play_url(Audio* instance, const char* url);

/**
 * @brief Get the playback status.
 *
 * @note Does not wait for the audio service.
 *
 * @param[in] instance pointer to the Audio instance
 * @returns current status
 */
AudioStatus audio_get_status(const Audio* instance);

/**
 * @brief Get the FuriState instance that holds the playback status.
 *
 * Item type: @ref AudioStatus. Subscribers are notified of changes only, before the corresponding
 * AudioEvent is published.
 *
 * @warning Subscribers run in the audio service thread. They must use the passed status and must
 *          not call audio_get_status() or start or stop a playback.
 *
 * @param[in] instance pointer to the Audio instance
 * @returns pointer to the FuriState instance, owned by the Audio instance
 */
FuriState* audio_get_state(const Audio* instance);

/**
 * @brief Stop the current playback and drop the one that is waiting to start, if any.
 *
 * The AudioEventTypePlayEnd events of both are published once the output has gone silent.
 *
 * @param[in,out] instance pointer to the Audio instance
 * @returns true if the audio is stopping, false if not playing
 */
bool audio_stop(Audio* instance);

/**
 * @brief Set the playback volume.
 *
 * The volume MUST be in range 0.0 (mute) to 1.0 (full volume). It is rounded to 0.01.
 *
 * Returns before the volume has been saved: audio_get_volume() returns the new value at once,
 * and an AudioEventTypeVolumeUpdate event is published once the volume has been saved.
 *
 * @param[in,out] instance pointer to the Audio instance
 * @param[in] volume new volume value (see above range)
 *
 */
void audio_set_volume(Audio* instance, float volume);

/**
 * @brief Get the playback volume.
 *
 * The volume is in range 0.0 (mute) to 1.0 (full volume).
 *
 * @note Does not block, so it may be called from any thread, including AudioEvent subscribers.
 *
 * @param[in] instance pointer to the Audio instance
 * @returns volume value (see above range)
 *
 */
float audio_get_volume(Audio* instance);

#ifdef __cplusplus
}
#endif
