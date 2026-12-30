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
 * The format of a file is selected by its extension, the format of a stream by its content type,
 * or by the extension if the type is not known. Stereo audio is mixed down to mono.
 *
 * Only one file or stream is played at a time, a newer one replaces it. Exactly one
 * AudioEventTypePlayEnd event is published for each that was accepted, even if it never started.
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
 * @brief The reasons why a playback can be rejected or fail.
 */
typedef enum {
    AudioErrorNone, /**< No error */
    AudioErrorUrl, /**< The URL is not valid */
    AudioErrorFile, /**< The file could not be opened, or is currently open for writing */
    AudioErrorConnection, /**< Could not connect to the server, or no valid response */
    AudioErrorRedirect, /**< The server responded with a redirect, which is not supported */
    AudioErrorHttpStatus, /**< The server responded with an error */
    AudioErrorFormat, /**< The data is invalid, empty, or its format is not supported */
    AudioErrorInterrupted, /**< The connection was lost before the end of the data */
    AudioErrorTimeout, /**< The stream has not started in time */
    AudioErrorBusy, /**< The notification was skipped, because something else is being played */
    AudioErrorMax, /**< Number of errors */
} AudioError;

/**
 * @brief Result of a request to start a playback.
 */
typedef struct {
    AudioError error; /**< AudioErrorNone if the playback was accepted. It can still fail later */
    AudioPlaybackId playback_id; /**< Identifier of the new playback, only valid if accepted */
} AudioPlayResult;

/**
 * @brief What is being played now.
 */
typedef enum {
    AudioStateIdle, /**< Nothing is played */
    AudioStateConnecting, /**< A stream is being started or reconnected */
    AudioStatePlaying, /**< A file or a stream is being played */
    AudioStateMax, /**< Number of states */
} AudioState;

/**
 * @brief Playback status.
 */
typedef struct {
    AudioState state; /**< Current state */
    AudioPlaybackId playback_id; /**< The newest playback, only valid if not AudioStateIdle */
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
    AudioError error; /**< AudioErrorNone if it was played to the end, stopped or replaced */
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
 * If the file is rejected, the current playback is not affected.
 *
 * @param[in,out] instance pointer to the Audio instance
 * @param[in] file_name full path to the file location on the storage
 * @returns result with AudioErrorNone if the file is valid and will be played,
 *          AudioErrorFile or AudioErrorFormat otherwise
 */
AudioPlayResult audio_play_file(Audio* instance, const char* file_name);

/**
 * @brief Play an optional sound, such as the feedback to a volume change.
 *
 * Same as audio_play_file(), but the sound is skipped if anything other than a notification
 * is being played or is about to start.
 *
 * @param[in,out] instance pointer to the Audio instance
 * @param[in] file_name full path to the file location on the storage
 * @returns same as audio_play_file(), or AudioErrorBusy if the sound was skipped
 */
AudioPlayResult audio_play_notification(Audio* instance, const char* file_name);

/**
 * @brief Play an audio stream (or a remote file) from an HTTP(S) server.
 *
 * Returns before the connection is made. The outcome is published later: AudioEventTypePlayStart
 * on success, AudioEventTypePlayEnd with an error on failure. A stream that has not started within
 * several seconds fails with AudioErrorTimeout.
 *
 * Redirects are not followed. A live stream (one with `icy-*` response headers) is reconnected
 * if it was interrupted.
 *
 * @param[in,out] instance pointer to the Audio instance
 * @param[in] url zero-terminated URL, starting with `http://` or `https://`,
 *                not longer than AUDIO_URL_LEN_MAX. Can be discarded after this call.
 * @returns result with AudioErrorUrl if the URL is not valid, AudioErrorNone otherwise
 */
AudioPlayResult audio_play_url(Audio* instance, const char* url);

/**
 * @brief Get the playback status.
 *
 * @note Does not wait for the audio service, even if it is busy.
 *
 * @param[in] instance pointer to the Audio instance
 * @returns current status
 */
AudioStatus audio_get_status(const Audio* instance);

/**
 * @brief Get the FuriState instance to follow the playback status.
 *
 * The contained item is of @ref AudioStatus type. Subscribers are only notified if it has changed.
 * The status is updated before the corresponding AudioEvent is published.
 *
 * @warning The subscribers are called from the audio service thread. They must use the status
 *          that was passed to them, and must not call audio_get_status() or any function that
 *          starts or stops a playback.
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
