#pragma once
#include <stdbool.h>
bool mock_load(const char *path);
bool mock_save(const char *path);
void mock_erase(void);
bool mock_sd_load(const char *path);
bool mock_sd_save(const char *path);
