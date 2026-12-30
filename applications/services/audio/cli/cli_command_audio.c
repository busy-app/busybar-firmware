#include "cli_command_audio.h"

#include <audio/audio.h>
#include <storage/storage.h>

#include <cli/args.h>

typedef enum {
    CliAudioCommandPlay,
    CliAudioCommandStop,
} CliAudioCommand;

static void audio_cli_command_print_usage(void) {
    printf("Usage:\r\n");
    printf("audio play <path|url>\r\n");
    printf("audio stop\r\n");
}

static bool audio_cli_command_is_url(const char* path) {
    return strstr(path, "://") != NULL;
}

static bool audio_cli_command_play(Audio* audio, const char* path) {
    AudioPlayResult result;

    if(audio_cli_command_is_url(path)) {
        result = audio_play_url(audio, path);
    } else {
        result = audio_play_file(audio, path);
    }

    return result.error == AudioErrorNone;
}

void cli_command_audio(PipeSide* pipe, FuriString* args, void* context) {
    UNUSED(pipe);
    UNUSED(context);

    FuriString* str_tmp = furi_string_alloc();
    CliAudioCommand cmd = CliAudioCommandPlay;
    Storage* storage = furi_record_open(RECORD_STORAGE);

    bool parsed = false;
    do {
        if(!args_read_string_and_trim(args, str_tmp)) {
            printf("Command is required\r\n\n");
            audio_cli_command_print_usage();
            break;
        }

        if(furi_string_cmp_str(str_tmp, "play") == 0) {
            cmd = CliAudioCommandPlay;
        } else if(furi_string_cmp_str(str_tmp, "stop") == 0) {
            cmd = CliAudioCommandStop;
        } else {
            printf("Invalid command %s\r\n", furi_string_get_cstr(str_tmp));
            audio_cli_command_print_usage();
            break;
        }

        if(cmd == CliAudioCommandPlay) {
            if(!args_read_string_and_trim(args, str_tmp)) {
                printf("File path or URL is required\r\n\n");
                audio_cli_command_print_usage();
                break;
            }
            if(!audio_cli_command_is_url(furi_string_get_cstr(str_tmp)) &&
               !storage_file_exists(storage, furi_string_get_cstr(str_tmp))) {
                printf("File %s does not exist\r\n", furi_string_get_cstr(str_tmp));
                break;
            }
        }
        parsed = true;
    } while(false);

    if(!parsed) {
        furi_string_free(str_tmp);
        furi_record_close(RECORD_STORAGE);
        return;
    }

    Audio* audio = furi_record_open(RECORD_AUDIO);
    if(cmd == CliAudioCommandPlay) {
        if(!audio_cli_command_play(audio, furi_string_get_cstr(str_tmp))) {
            printf("Failed to play %s\r\n", furi_string_get_cstr(str_tmp));
        }
    } else if(cmd == CliAudioCommandStop) {
        audio_stop(audio);
    }

    furi_record_close(RECORD_AUDIO);
    furi_record_close(RECORD_STORAGE);
    furi_string_free(str_tmp);
}
