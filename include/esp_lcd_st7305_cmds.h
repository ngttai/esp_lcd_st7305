/*
 * SPDX-FileCopyrightText: 2024-2026 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */
/**
 * @file
 * @brief ESP LCD ST7305 Init Commands
 */

#pragma once
#include "esp_lcd_st7305.h"

// ST7305 Command Definitions
#define ST7305_CMD_CASET    0x2A  // Column Address Set
#define ST7305_CMD_RASET    0x2B  // Row Address Set
#define ST7305_CMD_RAMWR    0x2C  // Memory Write
#define ST7305_CMD_MADCTL   0x36  // Memory Data Access Control

// MADCTL Bit Definitions
#define ST7305_MADCTL_MY    0x80  // Row Address Order
#define ST7305_MADCTL_MX    0x40  // Column Address Order
#define ST7305_MADCTL_MV    0x20  // Row/Column Exchange
#define ST7305_MADCTL_ML    0x10  // Vertical Refresh Order
#define ST7305_MADCTL_RGB   0x00  // RGB-BGR Order

/**
 * @brief Default ST7305 RLCD initialization commands
 * 
 * Based on Waveshare ESP32-S3-RLCD-4.2 reference implementation
 */
static const st7305_lcd_init_cmd_t st7305_rlcd_init_cmds_default[] = {
    // NVM Load Control
    {0xD6, (uint8_t[]){0x17, 0x02}, 2, 0},
    
    // Booster Enable
    {0xD1, (uint8_t[]){0x01}, 1, 0},
    
    // Gate Voltage Control
    {0xC0, (uint8_t[]){0x11, 0x04}, 2, 0},
    
    // VSHP Setting
    {0xC1, (uint8_t[]){0x41, 0x41, 0x41, 0x41}, 4, 0},
    
    // VSHN Setting
    {0xC2, (uint8_t[]){0x19, 0x19, 0x19, 0x19}, 4, 0},
    
    // VSLP Setting
    {0xC4, (uint8_t[]){0x41, 0x41, 0x41, 0x41}, 4, 0},
    
    // VSLN Setting
    {0xC5, (uint8_t[]){0x19, 0x19, 0x19, 0x19}, 4, 0},
    
    // VGH/VGL Control
    {0xD8, (uint8_t[]){0xA6, 0xE9}, 2, 0},
    
    // Display Mode Control
    {0xB2, (uint8_t[]){0x05}, 1, 0},
    
    // Source/Gate Scan Control
    {0xB3, (uint8_t[]){0xE5, 0xF6, 0x05, 0x46, 0x77, 0x77, 0x77, 0x77, 0x76, 0x45}, 10, 0},
    
    // Gate EQ Control
    {0xB4, (uint8_t[]){0x05, 0x46, 0x77, 0x77, 0x77, 0x77, 0x76, 0x45}, 8, 0},
    
    // VCOM Control
    {0x62, (uint8_t[]){0x32, 0x03, 0x1F}, 3, 0},
    
    // LV Detection Control
    {0xB7, (uint8_t[]){0x13}, 1, 0},
    
    // OSC Control
    {0xB0, (uint8_t[]){0x64}, 1, 0},
    
    // Sleep Out
    {0x11, NULL, 0, 200},
    
    // VCOM Output Enable
    {0xC9, (uint8_t[]){0x00}, 1, 0},
    
    // Memory Data Access Control (MADCTL)
    {0x36, (uint8_t[]){0x48}, 1, 0},
    
    // Interface Pixel Format
    {0x3A, (uint8_t[]){0x11}, 1, 0},  // 1-bit per pixel mode
    
    // CABC Control
    {0xB9, (uint8_t[]){0x20}, 1, 0},
    
    // Frame Rate Control
    {0xB8, (uint8_t[]){0x29}, 1, 0},
    
    // Display Inversion On
    {0x21, NULL, 0, 0},
    
    // Column Address Set
    {0x2A, (uint8_t[]){0x12, 0x2A}, 2, 0},
    
    // Page Address Set  
    {0x2B, (uint8_t[]){0x00, 0xC7}, 2, 0},
    
    // Tearing Effect Line ON
    {0x35, (uint8_t[]){0x00}, 1, 0},
    
    // Oscillator Control
    {0xD0, (uint8_t[]){0xFF}, 1, 0},
    
    // Idle Mode Off
    {0x38, NULL, 0, 0},
    
    // Display On
    {0x29, NULL, 0, 0},
};
