/**
 * @file audio_source_i.h
 * @brief Interface to be implemented by every type of AudioSource.
 */
#pragma once

#include "audio_source.h"

typedef void (*AudioSourceFreeCallback)(AudioSource* instance);
typedef size_t (*AudioSourceReadCallback)(AudioSource* instance, void* data, size_t data_size);
typedef bool (*AudioSourceSkipCallback)(AudioSource* instance, size_t data_size);
typedef bool (*AudioSourceGetSizeCallback)(AudioSource* instance, uint64_t* size);

/** See the public functions of the same names for the contracts. */
typedef struct {
    AudioSourceFreeCallback free;
    AudioSourceReadCallback read;
    AudioSourceSkipCallback skip;
    AudioSourceGetSizeCallback get_size;
} AudioSourceInterface;

/** Must be the first member of every implementation. */
struct AudioSource {
    const AudioSourceInterface* interface;
};
