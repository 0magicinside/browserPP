#pragma once
#include <lib/toolbox/level_duration.h>
#include <stdbool.h>
#include <stdint.h>

typedef struct SubGhzFileEncoderWorker SubGhzFileEncoderWorker;

SubGhzFileEncoderWorker* subghz_file_encoder_worker_alloc(void);
void subghz_file_encoder_worker_free(SubGhzFileEncoderWorker* instance);
bool subghz_file_encoder_worker_start(
    SubGhzFileEncoderWorker* instance,
    const char* file_path,
    const char* radio_device_name);
void subghz_file_encoder_worker_stop(SubGhzFileEncoderWorker* instance);
bool subghz_file_encoder_worker_is_running(SubGhzFileEncoderWorker* instance);
LevelDuration subghz_file_encoder_worker_get_level_duration(void* context);
