/* JerryScript port layer for the RP2040 (the stock "default" port needs a POSIX libc). */
#include "jerryscript.h"
#include "jerryscript-port.h"
#include "sprig.h"
#include "pico/stdlib.h"
#include "hardware/watchdog.h"

void jerry_port_fatal(jerry_fatal_code_t code) {
  /* JerryScript gave up (out of memory is the usual cause): say so, then reboot back into the launcher */
  gfx_clear(RGB(120, 0, 0));
  gfx_text(14, 40, "JS ENGINE CRASH", RGB(255, 255, 255));
  char b[24]; b[0] = 'C'; b[1] = 'O'; b[2] = 'D'; b[3] = 'E'; b[4] = ' ';
  int n = (int)code, i = 5; if (n >= 100) b[i++] = (char)('0' + n / 100 % 10); if (n >= 10) b[i++] = (char)('0' + n / 10 % 10); b[i++] = (char)('0' + n % 10); b[i] = 0;
  gfx_text(14, 54, b, RGB(255, 200, 200));
  gfx_text(14, 70, n == 10 ? "OUT OF MEMORY" : "REBOOTING", RGB(255, 200, 200));
  gfx_flush();
  sleep_ms(2500);
  watchdog_reboot(0, 0, 0);
  for (;;) {}
}
void jerry_port_log(jerry_log_level_t level, const char *format, ...) { (void)level; (void)format; }
void jerry_port_print_char(char c) { (void)c; }
double jerry_port_get_local_time_zone_adjustment(double unix_ms, bool is_utc) { (void)unix_ms; (void)is_utc; return 0.0; }
double jerry_port_get_current_time(void) { return (double)(time_us_64() / 1000u); }
jerry_value_t jerry_port_get_native_module(jerry_value_t name) { (void)name; return jerry_create_undefined(); }
size_t jerry_port_normalize_path(const char *in_path_p, char *out_buf_p, size_t out_buf_size, char *base_file_p) { (void)in_path_p; (void)out_buf_p; (void)out_buf_size; (void)base_file_p; return 0; }
uint8_t *jerry_port_read_source(const char *file_name_p, size_t *out_size_p) { (void)file_name_p; (void)out_size_p; return NULL; }
void jerry_port_release_source(uint8_t *buffer_p) { (void)buffer_p; }
void jerry_port_track_promise_rejection(const jerry_value_t promise, const jerry_promise_rejection_operation_t operation) { (void)promise; (void)operation; }
