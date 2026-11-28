/*
 * Copyright (c) 2020 The ZMK Contributors
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <lvgl.h>
#include <zephyr/kernel.h>

struct zmk_widget_logo {
    sys_snode_t node;
    lv_obj_t *obj;
    lv_obj_t *image;
    lv_obj_t *wordmark;
};

int zmk_widget_logo_init(struct zmk_widget_logo *widget, lv_obj_t *parent);
lv_obj_t *zmk_widget_logo_obj(struct zmk_widget_logo *widget);
void zmk_widget_logo_set_custom(struct zmk_widget_logo *widget, const lv_image_dsc_t *image);
