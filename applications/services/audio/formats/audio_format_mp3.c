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

#define AUDIO_FORMAT_MP3_APE_ID              "APETAGEX"
#define AUDIO_FORMAT_MP3_APE_ID_SIZE         (8)
#define AUDIO_FORMAT_MP3_APE_FLAG_HAS_HEADER (1UL << 31)
#define AUDIO_FORMAT_MP3_APE_FLAG_IS_HEADER  (1UL << 29)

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

/* The optional APE header has the same layout and precedes the items */
typedef struct FURI_PACKED {
    char id[AUDIO_FORMAT_MP3_APE_ID_SIZE];
    uint32_t version;
    uint32_t size; /* items and footer, without the header */
    uint32_t items_count;
    uint32_t flags;
    uint8_t reserved[8];
} AudioFormatMp3ApeFooter;

/* An APE tag is usually followed by an ID3v1 tag when both are present */
#define AUDIO_FORMAT_MP3_TRAILER_SIZE \
    (AUDIO_FORMAT_MP3_ID3V1_SIZE + sizeof(AudioFormatMp3ApeFooter))

typedef struct {
    AudioFormat base;
    AudioSource* source;
    bool is_size_known;
    uint32_t audio_size;
    uint32_t remaining_size;
    uint32_t trailer_size;

    mp3dec_t decoder;

    uint8_t input[AUDIO_FORMAT_MP3_INPUT_SIZE];
    size_t input_offset;
    size_t input_size;

    int16_t samples[MINIMP3_MAX_SAMPLES_PER_FRAME];
    size_t samples_offset;
    size_t samples_count;
} AudioFormatMp3;

static AudioFormat* audio_format_mp3_alloc(AudioSource* source) {
    AudioFormatMp3* instance = malloc(sizeof(AudioFormatMp3));
    instance->source = source;

    return &instance->base;
}

static void audio_format_mp3_free(AudioFormat* base) {
    furi_assert(base);
    free(base);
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

/* The data ends at the end of the file, an ID3v1 tag, if any, follows an APE tag. An APE tag may
 * extend before the start of the data, it is validated against the size of the audio data. */
static uint32_t audio_format_mp3_get_trailing_tags_size(
    const uint8_t* data,
    size_t data_size,
    uint32_t audio_size) {
    size_t end = data_size;
    uint32_t tags_size = 0;

    if(end >= AUDIO_FORMAT_MP3_ID3V1_SIZE && memcmp(
                                                 &data[end - AUDIO_FORMAT_MP3_ID3V1_SIZE],
                                                 AUDIO_FORMAT_MP3_ID3V1_ID,
                                                 AUDIO_FORMAT_MP3_ID3_ID_SIZE) == 0) {
        end -= AUDIO_FORMAT_MP3_ID3V1_SIZE;
        tags_size += AUDIO_FORMAT_MP3_ID3V1_SIZE;
    }

    AudioFormatMp3ApeFooter footer;

    if(end >= sizeof(footer)) {
        memcpy(&footer, &data[end - sizeof(footer)], sizeof(footer));

        if(memcmp(footer.id, AUDIO_FORMAT_MP3_APE_ID, sizeof(footer.id)) == 0) {
            const uint64_t ape_size =
                (uint64_t)footer.size +
                ((footer.flags & AUDIO_FORMAT_MP3_APE_FLAG_HAS_HEADER) ? sizeof(footer) : 0);

            if(footer.size < sizeof(footer) || ape_size > audio_size - tags_size) {
                FURI_LOG_W(TAG, "Ignoring invalid APE tag: %lu bytes", footer.size);
            } else {
                tags_size += ape_size;
            }
        }
    }

    return tags_size;
}

/* The tag must end at the end of the data, or right before an ID3v1 tag. */
static bool
    audio_format_mp3_is_ape_header(const uint8_t* data, uint32_t data_offset, uint32_t audio_size) {
    bool is_header = false;

    if(memcmp(data, AUDIO_FORMAT_MP3_APE_ID, AUDIO_FORMAT_MP3_APE_ID_SIZE) == 0) {
        AudioFormatMp3ApeFooter header;
        memcpy(&header, data, sizeof(header));

        const uint64_t tag_end = (uint64_t)data_offset + sizeof(header) + header.size;

        is_header = (header.flags & AUDIO_FORMAT_MP3_APE_FLAG_IS_HEADER) &&
                    header.size >= sizeof(header) &&
                    (tag_end == audio_size || tag_end + AUDIO_FORMAT_MP3_ID3V1_SIZE == audio_size);
    }

    return is_header;
}

/* Returns the input offset of a leading APE tag header, or the input size if there is none. */
static size_t audio_format_mp3_find_ape_header(const AudioFormatMp3* instance) {
    const uint32_t read_offset =
        instance->audio_size - instance->remaining_size - instance->trailer_size;
    const uint32_t input_start_offset = read_offset - instance->input_size;

    size_t header_input_offset = instance->input_size;

    for(size_t i = instance->input_offset;
        i + sizeof(AudioFormatMp3ApeFooter) <= instance->input_size;
        i++) {
        if(audio_format_mp3_is_ape_header(
               &instance->input[i], input_start_offset + i, instance->audio_size)) {
            header_input_offset = i;
            break;
        }
    }

    return header_input_offset;
}

/* The last bytes of the data are read separately as they may contain trailing tags. If the size of
 * the data is not known, neither is the position of the tags: all data is passed to the decoder. */
static bool audio_format_mp3_skip_id3v2(AudioFormatMp3* instance) {
    uint64_t source_size = UINT64_MAX;
    instance->is_size_known = audio_source_get_size(instance->source, &source_size);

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

        if(instance->is_size_known) {
            const uint32_t unread_size = source_size - MAX(id3v2_size, sizeof(header));

            instance->audio_size = source_size - id3v2_size;
            instance->trailer_size = MIN(unread_size, (uint32_t)AUDIO_FORMAT_MP3_TRAILER_SIZE);
            instance->remaining_size = unread_size - instance->trailer_size;
        } else {
            instance->remaining_size = UINT32_MAX;
        }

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
        instance->remaining_size -= instance->is_size_known ? data_size : 0;
    } else {
        instance->remaining_size = 0;
        instance->trailer_size = 0;
    }

    instance->input_size += read_size;

    if(instance->is_size_known) {
        /* A tag that does not fit into the trailer would reach the decoder before its footer is
         * read. Most tags also have a header, which is found before the decoder gets to it. */
        const size_t ape_header_offset = audio_format_mp3_find_ape_header(instance);

        if(ape_header_offset < instance->input_size) {
            instance->input_size = ape_header_offset;
            instance->remaining_size = 0;
            instance->trailer_size = 0;
        }
    }
}

/* Tags must not reach the decoder: as no valid frame header follows the last frame, it would be
 * dropped, together with every frame of a short file. */
static void audio_format_mp3_read_trailer(AudioFormatMp3* instance) {
    const size_t trailer_size = instance->trailer_size;
    const size_t read_size =
        audio_source_read(instance->source, &instance->input[instance->input_size], trailer_size);

    instance->input_size += read_size;
    instance->trailer_size = 0;

    if(read_size == trailer_size) {
        const size_t unread_size = instance->input_size - instance->input_offset;
        const uint32_t tags_size = audio_format_mp3_get_trailing_tags_size(
            &instance->input[instance->input_offset], unread_size, instance->audio_size);

        if(tags_size > unread_size) {
            FURI_LOG_W(
                TAG,
                "Tags already passed to the decoder: %lu of %zu bytes",
                tags_size,
                unread_size);
        }

        instance->input_size -= MIN(tags_size, unread_size);
    }
}

static size_t audio_format_mp3_fill_input(AudioFormatMp3* instance) {
    const size_t available_size = instance->input_size - instance->input_offset;

    if(available_size < AUDIO_FORMAT_MP3_INPUT_MIN_SIZE &&
       (instance->remaining_size > 0 || instance->trailer_size > 0)) {
        memmove(instance->input, &instance->input[instance->input_offset], available_size);
        instance->input_offset = 0;
        instance->input_size = available_size;

        if(instance->remaining_size > 0) {
            audio_format_mp3_read_input(instance);
        }

        const size_t free_size = sizeof(instance->input) - instance->input_size;

        if(instance->remaining_size == 0 && instance->trailer_size > 0 &&
           instance->trailer_size <= free_size) {
            audio_format_mp3_read_trailer(instance);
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
    const size_t id_offset = info->frame_offset + (info->channels == AudioFormatChannelCountMono ?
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

    if(success && info.channels == AudioFormatChannelCountStereo) {
        audio_format_mix_to_mono(instance->samples, instance->samples, samples_count);
    }

    instance->samples_offset = 0;
    instance->samples_count = success ? samples_count : 0;

    return success;
}

static bool audio_format_mp3_open(AudioFormat* base) {
    furi_assert(base);
    AudioFormatMp3* instance = (AudioFormatMp3*)base;

    bool success = false;

    do {
        if(!audio_format_mp3_skip_id3v2(instance)) {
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

static size_t audio_format_mp3_read(AudioFormat* base, int16_t* samples, size_t samples_count) {
    furi_assert(base);
    AudioFormatMp3* instance = (AudioFormatMp3*)base;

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

static const char* const audio_format_mp3_content_types[] =
    {"audio/mpeg", "audio/mp3", "audio/x-mpeg", "audio/x-mp3", NULL};

const AudioFormatInterface audio_format_mp3 = {
    .extension = ".mp3",
    .content_types = audio_format_mp3_content_types,
    .alloc = audio_format_mp3_alloc,
    .free = audio_format_mp3_free,
    .open = audio_format_mp3_open,
    .read = audio_format_mp3_read,
};
