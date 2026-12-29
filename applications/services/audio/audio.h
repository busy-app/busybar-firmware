/**
 * @file audio.h
 *
 * @brief APIs for playing audio (files from MMC storage and network streams).
 *
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <core/pubsub.h>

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
 * @brief Result of a request to start a playback.
 */
typedef struct {
    bool is_success; /**< Whether the playback was accepted */
    AudioPlaybackId playback_id; /**< Identifier of the new playback, only valid on success */
} AudioPlayResult;

/**
 * @brief What is being played now.
 */
typedef enum {
    AudioStateIdle, /**< Nothing is played */
    AudioStateConnecting, /**< A stream is being started or reconnected */
    AudioStatePlaying, /**< A file or a stream is being played */
    AudioStateError, /**< Nothing is played, the last playback was a stream that has failed */
    AudioStateMax, /**< Number of states */
} AudioState;

/**
 * @brief The reasons why a stream can fail.
 */
typedef enum {
    AudioErrorNone, /**< No error */
    AudioErrorConnection, /**< Could not connect to the server, or no valid response */
    AudioErrorRedirect, /**< The server responded with a redirect, which is not supported */
    AudioErrorHttpStatus, /**< The server responded with an error */
    AudioErrorFormat, /**< The data is invalid or its format is not supported */
    AudioErrorInterrupted, /**< The connection was lost before the end of the data */
    AudioErrorMax, /**< Number of reasons */
} AudioError;

/**
 * @brief Playback status.
 */
typedef struct {
    AudioState state; /**< Current state */
    AudioError error; /**< Reason of the failure, only valid for AudioStateError */
} AudioStatus;

/**
 * @brief The types of events that can occur.
 */
typedef enum {
    AudioEventTypeVolumeUpdate, /**< Volume has been changed */
    AudioEventTypePlayEnd, /**< Playback ended, was stopped or replaced before it started */
    AudioEventTypeMax, /**< Number of event types */
} AudioEventType;

/**
 * @brief Data of an AudioEventTypePlayEnd event.
 */
typedef struct {
    AudioPlaybackId playback_id; /**< Playback that ended */
} AudioEventPlayEnd;

/**
 * @brief Audio event structure emitted by the PubSub.
 */
typedef struct {
    AudioEventType type; /**< The event type, selects the valid union member */
    union {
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
 * The format is selected by the file extension (case-insensitive):
 * - `.snd`: raw 16-bit LE mono samples without a header, 44100 Hz
 * - `.wav`: 16-bit PCM, mono or stereo, 44100 Hz
 * - `.mp3`: MPEG-1 Layer III, mono or stereo, 44100 Hz
 *
 * Stereo files are mixed down to mono. Files with other extensions or parameters are rejected.
 *
 * If this function is called when a file is already playing, the new file
 * will start playing immediately without waiting for the playback to end.
 * If the new file is rejected, the current playback is not affected.
 *
 * Exactly one AudioEventTypePlayEnd event with the returned identifier is published for every
 * accepted file, including files that were stopped or replaced by a newer one before
 * they started playing.
 *
 * @param[in,out] instance pointer to the Audio instance
 * @param[in] file_name full path to the file location on the storage
 * @returns result with @c is_success set if the file is valid and will be played,
 *          cleared if it could not be opened, is being written to, or is not supported
 */
AudioPlayResult audio_play_file(Audio* instance, const char* file_name);

/**
 * @brief Play an audio stream (or a remote file) from an HTTP(S) server.
 *
 * The format is selected by the content type, or by the extension if the type is not known:
 * - `audio/wav`, `.wav`: 16-bit PCM, mono or stereo, 44100 Hz
 * - `audio/mpeg`, `.mp3`: MPEG-1 Layer III, mono or stereo, 44100 Hz
 *
 * Redirects are not followed. A live stream (one with `icy-*` response headers) is reconnected
 * if it was interrupted.
 *
 * Returns before the connection is made: whether the stream can be played becomes known later,
 * see audio_get_status().
 *
 * Replaces the current playback right away, and is itself replaced by any newer one. Publishes
 * exactly one AudioEventTypePlayEnd event, like audio_play_file(), including on failure.
 *
 * @param[in,out] instance pointer to the Audio instance
 * @param[in] url zero-terminated URL, starting with `http://` or `https://`,
 *                not longer than AUDIO_URL_LEN_MAX. Can be discarded after this call.
 * @returns result with @c is_success cleared if the URL is not valid, set otherwise
 */
AudioPlayResult audio_play_url(Audio* instance, const char* url);

/**
 * @brief Get the playback status.
 *
 * The error is kept until the next playback is started or audio_stop() is called.
 *
 * @param[in,out] instance pointer to the Audio instance
 * @returns current status
 */
AudioStatus audio_get_status(Audio* instance);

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
