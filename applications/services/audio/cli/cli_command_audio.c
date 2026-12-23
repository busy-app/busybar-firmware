#include "cli_command_audio.h"

#include <furi/furi.h>

#include <audio/audio.h>
#include <storage/storage.h>
#include <cli/args.h>

typedef enum {
    CliAudioCommandPlay,
    CliAudioCommandStop,
} CliAudioCommand;

static void audio_cli_command_print_usage(void) {
    printf("Usage:\r\n");
    printf("audio play <path>\r\n");
    printf("audio stop\r\n");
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
                printf("File path is required\r\n\n");
                audio_cli_command_print_usage();
                break;
            }
            if(!storage_file_exists(storage, furi_string_get_cstr(str_tmp))) {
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
        if(!audio_play_file(audio, furi_string_get_cstr(str_tmp)).is_success) {
            printf("Failed to play file %s\r\n", furi_string_get_cstr(str_tmp));
        }
    } else if(cmd == CliAudioCommandStop) {
        audio_stop(audio);
    }

    furi_record_close(RECORD_AUDIO);
    furi_record_close(RECORD_STORAGE);
    furi_string_free(str_tmp);
}
