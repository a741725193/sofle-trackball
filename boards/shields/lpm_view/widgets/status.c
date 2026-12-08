/*
 * Copyright (c) 2025 The ZMK Contributors
 * SPDX-License-Identifier: MIT
 */

#include <string.h>

#include <zephyr/kernel.h>

#include <zephyr/logging/log.h>
LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

#include <zmk/battery.h>
#include <zmk/display.h>
#include "status.h"
#include <zmk/events/usb_conn_state_changed.h>
#include <zmk/event_manager.h>
#include <zmk/events/battery_state_changed.h>
#include <zmk/events/ble_active_profile_changed.h>
#include <zmk/events/endpoint_changed.h>
#include <zmk/events/layer_state_changed.h>
#include <zmk/events/hid_indicators_changed.h>
#include <zmk/usb.h>
#include <zmk/ble.h>
#include <zmk/endpoints.h>
#include <zmk/keymap.h>
#include <zmk/hid_indicators.h>

static sys_slist_t widgets = SYS_SLIST_STATIC_INIT(&widgets);

struct output_status_state {
    struct zmk_endpoint_instance selected_endpoint;
    int active_profile_index;
    bool active_profile_connected;
    bool active_profile_bonded;
    bool profiles_connected[NICEVIEW_PROFILE_COUNT];
    bool profiles_bonded[NICEVIEW_PROFILE_COUNT];
};

struct layer_status_state {
    zmk_keymap_layer_index_t index;
    const char *label;
};

struct hid_indicators_state {
    bool caps_lock;
};

static void draw_screen(struct zmk_widget_status *widget) {
    lv_obj_t *canvas = lv_obj_get_child(widget->obj, 0);
    const struct status_state *state = &widget->state;

    lv_draw_rect_dsc_t bg_dsc;
    init_rect_dsc(&bg_dsc, LVGL_BACKGROUND);

    lv_draw_label_dsc_t label8_left;
    init_label_dsc(&label8_left, LVGL_FOREGROUND, &lv_font_unscii_8, LV_TEXT_ALIGN_LEFT);
    lv_draw_label_dsc_t label16_left;
    init_label_dsc(&label16_left, LVGL_FOREGROUND, &lv_font_montserrat_16, LV_TEXT_ALIGN_LEFT);
    lv_draw_label_dsc_t label20_center;
    init_label_dsc(&label20_center, LVGL_FOREGROUND, &lv_font_montserrat_20, LV_TEXT_ALIGN_CENTER);
    lv_draw_label_dsc_t label18;
    init_label_dsc(&label18, LVGL_FOREGROUND, &lv_font_montserrat_18, LV_TEXT_ALIGN_CENTER);
    lv_draw_label_dsc_t label18_bg;
    init_label_dsc(&label18_bg, LVGL_BACKGROUND, &lv_font_montserrat_18, LV_TEXT_ALIGN_CENTER);

    lv_draw_arc_dsc_t arc_dsc;
    init_arc_dsc(&arc_dsc, LVGL_FOREGROUND, 3);
    lv_draw_arc_dsc_t arc_fill_dsc;
    init_arc_dsc(&arc_fill_dsc, LVGL_FOREGROUND, 10);

    /* Fill the whole 72x144 panel, including the edge columns. */
    canvas_draw_rect(canvas, 0, 0, JDI_WIDTH, JDI_HEIGHT, &bg_dsc);

    /* Battery, upper right. */
    draw_battery_at(canvas, 38, 4, state);

    /* Transport indicator, upper middle. */
    bool usb_transport = state->selected_endpoint.transport == ZMK_TRANSPORT_USB;
    bool ble_empty = !state->active_profile_bonded;
    char output_text[10] = {};
    if (ble_empty) {
        strcat(output_text, LV_SYMBOL_SETTINGS);
    } else {
        switch (state->selected_endpoint.transport) {
        case ZMK_TRANSPORT_USB:
            strcat(output_text, "USB");
            break;
        case ZMK_TRANSPORT_BLE:
            if (state->active_profile_connected) {
                strcat(output_text, LV_SYMBOL_WIFI);
            } else {
                strcat(output_text, LV_SYMBOL_CLOSE);
            }
            break;
        }
    }
    if (ble_empty) {
        canvas_draw_text(canvas, 2, 2, 30, &label16_left, output_text);
    } else if (usb_transport) {
        canvas_draw_text(canvas, 2, 6, 30, &label8_left, output_text);
    } else {
        canvas_draw_text(canvas, 2, 2, 30, &label16_left, output_text);
    }

    /* Caps Lock indicator, centered below the battery row. */
    if (state->caps_lock) {
        lv_draw_rect_dsc_t caps_bg_dsc;
        init_rect_dsc(&caps_bg_dsc, LVGL_FOREGROUND);
        canvas_draw_rect(canvas, 19, 20, 34, 14, &caps_bg_dsc);
    }
    lv_draw_label_dsc_t caps_dsc;
    init_label_dsc(&caps_dsc, state->caps_lock ? LVGL_BACKGROUND : LVGL_FOREGROUND,
                   &lv_font_unscii_8, LV_TEXT_ALIGN_CENTER);
    canvas_draw_text(canvas, 19, 23, 34, &caps_dsc, "CAPS");

    /* BLE profile indicators, middle. */
    static const int cx[NICEVIEW_PROFILE_COUNT] = {20, 52, 36, 20, 52};
    static const int cy[NICEVIEW_PROFILE_COUNT] = {56, 56, 80, 104, 104};
    const int radius = 11;

    for (int i = 0; i < NICEVIEW_PROFILE_COUNT; i++) {
        bool selected = i == state->active_profile_index;

        if (state->profiles_connected[i]) {
            canvas_draw_arc(canvas, cx[i], cy[i], radius, 0, 360, &arc_dsc);
        } else if (state->profiles_bonded[i]) {
            const int gap_deg = 18;

            for (int q = 0; q < 4; ++q) {
                int start = q * 90 + gap_deg / 2;
                int end = (q + 1) * 90 - gap_deg / 2;
                canvas_draw_arc(canvas, cx[i], cy[i], radius, start, end, &arc_dsc);
            }
        } else {
            canvas_draw_arc(canvas, cx[i], cy[i], radius, 0, 360, &arc_dsc);
        }

        if (selected) {
            canvas_draw_arc(canvas, cx[i], cy[i], radius - 1, 0, 359, &arc_fill_dsc);
        }

        char label[2];
        snprintf(label, sizeof(label), "%d", i);
        canvas_draw_text(canvas, cx[i] - 8, cy[i] - 11, 16,
                         selected ? &label18_bg : &label18, label);
    }

    /* Layer name, bottom. */
    if (state->layer_label == NULL || strlen(state->layer_label) == 0) {
        char text[10] = {};
        snprintf(text, sizeof(text), "L%d", state->layer_index);
        canvas_draw_text(canvas, 2, 120, 68, &label20_center, text);
    } else {
        canvas_draw_text(canvas, 2, 120, 68, &label20_center, state->layer_label);
    }
}

static void set_battery_status(struct zmk_widget_status *widget,
                               struct battery_status_state state) {
#if IS_ENABLED(CONFIG_USB_DEVICE_STACK)
    widget->state.charging = state.usb_present;
#endif /* IS_ENABLED(CONFIG_USB_DEVICE_STACK) */

    widget->state.battery = state.level;

    draw_screen(widget);
}

static void battery_status_update_cb(struct battery_status_state state) {
    struct zmk_widget_status *widget;
    SYS_SLIST_FOR_EACH_CONTAINER(&widgets, widget, node) { set_battery_status(widget, state); }
}

static struct battery_status_state battery_status_get_state(const zmk_event_t *eh) {
    const struct zmk_battery_state_changed *ev = as_zmk_battery_state_changed(eh);

    return (struct battery_status_state){
        .level = (ev != NULL) ? ev->state_of_charge : zmk_battery_state_of_charge(),
#if IS_ENABLED(CONFIG_USB_DEVICE_STACK)
        .usb_present = zmk_usb_is_powered(),
#endif /* IS_ENABLED(CONFIG_USB_DEVICE_STACK) */
    };
}

ZMK_DISPLAY_WIDGET_LISTENER(widget_battery_status, struct battery_status_state,
                            battery_status_update_cb, battery_status_get_state)

ZMK_SUBSCRIPTION(widget_battery_status, zmk_battery_state_changed);
#if IS_ENABLED(CONFIG_USB_DEVICE_STACK)
ZMK_SUBSCRIPTION(widget_battery_status, zmk_usb_conn_state_changed);
#endif /* IS_ENABLED(CONFIG_USB_DEVICE_STACK) */

static void set_output_status(struct zmk_widget_status *widget,
                              const struct output_status_state *state) {
    widget->state.selected_endpoint = state->selected_endpoint;
    widget->state.active_profile_index = state->active_profile_index;
    widget->state.active_profile_connected = state->active_profile_connected;
    widget->state.active_profile_bonded = state->active_profile_bonded;
    for (int i = 0; i < NICEVIEW_PROFILE_COUNT; ++i) {
        widget->state.profiles_connected[i] = state->profiles_connected[i];
        widget->state.profiles_bonded[i] = state->profiles_bonded[i];
    }

    draw_screen(widget);
}

static void output_status_update_cb(struct output_status_state state) {
    struct zmk_widget_status *widget;
    SYS_SLIST_FOR_EACH_CONTAINER(&widgets, widget, node) { set_output_status(widget, &state); }
}

static struct output_status_state output_status_get_state(const zmk_event_t *_eh) {
    struct output_status_state state = {
        .selected_endpoint = zmk_endpoint_get_selected(),
        .active_profile_index = zmk_ble_active_profile_index(),
        .active_profile_connected = zmk_ble_active_profile_is_connected(),
        .active_profile_bonded = !zmk_ble_active_profile_is_open(),
    };
    for (int i = 0; i < MIN(NICEVIEW_PROFILE_COUNT, ZMK_BLE_PROFILE_COUNT); ++i) {
        state.profiles_connected[i] = zmk_ble_profile_is_connected(i);
        state.profiles_bonded[i] = !zmk_ble_profile_is_open(i);
    }
    return state;
}

ZMK_DISPLAY_WIDGET_LISTENER(widget_output_status, struct output_status_state,
                            output_status_update_cb, output_status_get_state)
ZMK_SUBSCRIPTION(widget_output_status, zmk_endpoint_changed);

#if IS_ENABLED(CONFIG_USB_DEVICE_STACK)
ZMK_SUBSCRIPTION(widget_output_status, zmk_usb_conn_state_changed);
#endif
#if defined(CONFIG_ZMK_BLE)
ZMK_SUBSCRIPTION(widget_output_status, zmk_ble_active_profile_changed);
#endif

static void set_layer_status(struct zmk_widget_status *widget, struct layer_status_state state) {
    widget->state.layer_index = state.index;
    widget->state.layer_label = state.label;

    draw_screen(widget);
}

static void layer_status_update_cb(struct layer_status_state state) {
    struct zmk_widget_status *widget;
    SYS_SLIST_FOR_EACH_CONTAINER(&widgets, widget, node) { set_layer_status(widget, state); }
}

static struct layer_status_state layer_status_get_state(const zmk_event_t *eh) {
    zmk_keymap_layer_index_t index = zmk_keymap_highest_layer_active();
    return (struct layer_status_state){
        .index = index, .label = zmk_keymap_layer_name(zmk_keymap_layer_index_to_id(index))};
}

ZMK_DISPLAY_WIDGET_LISTENER(widget_layer_status, struct layer_status_state, layer_status_update_cb,
                            layer_status_get_state)

ZMK_SUBSCRIPTION(widget_layer_status, zmk_layer_state_changed);

static struct hid_indicators_state hid_indicators_get_state(const zmk_event_t *eh) {
    zmk_hid_indicators_t indicators = zmk_hid_indicators_get_current_profile();
    return (struct hid_indicators_state){.caps_lock = (indicators & BIT(1)) != 0};
}

static void set_hid_indicators(struct zmk_widget_status *widget, struct hid_indicators_state state) {
    widget->state.caps_lock = state.caps_lock;
    draw_screen(widget);
}

static void hid_indicators_update_cb(struct hid_indicators_state state) {
    struct zmk_widget_status *widget;
    SYS_SLIST_FOR_EACH_CONTAINER(&widgets, widget, node) {
        set_hid_indicators(widget, state);
    }
}

ZMK_DISPLAY_WIDGET_LISTENER(widget_hid_indicators, struct hid_indicators_state,
                            hid_indicators_update_cb, hid_indicators_get_state)
ZMK_SUBSCRIPTION(widget_hid_indicators, zmk_hid_indicators_changed);

int zmk_widget_status_init(struct zmk_widget_status *widget, lv_obj_t *parent) {
    widget->obj = lv_obj_create(parent);
    lv_obj_set_size(widget->obj, JDI_WIDTH, JDI_HEIGHT);
    lv_obj_set_style_border_width(widget->obj, 0, 0);
    lv_obj_set_style_pad_all(widget->obj, 0, 0);
    lv_obj_set_style_radius(widget->obj, 0, 0);
    lv_obj_set_style_bg_opa(widget->obj, LV_OPA_TRANSP, 0);

    lv_obj_t *canvas = lv_canvas_create(widget->obj);
    lv_obj_align(canvas, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_set_style_border_width(canvas, 0, 0);
    lv_obj_set_style_pad_all(canvas, 0, 0);
    lv_canvas_set_buffer(canvas, widget->cbuf, JDI_WIDTH, JDI_HEIGHT, CANVAS_COLOR_FORMAT);

    sys_slist_append(&widgets, &widget->node);
    widget_battery_status_init();
    widget_output_status_init();
    widget_layer_status_init();
    widget_hid_indicators_init();

    draw_screen(widget);

    return 0;
}

lv_obj_t *zmk_widget_status_obj(struct zmk_widget_status *widget) { return widget->obj; }
