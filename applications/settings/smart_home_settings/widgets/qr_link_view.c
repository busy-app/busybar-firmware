#include "qr_link_view.h"
#include "../smart_home_settings_i.h"

#include <gui/widget_i.h>

#define QR_LINK_VIEW_TITLE_COLOR   lv_color_hex(0x888888)
#define QR_LINK_VIEW_TEXT_COLOR    lv_color_hex(0xffffff)
#define QR_LINK_VIEW_LINK_COLOR    lv_color_hex(0x888888)
#define QR_LINK_VIEW_HR_LINE_COLOR lv_color_hex(0x888888)

#define QR_LINK_VIEW_QR_RECT_SIZE   (64)
#define QR_LINK_VIEW_QR_RECT_RADIUS (3)
#define QR_LINK_VIEW_QR_CODE_SIZE   (58)

#define QR_LINK_VIEW_LINK_ICON_IMAGE_PATH IMG_PATH("link_7x7.image")

struct QrLinkView {
    Widget base;

    lv_obj_t* info_box;
    lv_obj_t* qr_box;
    lv_obj_t* title_label;
    lv_obj_t* text_label;
    lv_obj_t* hr_line;
    lv_obj_t* url_box;
    lv_obj_t* link_icon_image;
    lv_obj_t* url_label;
    lv_obj_t* qr_rect;
    lv_obj_t* qr_code;

    FontRegistry* font_registry;
    const lv_font_t* font_busy_regular_7;
};

const lv_obj_class_t qr_link_view_lvgl_class;

// ==========
// Public API
// ==========

QrLinkView* qr_link_view_alloc(Widget* parent) {
    furi_check(parent);

    lv_obj_t* obj = lv_obj_class_create_obj(&qr_link_view_lvgl_class, TO_LV_OBJ(parent));
    lv_obj_class_init_obj(obj);

    QrLinkView* instance = (QrLinkView*)obj;

    return instance;
}

void qr_link_view_free(QrLinkView* instance) {
    furi_check(instance);
    lv_obj_delete(TO_LV_OBJ(instance));
}

Widget* qr_link_view_get_base(QrLinkView* instance) {
    furi_check(instance);
    return &instance->base;
}

void qr_link_view_set_title(QrLinkView* instance, const char* title) {
    lv_label_set_text(instance->title_label, title);
}

void qr_link_view_set_text(QrLinkView* instance, const char* text) {
    lv_label_set_text(instance->text_label, text);
}

void qr_link_view_set_url(QrLinkView* instance, const char* url) {
    lv_label_set_text(instance->url_label, url);
}

void qr_link_view_set_qr_url(QrLinkView* instance, const char* url) {
    lv_qrcode_update(instance->qr_code, url, strlen(url));
}

// ===============
// Private helpers
// ===============

static lv_obj_t* qr_link_view_create_box(lv_obj_t* parent) {
    lv_obj_t* box = lv_obj_create(parent);
    lv_obj_set_style_pad_all(box, 0, LV_PART_MAIN);
    lv_obj_set_style_border_width(box, 0, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(box, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_scrollbar_mode(box, LV_SCROLLBAR_MODE_OFF);
    return box;
}

static lv_obj_t*
    qr_link_view_create_label(QrLinkView* instance, lv_obj_t* parent, lv_color_t color) {
    lv_obj_t* label = lv_label_create(parent);
    lv_obj_set_style_text_color(label, color, LV_PART_MAIN);
    lv_obj_set_style_text_font(label, instance->font_busy_regular_7, LV_PART_MAIN);
    return label;
}

// LVGL draws horizontal dashes dash_width + 1 pixels long, so a 1-1 dotted pattern
// cannot be achieved with lv_draw_line and the dots are filled one by one instead
static void qr_link_view_dotted_line_draw_callback(lv_event_t* event) {
    lv_obj_t* obj = lv_event_get_target_obj(event);
    lv_layer_t* layer = lv_event_get_layer(event);

    lv_area_t coords;
    lv_obj_get_coords(obj, &coords);

    lv_draw_fill_dsc_t fill_dsc;
    lv_draw_fill_dsc_init(&fill_dsc);
    fill_dsc.color = QR_LINK_VIEW_HR_LINE_COLOR;

    for(int32_t x = coords.x1; x <= coords.x2; x += 2) {
        const lv_area_t dot_area = {.x1 = x, .y1 = coords.y1, .x2 = x, .y2 = coords.y1};
        lv_draw_fill(layer, &fill_dsc, &dot_area);
    }
}

static void qr_link_view_create_url_box(QrLinkView* instance) {
    instance->url_box = qr_link_view_create_box(instance->info_box);
    lv_obj_set_size(instance->url_box, LV_PCT(100), 12);
    lv_obj_set_flex_flow(instance->url_box, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(
        instance->url_box, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);

    instance->link_icon_image = lv_image_create(instance->url_box);
    lv_image_set_src(instance->link_icon_image, QR_LINK_VIEW_LINK_ICON_IMAGE_PATH);
    lv_obj_set_style_translate_y(instance->link_icon_image, -2, LV_PART_MAIN);

    instance->url_label =
        qr_link_view_create_label(instance, instance->url_box, QR_LINK_VIEW_LINK_COLOR);
    lv_obj_set_flex_grow(instance->url_label, 1);
    lv_obj_set_style_pad_left(instance->url_label, 3, LV_PART_MAIN);
    lv_label_set_long_mode(instance->url_label, LV_LABEL_LONG_MODE_DOTS);
}

static void qr_link_view_create_info_box(QrLinkView* instance) {
    lv_obj_t* obj = TO_LV_OBJ(instance);

    instance->info_box = qr_link_view_create_box(obj);
    lv_obj_set_size(instance->info_box, 90, LV_PCT(100));
    lv_obj_set_style_pad_top(instance->info_box, 1, LV_PART_MAIN);
    lv_obj_set_flex_flow(instance->info_box, LV_FLEX_FLOW_COLUMN);

    instance->title_label =
        qr_link_view_create_label(instance, instance->info_box, QR_LINK_VIEW_TITLE_COLOR);

    lv_obj_t* text_box = qr_link_view_create_box(instance->info_box);
    lv_obj_set_width(text_box, LV_PCT(100));
    lv_obj_set_flex_grow(text_box, 1);
    lv_obj_set_flex_flow(text_box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(
        text_box, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

    instance->text_label = qr_link_view_create_label(instance, text_box, QR_LINK_VIEW_TEXT_COLOR);
    lv_obj_set_width(instance->text_label, LV_PCT(100));
    lv_obj_set_style_text_align(instance->text_label, LV_TEXT_ALIGN_LEFT, LV_PART_MAIN);

    instance->hr_line = qr_link_view_create_box(instance->info_box);
    lv_obj_set_size(instance->hr_line, 79, 1);
    lv_obj_add_event_cb(
        instance->hr_line, qr_link_view_dotted_line_draw_callback, LV_EVENT_DRAW_MAIN, NULL);

    qr_link_view_create_url_box(instance);
}

static void qr_link_view_create_qr_box(QrLinkView* instance) {
    lv_obj_t* obj = TO_LV_OBJ(instance);

    instance->qr_box = qr_link_view_create_box(obj);
    lv_obj_set_height(instance->qr_box, LV_PCT(100));
    lv_obj_set_flex_grow(instance->qr_box, 1);

    instance->qr_rect = qr_link_view_create_box(instance->qr_box);
    lv_obj_set_size(instance->qr_rect, QR_LINK_VIEW_QR_RECT_SIZE, QR_LINK_VIEW_QR_RECT_SIZE);
    lv_obj_set_style_radius(instance->qr_rect, QR_LINK_VIEW_QR_RECT_RADIUS, LV_PART_MAIN);
    lv_obj_set_style_bg_color(instance->qr_rect, lv_color_white(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(instance->qr_rect, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_center(instance->qr_rect);

    instance->qr_code = lv_qrcode_create(instance->qr_box);
    lv_qrcode_set_size(instance->qr_code, QR_LINK_VIEW_QR_CODE_SIZE);
    lv_obj_center(instance->qr_code);
}

// =================
// Class descriptors
// =================

static void qr_link_view_lvgl_constructor(const lv_obj_class_t* class_p, lv_obj_t* obj) {
    UNUSED(class_p);

    QrLinkView* instance = (QrLinkView*)obj;
    lv_obj_set_style_pad_hor(obj, 2, LV_PART_MAIN);
    lv_obj_set_style_pad_ver(obj, 4, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(obj, lv_color_black(), LV_PART_MAIN);

    instance->font_registry = furi_record_open(RECORD_FONT_REGISTRY);
    instance->font_busy_regular_7 =
        font_registry_load_font(instance->font_registry, FONT_BUSY_REGULAR_7);

    lv_obj_set_flex_flow(obj, LV_FLEX_FLOW_ROW);
    lv_obj_set_scrollbar_mode(obj, LV_SCROLLBAR_MODE_OFF);

    qr_link_view_create_info_box(instance);
    qr_link_view_create_qr_box(instance);

    /*
    The whole widget is divided horizontally:
        info_box: takes the left part of the widget, width 90, height 100%
        qr_box: takes the remaining right part

        info_box contains vertically:
            title_label: aligned top-left
            text_label: takes the space in the middle, text is h-aligned left, v-aligned center
            hr_line: w 79 h 1 dotted
            url_box: w 100% h 12
                link_icon_image: w 7 h 5 aligned bottom-left
                url_label: right to link_icon_image, left padding 3, aligned bottom-left
        qr_box contains a rounded rect qr_rect (64x64, white, radius 3) and qr_code centered on top of it
    */
}

static void qr_link_view_lvgl_destructor(const lv_obj_class_t* class_p, lv_obj_t* obj) {
    UNUSED(class_p);

    QrLinkView* instance = (QrLinkView*)obj;

    font_registry_unload_font(instance->font_registry, instance->font_busy_regular_7);

    furi_record_close(RECORD_FONT_REGISTRY);
}

const lv_obj_class_t qr_link_view_lvgl_class = {
    .base_class = &widget_lvgl_class,
    .constructor_cb = qr_link_view_lvgl_constructor,
    .destructor_cb = qr_link_view_lvgl_destructor,
    .name = "widget-qr-link-view",
    .width_def = LV_PCT(100),
    .height_def = LV_PCT(100),
    .instance_size = sizeof(QrLinkView),
};
