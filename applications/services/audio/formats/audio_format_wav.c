#include "audio_format_i.h"

#include <core/check.h>
#include <core/log.h>

#define TAG "AudioFormatWav"

#define AUDIO_FORMAT_WAV_ID_SIZE (4)
#define AUDIO_FORMAT_WAV_ID_RIFF "RIFF"
#define AUDIO_FORMAT_WAV_ID_WAVE "WAVE"
#define AUDIO_FORMAT_WAV_ID_FMT  "fmt "
#define AUDIO_FORMAT_WAV_ID_DATA "data"

#define AUDIO_FORMAT_WAV_TAG_UNKNOWN    (0x0000)
#define AUDIO_FORMAT_WAV_TAG_PCM        (0x0001)
#define AUDIO_FORMAT_WAV_TAG_EXTENSIBLE (0xFFFE)

#define AUDIO_FORMAT_WAV_GUID_SUFFIX_SIZE (14)

#define AUDIO_FORMAT_WAV_BITS_PER_SAMPLE (16)
#define AUDIO_FORMAT_WAV_MAX_CHUNKS      (64)
#define AUDIO_FORMAT_WAV_BUFFER_FRAMES   (1024U)

/* Set by the encoders that do not know the size in advance */
#define AUDIO_FORMAT_WAV_DATA_SIZE_UNKNOWN (UINT32_MAX)

typedef struct FURI_PACKED {
    char riff_id[AUDIO_FORMAT_WAV_ID_SIZE];
    uint32_t size;
    char wave_id[AUDIO_FORMAT_WAV_ID_SIZE];
} AudioFormatWavFileHeader;

typedef struct FURI_PACKED {
    char id[AUDIO_FORMAT_WAV_ID_SIZE];
    uint32_t size;
} AudioFormatWavChunkHeader;

typedef struct FURI_PACKED {
    uint16_t format_tag;
    uint16_t channels_count;
    uint32_t sample_rate;
    uint32_t byte_rate;
    uint16_t block_align;
    uint16_t bits_per_sample;
} AudioFormatWavFmt;

typedef struct FURI_PACKED {
    AudioFormatWavFmt base;
    uint16_t extension_size;
    uint16_t valid_bits_per_sample;
    uint32_t channel_mask;
    uint16_t sub_format_tag;
    uint8_t sub_format_guid_suffix[AUDIO_FORMAT_WAV_GUID_SUFFIX_SIZE];
} AudioFormatWavFmtExtensible;

#define AUDIO_FORMAT_WAV_EXTENSION_SIZE    \
    (sizeof(AudioFormatWavFmtExtensible) - \
     offsetof(AudioFormatWavFmtExtensible, valid_bits_per_sample))

/* The sub-format GUIDs of the classic encodings share these bytes, see KSDATAFORMAT_SUBTYPE_PCM */
static const uint8_t audio_format_wav_guid_suffix[AUDIO_FORMAT_WAV_GUID_SUFFIX_SIZE] =
    {0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71};

typedef struct {
    AudioFormat base;
    AudioSource* source;
    uint32_t remaining_size;
    bool is_endless;
    AudioFormatChannelCount channels_count;
    int16_t stereo_buffer[AUDIO_FORMAT_WAV_BUFFER_FRAMES * AudioFormatChannelCountStereo];
} AudioFormatWav;

static AudioFormat* audio_format_wav_alloc(AudioSource* source) {
    AudioFormatWav* instance = malloc(sizeof(AudioFormatWav));
    instance->source = source;

    return &instance->base;
}

static void audio_format_wav_free(AudioFormat* base) {
    furi_assert(base);
    free(base);
}

static bool audio_format_wav_id_equal(const char* id, const char* expected_id) {
    return memcmp(id, expected_id, AUDIO_FORMAT_WAV_ID_SIZE) == 0;
}

static bool audio_format_wav_check_file_header(AudioFormatWav* instance) {
    AudioFormatWavFileHeader header;

    const bool is_valid = audio_source_read(instance->source, &header, sizeof(header)) ==
                              sizeof(header) &&
                          audio_format_wav_id_equal(header.riff_id, AUDIO_FORMAT_WAV_ID_RIFF) &&
                          audio_format_wav_id_equal(header.wave_id, AUDIO_FORMAT_WAV_ID_WAVE);

    if(!is_valid) {
        FURI_LOG_E(TAG, "Not a WAV file");
    }

    return is_valid;
}

// Chunks are aligned to 2 bytes, the padding is not included in the size
static uint64_t audio_format_wav_get_padded_size(uint32_t chunk_size) {
    return (uint64_t)chunk_size + (chunk_size % 2);
}

static bool
    audio_format_wav_skip_chunk(AudioFormatWav* instance, uint32_t chunk_size, size_t read_size) {
    const size_t skip_size = (size_t)(audio_format_wav_get_padded_size(chunk_size) - read_size);
    const bool success = audio_source_skip(instance->source, skip_size);

    if(!success) {
        FURI_LOG_E(TAG, "Failed to skip chunk: %zu bytes", skip_size);
    }

    return success;
}

static uint16_t
    audio_format_wav_get_format_tag(const AudioFormatWavFmtExtensible* fmt, size_t fmt_size) {
    uint16_t format_tag = fmt->base.format_tag;

    if(format_tag == AUDIO_FORMAT_WAV_TAG_EXTENSIBLE) {
        if(fmt_size < sizeof(*fmt) || fmt->extension_size < AUDIO_FORMAT_WAV_EXTENSION_SIZE) {
            FURI_LOG_E(
                TAG,
                "Incomplete extensible format: chunk %zu, extension %u bytes",
                fmt_size,
                fmt->extension_size);
            format_tag = AUDIO_FORMAT_WAV_TAG_UNKNOWN;

        } else if(
            memcmp(
                fmt->sub_format_guid_suffix,
                audio_format_wav_guid_suffix,
                sizeof(audio_format_wav_guid_suffix)) != 0) {
            FURI_LOG_E(TAG, "Unknown sub-format GUID");
            format_tag = AUDIO_FORMAT_WAV_TAG_UNKNOWN;

        } else {
            format_tag = fmt->sub_format_tag;
        }
    }

    return format_tag;
}

static bool audio_format_wav_read_fmt(AudioFormatWav* instance, uint32_t chunk_size) {
    AudioFormatWavFmtExtensible fmt = {};
    const size_t fmt_size = MIN(chunk_size, sizeof(fmt));

    bool success = false;

    do {
        if(fmt_size < sizeof(fmt.base)) {
            FURI_LOG_E(TAG, "Format chunk is too small: %lu", chunk_size);
            break;
        }

        if(audio_source_read(instance->source, &fmt, fmt_size) != fmt_size) {
            FURI_LOG_E(TAG, "Failed to read format chunk");
            break;
        }

        if(!audio_format_wav_skip_chunk(instance, chunk_size, fmt_size)) {
            break;
        }

        const uint16_t format_tag = audio_format_wav_get_format_tag(&fmt, fmt_size);

        if(format_tag != AUDIO_FORMAT_WAV_TAG_PCM) {
            FURI_LOG_E(TAG, "Unsupported encoding: 0x%04X", format_tag);
            break;
        }

        if(fmt.base.channels_count != AudioFormatChannelCountMono &&
           fmt.base.channels_count != AudioFormatChannelCountStereo) {
            FURI_LOG_E(TAG, "Unsupported channel count: %u", fmt.base.channels_count);
            break;
        }

        if(fmt.base.sample_rate != AUDIO_FORMAT_SAMPLE_RATE) {
            FURI_LOG_E(TAG, "Unsupported sample rate: %lu", fmt.base.sample_rate);
            break;
        }

        if(fmt.base.bits_per_sample != AUDIO_FORMAT_WAV_BITS_PER_SAMPLE) {
            FURI_LOG_E(TAG, "Unsupported bit depth: %u", fmt.base.bits_per_sample);
            break;
        }

        if(fmt.base.block_align != fmt.base.channels_count * AUDIO_FORMAT_SAMPLE_SIZE) {
            FURI_LOG_E(TAG, "Invalid block alignment: %u", fmt.base.block_align);
            break;
        }

        instance->channels_count = fmt.base.channels_count;
        success = true;
    } while(false);

    return success;
}

static bool audio_format_wav_set_data_size(AudioFormatWav* instance, uint64_t data_size) {
    bool success = false;

    do {
        if(instance->channels_count == AudioFormatChannelCountUnknown) {
            FURI_LOG_E(TAG, "No format chunk before data");
            break;
        }

        const size_t frame_size = instance->channels_count * AUDIO_FORMAT_SAMPLE_SIZE;
        instance->remaining_size = data_size - (data_size % frame_size);

        if(instance->remaining_size == 0) {
            FURI_LOG_E(TAG, "Data chunk is empty");
            break;
        }

        success = true;
    } while(false);

    return success;
}

static bool audio_format_wav_open(AudioFormat* base) {
    furi_assert(base);
    AudioFormatWav* instance = (AudioFormatWav*)base;

    uint64_t source_size = UINT64_MAX;
    const bool is_size_known = audio_source_get_size(instance->source, &source_size);
    uint64_t offset = sizeof(AudioFormatWavFileHeader);

    bool success = false;
    bool should_continue = audio_format_wav_check_file_header(instance);

    for(size_t i = 0; should_continue; i++) {
        AudioFormatWavChunkHeader chunk;

        if(i == AUDIO_FORMAT_WAV_MAX_CHUNKS || offset + sizeof(chunk) > source_size ||
           audio_source_read(instance->source, &chunk, sizeof(chunk)) != sizeof(chunk)) {
            FURI_LOG_E(TAG, "Data chunk not found");
            break;
        }

        offset += sizeof(chunk);
        const uint64_t next_offset = offset + audio_format_wav_get_padded_size(chunk.size);

        if(audio_format_wav_id_equal(chunk.id, AUDIO_FORMAT_WAV_ID_DATA)) {
            instance->is_endless = !is_size_known &&
                                   chunk.size == AUDIO_FORMAT_WAV_DATA_SIZE_UNKNOWN;
            success =
                audio_format_wav_set_data_size(instance, MIN(chunk.size, source_size - offset));
            should_continue = false;

        } else if(next_offset > source_size) {
            FURI_LOG_E(TAG, "Chunk exceeds the data size: %lu", chunk.size);
            should_continue = false;

        } else if(audio_format_wav_id_equal(chunk.id, AUDIO_FORMAT_WAV_ID_FMT)) {
            should_continue = audio_format_wav_read_fmt(instance, chunk.size);

        } else {
            should_continue = audio_format_wav_skip_chunk(instance, chunk.size, 0);
        }

        offset = next_offset;
    }

    return success;
}

static size_t
    audio_format_wav_read_frames(AudioFormatWav* instance, int16_t* buffer, size_t frames_count) {
    const size_t frame_size = instance->channels_count * AUDIO_FORMAT_SAMPLE_SIZE;
    const size_t data_size = MIN(frames_count * frame_size, instance->remaining_size);
    const size_t read_size = audio_source_read(instance->source, buffer, data_size);

    if(read_size != data_size) {
        instance->remaining_size = 0;
    } else if(!instance->is_endless) {
        instance->remaining_size -= data_size;
    }

    return read_size / frame_size;
}

static size_t
    audio_format_wav_read_stereo(AudioFormatWav* instance, int16_t* samples, size_t samples_count) {
    size_t total_count = 0;

    while(total_count < samples_count && instance->remaining_size > 0) {
        const size_t frames_to_read =
            MIN(samples_count - total_count, AUDIO_FORMAT_WAV_BUFFER_FRAMES);

        const size_t frames_count =
            audio_format_wav_read_frames(instance, instance->stereo_buffer, frames_to_read);

        audio_format_mix_to_mono(instance->stereo_buffer, &samples[total_count], frames_count);
        total_count += frames_count;
    }

    return total_count;
}

static size_t audio_format_wav_read(AudioFormat* base, int16_t* samples, size_t samples_count) {
    furi_assert(base);
    AudioFormatWav* instance = (AudioFormatWav*)base;

    size_t total_count;

    if(instance->channels_count == AudioFormatChannelCountMono) {
        total_count = audio_format_wav_read_frames(instance, samples, samples_count);
    } else {
        total_count = audio_format_wav_read_stereo(instance, samples, samples_count);
    }

    return total_count;
}

static const char* const audio_format_wav_content_types[] =
    {"audio/wav", "audio/x-wav", "audio/wave", "audio/vnd.wave", NULL};

const AudioFormatInterface audio_format_wav = {
    .extension = ".wav",
    .content_types = audio_format_wav_content_types,
    .alloc = audio_format_wav_alloc,
    .free = audio_format_wav_free,
    .open = audio_format_wav_open,
    .read = audio_format_wav_read,
};
