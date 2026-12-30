/**
 * @file audio_source_i.h
 * @brief Interface of the AudioSource implementations.
 */
#pragma once

#include "audio_source.h"

typedef void (*AudioSourceFreeCallback)(AudioSource* instance);
typedef size_t (*AudioSourceReadCallback)(AudioSource* instance, void* data, size_t data_size);
typedef bool (*AudioSourceSkipCallback)(AudioSource* instance, size_t data_size);
typedef bool (*AudioSourceGetSizeCallback)(AudioSource* instance, uint64_t* size);

/** Contracts: see the public functions of the same names. */
typedef struct {
    AudioSourceFreeCallback free;
    AudioSourceReadCallback read;
    AudioSourceSkipCallback skip;
    AudioSourceGetSizeCallback get_size;
} AudioSourceInterface;

/** Must be the first member of each implementation. */
struct AudioSource {
    const AudioSourceInterface* interface;
};
