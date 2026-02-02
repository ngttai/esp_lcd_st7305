# ESP LCD ST7305

ESP-IDF driver component for ST7305 RLCD (Reflective LCD) controller.

Tested on **Waveshare 4.2" RLCD** displays using the ST7305 controller.

| LCD Controller | Display | Communication | Resolution      | Type | Datasheet |
| :------------: | :-----: | :-----------: | :-------------: | :--: | :-------: |
| ST7305         | Waveshare 4.2" RLCD | SPI | 400×300, 300×400 | 1bpp Mono | [PDF](https://files.waveshare.com/wiki/common/ST_7305_V0_2.pdf) |

## Features

- **ST7305 Controller Support**: Monochrome reflective LCD displays (1bpp)
- **1-bit Per Pixel**: Reflective LCD displays (400×300 or 300×400)
- **Dual Orientation**: Landscape (400×300) and portrait (300×400) modes
- **Three Algorithm Options**: Ported from Waveshare, configurable via menuconfig
  - Algorithm 1: Division/modulo (0 extra RAM, ~45ms/frame)
  - Algorithm 2: Bit shifts (0 extra RAM, ~33ms/frame) 
  - Algorithm 3: Lookup tables (360KB SPIRAM, ~21ms/frame, fastest)
- **Software Transforms**: Mirror X/Y support with automatic LUT rebuild (Algorithm 3)
- **Comprehensive Initialization**: Based on Waveshare ESP32-S3-RLCD-4.2 reference
- **Custom Init Commands**: Override default initialization sequence
- **esp_lcd Compatible**: Standard ESP-IDF LCD component interface

## Installation

### Option 1: Git Dependency

Add to your project's `idf_component.yml`:

```yaml
dependencies:
  esp_lcd_st7305:
    git: https://github.com/ngttai/esp_lcd_st7305.git
    version: v1.0.0  # Or use a specific branch/tag
```

### Option 2: Manual Installation

Copy this component directory to your project's `components/` folder:

```bash
cp -r esp_lcd_st7305 /path/to/your/project/components/
```

The component will be automatically detected and built with your project.

## Configuration

Access configuration via `idf.py menuconfig` → Component config → ESP LCD ST7305:

- **Display Orientation**: Select landscape (400×300) or portrait (300×400)
- **Algorithm Optimization**: Select performance/memory tradeoff
  - Algorithm 1: Minimal memory (0 extra bytes)
  - Algorithm 2: Balanced (0 extra bytes, 27% faster than Alg 1)
  - Algorithm 3: Maximum speed (requires 360KB SPIRAM, 2× faster than Alg 2)

**Note**: Algorithm 3 requires SPIRAM. Enable via `menuconfig` → Component config → ESP PSRAM → Support for external PSRAM.

## Default Initialization Sequence

Comprehensive initialization based on Waveshare ESP32-S3-RLCD-4.2:

| Command | Register | Purpose |
|---------|----------|---------|
| 0xD6 | NVM Load Control | Load non-volatile memory settings |
| 0xD1 | Booster Enable | Enable voltage booster circuit |
| 0xC0 | Gate Voltage | Configure VGH/VGL levels |
| 0xC1-C5 | VSHP/VSHN/VSLP/VSLN | Source voltage settings |
| 0xB2-B4 | Display Timing | Source/Gate scan control |
| 0x62 | VCOM Control | Contrast voltage |
| 0x3A | Interface Format | 1bpp monochrome (0x11) |
| 0x36 | MADCTL | Memory access control (0x48) |
| 0x2A, 0x2B | CASET/RASET | Display window |

**Hardware Reset**: High 50ms → Low 20ms → High 50ms

## Usage Example

### Basic Setup

```c
#include "esp_lcd_st7305.h"

#define LCD_HOST        SPI2_HOST
#define LCD_PIXEL_CLK   40000000  // 40MHz
#define PIN_SCLK        GPIO_NUM_12
#define PIN_MOSI        GPIO_NUM_13
#define PIN_CS          GPIO_NUM_10
#define PIN_DC          GPIO_NUM_11
#define PIN_RST         GPIO_NUM_9

// Initialize SPI bus
spi_bus_config_t bus_cfg = {
    .sclk_io_num = PIN_SCLK,
    .mosi_io_num = PIN_MOSI,
    .miso_io_num = -1,
    .quadwp_io_num = -1,
    .quadhd_io_num = -1,
    .max_transfer_sz = 400 * 300 / 8 + 8,  // 15008 bytes for 400×300 @ 1bpp
};
ESP_ERROR_CHECK(spi_bus_initialize(LCD_HOST, &bus_cfg, SPI_DMA_CH_AUTO));

// Install panel IO
esp_lcd_panel_io_handle_t io_handle = NULL;
esp_lcd_panel_io_spi_config_t io_cfg = {
    .dc_gpio_num = PIN_DC,
    .cs_gpio_num = PIN_CS,
    .pclk_hz = LCD_PIXEL_CLK,
    .spi_mode = 0,
    .trans_queue_depth = 10,
    .lcd_cmd_bits = 8,
    .lcd_param_bits = 8,
};
ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)LCD_HOST, &io_cfg, &io_handle));

// Install ST7305 panel driver
esp_lcd_panel_handle_t panel_handle = NULL;
esp_lcd_panel_dev_config_t panel_cfg = {
    .reset_gpio_num = PIN_RST,
    .color_space = ESP_LCD_COLOR_SPACE_MONOCHROME,
    .bits_per_pixel = 1,
};
ESP_ERROR_CHECK(esp_lcd_new_panel_st7305(io_handle, &panel_cfg, &panel_handle));

// Initialize and turn on display
ESP_ERROR_CHECK(esp_lcd_panel_reset(panel_handle));
ESP_ERROR_CHECK(esp_lcd_panel_init(panel_handle));
ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(panel_handle, true));
```

### Drawing to Display

```c
// Prepare 1bpp buffer: 400×300 = 15000 bytes (landscape)
size_t buffer_size = 400 * 300 / 8;
uint8_t *buffer = heap_caps_malloc(buffer_size, MALLOC_CAP_DMA);
memset(buffer, 0xFF, buffer_size);  // Fill with white

// Draw to display
ESP_ERROR_CHECK(esp_lcd_panel_draw_bitmap(panel_handle, 0, 0, 400, 300, buffer));
free(buffer);
```

### Custom Initialization Commands

```c
static const st7305_lcd_init_cmd_t custom_init_cmds[] = {
    {0xD6, (uint8_t[]){0x17, 0x02}, 2, 0},  // NVM Load
    {0xD1, (uint8_t[]){0x01}, 1, 0},         // Booster Enable
    {0x11, NULL, 0, 200},                    // Sleep Out + delay
    {0x29, NULL, 0, 0},                      // Display On
};

st7305_vendor_config_t vendor_cfg = {
    .init_cmds = custom_init_cmds,
    .init_cmds_size = sizeof(custom_init_cmds) / sizeof(st7305_lcd_init_cmd_t),
};

esp_lcd_panel_dev_config_t panel_cfg = {
    .reset_gpio_num = PIN_RST,
    .color_space = ESP_LCD_COLOR_SPACE_MONOCHROME,
    .bits_per_pixel = 1,
    .vendor_config = &vendor_cfg,  // Use custom init
};
```

### Mirror Transform

```c
// Mirror display (requires redraw to see effect)
ESP_ERROR_CHECK(esp_lcd_panel_mirror(panel_handle, true, false));  // Mirror X-axis
```

## Technical Details

### Memory Layout

- **Display Buffer**: 15,000 bytes (400×300 @ 1bpp) per frame
- **Algorithm 1/2**: No extra RAM required
- **Algorithm 3**: 360KB lookup tables (SPIRAM recommended)
  - pixel_index_lut: 240KB (400×300×2 bytes)
  - pixel_bit_lut: 120KB (400×300×1 byte)

### Performance (@ 40MHz SPI)

| Algorithm | Extra RAM | Frame Time | FPS | Use Case |
|-----------|-----------|------------|-----|----------|
| 1 (div/mod) | 0 bytes | ~45ms | ~22 | Memory-constrained |
| 2 (bit shift) | 0 bytes | ~33ms | ~30 | Balanced |
| 3 (LUT) | 360KB | ~21ms | ~47 | Maximum performance |

### Pixel Format

ST7305 controller uses 2×4 pixel blocks per byte:
- **Landscape (400×300)**: Rotated addressing, Y-axis inversion compensated
- **Portrait (300×400)**: Direct addressing, no rotation

Orientation is determined by width/height values (not swap_xy).

**Note**: Algorithms ported from Waveshare reference implementation.

## Notes

- Tested on Waveshare 4.2" RLCD displays with ST7305 controller
- Monochrome only (1-bit per pixel), no color support
- Requires ESP-IDF 5.0 or later
- Algorithms ported from Waveshare reference implementation
- Algorithm 3 automatically falls back to internal RAM if SPIRAM unavailable (may cause allocation failure)
- Hardware reset follows Waveshare timing specification

### Limitations

- **swap_xy not supported**: Orientation is determined by width/height configuration (via menuconfig), not the swap_xy API
- **set_gap has limited effect**: Gap adjustment may not work as expected for all display configurations
- **Mirror transform is software-based**: Mirror X/Y operations are implemented in software, requiring LUT rebuild for Algorithm 3. Redraw required to see effect.

## References

- [ST7305 Datasheet](https://files.waveshare.com/wiki/common/ST_7305_V0_2.pdf)
- [Waveshare ESP32-S3-RLCD-4.2](https://www.waveshare.com/wiki/ESP32-S3-RLCD-4.2)

## License

Apache License 2.0

```c
// Prepare 1bpp buffer: 400×300 = 15000 bytes (landscape)
size_t buffer_size = 400 * 300 / 8;
uint8_t *buffer = heap_caps_malloc(buffer_size, MALLOC_CAP_DMA);
memset(buffer, 0xFF, buffer_size);  // Fill with white

// Draw to display
ESP_ERROR_CHECK(esp_lcd_panel_draw_bitmap(panel_handle, 0, 0, 400, 300, buffer));
free(buffer);
```

### Custom Initialization Commands

```c
static const st7305_lcd_init_cmd_t custom_init_cmds[] = {
    {0xD6, (uint8_t[]){0x17, 0x02}, 2, 0},  // NVM Load
    {0xD1, (uint8_t[]){0x01}, 1, 0},         // Booster Enable
    {0x11, NULL, 0, 200},                    // Sleep Out + delay
    {0x29, NULL, 0, 0},                      // Display On
};

st7305_vendor_config_t vendor_cfg = {
    .init_cmds = custom_init_cmds,
    .init_cmds_size = sizeof(custom_init_cmds) / sizeof(st7305_lcd_init_cmd_t),
};

esp_lcd_panel_dev_config_t panel_cfg = {
    .reset_gpio_num = PIN_RST,
    .color_space = ESP_LCD_COLOR_SPACE_MONOCHROME,
    .bits_per_pixel = 1,
    .vendor_config = &vendor_cfg,  // Use custom init
};
```

### Mirror Transform

```c
// Mirror display (requires redraw to see effect)
ESP_ERROR_CHECK(esp_lcd_panel_mirror(panel_handle, true, false));  // Mirror X-axis
```

## Technical Details
