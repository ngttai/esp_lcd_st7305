/*
 * SPDX-FileCopyrightText: 2024-2026 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */
/**
 * @file
 * @brief ESP LCD: ST7305
 */

#pragma once

#include "esp_lcd_panel_vendor.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief ST7305 SPI bus configuration macro
 *
 * This macro initializes the SPI bus configuration for ST7305 LCD panels
 *
 * @param sclk  GPIO number for SPI clock line
 * @param mosi  GPIO number for SPI MOSI line
 * @param max_trans_bytes  Maximum transfer size in bytes
 */
#define ST7305_PANEL_BUS_SPI_CONFIG(sclk, mosi, max_trans_bytes) \
    {                                                            \
        .sclk_io_num = sclk,                                     \
        .mosi_io_num = mosi,                                     \
        .miso_io_num = -1,                                       \
        .quadwp_io_num = -1,                                     \
        .quadhd_io_num = -1,                                     \
        .max_transfer_sz = max_trans_bytes,                      \
    }

/**
 * @brief ST7305 SPI panel IO configuration macro
 *
 * This macro initializes the SPI panel IO configuration for ST7305 LCD panels
 *
 * @param cs    GPIO number for chip select line
 * @param dc    GPIO number for data/command selection line
 * @param clk   SPI clock frequency in Hz
 * @param callback  User callback function (can be NULL)
 * @param callback_ctx  User callback context (can be NULL)
 */
#define ST7305_PANEL_IO_SPI_CONFIG(cs, dc, clk, callback, callback_ctx) \
    {                                                                   \
        .dc_gpio_num = dc,                                              \
        .cs_gpio_num = cs,                                              \
        .pclk_hz = clk,                                                 \
        .lcd_cmd_bits = 8,                                              \
        .lcd_param_bits = 8,                                            \
        .spi_mode = 0,                                                  \
        .trans_queue_depth = 10,                                        \
        .on_color_trans_done = callback,                                \
        .user_ctx = callback_ctx,                                       \
    }

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief ST7305 display dimensions
 * 
 * ST7305 supports both landscape and portrait orientations:
 * - Landscape: 400×300 (default)
 * - Portrait: 300×400
 * 
 * Configure via menuconfig: Component config → ESP LCD ST7305 Configuration → Display orientation
 */
#ifdef CONFIG_LCD_ST7305_WIDTH
#define LCD_ST7305_WIDTH  CONFIG_LCD_ST7305_WIDTH
#define LCD_ST7305_HEIGHT CONFIG_LCD_ST7305_HEIGHT
#else
// Default to landscape if Kconfig not available
#define LCD_ST7305_WIDTH  400
#define LCD_ST7305_HEIGHT 300
#endif

/**
 * @brief LCD panel initialization commands.
 *
 */
typedef struct {
    int cmd;                /*<! The specific LCD command */
    const void *data;       /*<! Buffer that holds the command specific data */
    size_t data_bytes;      /*<! Size of `data` in memory, in bytes */
    unsigned int delay_ms;  /*<! Delay in milliseconds after this command */
} st7305_lcd_init_cmd_t;

/**
 * @brief LCD panel vendor configuration.
 *
 * @note  This structure needs to be passed to the `vendor_config` field in `esp_lcd_panel_dev_config_t`.
 *
 */
typedef struct {
    const st7305_lcd_init_cmd_t
    *init_cmds;     /*!< Pointer to initialization commands array. Set to NULL if using default commands.
                                                 *   The array should be declared as `static const` and positioned outside the function.
                                                 *   Please refer to `vendor_specific_init_default` in source file.
                                                 */
    uint16_t init_cmds_size;                    /*<! Number of commands in above array */
} st7305_vendor_config_t;

/**
 * @brief Create LCD panel for model ST7305 (RLCD - Reflective LCD)
 *
 * @note  ST7305 is a monochrome RLCD controller. Only ESP_LCD_COLOR_SPACE_MONOCHROME is supported.
 * @note  Default initialization sequence is optimized for RLCD displays based on Waveshare ESP32-S3-RLCD-4.2
 *        reference implementation, including comprehensive voltage control, timing, and display settings.
 * @note  Vendor specific initialization can be different between manufacturers. Custom initialization 
 *        commands can be provided via st7305_vendor_config_t if needed.
 *
 * @param[in] io LCD panel IO handle
 * @param[in] panel_dev_config General panel device configuration. Must set color_space to 
 *                              ESP_LCD_COLOR_SPACE_MONOCHROME and bits_per_pixel to 1.
 * @param[out] ret_panel Returned LCD panel handle
 * @return
 *          - ESP_ERR_INVALID_ARG   if parameter is invalid
 *          - ESP_ERR_NO_MEM        if out of memory
 *          - ESP_OK                on success
 */
esp_err_t esp_lcd_new_panel_st7305(const esp_lcd_panel_io_handle_t io,
                                    const esp_lcd_panel_dev_config_t *panel_dev_config, esp_lcd_panel_handle_t *ret_panel);

#ifdef __cplusplus
}
#endif
