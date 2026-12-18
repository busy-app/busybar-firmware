#include "audio_format_i.h"

#include <core/check.h>
#include <core/log.h>

#include <minimp3.h>

#define TAG "AudioFormatMp3"

#define AUDIO_FORMAT_MP3_LAYER (3)

/* The decoder needs a complete frame and the header of the next one to synchronise.
 * The largest possible frame at 44100 Hz is 1045 bytes (320 kbps with padding). */
#define AUDIO_FORMAT_MP3_INPUT_SIZE     (4096)
#define AUDIO_FORMAT_MP3_INPUT_MIN_SIZE (2048)

#define AUDIO_FORMAT_MP3_MAX_GARBAGE_SIZE (32 * 1024)

#define AUDIO_FORMAT_MP3_ID3V1_ID   "TAG"
#define AUDIO_FORMAT_MP3_ID3V1_SIZE (128)

#define AUDIO_FORMAT_MP3_ID3V2_ID          "ID3"
#define AUDIO_FORMAT_MP3_ID3V2_FLAG_FOOTER (1U << 4)

#define AUDIO_FORMAT_MP3_ID3_ID_SIZE (3)

#define AUDIO_FORMAT_MP3_INFO_ID_CBR        "Info"
#define AUDIO_FORMAT_MP3_INFO_ID_VBR        "Xing"
#define AUDIO_FORMAT_MP3_INFO_ID_SIZE       (4)
#define AUDIO_FORMAT_MP3_INFO_OFFSET_MONO   (21)
#define AUDIO_FORMAT_MP3_INFO_OFFSET_STEREO (36)

typedef struct FURI_PACKED {
    char id[AUDIO_FORMAT_MP3_ID3_ID_SIZE];
    uint8_t version[2];
    uint8_t flags;
    uint8_t size[4];
} AudioFormatMp3Id3v2Header;

typedef struct {
    AudioSource* source;
    uint32_t remaining_size;
    uint32_t tail_size;

    mp3dec_t decoder;

    uint8_t input[AUDIO_FORMAT_MP3_INPUT_SIZE];
    size_t input_offset;
    size_t input_size;

    int16_t samples[MINIMP3_MAX_SAMPLES_PER_FRAME];
    size_t samples_offset;
    size_t samples_count;
} AudioFormatMp3;

static void* audio_format_mp3_alloc(AudioSource* source) {
    AudioFormatMp3* instance = malloc(sizeof(AudioFormatMp3));
    instance->source = source;

    return instance;
}

static void audio_format_mp3_free(AudioFormat* _instance) {
    furi_assert(_instance);
    free(_instance);
}

static uint32_t audio_format_mp3_get_id3v2_size(const AudioFormatMp3Id3v2Header* header) {
    uint32_t tag_size = 0;

    if(memcmp(header->id, AUDIO_FORMAT_MP3_ID3V2_ID, sizeof(header->id)) == 0) {
        // Only the lower 7 bits of each byte are used
        for(size_t i = 0; i < COUNT_OF(header->size); i++) {
            tag_size = (tag_size << 7) | (header->size[i] & 0x7F);
        }

        tag_size += sizeof(*header);

        if(header->flags & AUDIO_FORMAT_MP3_ID3V2_FLAG_FOOTER) {
            tag_size += sizeof(*header);
        }
    }

    return tag_size;
}

/* The last bytes of the data are read separately as they may contain an ID3v1 tag. */
static bool audio_format_mp3_skip_tags(AudioFormatMp3* instance) {
    const uint32_t source_size = audio_source_get_size(instance->source);
    AudioFormatMp3Id3v2Header header;

    bool success = false;

    do {
        if(source_size <= sizeof(header)) {
            FURI_LOG_E(TAG, "No audio data");
            break;
        }

        if(audio_source_read(instance->source, &header, sizeof(header)) != sizeof(header)) {
            FURI_LOG_E(TAG, "Failed to read header");
            break;
        }

        const uint32_t id3v2_size = audio_format_mp3_get_id3v2_size(&header);

        if(id3v2_size >= source_size) {
            FURI_LOG_E(TAG, "No audio data");
            break;
        }

        if(id3v2_size == 0) {
            memcpy(instance->input, &header, sizeof(header));
            instance->input_size = sizeof(header);

        } else if(!audio_source_skip(instance->source, id3v2_size - sizeof(header))) {
            FURI_LOG_E(TAG, "Failed to skip ID3v2 tag: %lu bytes", id3v2_size);
            break;
        }

        const uint32_t unread_size = source_size - MAX(id3v2_size, sizeof(header));

        instance->tail_size = MIN(unread_size, (uint32_t)AUDIO_FORMAT_MP3_ID3V1_SIZE);
        instance->remaining_size = unread_size - instance->tail_size;
        success = true;
    } while(false);

    return success;
}

static void audio_format_mp3_read_input(AudioFormatMp3* instance) {
    const size_t data_size =
        MIN(sizeof(instance->input) - instance->input_size, instance->remaining_size);
    const size_t read_size =
        audio_source_read(instance->source, &instance->input[instance->input_size], data_size);

    if(read_size == data_size) {
        instance->remaining_size -= data_size;
    } else {
        instance->remaining_size = 0;
        instance->tail_size = 0;
    }

    instance->input_size += read_size;
}

/* An ID3v1 tag must not reach the decoder: it would drop the last frame, as no valid header follows it. */
static void audio_format_mp3_read_tail(AudioFormatMp3* instance) {
    uint8_t* tail = &instance->input[instance->input_size];
    const size_t read_size = audio_source_read(instance->source, tail, instance->tail_size);
    const bool is_id3v1 = read_size == AUDIO_FORMAT_MP3_ID3V1_SIZE &&
                          memcmp(tail, AUDIO_FORMAT_MP3_ID3V1_ID, AUDIO_FORMAT_MP3_ID3_ID_SIZE) ==
                              0;

    if(!is_id3v1) {
        instance->input_size += read_size;
    }

    instance->tail_size = 0;
}

static size_t audio_format_mp3_fill_input(AudioFormatMp3* instance) {
    const size_t available_size = instance->input_size - instance->input_offset;

    if(available_size < AUDIO_FORMAT_MP3_INPUT_MIN_SIZE &&
       (instance->remaining_size > 0 || instance->tail_size > 0)) {
        memmove(instance->input, &instance->input[instance->input_offset], available_size);
        instance->input_offset = 0;
        instance->input_size = available_size;

        if(instance->remaining_size > 0) {
            audio_format_mp3_read_input(instance);
        }

        const size_t free_size = sizeof(instance->input) - instance->input_size;

        if(instance->remaining_size == 0 && instance->tail_size > 0 &&
           instance->tail_size <= free_size) {
            audio_format_mp3_read_tail(instance);
        }
    }

    return instance->input_size - instance->input_offset;
}

/* If samples is NULL, the frame is located, but neither decoded nor consumed. */
static size_t audio_format_mp3_next_frame(
    AudioFormatMp3* instance,
    int16_t* samples,
    mp3dec_frame_info_t* info) {
    size_t samples_count = 0;
    size_t garbage_size = 0;

    while(samples_count == 0 && garbage_size < AUDIO_FORMAT_MP3_MAX_GARBAGE_SIZE) {
        const size_t available_size = audio_format_mp3_fill_input(instance);

        if(available_size == 0) {
            break;
        }

        samples_count = mp3dec_decode_frame(
            &instance->decoder,
            &instance->input[instance->input_offset],
            available_size,
            samples,
            info);

        if(samples_count == 0 || samples != NULL) {
            instance->input_offset += info->frame_bytes;
            garbage_size += info->frame_bytes;
        }
    }

    return samples_count;
}

static bool audio_format_mp3_is_supported(const mp3dec_frame_info_t* info) {
    bool is_supported = false;

    do {
        if(info->layer != AUDIO_FORMAT_MP3_LAYER) {
            FURI_LOG_E(TAG, "Unsupported layer: %d", info->layer);
            break;
        }

        if(info->hz != AUDIO_FORMAT_SAMPLE_RATE) {
            FURI_LOG_E(TAG, "Unsupported sample rate: %d", info->hz);
            break;
        }

        is_supported = true;
    } while(false);

    return is_supported;
}

/* Encoders may store stream information in the first frame, which decodes to silence. */
static void
    audio_format_mp3_skip_info_frame(AudioFormatMp3* instance, const mp3dec_frame_info_t* info) {
    const size_t id_offset = info->frame_offset + (info->channels == AUDIO_FORMAT_CHANNELS_MONO ?
                                                       AUDIO_FORMAT_MP3_INFO_OFFSET_MONO :
                                                       AUDIO_FORMAT_MP3_INFO_OFFSET_STEREO);

    if(id_offset + AUDIO_FORMAT_MP3_INFO_ID_SIZE <= (size_t)info->frame_bytes) {
        const uint8_t* id = &instance->input[instance->input_offset + id_offset];

        if(memcmp(id, AUDIO_FORMAT_MP3_INFO_ID_CBR, AUDIO_FORMAT_MP3_INFO_ID_SIZE) == 0 ||
           memcmp(id, AUDIO_FORMAT_MP3_INFO_ID_VBR, AUDIO_FORMAT_MP3_INFO_ID_SIZE) == 0) {
            instance->input_offset += info->frame_bytes;
        }
    }
}

static bool audio_format_mp3_decode_frame(AudioFormatMp3* instance) {
    mp3dec_frame_info_t info;
    const size_t samples_count = audio_format_mp3_next_frame(instance, instance->samples, &info);
    const bool success = samples_count > 0 && audio_format_mp3_is_supported(&info);

    if(success && info.channels == AUDIO_FORMAT_CHANNELS_STEREO) {
        audio_format_mix_to_mono(instance->samples, instance->samples, samples_count);
    }

    instance->samples_offset = 0;
    instance->samples_count = success ? samples_count : 0;

    return success;
}

static bool audio_format_mp3_open(AudioFormat* _instance) {
    furi_assert(_instance);
    AudioFormatMp3* instance = _instance;

    bool success = false;

    do {
        if(!audio_format_mp3_skip_tags(instance)) {
            break;
        }

        mp3dec_init(&instance->decoder);

        mp3dec_frame_info_t info;
        if(audio_format_mp3_next_frame(instance, NULL, &info) == 0) {
            FURI_LOG_E(TAG, "No MP3 frames found");
            break;
        }

        if(!audio_format_mp3_is_supported(&info)) {
            break;
        }

        audio_format_mp3_skip_info_frame(instance, &info);
        mp3dec_init(&instance->decoder);

        // Valid headers do not guarantee valid data, the decoded samples are kept for reading
        if(!audio_format_mp3_decode_frame(instance)) {
            FURI_LOG_E(TAG, "No decodable MP3 frames found");
            break;
        }

        success = true;
    } while(false);

    return success;
}

static size_t
    audio_format_mp3_read(AudioFormat* _instance, int16_t* samples, size_t samples_count) {
    furi_assert(_instance);
    AudioFormatMp3* instance = _instance;

    size_t total_count = 0;

    while(total_count < samples_count) {
        if(instance->samples_offset == instance->samples_count &&
           !audio_format_mp3_decode_frame(instance)) {
            break;
        }

        const size_t count =
            MIN(samples_count - total_count, instance->samples_count - instance->samples_offset);

        memcpy(
            &samples[total_count],
            &instance->samples[instance->samples_offset],
            count * AUDIO_FORMAT_SAMPLE_SIZE);

        instance->samples_offset += count;
        total_count += count;
    }

    return total_count;
}

const AudioFormatInterface audio_format_mp3 = {
    .extension = ".mp3",
    .alloc = audio_format_mp3_alloc,
    .free = audio_format_mp3_free,
    .open = audio_format_mp3_open,
    .read = audio_format_mp3_read,
};
