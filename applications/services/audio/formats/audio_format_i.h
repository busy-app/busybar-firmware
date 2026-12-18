/**
 * @file audio_format_i.h
 * @brief Private common functions and types for AutioFormat decoders.
 */
#pragma once

#include "audio_format.h"

/**
 * @brief Number of channels in mono/stereo formats.
 */
typedef enum {
    AudioFormatChannelCountUnknown = 0,
    AudioFormatChannelCountMono = 1,
    AudioFormatChannelCountStereo = 2,
} AudioFormatChannelCount;

/**
 * @brief Mix interleaved stereo samples down to mono.
 *
 * @param[in] stereo pointer to the source buffer (2 * frames_count samples)
 * @param[out] mono pointer to the output buffer (frames_count samples), can be equal to @p stereo
 * @param[in] frames_count number of left-right sample pairs
 */
void audio_format_mix_to_mono(const int16_t* stereo, int16_t* mono, size_t frames_count);
