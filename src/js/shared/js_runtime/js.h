#pragma once
/* SprigOS version of spade's js.h: sets up the JerryScript globals, runs engine.js + the game, and calls the
 * press / frame callbacks that engine.js registers. Parse/run errors land in errorbuf and are drawn on screen. */
#include "jerryscript.h"
#include "jerryxx.h"
#include "shared/sprig_engine/module_native.h"
#include "shared/sprig_engine/base_engine.h"
#include "shared/sprig_engine/script.h"

JERRYXX_FUN(console_log) {
  jerryxx_print_value(JERRYXX_GET_ARG(0));
  return jerry_create_undefined();
}
static struct {
  jerry_value_t press_cb, frame_cb;
} spade_state = {0};

static bool js_failed;

static bool parse_and_run_code(const char *tag, const char *code, size_t code_len) {
  jerry_value_t parsed_code = jerry_parse((const jerry_char_t *)tag, strlen(tag), (const jerry_char_t *)code, code_len, JERRY_PARSE_STRICT_MODE);
  if (jerry_value_is_error(parsed_code)) {
    errorbuf_color = color16(255, 60, 60);
    jerryxx_print_error(parsed_code, 1);
    jerry_release_value(parsed_code);
    return false;
  }
  jerry_value_t ret_value = jerry_run(parsed_code);
  jerry_release_value(parsed_code);
  if (jerry_value_is_error(ret_value)) {
    errorbuf_color = color16(255, 60, 60);
    jerryxx_print_error(ret_value, 1);
    jerry_release_value(ret_value);
    return false;
  }
  jerry_release_value(ret_value);
  return true;
}

static bool js_run(const char *game_code, size_t game_len) {
  jerry_value_t global_object = jerry_get_global_object();
  { /* console */
    jerry_value_t console_obj = jerry_create_object();
    jerryxx_set_property_function(console_obj, "log", console_log);
    jerryxx_set_property_function(console_obj, "error", console_log);
    jerry_value_t prop_console = jerry_create_string((const jerry_char_t *)"console");
    jerry_release_value(jerry_set_property(global_object, prop_console, console_obj));
    jerry_release_value(prop_console);
    jerry_release_value(console_obj);
  }
  { /* native: the C half of the Sprig engine */
    jerry_value_t native_obj = jerry_create_object();
    module_native_init(native_obj);
    jerry_value_t prop_native = jerry_create_string((const jerry_char_t *)"native");
    jerry_release_value(jerry_set_property(global_object, prop_native, native_obj));
    jerry_release_value(prop_native);
    jerry_release_value(native_obj);
  }
  jerry_release_value(global_object);

  if (!parse_and_run_code("engine", engine_script, sizeof(engine_script) - 1)) return false;
  return parse_and_run_code("game", game_code, game_len);
}

static void js_promises(void) {
  static int aborted = 0;
  if (aborted) return;
  for (;;) {
    jerry_value_t job_value = jerry_run_all_enqueued_jobs();
    if (jerry_value_is_error(job_value)) {
      errorbuf_color = color16(255, 60, 60);
      jerryxx_print_error(job_value, 1);
      if (jerry_value_is_abort(job_value)) { aborted = 1; jerry_release_value(job_value); return; }
      jerry_release_value(job_value);
    } else { jerry_release_value(job_value); break; }
  }
}

static void spade_call(jerry_value_t cb, double arg) {
  if (!cb) return;
  jerry_value_t args[] = { jerry_create_number(arg) };
  jerry_value_t res = jerry_call_function(cb, jerry_create_undefined(), args, 1);
  if (jerry_value_is_error(res)) {
    errorbuf_color = color16(255, 60, 60);
    jerryxx_print_error(res, 1);
  }
  jerry_release_value(res);
  jerry_release_value(args[0]);
}
static void spade_call_press(int button) { spade_call(spade_state.press_cb, button); }
static void spade_call_frame(double dt) { spade_call(spade_state.frame_cb, dt); }
