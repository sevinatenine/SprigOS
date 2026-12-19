/* syntax-check stand-in for pico/stdlib.h */
#pragma once
#include <stdint.h>
typedef uint64_t absolute_time_t;
static inline absolute_time_t get_absolute_time(void) { return 0; }
static inline uint32_t to_ms_since_boot(absolute_time_t t) { return (uint32_t)t; }
static inline uint64_t time_us_64(void) { return 0; }
static inline void sleep_us(uint64_t u) { (void)u; }
