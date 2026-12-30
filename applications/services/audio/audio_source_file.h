/**
 * @file audio_source_file.h
 * @brief AudioSource that reads a file from storage.
 */
#pragma once

#include "audio_source.h"

#include <storage/storage.h>

/**
 * @brief Open a file as an audio source.
 *
 * @param[in] storage pointer to the Storage instance
 * @param[in] path full path to the file
 * @returns pointer to the source, or @c NULL if the file could not be opened
 *          or is currently open for writing. Must be freed with audio_source_free().
 */
AudioSource* audio_source_file_alloc(Storage* storage, const char* path);
