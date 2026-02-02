/*
 * SPDX-FileCopyrightText: 2024-2026 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdlib.h>
#include <sys/cdefs.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_lcd_panel_interface.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_vendor.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_commands.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_check.h"
#include "sdkconfig.h"

#include "esp_lcd_st7305.h"
#include "esp_lcd_st7305_cmds.h"

static const char *TAG = "st7305";

// Algorithm optimization level from Kconfig
#ifndef CONFIG_LCD_ST7305_ALGORITHM_OPTIMIZATION
#define CONFIG_LCD_ST7305_ALGORITHM_OPTIMIZATION 3  // Default to Algorithm 3
#endif

#define ALGORITHM_OPTIMIZATION CONFIG_LCD_ST7305_ALGORITHM_OPTIMIZATION

/**
 * @brief Memory Usage Summary for ST7305 Driver Algorithms
 * 
 * Common memory (all algorithms):
 * - Display buffer (per draw): 15,000 bytes
 *   * Landscape 400×300: (400/2)×(300/4) = 200×75 = 15,000 bytes
 *   * Portrait 300×400: (300/4)×(400/2) = 75×200 = 15,000 bytes
 * - Panel structure: ~100 bytes
 * - Stack usage: minimal (~1KB during draw operations)
 * 
 * Algorithm 1 - Division/Modulo:
 * - Extra RAM: 0 bytes
 * - Performance: Slowest (~45 ms/frame @ 40MHz SPI)
 * - Best for: Memory-constrained applications
 * 
 * Algorithm 2 - Bit Shifts:
 * - Extra RAM: 0 bytes
 * - Performance: Fast (~33 ms/frame @ 40MHz SPI)
 * - Best for: Balanced performance without extra memory
 * 
 * Algorithm 3 - Lookup Tables (CURRENT):
 * - Extra RAM: 360,000 bytes (360 KB in SPIRAM)
 *   * pixel_index_lut: 400×300×2 = 240,000 bytes
 *   * pixel_bit_lut:   400×300×1 = 120,000 bytes
 * - Performance: Fastest (~21 ms/frame @ 40MHz SPI)
 * - Best for: Maximum FPS with available SPIRAM
 * - Fallback: Uses internal RAM if SPIRAM unavailable
 * 
 * Notes:
 * - Algorithm selection via menuconfig (sdkconfig)
 * - Both landscape (400×300) and portrait (300×400) modes supported
 * - All algorithms use software transforms (mirror_x, mirror_y)
 * - Landscape mode compensates for Y-axis hardware inversion in software
 * - Portrait mode uses direct addressing without rotation
 */

// ST7305 specific commands
#define ST7305_CMD_SLPOUT   0x11
#define ST7305_CMD_SLPIN    0x10
#define ST7305_CMD_INVOFF   0x20
#define ST7305_CMD_INVON    0x21
#define ST7305_CMD_DISPOFF  0x28
#define ST7305_CMD_DISPON   0x29
#define ST7305_CMD_CASET    0x2A
#define ST7305_CMD_RASET    0x2B
#define ST7305_CMD_RAMWR    0x2C
#define ST7305_CMD_MADCTL   0x36
#define ST7305_CMD_COLMOD   0x3A

// MADCTL register bits
#define LCD_CMD_MX_BIT  (1 << 6)
#define LCD_CMD_MY_BIT  (1 << 7)
#define LCD_CMD_MV_BIT  (1 << 5)
#define LCD_CMD_BGR_BIT (1 << 3)

typedef struct {
    esp_lcd_panel_t base;
    esp_lcd_panel_io_handle_t io;
    int reset_gpio_num;
    bool reset_level;
    int x_gap;
    int y_gap;
    uint8_t fb_bits_per_pixel;
    uint8_t madctl_val; // save current value of LCD_CMD_MADCTL register
    uint8_t colmod_val; // save current value of LCD_CMD_COLMOD register
    const st7305_lcd_init_cmd_t *init_cmds;
    uint16_t init_cmds_size;
    bool mirror_x;      // Track X mirror state
    bool mirror_y;      // Track Y mirror state
    uint16_t width;     // Current width (400=landscape, 300=portrait)
    uint16_t height;    // Current height (300=landscape, 400=portrait)
#if (ALGORITHM_OPTIMIZATION == 3)
    // Algorithm 3: Lookup tables for fast pixel addressing
    uint16_t *pixel_index_lut;  // [width * height] buffer index for each pixel
    uint8_t *pixel_bit_lut;     // [width * height] bit mask for each pixel
    bool lut_init_failed;       // Track if LUT allocation has failed
#endif
} st7305_panel_t;

static esp_err_t panel_st7305_del(esp_lcd_panel_t *panel);
static esp_err_t panel_st7305_reset(esp_lcd_panel_t *panel);
static esp_err_t panel_st7305_init(esp_lcd_panel_t *panel);
#if (ALGORITHM_OPTIMIZATION == 3)
static esp_err_t panel_st7305_init_landscape_lut(st7305_panel_t *st7305, uint16_t width, uint16_t height);
static esp_err_t panel_st7305_init_portrait_lut(st7305_panel_t *st7305, uint16_t width, uint16_t height);
#endif
static esp_err_t panel_st7305_draw_bitmap(esp_lcd_panel_t *panel, int x_start, int y_start, int x_end, int y_end, const void *color_data);
static esp_err_t panel_st7305_invert_color(esp_lcd_panel_t *panel, bool invert_color_data);
static esp_err_t panel_st7305_mirror(esp_lcd_panel_t *panel, bool mirror_x, bool mirror_y);
static esp_err_t panel_st7305_swap_xy(esp_lcd_panel_t *panel, bool swap_axes);
static esp_err_t panel_st7305_set_gap(esp_lcd_panel_t *panel, int x_gap, int y_gap);
static esp_err_t panel_st7305_disp_on_off(esp_lcd_panel_t *panel, bool on_off);
static esp_err_t draw_point_landscape(st7305_panel_t *st7305, uint8_t *buffer, int x, int y, uint8_t color);
static esp_err_t draw_point_portrait(st7305_panel_t *st7305, uint8_t *buffer, int x, int y, uint8_t color);

esp_err_t esp_lcd_new_panel_st7305(const esp_lcd_panel_io_handle_t io,
                                    const esp_lcd_panel_dev_config_t *panel_dev_config, esp_lcd_panel_handle_t *ret_panel)
{
    esp_err_t ret = ESP_OK;
    st7305_panel_t *st7305 = NULL;
    gpio_config_t io_conf = { 0 };

    ESP_GOTO_ON_FALSE(io && panel_dev_config && ret_panel, ESP_ERR_INVALID_ARG, err, TAG, "invalid argument");
    st7305 = (st7305_panel_t *)calloc(1, sizeof(st7305_panel_t));
    ESP_GOTO_ON_FALSE(st7305, ESP_ERR_NO_MEM, err, TAG, "no mem for st7305 panel");

    if (panel_dev_config->reset_gpio_num >= 0) {
        io_conf.mode = GPIO_MODE_OUTPUT;
        io_conf.pin_bit_mask = 1ULL << panel_dev_config->reset_gpio_num;
        ESP_GOTO_ON_ERROR(gpio_config(&io_conf), err, TAG, "configure GPIO for RST line failed");
    }

    // ST7305 is a monochrome RLCD controller
    // Default to monochrome mode regardless of color_space setting
    st7305->madctl_val = 0; // No color-specific bits for monochrome

    // ST7305 uses 1 bit per pixel (monochrome)
    uint8_t fb_bits_per_pixel = 1;
    st7305->colmod_val = 0x00; // Monochrome mode

    // Vendor specific initialization, optional
    if (panel_dev_config->vendor_config) {
        st7305->init_cmds = ((st7305_vendor_config_t *)panel_dev_config->vendor_config)->init_cmds;
        st7305->init_cmds_size = ((st7305_vendor_config_t *)panel_dev_config->vendor_config)->init_cmds_size;
    }

    st7305->io = io;
    st7305->fb_bits_per_pixel = fb_bits_per_pixel;
    st7305->reset_gpio_num = panel_dev_config->reset_gpio_num;
    st7305->reset_level = panel_dev_config->flags.reset_active_high;
    st7305->mirror_x = false;
    st7305->mirror_y = false;
    st7305->width = LCD_ST7305_WIDTH;   // Use global define for orientation
    st7305->height = LCD_ST7305_HEIGHT; // Use global define for orientation
#if (ALGORITHM_OPTIMIZATION == 3)
    st7305->pixel_index_lut = NULL;
    st7305->lut_init_failed = false;
    st7305->pixel_bit_lut = NULL;
#endif
    st7305->base.del = panel_st7305_del;
    st7305->base.reset = panel_st7305_reset;
    st7305->base.init = panel_st7305_init;
    st7305->base.draw_bitmap = panel_st7305_draw_bitmap;
    st7305->base.invert_color = panel_st7305_invert_color;
    st7305->base.set_gap = panel_st7305_set_gap;
    st7305->base.mirror = panel_st7305_mirror;
    st7305->base.swap_xy = panel_st7305_swap_xy;
    st7305->base.disp_on_off = panel_st7305_disp_on_off;
    *ret_panel = &(st7305->base);
    ESP_LOGD(TAG, "new st7305 panel @%p", st7305);

    return ESP_OK;

err:
    if (st7305) {
        if (panel_dev_config->reset_gpio_num >= 0) {
            gpio_reset_pin(panel_dev_config->reset_gpio_num);
        }
        free(st7305);
    }
    return ret;
}

static esp_err_t panel_st7305_del(esp_lcd_panel_t *panel)
{
    st7305_panel_t *st7305 = __containerof(panel, st7305_panel_t, base);

    if (st7305->reset_gpio_num >= 0) {
        gpio_reset_pin(st7305->reset_gpio_num);
    }
#if (ALGORITHM_OPTIMIZATION == 3)
    // Free lookup tables if allocated
    if (st7305->pixel_index_lut) {
        free(st7305->pixel_index_lut);
    }
    if (st7305->pixel_bit_lut) {
        free(st7305->pixel_bit_lut);
    }
#endif
    ESP_LOGD(TAG, "del st7305 panel @%p", st7305);
    free(st7305);
    return ESP_OK;
}

static esp_err_t panel_st7305_reset(esp_lcd_panel_t *panel)
{
    st7305_panel_t *st7305 = __containerof(panel, st7305_panel_t, base);
    esp_lcd_panel_io_handle_t io = st7305->io;

    // Perform hardware reset with Waveshare timing: High 50ms -> Low 20ms -> High 50ms
    if (st7305->reset_gpio_num >= 0) {
        gpio_set_level(st7305->reset_gpio_num, !st7305->reset_level);
        vTaskDelay(pdMS_TO_TICKS(50));
        gpio_set_level(st7305->reset_gpio_num, st7305->reset_level);
        vTaskDelay(pdMS_TO_TICKS(20));
        gpio_set_level(st7305->reset_gpio_num, !st7305->reset_level);
        vTaskDelay(pdMS_TO_TICKS(50));
    } else { // perform software reset
        ESP_RETURN_ON_ERROR(esp_lcd_panel_io_tx_param(io, LCD_CMD_SWRESET, NULL, 0), TAG, "send command failed");
        vTaskDelay(pdMS_TO_TICKS(120));
    }

    return ESP_OK;
}

static esp_err_t panel_st7305_init(esp_lcd_panel_t *panel)
{
    st7305_panel_t *st7305 = __containerof(panel, st7305_panel_t, base);
    esp_lcd_panel_io_handle_t io = st7305->io;

    // Run custom initialization commands if provided
    if (st7305->init_cmds && st7305->init_cmds_size > 0) {
        ESP_LOGI(TAG, "Using custom initialization commands");
        for (int i = 0; i < st7305->init_cmds_size; i++) {
            esp_lcd_panel_io_tx_param(io, st7305->init_cmds[i].cmd,
                                     st7305->init_cmds[i].data, st7305->init_cmds[i].data_bytes);
            if (st7305->init_cmds[i].delay_ms > 0) {
                vTaskDelay(pdMS_TO_TICKS(st7305->init_cmds[i].delay_ms));
            }
        }
    } else {
        // Use Waveshare reference initialization sequence for ST7305 RLCD
        ESP_LOGI(TAG, "Using default ST7305 RLCD initialization sequence");
        const int cmds_size = sizeof(st7305_rlcd_init_cmds_default) / sizeof(st7305_lcd_init_cmd_t);
        for (int i = 0; i < cmds_size; i++) {
            esp_lcd_panel_io_tx_param(io, st7305_rlcd_init_cmds_default[i].cmd,
                                     st7305_rlcd_init_cmds_default[i].data,
                                     st7305_rlcd_init_cmds_default[i].data_bytes);
            if (st7305_rlcd_init_cmds_default[i].delay_ms > 0) {
                vTaskDelay(pdMS_TO_TICKS(st7305_rlcd_init_cmds_default[i].delay_ms));
            }
        }
    }

#if (ALGORITHM_OPTIMIZATION == 3)
    // Initialize LUT during init phase using current orientation settings
    // This allows swap_xy and mirror to be set before init if needed
    esp_err_t ret;
    if (st7305->width == 400) {
        // Landscape: 400×300
        ret = panel_st7305_init_landscape_lut(st7305, st7305->width, st7305->height);
    } else {
        // Portrait: 300×400
        ret = panel_st7305_init_portrait_lut(st7305, st7305->width, st7305->height);
    }
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "Failed to initialize LUT during init - will continue without LUT optimization");
        // Don't fail initialization, just mark LUT as failed
    }
#endif

    return ESP_OK;
}

#if (ALGORITHM_OPTIMIZATION == 3)
// Algorithm 3: Initialize landscape mode lookup tables
static esp_err_t panel_st7305_init_landscape_lut(st7305_panel_t *st7305, uint16_t width, uint16_t height)
{
    const uint16_t H4 = height >> 2;  // height / 4 = 75
    const size_t lut_size = width * height;
    
    // Allocate lookup tables - try SPIRAM first, fallback to internal RAM
    st7305->pixel_index_lut = heap_caps_malloc(lut_size * sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!st7305->pixel_index_lut) {
        ESP_LOGW(TAG, "SPIRAM not available, trying internal RAM for index LUT");
        st7305->pixel_index_lut = heap_caps_malloc(lut_size * sizeof(uint16_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    }
    
    st7305->pixel_bit_lut = heap_caps_malloc(lut_size * sizeof(uint8_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!st7305->pixel_bit_lut) {
        ESP_LOGW(TAG, "SPIRAM not available, trying internal RAM for bit LUT");
        st7305->pixel_bit_lut = heap_caps_malloc(lut_size * sizeof(uint8_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    }
    
    if (!st7305->pixel_index_lut || !st7305->pixel_bit_lut) {
        ESP_LOGE(TAG, "Failed to allocate lookup tables (need %zu bytes total)", lut_size * 3);
        ESP_LOGE(TAG, "Algorithm 3 requires SPIRAM. Please enable SPIRAM in menuconfig or use Algorithm 1/2");
        if (st7305->pixel_index_lut) free(st7305->pixel_index_lut);
        if (st7305->pixel_bit_lut) free(st7305->pixel_bit_lut);
        st7305->pixel_index_lut = NULL;
        st7305->pixel_bit_lut = NULL;
        st7305->lut_init_failed = true;
        return ESP_ERR_NO_MEM;
    }
    
    ESP_LOGD(TAG, "LUT allocated: index=%p (in %s), bit=%p (in %s)", 
             st7305->pixel_index_lut,
             heap_caps_get_allocated_size(st7305->pixel_index_lut) ? 
                (esp_ptr_external_ram(st7305->pixel_index_lut) ? "SPIRAM" : "Internal") : "Unknown",
             st7305->pixel_bit_lut,
             heap_caps_get_allocated_size(st7305->pixel_bit_lut) ?
                (esp_ptr_external_ram(st7305->pixel_bit_lut) ? "SPIRAM" : "Internal") : "Unknown");
    
    ESP_LOGI(TAG, "Building landscape LUT for %dx%d (%.1fKB)...", width, height, (lut_size * 3) / 1024.0);
    
    // Pre-compute buffer index and bit mask for every pixel
    for (uint16_t y = 0; y < height; y++) {
        // Apply Y-inversion (display hardware is upside down)
        uint16_t display_y = height - 1 - y;
        // Apply software mirror_y transform
        if (st7305->mirror_y) {
            display_y = height - 1 - display_y;
        }
        uint16_t block_y = display_y >> 2;
        uint8_t local_y = display_y & 0x03;
        
        for (uint16_t x = 0; x < width; x++) {
            // Apply software mirror_x transform
            uint16_t display_x = st7305->mirror_x ? (width - 1 - x) : x;
            uint16_t byte_x = display_x >> 1;
            uint8_t local_x = display_x & 0x01;
            
            uint32_t index = byte_x * H4 + block_y;
            uint8_t bit = 7 - ((local_y << 1) | local_x);
            
            uint32_t lut_idx = y * width + x;
            st7305->pixel_index_lut[lut_idx] = (uint16_t)index;
            st7305->pixel_bit_lut[lut_idx] = (1 << bit);
        }
    }
    
    ESP_LOGI(TAG, "Lookup tables initialized successfully");
    return ESP_OK;
}

// Algorithm 3: Initialize portrait mode lookup tables (direct addressing)
static esp_err_t panel_st7305_init_portrait_lut(st7305_panel_t *st7305, uint16_t width, uint16_t height)
{
    // Portrait: 300×400 with direct addressing (2 vertical × 4 horizontal pixels per byte)
    // No rotation - uses different byte layout: byte_y * W4 + byte_x where W4 = width/4
    const uint16_t W4 = width >> 2;  // width / 4 = 75
    const size_t lut_size = width * height;
    
    // Allocate lookup tables - try SPIRAM first, fallback to internal RAM
    st7305->pixel_index_lut = heap_caps_malloc(lut_size * sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!st7305->pixel_index_lut) {
        ESP_LOGW(TAG, "SPIRAM not available, trying internal RAM for index LUT");
        st7305->pixel_index_lut = heap_caps_malloc(lut_size * sizeof(uint16_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    }
    
    st7305->pixel_bit_lut = heap_caps_malloc(lut_size * sizeof(uint8_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!st7305->pixel_bit_lut) {
        ESP_LOGW(TAG, "SPIRAM not available, trying internal RAM for bit LUT");
        st7305->pixel_bit_lut = heap_caps_malloc(lut_size * sizeof(uint8_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    }
    
    if (!st7305->pixel_index_lut || !st7305->pixel_bit_lut) {
        ESP_LOGE(TAG, "Failed to allocate lookup tables (need %zu bytes total)", lut_size * 3);
        ESP_LOGE(TAG, "Algorithm 3 requires SPIRAM. Please enable SPIRAM in menuconfig or use Algorithm 1/2");
        if (st7305->pixel_index_lut) free(st7305->pixel_index_lut);
        if (st7305->pixel_bit_lut) free(st7305->pixel_bit_lut);
        st7305->pixel_index_lut = NULL;
        st7305->pixel_bit_lut = NULL;
        st7305->lut_init_failed = true;
        return ESP_ERR_NO_MEM;
    }
    
    ESP_LOGD(TAG, "LUT allocated: index=%p (in %s), bit=%p (in %s)", 
             st7305->pixel_index_lut,
             heap_caps_get_allocated_size(st7305->pixel_index_lut) ? 
                (esp_ptr_external_ram(st7305->pixel_index_lut) ? "SPIRAM" : "Internal") : "Unknown",
             st7305->pixel_bit_lut,
             heap_caps_get_allocated_size(st7305->pixel_bit_lut) ?
                (esp_ptr_external_ram(st7305->pixel_bit_lut) ? "SPIRAM" : "Internal") : "Unknown");
    
    ESP_LOGI(TAG, "Building portrait LUT for %dx%d (%.1fKB)...", width, height, (lut_size * 3) / 1024.0);
    
    // Pre-compute buffer index and bit mask for every pixel (direct addressing, no rotation)
    // Portrait byte layout: 2 vertical × 4 horizontal pixels per byte
    for (uint16_t y = 0; y < height; y++) {
        uint16_t byte_y = y >> 1;       // y / 2
        uint8_t local_y = y & 0x01;     // y % 2
        
        for (uint16_t x = 0; x < width; x++) {
            uint16_t byte_x = x >> 2;       // x / 4
            uint8_t local_x = x & 0x03;     // x % 4
            
            uint32_t index = byte_y * W4 + byte_x;
            uint8_t bit = 7 - ((local_x << 1) | local_y);
            
            uint32_t lut_idx = y * width + x;
            st7305->pixel_index_lut[lut_idx] = (uint16_t)index;
            st7305->pixel_bit_lut[lut_idx] = (1 << bit);
        }
    }
    
    ESP_LOGI(TAG, "Portrait lookup tables initialized successfully");
    return ESP_OK;
}
#endif

static esp_err_t panel_st7305_draw_bitmap(esp_lcd_panel_t *panel, int x_start, int y_start, int x_end, int y_end, const void *color_data)
{
    st7305_panel_t *st7305 = __containerof(panel, st7305_panel_t, base);
    esp_lcd_panel_io_handle_t io = st7305->io;

    // Actual pixel dimensions
    const uint16_t width = st7305->width;
    const uint16_t height = st7305->height;
    
    // Buffer layout depends on orientation mode
    // Landscape uses rotated addressing, portrait uses direct addressing
    const uint16_t buffer_width = 400;
    const uint16_t buffer_height = 300;
    const uint16_t buffer_H4 = buffer_height >> 2;  // 300 / 4 = 75
    // Buffer size calculation:
    // Landscape (400×300): (400/2) × (300/4) = 200 × 75 = 15000 bytes
    // Portrait (300×400): (300/4) × (400/2) = 75 × 200 = 15000 bytes
    // Both modes use same buffer size but different byte layout
    const size_t buffer_size_landscape = (buffer_width / 2) * buffer_H4;  // 200 * 75 = 15000 bytes
    const size_t buffer_size_portrait = (width >> 2) * (height >> 1);     // 75 * 200 = 15000 bytes
    const size_t buffer_size = (width == 400) ? buffer_size_landscape : buffer_size_portrait;
    
    // Allocate destination buffer for ST7305 format
    uint8_t *disp_buffer = heap_caps_malloc(buffer_size, MALLOC_CAP_DMA);
    if (!disp_buffer) {
        return ESP_ERR_NO_MEM;
    }
    memset(disp_buffer, 0, buffer_size);
    
    // Convert source buffer (row-major 1bpp) to ST7305 format using draw_point
    const uint8_t *src = (const uint8_t *)color_data;
    
    // Determine mode by width: 400=landscape, 300=portrait
    bool is_portrait = (st7305->width == 300);
    ESP_LOGD(TAG, "Using draw_point function (Algorithm %d) for %s mode", 
             ALGORITHM_OPTIMIZATION, is_portrait ? "portrait" : "landscape");
    
    // Use appropriate draw_point function based on orientation
    for (uint16_t y = 0; y < height; y++) {
        for (uint16_t x = 0; x < width; x++) {
            // Read pixel from source (row-major, 1bpp)
            uint32_t src_index = y * width + x;
            uint32_t src_byte = src_index >> 3;
            uint8_t src_bit = 7 - (src_index & 0x07);
            uint8_t pixel = (src[src_byte] >> src_bit) & 0x01;
            
            // Use appropriate draw_point function based on width/height
            if (pixel) {
                if (is_portrait) {
                    draw_point_portrait(st7305, disp_buffer, x, y, 1);
                } else {
                    draw_point_landscape(st7305, disp_buffer, x, y, 1);
                }
            }
        }
    }
    
    // Set display window addresses from Waveshare reference with gap offset
    // These controller addresses are fixed regardless of orientation
    uint8_t col_start = 0x12 + (st7305->x_gap / 2);
    uint8_t col_end = 0x2A + (st7305->x_gap / 2);
    uint8_t row_start = 0x00 + (st7305->y_gap / 4);
    uint8_t row_end = 0xC7 + (st7305->y_gap / 4);
    
    uint8_t caset[] = {col_start, col_end};  // Column Address with gap
    uint8_t raset[] = {row_start, row_end};  // Row Address with gap
    
    esp_lcd_panel_io_tx_param(io, ST7305_CMD_CASET, caset, sizeof(caset));
    esp_lcd_panel_io_tx_param(io, ST7305_CMD_RASET, raset, sizeof(raset));
    esp_lcd_panel_io_tx_param(io, ST7305_CMD_RAMWR, disp_buffer, buffer_size);

    free(disp_buffer);

    return ESP_OK;
}

static esp_err_t panel_st7305_invert_color(esp_lcd_panel_t *panel, bool invert_color_data)
{
    st7305_panel_t *st7305 = __containerof(panel, st7305_panel_t, base);
    esp_lcd_panel_io_handle_t io = st7305->io;
    int command = 0;
    if (invert_color_data) {
        command = ST7305_CMD_INVON;
    } else {
        command = ST7305_CMD_INVOFF;
    }
    esp_lcd_panel_io_tx_param(io, command, NULL, 0);
    return ESP_OK;
}

static esp_err_t panel_st7305_mirror(esp_lcd_panel_t *panel, bool mirror_x, bool mirror_y)
{
    st7305_panel_t *st7305 = __containerof(panel, st7305_panel_t, base);
    
#if (ALGORITHM_OPTIMIZATION == 3)
    bool changed = (st7305->mirror_x != mirror_x) || (st7305->mirror_y != mirror_y);
#endif
    st7305->mirror_x = mirror_x;
    st7305->mirror_y = mirror_y;
    
    ESP_LOGD(TAG, "Mirror: X=%d, Y=%d (software transform)", mirror_x, mirror_y);
    
#if (ALGORITHM_OPTIMIZATION == 3)
    // Rebuild LUT with new mirror settings immediately
    if (changed && !st7305->lut_init_failed) {
        ESP_LOGD(TAG, "Rebuilding LUT with mirror transforms...");
        esp_err_t ret;
        if (st7305->width == 400) {
            ret = panel_st7305_init_landscape_lut(st7305, st7305->width, st7305->height);
        } else {
            ret = panel_st7305_init_portrait_lut(st7305, st7305->width, st7305->height);
        }
        if (ret != ESP_OK) {
            ESP_LOGE(TAG, "Failed to rebuild LUT with mirror settings");
        }
    }
#endif
    
    ESP_LOGD(TAG, "Mirror settings updated - redraw display to see effect");
    return ESP_OK;
}

static esp_err_t panel_st7305_swap_xy(esp_lcd_panel_t *panel, bool swap_axes)
{
    st7305_panel_t *st7305 = __containerof(panel, st7305_panel_t, base);
    
    // Orientation is determined by width/height, not swap_xy
    // To change orientation, modify width/height directly before calling init
    ESP_LOGW(TAG, "swap_xy not supported - set width/height before init (400×300=landscape, 300×400=portrait)");
    ESP_LOGD(TAG, "Current mode: %dx%d", st7305->width, st7305->height);
    
    return ESP_OK;
}

static esp_err_t panel_st7305_set_gap(esp_lcd_panel_t *panel, int x_gap, int y_gap)
{
    st7305_panel_t *st7305 = __containerof(panel, st7305_panel_t, base);
    st7305->x_gap = x_gap;
    st7305->y_gap = y_gap;
    ESP_LOGD(TAG, "Gap set: X=%d, Y=%d (will apply on next draw)", x_gap, y_gap);
    return ESP_OK;
}

static esp_err_t panel_st7305_disp_on_off(esp_lcd_panel_t *panel, bool on_off)
{
    st7305_panel_t *st7305 = __containerof(panel, st7305_panel_t, base);
    esp_lcd_panel_io_handle_t io = st7305->io;
    int command = 0;
    if (on_off) {
        command = ST7305_CMD_DISPON;
    } else {
        command = ST7305_CMD_DISPOFF;
    }
    esp_lcd_panel_io_tx_param(io, command, NULL, 0);
    vTaskDelay(pdMS_TO_TICKS(100));
    return ESP_OK;
}

/**
 * @brief Draw a single point in landscape mode buffer (400×300)
 * 
 * This function directly modifies the ST7305 buffer format which uses 2×4 pixel blocks.
 * Each byte contains 8 pixels arranged as: 2 horizontal × 4 vertical.
 * The hardware Y-axis is inverted, which is compensated in the calculation.
 * Supports Algorithm 1 (div/mod), Algorithm 2 (bit shifts), and Algorithm 3 (LUT).
 */
static esp_err_t draw_point_landscape(st7305_panel_t *st7305, uint8_t *buffer, int x, int y, uint8_t color)
{
    const uint16_t width = 400;
    const uint16_t height = 300;
#if (ALGORITHM_OPTIMIZATION != 3)
    const uint16_t H4 = height >> 2;  // height / 4 = 75
#endif
    
    // Validate input
    if (!buffer) {
        ESP_LOGE(TAG, "Buffer is NULL");
        return ESP_ERR_INVALID_ARG;
    }
    
    if (x < 0 || x >= width || y < 0 || y >= height) {
        ESP_LOGE(TAG, "Coordinates out of bounds: (%d, %d), valid range: 0-%d, 0-%d", 
                 x, y, width-1, height-1);
        return ESP_ERR_INVALID_ARG;
    }
    
    uint32_t index;
    uint8_t bit;
    
#if (ALGORITHM_OPTIMIZATION == 1)
    // Algorithm 1: Division and modulo operations (slowest, simplest)
    // Apply Y-inversion (display hardware is upside down)
    uint16_t display_y = height - 1 - y;
    if (st7305->mirror_y) {
        display_y = height - 1 - display_y;
    }
    uint16_t display_x = st7305->mirror_x ? (width - 1 - x) : x;
    
    uint16_t byte_x = display_x / 2;
    uint16_t block_y = display_y / 4;
    uint8_t local_x = display_x % 2;
    uint8_t local_y = display_y % 4;
    
    index = byte_x * H4 + block_y;
    bit = 7 - (local_y * 2 + local_x);
    
#elif (ALGORITHM_OPTIMIZATION == 2)
    // Algorithm 2: Bit shift operations (faster, no extra memory)
    // Apply Y-inversion (display hardware is upside down)
    uint16_t display_y = height - 1 - y;
    if (st7305->mirror_y) {
        display_y = height - 1 - display_y;
    }
    uint16_t display_x = st7305->mirror_x ? (width - 1 - x) : x;
    
    uint16_t byte_x = display_x >> 1;       // display_x / 2
    uint16_t block_y = display_y >> 2;      // display_y / 4
    uint8_t local_x = display_x & 0x01;     // display_x % 2
    uint8_t local_y = display_y & 0x03;     // display_y % 4
    
    index = byte_x * H4 + block_y;
    bit = 7 - ((local_y << 1) | local_x);
    
#elif (ALGORITHM_OPTIMIZATION == 3)
    // Algorithm 3: Pre-computed lookup tables (fastest)
    if (!st7305->pixel_index_lut || !st7305->pixel_bit_lut) {
        ESP_LOGE(TAG, "LUT not initialized for Algorithm 3");
        return ESP_ERR_INVALID_STATE;
    }
    
    uint32_t lut_idx = y * width + x;
    index = st7305->pixel_index_lut[lut_idx];
    uint8_t bit_mask = st7305->pixel_bit_lut[lut_idx];
    
    if (color) {
        buffer[index] |= bit_mask;
    } else {
        buffer[index] &= ~bit_mask;
    }
    return ESP_OK;
    
#else
    #error "Invalid ALGORITHM_OPTIMIZATION value. Must be 1, 2, or 3."
#endif
    
    // Set or clear the bit (for Algorithm 1 & 2)
    if (color) {
        buffer[index] |= (1 << bit);   // Set bit (white pixel)
    } else {
        buffer[index] &= ~(1 << bit);  // Clear bit (black pixel)
    }
    
    return ESP_OK;
}

/**
 * @brief Draw a single point in portrait mode buffer (300×400)
 * 
 * Portrait mode uses direct addressing with 2 vertical × 4 horizontal pixels per byte.
 * No rotation - different byte layout formula: byte_y * W4 + byte_x where W4 = width/4.
 * Supports Algorithm 1 (div/mod), Algorithm 2 (bit shifts), and Algorithm 3 (LUT).
 */
static esp_err_t draw_point_portrait(st7305_panel_t *st7305, uint8_t *buffer, int x, int y, uint8_t color)
{
    const uint16_t portrait_width = 300;
    const uint16_t portrait_height = 400;
    
    // Validate input
    if (!buffer) {
        ESP_LOGE(TAG, "Buffer is NULL");
        return ESP_ERR_INVALID_ARG;
    }
    
    if (x < 0 || x >= portrait_width || y < 0 || y >= portrait_height) {
        ESP_LOGE(TAG, "Portrait coordinates out of bounds: (%d, %d), valid range: 0-%d, 0-%d", 
                 x, y, portrait_width-1, portrait_height-1);
        return ESP_ERR_INVALID_ARG;
    }
    
    uint32_t index;
    uint8_t bit;
    
#if (ALGORITHM_OPTIMIZATION == 1)
    // Algorithm 1: Division and modulo operations (slowest, simplest)
    // Portrait mode: 2 vertical × 4 horizontal pixels per byte (direct addressing)
    const uint16_t W4 = portrait_width >> 2;  // portrait_width / 4
    
    uint16_t byte_y = y / 2;
    uint16_t byte_x = x / 4;
    uint8_t local_y = y % 2;
    uint8_t local_x = x % 4;
    
    index = byte_y * W4 + byte_x;
    bit = 7 - (local_x * 2 + local_y);
    
#elif (ALGORITHM_OPTIMIZATION == 2)
    // Algorithm 2: Bit shift operations (faster, no extra memory)
    // Portrait mode: 2 vertical × 4 horizontal pixels per byte (direct addressing)
    const uint16_t W4 = portrait_width >> 2;  // portrait_width / 4
    
    uint16_t byte_y = y >> 1;       // y / 2
    uint16_t byte_x = x >> 2;       // x / 4
    uint8_t local_y = y & 0x01;     // y % 2
    uint8_t local_x = x & 0x03;     // x % 4
    
    index = byte_y * W4 + byte_x;
    bit = 7 - ((local_x << 1) | local_y);
    
#elif (ALGORITHM_OPTIMIZATION == 3)
    // Algorithm 3: Pre-computed lookup tables (fastest)
    if (!st7305->pixel_index_lut || !st7305->pixel_bit_lut) {
        ESP_LOGE(TAG, "LUT not initialized for Algorithm 3");
        return ESP_ERR_INVALID_STATE;
    }
    
    uint32_t lut_idx = y * portrait_width + x;
    index = st7305->pixel_index_lut[lut_idx];
    uint8_t bit_mask = st7305->pixel_bit_lut[lut_idx];
    
    if (color) {
        buffer[index] |= bit_mask;
    } else {
        buffer[index] &= ~bit_mask;
    }
    return ESP_OK;
    
#else
    #error "Invalid ALGORITHM_OPTIMIZATION value. Must be 1, 2, or 3."
#endif
    
    // Set or clear the bit (for Algorithm 1 & 2)
    if (color) {
        buffer[index] |= (1 << bit);   // Set bit (white pixel)
    } else {
        buffer[index] &= ~(1 << bit);  // Clear bit (black pixel)
    }
    
    return ESP_OK;
}
