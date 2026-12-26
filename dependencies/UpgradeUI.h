#pragma once

#include "../lvgl-gui/lvgl/lvgl.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define UI_COLOR_BG         lv_color_make(0x1E, 0x1E, 0x1E)
#define UI_COLOR_PRIMARY    lv_color_make(0x00, 0x7A, 0xFF)
#define UI_COLOR_SUCCESS    lv_color_make(0x4C, 0xAF, 0x50)
#define UI_COLOR_ERROR      lv_color_make(0xF4, 0x43, 0x36)
#define UI_COLOR_WARNING    lv_color_make(0xFF, 0x98, 0x00)
#define UI_COLOR_TEXT_WHITE lv_color_make(0xFF, 0xFF, 0xFF)

typedef struct {
    lv_obj_t* progress_window;
    lv_obj_t* progress_bar;
    lv_obj_t* progress_label;
    lv_obj_t* status_label;
    lv_obj_t* warning_label;
    lv_obj_t* percent_label;
} UpgradeUI_t;

extern UpgradeUI_t upui;

void upgrade_ui_update_progress(int percent, const char* message);

void upgrade_ui_show_message(const char* title, const char* message, bool error);

void upgrade_ui_create_progress_window(void);

bool upgrade_ui_is_ready(void);

void upgrade_ui_pump(void);

// void upgrade_ui_init(void);

void upgrade_ui_close_progress_window(void);

// void upgrade_ui_cleanup(void);

// bool upgrade_ui_is_initialized(void);

typedef void (*UpgradeUICallback)(int event, const char* data);
void upgrade_ui_set_callback(UpgradeUICallback callback);

#ifdef __cplusplus
}
#endif
