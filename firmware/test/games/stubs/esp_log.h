#pragma once
#include <stdio.h>
extern int g_log;
#define ESP_LOGI(t, ...) do { (void)t; if (g_log) { printf("%s: ", t); printf(__VA_ARGS__); puts(""); } } while (0)
#define ESP_LOGE(t, ...) do { (void)t; if (g_log) { printf("%s: ", t); printf(__VA_ARGS__); puts(""); } } while (0)
