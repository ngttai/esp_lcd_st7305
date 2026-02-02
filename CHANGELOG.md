# Changelog

## [1.0.0] - 2026-02-02

### Added
- ESP-IDF driver component for ST7305 RLCD controller
- Tested on Waveshare 4.2" RLCD displays (400×300 monochrome)
- Support for 400×300 landscape and 300×400 portrait orientations
- Three optimization algorithms (ported from Waveshare implementation):
  - Algorithm 1: Division/modulo (low memory, slower)
  - Algorithm 2: Bit shifts (low memory, fast)
  - Algorithm 3: Lookup tables (360KB SPIRAM, fastest)
- Default initialization sequence based on Waveshare ESP32-S3-RLCD-4.2
- Custom initialization command support via vendor config
- Software mirror transforms (mirror_x, mirror_y)
- Hardware Y-axis inversion compensation
- SPI interface with configurable speed and DMA
- Standard panel operations: reset, init, draw_bitmap, mirror, invert_color, disp_on_off

### Technical
- 1-bit per pixel monochrome (ESP_LCD_COLOR_SPACE_MONOCHROME)
- Display buffer: 15,000 bytes per frame
- Requires ESP-IDF 5.0 or later (tested on ESP-IDF v5.x)
- Proper reset timing: High 50ms → Low 20ms → High 50ms

### Limitations
- swap_xy not supported (use orientation config instead)
- set_gap has limited effect
- Mirror transforms are software-based (not hardware)
