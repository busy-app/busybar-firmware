#include "../unit_tests.h"
#include <raster/raster.h>
#include <stdalign.h>
#include <stddef.h>

#define RASTER_TEST_WHITE (0xFFFFFFUL)
#define RASTER_TEST_BLACK (0x000000UL)

#define RASTER_TEST_OPAQUE      (0xFF000000UL)
#define RASTER_TEST_TRANSPARENT (0x00000000UL)

#define RASTER_TEST_PIXEL_SET   '#'
#define RASTER_TEST_PIXEL_CLEAR '.'

#define RASTER_TEST_CLIP_WINDOW_X    (16)
#define RASTER_TEST_CLIP_WINDOW_Y    (12)
#define RASTER_TEST_CLIP_WINDOW_SIZE (16U)
#define RASTER_TEST_CLIP_BIG_SIZE    (48U)

typedef struct {
    int32_t x0;
    int32_t y0;
    int32_t x1;
    int32_t y1;
} RasterTestLine;

static const Color raster_test_white = COLOR_MAKE_HEX(RASTER_TEST_WHITE);
static const Color raster_test_black = COLOR_MAKE_HEX(RASTER_TEST_BLACK);

static const RasterTestLine raster_test_lines[] = {
    {0, 0, 47, 47},
    {47, 3, 2, 40},
    {-100, 20, 140, 27},
    {20, -100, 27, 140},
    {30, 45, 10, 0},
    {-1000, -999, 1000, 1001},
    {5, 30, 45, 29},
    {17, 13, 17, 13},
};

// Compares an L8 raster to rows of RASTER_TEST_PIXEL_SET (white) and RASTER_TEST_PIXEL_CLEAR (black)
static bool raster_test_matches(const Raster* raster, const char* pattern) {
    const uint8_t* data = raster_get_data(raster);
    const size_t data_size = raster_get_data_size(raster);

    bool is_equal = (strlen(pattern) == data_size);

    for(size_t i = 0; (i < data_size) && is_equal; ++i) {
        const uint8_t expected = (pattern[i] == RASTER_TEST_PIXEL_SET) ? UINT8_MAX : 0;
        is_equal = (data[i] == expected);
    }

    return is_equal;
}

static bool raster_test_window_matches(const Raster* big, const Raster* window) {
    const uint8_t* big_data = raster_get_data(big);
    const uint8_t* window_data = raster_get_data(window);
    const size_t big_width = raster_get_width(big);
    const size_t window_width = raster_get_width(window);

    bool is_equal = true;

    for(size_t y = 0; (y < raster_get_height(window)) && is_equal; ++y) {
        const uint8_t* big_row =
            big_data + (y + RASTER_TEST_CLIP_WINDOW_Y) * big_width + RASTER_TEST_CLIP_WINDOW_X;
        is_equal = (memcmp(big_row, window_data + y * window_width, window_width) == 0);
    }

    return is_equal;
}

// Converts rows of RASTER_TEST_PIXEL_SET (white) and RASTER_TEST_PIXEL_CLEAR (black) to colours
static void raster_test_colors_from_pattern(const char* pattern, uint32_t* out_colors) {
    for(size_t i = 0; pattern[i] != '\0'; ++i) {
        out_colors[i] = (pattern[i] == RASTER_TEST_PIXEL_SET) ? RASTER_TEST_WHITE :
                                                                RASTER_TEST_BLACK;
    }
}

MU_TEST(raster_alloc_black) {
    Raster* raster = raster_alloc(RasterFormatBGR888, 4, 3);

    mu_assert_int_eq(RasterFormatBGR888, raster_get_format(raster));
    mu_assert_int_eq(4, raster_get_width(raster));
    mu_assert_int_eq(3, raster_get_height(raster));
    mu_assert_int_eq(4 * 3 * 3, raster_get_data_size(raster));

    const uint8_t zeros[4 * 3 * 3] = {0};
    mu_assert_mem_eq(zeros, raster_get_data(raster), sizeof(zeros));

    raster_free(raster);
}

MU_TEST(raster_bgr888_byte_order) {
    Raster* raster = raster_alloc(RasterFormatBGR888, 2, 1);
    const Color color = COLOR_MAKE_HEX(0x123456);

    raster_fill(raster, color);

    const uint8_t expected[] = {0x56, 0x34, 0x12, 0x56, 0x34, 0x12};
    mu_assert_mem_eq(expected, raster_get_data(raster), sizeof(expected));

    raster_free(raster);
}

MU_TEST(raster_l8_uses_luma) {
    Raster* raster = raster_alloc(RasterFormatL8, 3, 1);
    const Color red = COLOR_MAKE_HEX(0xFF0000);
    const Color green = COLOR_MAKE_HEX(0x00FF00);
    const Color blue = COLOR_MAKE_HEX(0x0000FF);

    raster_set_pixel(raster, 0, 0, red);
    raster_set_pixel(raster, 1, 0, green);
    raster_set_pixel(raster, 2, 0, blue);

    const uint8_t expected[] = {
        color_rgb_to_l8(red),
        color_rgb_to_l8(green),
        color_rgb_to_l8(blue),
    };
    mu_assert_mem_eq(expected, raster_get_data(raster), sizeof(expected));

    raster_free(raster);
}

MU_TEST(raster_alpha_ignored) {
    Raster* raster = raster_alloc(RasterFormatL8, 1, 1);
    const Color transparent_white = COLOR_MAKE_HEXA(0xFFFFFF00);

    raster_fill(raster, transparent_white);

    mu_check(raster_test_matches(raster, "#"));

    raster_free(raster);
}

MU_TEST(raster_set_pixel_clipped) {
    Raster* raster = raster_alloc(RasterFormatL8, 3, 2);

    raster_set_pixel(raster, -1, 0, raster_test_white);
    raster_set_pixel(raster, 3, 0, raster_test_white);
    raster_set_pixel(raster, 0, 2, raster_test_white);
    raster_set_pixel(raster, RASTER_COORDINATE_MAX, -RASTER_COORDINATE_MAX, raster_test_white);
    raster_set_pixel(raster, 2, 1, raster_test_white);

    mu_check(raster_test_matches(
        raster,
        "..."
        "..#"));

    raster_free(raster);
}

MU_TEST(raster_fill_rect_clipped) {
    Raster* raster = raster_alloc(RasterFormatL8, 5, 4);

    raster_fill_rect(raster, -2, -1, 4, 3, raster_test_white);
    raster_fill_rect(raster, 4, 3, 10, 10, raster_test_white);

    mu_check(raster_test_matches(
        raster,
        "##..."
        "##..."
        "....."
        "....#"));

    raster_free(raster);
}

MU_TEST(raster_fill_rect_negative_size) {
    Raster* raster = raster_alloc(RasterFormatL8, 5, 4);

    raster_fill_rect(raster, 4, 3, -2, -2, raster_test_white);

    mu_check(raster_test_matches(
        raster,
        "....."
        "..##."
        "..##."
        "....."));

    raster_free(raster);
}

MU_TEST(raster_fill_rect_empty) {
    Raster* raster = raster_alloc(RasterFormatL8, 3, 2);

    raster_fill_rect(raster, 1, 1, 0, 5, raster_test_white);
    raster_fill_rect(raster, 1, 1, 5, 0, raster_test_white);
    raster_fill_rect(
        raster,
        -RASTER_COORDINATE_MAX,
        -RASTER_COORDINATE_MAX,
        RASTER_COORDINATE_MAX,
        RASTER_COORDINATE_MAX,
        raster_test_white);

    mu_check(raster_test_matches(
        raster,
        "..."
        "..."));

    raster_free(raster);
}

MU_TEST(raster_fill_rect_bgr888) {
    Raster* raster = raster_alloc(RasterFormatBGR888, 3, 2);
    const Color color = COLOR_MAKE_HEX(0x010203);

    raster_fill_rect(raster, 1, 1, 5, 5, color);

    const uint8_t expected[] = {
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0, //
        0,
        0,
        0,
        3,
        2,
        1,
        3,
        2,
        1, //
    };
    mu_assert_mem_eq(expected, raster_get_data(raster), sizeof(expected));

    raster_free(raster);
}

MU_TEST(raster_covered_by_rect) {
    Raster* raster = raster_alloc(RasterFormatL8, 5, 4);

    mu_check(raster_is_covered_by_rect(raster, 0, 0, 5, 4));
    mu_check(raster_is_covered_by_rect(raster, 5, 4, -5, -4));
    mu_check(raster_is_covered_by_rect(
        raster,
        -RASTER_COORDINATE_MAX / 2,
        -RASTER_COORDINATE_MAX / 2,
        RASTER_COORDINATE_MAX,
        RASTER_COORDINATE_MAX));
    mu_check(!raster_is_covered_by_rect(raster, 0, 0, 4, 4));
    mu_check(!raster_is_covered_by_rect(raster, 0, 1, 5, 4));
    mu_check(!raster_is_covered_by_rect(raster, 0, 0, 0, 0));

    raster_free(raster);
}

MU_TEST(raster_stroke_rect_outline) {
    Raster* raster = raster_alloc(RasterFormatL8, 6, 5);

    raster_stroke_rect(raster, 0, 0, 6, 5, raster_test_white);
    raster_stroke_rect(raster, 2, 2, 2, 1, raster_test_white);

    mu_check(raster_test_matches(
        raster,
        "######"
        "#....#"
        "#.##.#"
        "#....#"
        "######"));

    raster_free(raster);
}

MU_TEST(raster_stroke_rect_thin) {
    Raster* raster = raster_alloc(RasterFormatL8, 5, 4);

    raster_stroke_rect(raster, 0, 0, 1, 4, raster_test_white);
    raster_stroke_rect(raster, 2, 1, 1, 1, raster_test_white);
    raster_stroke_rect(raster, 4, 3, -2, 0, raster_test_white);

    mu_check(raster_test_matches(
        raster,
        "#...."
        "#.#.."
        "#...."
        "#...."));

    raster_free(raster);
}

MU_TEST(raster_stroke_rect_clipped) {
    Raster* raster = raster_alloc(RasterFormatL8, 5, 4);

    raster_stroke_rect(raster, -1, -1, 4, 4, raster_test_white);

    mu_check(raster_test_matches(
        raster,
        "..#.."
        "..#.."
        "###.."
        "....."));

    raster_free(raster);
}

MU_TEST(raster_line_includes_end_points) {
    Raster* raster = raster_alloc(RasterFormatL8, 5, 4);

    raster_draw_line(raster, 4, 0, 0, 0, raster_test_white);
    raster_draw_line(raster, 0, 3, 0, 1, raster_test_white);
    raster_draw_line(raster, 2, 2, 2, 2, raster_test_white);

    mu_check(raster_test_matches(
        raster,
        "#####"
        "#...."
        "#.#.."
        "#...."));

    raster_free(raster);
}

MU_TEST(raster_line_shallow) {
    Raster* raster = raster_alloc(RasterFormatL8, 5, 3);

    raster_draw_line(raster, 0, 0, 4, 2, raster_test_white);

    mu_check(raster_test_matches(
        raster,
        "#...."
        ".##.."
        "...##"));

    raster_free(raster);
}

MU_TEST(raster_line_steep_reversed) {
    Raster* raster = raster_alloc(RasterFormatL8, 3, 5);

    raster_draw_line(raster, 2, 4, 0, 0, raster_test_white);

    mu_check(raster_test_matches(
        raster,
        "#.."
        "#.."
        ".#."
        ".#."
        "..#"));

    raster_free(raster);
}

MU_TEST(raster_line_far_end_points) {
    Raster* raster = raster_alloc(RasterFormatL8, 4, 4);

    raster_draw_line(
        raster,
        -RASTER_COORDINATE_MAX,
        -RASTER_COORDINATE_MAX,
        RASTER_COORDINATE_MAX,
        RASTER_COORDINATE_MAX,
        raster_test_white);
    raster_draw_line(
        raster, -RASTER_COORDINATE_MAX, 3, RASTER_COORDINATE_MAX, 3, raster_test_white);
    raster_draw_line(
        raster, RASTER_COORDINATE_MAX, -1, -RASTER_COORDINATE_MAX, -1, raster_test_white);

    mu_check(raster_test_matches(
        raster,
        "#..."
        ".#.."
        "..#."
        "####"));

    raster_free(raster);
}

MU_TEST(raster_line_clipping_keeps_pixels) {
    Raster* big =
        raster_alloc(RasterFormatL8, RASTER_TEST_CLIP_BIG_SIZE, RASTER_TEST_CLIP_BIG_SIZE);
    Raster* window =
        raster_alloc(RasterFormatL8, RASTER_TEST_CLIP_WINDOW_SIZE, RASTER_TEST_CLIP_WINDOW_SIZE);

    for(size_t i = 0; i < COUNT_OF(raster_test_lines); ++i) {
        const RasterTestLine* line = &raster_test_lines[i];

        raster_fill(big, raster_test_black);
        raster_fill(window, raster_test_black);

        raster_draw_line(big, line->x0, line->y0, line->x1, line->y1, raster_test_white);
        raster_draw_line(
            window,
            line->x0 - RASTER_TEST_CLIP_WINDOW_X,
            line->y0 - RASTER_TEST_CLIP_WINDOW_Y,
            line->x1 - RASTER_TEST_CLIP_WINDOW_X,
            line->y1 - RASTER_TEST_CLIP_WINDOW_Y,
            raster_test_white);

        mu_check(raster_test_window_matches(big, window));
    }

    raster_free(window);
    raster_free(big);
}

MU_TEST(raster_copy_pixels) {
    Raster* source = raster_alloc(RasterFormatL8, 3, 2);
    Raster* destination = raster_alloc(RasterFormatL8, 3, 2);

    raster_set_pixel(source, 1, 1, raster_test_white);
    raster_fill(destination, raster_test_white);
    raster_copy(destination, source);

    mu_check(raster_test_matches(
        destination,
        "..."
        ".#."));

    raster_free(destination);
    raster_free(source);
}

MU_TEST(raster_put_pixels_bgr888_stride) {
    Raster* raster = raster_alloc(RasterFormatBGR888, 3, 2);
    const uint32_t colors[] = {
        0x010203,
        0xAB040506,
        0xFFFFFF, // The last colour of each row is skipped by the stride
        0x070809,
        0x0A0B0C,
        0xFFFFFF,
    };

    raster_put_pixels(raster, 1, 0, 2, 2, colors, 3);

    const uint8_t expected[] = {
        0x00,
        0x00,
        0x00,
        0x03,
        0x02,
        0x01,
        0x06,
        0x05,
        0x04,
        0x00,
        0x00,
        0x00,
        0x09,
        0x08,
        0x07,
        0x0C,
        0x0B,
        0x0A,
    };
    mu_assert_mem_eq(expected, raster_get_data(raster), sizeof(expected));

    raster_free(raster);
}

MU_TEST(raster_put_pixels_l8_uses_luma) {
    Raster* put = raster_alloc(RasterFormatL8, 4, 1);
    Raster* set = raster_alloc(RasterFormatL8, 4, 1);
    const uint32_t colors[] = {0xFF0000, 0x00FF00, 0x0000FF, 0x123456};

    raster_put_pixels(put, 0, 0, COUNT_OF(colors), 1, colors, COUNT_OF(colors));
    for(size_t i = 0; i < COUNT_OF(colors); ++i) {
        raster_set_pixel(set, i, 0, (Color)COLOR_MAKE_HEX(colors[i]));
    }

    mu_assert_mem_eq(raster_get_data(set), raster_get_data(put), raster_get_data_size(set));

    raster_free(set);
    raster_free(put);
}

MU_TEST(raster_put_pixels_clipped) {
    Raster* raster = raster_alloc(RasterFormatL8, 4, 3);
    const char* block = "#....#"
                        ".#..#."
                        "..##.."
                        ".#..#."
                        "#....#";
    uint32_t colors[6 * 5];
    raster_test_colors_from_pattern(block, colors);

    raster_put_pixels(raster, -1, -1, 6, 5, colors, 6);

    mu_assert(
        raster_test_matches(
            raster,
            "#..#"
            ".##."
            "#..#"),
        "Block not clipped on every edge");

    raster_free(raster);
}

MU_TEST(raster_put_pixels_nothing_visible) {
    Raster* raster = raster_alloc(RasterFormatL8, 4, 3);
    const uint32_t colors[] = {RASTER_TEST_WHITE, RASTER_TEST_WHITE};

    raster_put_pixels(raster, 4, 0, 2, 1, colors, 2);
    raster_put_pixels(raster, -2, 0, 2, 1, colors, 2);
    raster_put_pixels(raster, 0, -RASTER_COORDINATE_MAX, 2, 1, colors, 2);
    raster_put_pixels(raster, 0, 0, 0, 0, NULL, 0);

    mu_assert(
        raster_test_matches(
            raster,
            "...."
            "...."
            "...."),
        "Pixels drawn outside of the block");

    raster_free(raster);
}

MU_TEST(raster_blend_pixels_bgr888) {
    Raster* raster = raster_alloc(RasterFormatBGR888, 3, 1);
    raster_fill(raster, (Color)COLOR_MAKE_HEX(0x204060));

    const uint32_t colors[] = {
        RASTER_TEST_TRANSPARENT | 0xFFFFFF,
        RASTER_TEST_OPAQUE | 0x010203,
        0x80FF0000, // (source * 0x80 + destination * 0x7F) / 0xFF, rounded to the nearest
    };

    raster_blend_pixels(raster, 0, 0, COUNT_OF(colors), 1, colors, COUNT_OF(colors));

    const uint8_t expected[] = {0x60, 0x40, 0x20, 0x03, 0x02, 0x01, 0x30, 0x20, 0x90};
    mu_assert_mem_eq(expected, raster_get_data(raster), sizeof(expected));

    raster_free(raster);
}

MU_TEST(raster_blend_pixels_l8_mixes_luma) {
    Raster* blend = raster_alloc(RasterFormatL8, 3, 1);
    Raster* set = raster_alloc(RasterFormatL8, 3, 1);
    raster_fill(blend, raster_test_white);
    raster_fill(set, raster_test_white);

    const uint32_t colors[] = {
        0x40000000,
        RASTER_TEST_OPAQUE | 0xFF0000,
        RASTER_TEST_TRANSPARENT | 0x123456,
    };

    raster_blend_pixels(blend, 0, 0, COUNT_OF(colors), 1, colors, COUNT_OF(colors));
    raster_set_pixel(set, 1, 0, (Color)COLOR_MAKE_HEX(0xFF0000));

    const uint8_t* data = raster_get_data(blend);
    mu_assert_int_eq(191, data[0]);
    mu_assert_int_eq(raster_get_data(set)[1], data[1]);
    mu_assert_int_eq(UINT8_MAX, data[2]);

    raster_free(set);
    raster_free(blend);
}

MU_TEST(raster_blend_pixels_clipped_transparent) {
    Raster* raster = raster_alloc(RasterFormatL8, 4, 3);
    const char* block = "#....#"
                        ".#..#."
                        "..##.."
                        ".#..#."
                        "#....#";
    uint32_t colors[6 * 5];

    for(size_t i = 0; i < COUNT_OF(colors); ++i) {
        const bool is_set = (block[i] == RASTER_TEST_PIXEL_SET);
        colors[i] = RASTER_TEST_WHITE | (is_set ? RASTER_TEST_OPAQUE : RASTER_TEST_TRANSPARENT);
    }

    raster_blend_pixels(raster, -1, -1, 6, 5, colors, 6);

    mu_assert(
        raster_test_matches(
            raster,
            "#..#"
            ".##."
            "#..#"),
        "Block not clipped, or transparent pixels drawn");

    raster_free(raster);
}

MU_TEST(raster_fill_mask_bgr888) {
    Raster* raster = raster_alloc(RasterFormatBGR888, 3, 1);
    raster_fill(raster, (Color)COLOR_MAKE_HEX(0x204060));

    // The same mixes as raster_blend_pixels_bgr888, with the colour from the last pixel
    const uint8_t coverage[] = {0x00, 0xFF, 0x80};

    raster_fill_mask(
        raster,
        0,
        0,
        COUNT_OF(coverage),
        1,
        coverage,
        COUNT_OF(coverage),
        (Color)COLOR_MAKE_HEX(0xFF0000));

    const uint8_t expected[] = {0x60, 0x40, 0x20, 0x00, 0x00, 0xFF, 0x30, 0x20, 0x90};
    mu_assert_mem_eq(expected, raster_get_data(raster), sizeof(expected));

    raster_free(raster);
}

MU_TEST(raster_fill_mask_l8_matches_set_pixel) {
    Raster* mask = raster_alloc(RasterFormatL8, 2, 1);
    Raster* set = raster_alloc(RasterFormatL8, 2, 1);
    const Color red = (Color)COLOR_MAKE_HEX(0xFF0000);
    const uint8_t coverage[] = {0xFF, 0x00};

    raster_fill_mask(mask, 0, 0, COUNT_OF(coverage), 1, coverage, COUNT_OF(coverage), red);
    raster_set_pixel(set, 0, 0, red);

    mu_assert_mem_eq(raster_get_data(set), raster_get_data(mask), raster_get_data_size(set));

    raster_free(set);
    raster_free(mask);
}

MU_TEST(raster_fill_mask_clipped_with_stride) {
    Raster* raster = raster_alloc(RasterFormatL8, 4, 3);
    // The last column pads the rows to the stride
    const char* block = "#....#x"
                        ".#..#.x"
                        "..##..x"
                        ".#..#.x"
                        "#....#x";
    const size_t stride = 7;
    uint8_t coverage[7 * 5];

    for(size_t i = 0; i < COUNT_OF(coverage); ++i) {
        coverage[i] = (block[i] == RASTER_TEST_PIXEL_CLEAR) ? 0 : UINT8_MAX;
    }

    raster_fill_mask(raster, -1, -1, 6, 5, coverage, stride, raster_test_white);

    mu_assert(
        raster_test_matches(
            raster,
            "#..#"
            ".##."
            "#..#"),
        "Mask not clipped, or rows not found by the stride");

    raster_free(raster);
}

MU_TEST(raster_clip_limits_every_primitive) {
    Raster* raster = raster_alloc(RasterFormatL8, 6, 5);
    const char* clipped = "......"
                          ".###.."
                          ".###.."
                          ".###.."
                          "......";
    uint32_t colors[6 * 5];
    uint32_t opaque_colors[6 * 5];
    uint8_t coverage[6 * 5];

    for(size_t i = 0; i < COUNT_OF(colors); ++i) {
        colors[i] = RASTER_TEST_WHITE;
        opaque_colors[i] = RASTER_TEST_OPAQUE | RASTER_TEST_WHITE;
        coverage[i] = UINT8_MAX;
    }

    raster_set_clip(raster, 1, 1, 3, 3);

    raster_fill(raster, raster_test_white);
    mu_assert(raster_test_matches(raster, clipped), "raster_fill() not clipped");

    raster_reset_clip(raster);
    raster_fill(raster, raster_test_black);
    raster_set_clip(raster, 1, 1, 3, 3);
    raster_fill_rect(raster, -1, -1, 10, 10, raster_test_white);
    mu_assert(raster_test_matches(raster, clipped), "raster_fill_rect() not clipped");

    raster_reset_clip(raster);
    raster_fill(raster, raster_test_black);
    raster_set_clip(raster, 1, 1, 3, 3);
    raster_put_pixels(raster, 0, 0, 6, 5, colors, 6);
    mu_assert(raster_test_matches(raster, clipped), "raster_put_pixels() not clipped");

    raster_reset_clip(raster);
    raster_fill(raster, raster_test_black);
    raster_set_clip(raster, 1, 1, 3, 3);
    raster_blend_pixels(raster, 0, 0, 6, 5, opaque_colors, 6);
    mu_assert(raster_test_matches(raster, clipped), "raster_blend_pixels() not clipped");

    raster_reset_clip(raster);
    raster_fill(raster, raster_test_black);
    raster_set_clip(raster, 1, 1, 3, 3);
    raster_fill_mask(raster, 0, 0, 6, 5, coverage, 6, raster_test_white);
    mu_assert(raster_test_matches(raster, clipped), "raster_fill_mask() not clipped");

    raster_reset_clip(raster);
    raster_fill(raster, raster_test_black);
    raster_set_clip(raster, 1, 1, 3, 3);
    raster_stroke_rect(raster, 0, 0, 6, 5, raster_test_white);
    raster_stroke_rect(raster, 1, 1, 5, 5, raster_test_white);
    raster_set_pixel(raster, 0, 0, raster_test_white);
    raster_set_pixel(raster, 3, 3, raster_test_white);
    raster_set_pixel(raster, 4, 3, raster_test_white);
    mu_assert(
        raster_test_matches(
            raster,
            "......"
            ".###.."
            ".#...."
            ".#.#.."
            "......"),
        "raster_stroke_rect() or raster_set_pixel() not clipped");

    raster_reset_clip(raster);
    raster_fill(raster, raster_test_white);
    mu_check(raster_test_matches(
        raster,
        "######"
        "######"
        "######"
        "######"
        "######"));

    raster_free(raster);
}

MU_TEST(raster_clip_keeps_line_pixels) {
    Raster* whole =
        raster_alloc(RasterFormatL8, RASTER_TEST_CLIP_BIG_SIZE, RASTER_TEST_CLIP_BIG_SIZE);
    Raster* clipped =
        raster_alloc(RasterFormatL8, RASTER_TEST_CLIP_BIG_SIZE, RASTER_TEST_CLIP_BIG_SIZE);
    Raster* window =
        raster_alloc(RasterFormatL8, RASTER_TEST_CLIP_WINDOW_SIZE, RASTER_TEST_CLIP_WINDOW_SIZE);

    for(size_t i = 0; i < COUNT_OF(raster_test_lines); ++i) {
        const RasterTestLine* line = &raster_test_lines[i];

        raster_reset_clip(clipped);
        raster_fill(clipped, raster_test_black);
        raster_set_clip(
            clipped,
            RASTER_TEST_CLIP_WINDOW_X,
            RASTER_TEST_CLIP_WINDOW_Y,
            RASTER_TEST_CLIP_WINDOW_SIZE,
            RASTER_TEST_CLIP_WINDOW_SIZE);
        raster_draw_line(clipped, line->x0, line->y0, line->x1, line->y1, raster_test_white);

        raster_fill(whole, raster_test_black);
        raster_draw_line(whole, line->x0, line->y0, line->x1, line->y1, raster_test_white);

        // The window shows what the clip lets through; outside of it the clipped raster stays black
        raster_fill(window, raster_test_black);
        raster_draw_line(
            window,
            line->x0 - RASTER_TEST_CLIP_WINDOW_X,
            line->y0 - RASTER_TEST_CLIP_WINDOW_Y,
            line->x1 - RASTER_TEST_CLIP_WINDOW_X,
            line->y1 - RASTER_TEST_CLIP_WINDOW_Y,
            raster_test_white);
        mu_check(raster_test_window_matches(clipped, window));
        mu_check(raster_test_window_matches(whole, window));

        // Blanking the clip then leaves no pixel lit
        raster_fill(clipped, raster_test_black);
        const uint8_t* data = raster_get_data(clipped);
        bool is_black = true;
        for(size_t k = 0; (k < raster_get_data_size(clipped)) && is_black; ++k) {
            is_black = (data[k] == 0);
        }
        mu_assert(is_black, "Line drawn outside of the clip");
    }

    raster_free(window);
    raster_free(clipped);
    raster_free(whole);
}

MU_TEST(raster_clip_normalized) {
    Raster* raster = raster_alloc(RasterFormatL8, 4, 3);

    raster_set_clip(raster, 3, 2, -2, -2);
    raster_fill(raster, raster_test_white);
    mu_assert(
        raster_test_matches(
            raster,
            ".##."
            ".##."
            "...."),
        "Negative clip size not normalized");

    raster_reset_clip(raster);
    raster_fill(raster, raster_test_black);
    raster_set_clip(raster, -5, -5, 3, 3);
    raster_fill(raster, raster_test_white);
    raster_draw_line(raster, -10, -10, 10, 10, raster_test_white);
    raster_set_clip(raster, 2, 1, 5, 5);
    raster_set_pixel(raster, 3, 2, raster_test_white);
    raster_set_pixel(raster, 1, 2, raster_test_white);
    mu_assert(
        raster_test_matches(
            raster,
            "...."
            "...."
            "...#"),
        "Clip outside of the raster draws, or the clip is not limited to the raster");
    mu_check(raster_is_covered_by_rect(raster, 0, 0, 4, 3));

    raster_free(raster);
}

#define RASTER_TEST_HALF_OPACITY (0x80U)
// White over black at half opacity: (0xFF * 0x80 + 0x00 * 0x7F) / 0xFF, rounded
#define RASTER_TEST_HALF_WHITE   (0x80U)

MU_TEST(raster_opacity_mixes_every_primitive) {
    Raster* raster = raster_alloc(RasterFormatL8, 5, 1);
    raster_set_opacity(raster, RASTER_TEST_HALF_OPACITY);

    raster_set_pixel(raster, 0, 0, raster_test_white);
    raster_fill_rect(raster, 1, 0, 1, 1, raster_test_white);
    raster_stroke_rect(raster, 2, 0, 1, 1, raster_test_white);
    raster_draw_line(raster, 3, 0, 3, 0, raster_test_white);

    const uint8_t expected[] = {
        RASTER_TEST_HALF_WHITE,
        RASTER_TEST_HALF_WHITE,
        RASTER_TEST_HALF_WHITE,
        RASTER_TEST_HALF_WHITE,
        0};
    mu_assert_mem_eq(expected, raster_get_data(raster), sizeof(expected));

    raster_free(raster);
}

MU_TEST(raster_opacity_fill_bgr888) {
    Raster* raster = raster_alloc(RasterFormatBGR888, 2, 1);
    raster_fill(raster, (Color)COLOR_MAKE_HEX(0x204060));

    raster_set_opacity(raster, RASTER_TEST_HALF_OPACITY);
    raster_fill(raster, raster_test_white);
    raster_set_clip(raster, 1, 0, 1, 1);
    raster_set_opacity(raster, 0);
    raster_fill(raster, raster_test_black);

    // (0xFF * 0x80 + channel * 0x7F) / 0xFF, rounded
    const uint8_t expected[] = {0xB0, 0xA0, 0x90, 0xB0, 0xA0, 0x90};
    mu_assert_mem_eq(expected, raster_get_data(raster), sizeof(expected));

    raster_free(raster);
}

MU_TEST(raster_opacity_scales_blocks_and_masks) {
    Raster* raster = raster_alloc(RasterFormatL8, 4, 1);
    raster_set_opacity(raster, RASTER_TEST_HALF_OPACITY);

    const uint32_t opaque = 0xFFFFFF;
    const uint32_t half = 0x80FFFFFF;
    const uint8_t coverage = UINT8_MAX;

    raster_put_pixels(raster, 0, 0, 1, 1, &opaque, 1);
    raster_blend_pixels(raster, 1, 0, 1, 1, &opaque, 1);
    raster_blend_pixels(raster, 2, 0, 1, 1, &half, 1);
    raster_fill_mask(raster, 3, 0, 1, 1, &coverage, 1, raster_test_white);

    // The second pixel has no alpha byte: transparent before the opacity applies.
    // The third: 0x80 * 0x80 / 0xFF = 0x40 opacity, then white over black.
    const uint8_t expected[] = {RASTER_TEST_HALF_WHITE, 0, 0x40, RASTER_TEST_HALF_WHITE};
    mu_assert_mem_eq(expected, raster_get_data(raster), sizeof(expected));

    raster_free(raster);
}

MU_TEST(raster_data_aligned) {
    for(size_t format = 0; format < RasterFormatMax; ++format) {
        Raster* raster = raster_alloc(format, 1, 1);
        mu_assert_int_eq(0, (uintptr_t)raster_get_data(raster) % alignof(max_align_t));
        raster_free(raster);
    }
}

#define RASTER_TEST_CIRCLE_RADIUS_MAX (12)
#define RASTER_TEST_ROUND_SIDE_MAX    (9)
#define RASTER_TEST_ROUND_RADIUS_MAX  (5)
#define RASTER_TEST_ROUND_MARGIN      (1)
#define RASTER_TEST_ROUND_CLIP_SIDE   (6)
#define RASTER_TEST_ROUND_HUGE_SIDE   (RASTER_COORDINATE_MAX)
#define RASTER_TEST_ROUND_HUGE_RASTER (4)

// The classic midpoint circle algorithm, plotting eight points, or spans between them, per step
static void raster_test_draw_midpoint_circle(
    Raster* raster,
    int32_t center,
    int32_t radius,
    bool is_filled) {
    int32_t x = radius;
    int32_t y = 0;
    int32_t decision = 1 - radius;

    while(x >= y) {
        const int32_t points[][2] = {{x, y}, {y, x}};

        for(size_t i = 0; i < COUNT_OF(points); ++i) {
            const int32_t dx = points[i][0];
            const int32_t dy = points[i][1];

            if(is_filled) {
                raster_fill_rect(
                    raster, center - dx, center - dy, 2 * dx + 1, 1, raster_test_white);
                raster_fill_rect(
                    raster, center - dx, center + dy, 2 * dx + 1, 1, raster_test_white);
            } else {
                raster_set_pixel(raster, center - dx, center - dy, raster_test_white);
                raster_set_pixel(raster, center + dx, center - dy, raster_test_white);
                raster_set_pixel(raster, center - dx, center + dy, raster_test_white);
                raster_set_pixel(raster, center + dx, center + dy, raster_test_white);
            }
        }

        ++y;
        if(decision < 0) {
            decision += 2 * y + 1;
        } else {
            --x;
            decision += 2 * (y - x) + 1;
        }
    }
}

MU_TEST(raster_round_rect_square_is_midpoint_circle) {
    for(int32_t radius = 0; radius <= RASTER_TEST_CIRCLE_RADIUS_MAX; ++radius) {
        const int32_t diameter = 2 * radius + 1;
        const int32_t side = diameter + 2 * RASTER_TEST_ROUND_MARGIN;
        const int32_t center = RASTER_TEST_ROUND_MARGIN + radius;

        for(size_t is_filled = 0; is_filled <= 1; ++is_filled) {
            Raster* round = raster_alloc(RasterFormatL8, side, side);
            Raster* expected = raster_alloc(RasterFormatL8, side, side);

            if(is_filled) {
                raster_fill_round_rect(
                    round,
                    RASTER_TEST_ROUND_MARGIN,
                    RASTER_TEST_ROUND_MARGIN,
                    diameter,
                    diameter,
                    radius,
                    raster_test_white);
            } else {
                raster_stroke_round_rect(
                    round,
                    RASTER_TEST_ROUND_MARGIN,
                    RASTER_TEST_ROUND_MARGIN,
                    diameter,
                    diameter,
                    radius,
                    raster_test_white);
            }
            raster_test_draw_midpoint_circle(expected, center, radius, is_filled);

            mu_assert_mem_eq(
                raster_get_data(expected), raster_get_data(round), (size_t)side * side);

            raster_free(expected);
            raster_free(round);
        }
    }
}

static bool raster_test_is_set(const Raster* raster, int32_t x, int32_t y) {
    const int32_t width = raster_get_width(raster);
    const int32_t height = raster_get_height(raster);
    const bool is_inside = (x >= 0) && (y >= 0) && (x < width) && (y < height);
    return is_inside && (raster_get_data(raster)[y * width + x] != 0);
}

// At half opacity a pixel drawn twice would be brighter than one drawn once
static void raster_test_check_round_rect(int32_t width, int32_t height, int32_t radius) {
    const int32_t raster_width = width + 2 * RASTER_TEST_ROUND_MARGIN;
    const int32_t raster_height = height + 2 * RASTER_TEST_ROUND_MARGIN;
    Raster* fill = raster_alloc(RasterFormatL8, raster_width, raster_height);
    Raster* stroke = raster_alloc(RasterFormatL8, raster_width, raster_height);

    raster_set_opacity(fill, RASTER_TEST_HALF_OPACITY);
    raster_set_opacity(stroke, RASTER_TEST_HALF_OPACITY);
    raster_fill_round_rect(
        fill,
        RASTER_TEST_ROUND_MARGIN,
        RASTER_TEST_ROUND_MARGIN,
        width,
        height,
        radius,
        raster_test_white);
    raster_stroke_round_rect(
        stroke,
        RASTER_TEST_ROUND_MARGIN,
        RASTER_TEST_ROUND_MARGIN,
        width,
        height,
        radius,
        raster_test_white);

    for(int32_t y = 0; y < raster_height; ++y) {
        for(int32_t x = 0; x < raster_width; ++x) {
            const bool is_filled = raster_test_is_set(fill, x, y);
            const bool is_edge =
                is_filled &&
                (!raster_test_is_set(fill, x - 1, y) || !raster_test_is_set(fill, x + 1, y) ||
                 !raster_test_is_set(fill, x, y - 1) || !raster_test_is_set(fill, x, y + 1));
            const size_t index = (size_t)y * raster_width + x;

            mu_assert_int_eq(is_filled ? RASTER_TEST_HALF_WHITE : 0, raster_get_data(fill)[index]);
            mu_assert_int_eq(is_edge ? RASTER_TEST_HALF_WHITE : 0, raster_get_data(stroke)[index]);
        }
    }

    // However large the radius, the middle of every side stays
    const int32_t middle = RASTER_TEST_ROUND_MARGIN + height / 2;
    mu_assert(raster_test_is_set(fill, RASTER_TEST_ROUND_MARGIN, middle), "left edge is filled");
    mu_assert(
        raster_test_is_set(fill, RASTER_TEST_ROUND_MARGIN + width - 1, middle),
        "right edge is filled");

    raster_free(stroke);
    raster_free(fill);
}

MU_TEST(raster_round_rect_outline_is_fill_edge) {
    for(int32_t width = 1; width <= RASTER_TEST_ROUND_SIDE_MAX; ++width) {
        for(int32_t height = 1; height <= RASTER_TEST_ROUND_SIDE_MAX; ++height) {
            for(int32_t radius = 0; radius <= RASTER_TEST_ROUND_RADIUS_MAX; ++radius) {
                raster_test_check_round_rect(width, height, radius);
            }
        }
    }
}

MU_TEST(raster_round_rect_radius_0_is_rect) {
    for(int32_t width = -RASTER_TEST_ROUND_SIDE_MAX; width <= RASTER_TEST_ROUND_SIDE_MAX;
        ++width) {
        const int32_t height = RASTER_TEST_ROUND_SIDE_MAX - width / 2;
        const int32_t side = 2 * RASTER_TEST_ROUND_SIDE_MAX;
        const int32_t origin = RASTER_TEST_ROUND_SIDE_MAX;
        Raster* round = raster_alloc(RasterFormatL8, side, side);
        Raster* rect = raster_alloc(RasterFormatL8, side, side);

        raster_fill_round_rect(round, origin, 0, width, height, 0, raster_test_white);
        raster_fill_rect(rect, origin, 0, width, height, raster_test_white);
        raster_stroke_round_rect(round, origin, 0, width, height, 0, raster_test_black);
        raster_stroke_rect(rect, origin, 0, width, height, raster_test_black);

        mu_assert_mem_eq(raster_get_data(rect), raster_get_data(round), (size_t)side * side);

        raster_free(rect);
        raster_free(round);
    }
}

MU_TEST(raster_round_rect_radius_reduced_to_fit) {
    const int32_t sizes[][2] = {{7, 5}, {6, 6}, {-6, 9}};

    for(size_t i = 0; i < COUNT_OF(sizes); ++i) {
        const int32_t width = sizes[i][0];
        const int32_t height = sizes[i][1];
        const int32_t fitting_radius = (MIN(abs(width), abs(height)) - 1) / 2;
        const int32_t side = RASTER_TEST_ROUND_SIDE_MAX * 2;
        Raster* large = raster_alloc(RasterFormatL8, side, side);
        Raster* fitting = raster_alloc(RasterFormatL8, side, side);

        raster_fill_round_rect(
            large,
            RASTER_TEST_ROUND_SIDE_MAX,
            1,
            width,
            height,
            RASTER_COORDINATE_MAX,
            raster_test_white);
        raster_fill_round_rect(
            fitting,
            RASTER_TEST_ROUND_SIDE_MAX,
            1,
            width,
            height,
            fitting_radius,
            raster_test_white);
        raster_stroke_round_rect(
            large,
            RASTER_TEST_ROUND_SIDE_MAX,
            1,
            width,
            height,
            fitting_radius + 1,
            raster_test_black);
        raster_stroke_round_rect(
            fitting,
            RASTER_TEST_ROUND_SIDE_MAX,
            1,
            width,
            height,
            fitting_radius,
            raster_test_black);

        mu_assert_mem_eq(raster_get_data(fitting), raster_get_data(large), (size_t)side * side);

        raster_free(fitting);
        raster_free(large);
    }
}

typedef void (*RasterTestRoundRectDraw)(
    Raster* instance,
    int32_t x,
    int32_t y,
    int32_t width,
    int32_t height,
    int32_t radius,
    Color color);

MU_TEST(raster_round_rect_clipped) {
    const RasterTestRoundRectDraw draws[] = {raster_fill_round_rect, raster_stroke_round_rect};
    const int32_t side = RASTER_TEST_ROUND_CLIP_SIDE * 2;
    const int32_t clip_top = RASTER_TEST_ROUND_CLIP_SIDE;
    const int32_t clip_bottom = side - 1;

    for(size_t i = 0; i < COUNT_OF(draws); ++i) {
        Raster* clipped = raster_alloc(RasterFormatL8, side, side);
        Raster* whole = raster_alloc(RasterFormatL8, side, side);

        raster_set_clip(clipped, 1, clip_top, side, clip_bottom - clip_top);
        draws[i](clipped, 0, 1, side, side - 1, RASTER_TEST_ROUND_CLIP_SIDE, raster_test_white);
        draws[i](whole, 0, 1, side, side - 1, RASTER_TEST_ROUND_CLIP_SIDE, raster_test_white);

        for(int32_t y = 0; y < side; ++y) {
            for(int32_t x = 0; x < side; ++x) {
                const bool is_in_clip = (x >= 1) && (y >= clip_top) && (y < clip_bottom);
                mu_assert_int_eq(
                    is_in_clip && raster_test_is_set(whole, x, y),
                    raster_test_is_set(clipped, x, y));
            }
        }

        raster_free(whole);
        raster_free(clipped);
    }
}

MU_TEST(raster_round_rect_huge) {
    Raster* raster =
        raster_alloc(RasterFormatL8, RASTER_TEST_ROUND_HUGE_RASTER, RASTER_TEST_ROUND_HUGE_RASTER);
    const int32_t origin = -RASTER_TEST_ROUND_HUGE_SIDE / 2;

    raster_fill_round_rect(
        raster,
        origin,
        origin,
        RASTER_TEST_ROUND_HUGE_SIDE,
        RASTER_TEST_ROUND_HUGE_SIDE,
        RASTER_COORDINATE_MAX,
        raster_test_white);
    raster_stroke_round_rect(
        raster,
        origin,
        origin,
        RASTER_TEST_ROUND_HUGE_SIDE,
        RASTER_TEST_ROUND_HUGE_SIDE,
        RASTER_COORDINATE_MAX,
        raster_test_black);

    for(size_t i = 0; i < RASTER_TEST_ROUND_HUGE_RASTER * RASTER_TEST_ROUND_HUGE_RASTER; ++i) {
        mu_assert_int_eq(UINT8_MAX, raster_get_data(raster)[i]);
    }

    raster_free(raster);
}

MU_TEST_SUITE(raster_test_suite) {
    MU_RUN_TEST(raster_alloc_black);
    MU_RUN_TEST(raster_bgr888_byte_order);
    MU_RUN_TEST(raster_l8_uses_luma);
    MU_RUN_TEST(raster_alpha_ignored);
    MU_RUN_TEST(raster_set_pixel_clipped);
    MU_RUN_TEST(raster_fill_rect_clipped);
    MU_RUN_TEST(raster_fill_rect_negative_size);
    MU_RUN_TEST(raster_fill_rect_empty);
    MU_RUN_TEST(raster_fill_rect_bgr888);
    MU_RUN_TEST(raster_covered_by_rect);
    MU_RUN_TEST(raster_stroke_rect_outline);
    MU_RUN_TEST(raster_stroke_rect_thin);
    MU_RUN_TEST(raster_stroke_rect_clipped);
    MU_RUN_TEST(raster_line_includes_end_points);
    MU_RUN_TEST(raster_line_shallow);
    MU_RUN_TEST(raster_line_steep_reversed);
    MU_RUN_TEST(raster_line_far_end_points);
    MU_RUN_TEST(raster_line_clipping_keeps_pixels);
    MU_RUN_TEST(raster_copy_pixels);
    MU_RUN_TEST(raster_put_pixels_bgr888_stride);
    MU_RUN_TEST(raster_put_pixels_l8_uses_luma);
    MU_RUN_TEST(raster_put_pixels_clipped);
    MU_RUN_TEST(raster_put_pixels_nothing_visible);
    MU_RUN_TEST(raster_blend_pixels_bgr888);
    MU_RUN_TEST(raster_blend_pixels_l8_mixes_luma);
    MU_RUN_TEST(raster_blend_pixels_clipped_transparent);
    MU_RUN_TEST(raster_fill_mask_bgr888);
    MU_RUN_TEST(raster_fill_mask_l8_matches_set_pixel);
    MU_RUN_TEST(raster_fill_mask_clipped_with_stride);
    MU_RUN_TEST(raster_clip_limits_every_primitive);
    MU_RUN_TEST(raster_clip_keeps_line_pixels);
    MU_RUN_TEST(raster_clip_normalized);
    MU_RUN_TEST(raster_opacity_mixes_every_primitive);
    MU_RUN_TEST(raster_opacity_fill_bgr888);
    MU_RUN_TEST(raster_opacity_scales_blocks_and_masks);
    MU_RUN_TEST(raster_data_aligned);
    MU_RUN_TEST(raster_round_rect_square_is_midpoint_circle);
    MU_RUN_TEST(raster_round_rect_outline_is_fill_edge);
    MU_RUN_TEST(raster_round_rect_radius_0_is_rect);
    MU_RUN_TEST(raster_round_rect_radius_reduced_to_fit);
    MU_RUN_TEST(raster_round_rect_clipped);
    MU_RUN_TEST(raster_round_rect_huge);
}

int run_minunit_raster_test(void) {
    MU_RUN_SUITE(raster_test_suite);
    return MU_EXIT_CODE;
}
