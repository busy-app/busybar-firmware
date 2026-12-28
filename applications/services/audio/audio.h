/**
 * @file audio.h
 *
 * @brief APIs for playing audio (e.g. files from MMC storage).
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
