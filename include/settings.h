#pragma once
#include "halo.h"

extern bool remember_model_key;
bool settings_ready(void);
bool settings_has_disk(void);
const char *settings_status(void);
void settings_changed(void);
// FatFs calls run exclusively on the storage worker.
void settings_load(void);
bool settings_writeback(void);
