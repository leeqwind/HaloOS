#pragma once
#include "halo.h"

#define MODEL_PROFILE_FAT "/HaloOS/model.cfg"
#define MODEL_PROFILE_PATH "/data" MODEL_PROFILE_FAT
#define MODEL_KEY_SAVE_NOTICE "API key queued for plaintext storage at " MODEL_PROFILE_PATH

extern bool remember_model_key;
bool settings_ready(void);
bool settings_has_disk(void);
const char *settings_status(void);
void settings_changed(void);
// FatFs calls run exclusively on the storage worker.
void settings_load(void);
bool settings_writeback(void);
