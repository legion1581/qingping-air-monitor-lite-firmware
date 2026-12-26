#pragma once
#include <stddef.h>
#define ESP_OK 0
int settings_get_str(const char *k, char *b, size_t n);
int settings_set_str(const char *k, const char *v);
