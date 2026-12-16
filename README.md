# ST7789

Sitronix ST7789 SPI 彩屏驱动模块，支持 RGB565 窗口与填充写入 / Driver Module for the Sitronix ST7789 SPI TFT display with RGB565 window and fill writes

## 1. 模块作用 / Purpose

ST7789 通过四线 SPI 驱动 Sitronix ST7789 彩屏控制器，支持 0°/90°/180°/270° 旋转、非对称窗口偏移（如 135×240、172×320、240×240、240×320 面板）、RGB/BGR 顺序、反色、休眠、背光控制以及同步 RGB565 矩形写入与纯色填充。

`auto_init` 为 `false`（默认）时，构造函数仅绑定外设、不执行阻塞延时；由单一显示任务调用 `Init()` 完成复位与初始化（约含 260 ms 等待）。`rst` 为 `nullptr` 时改用 `SWRESET (0x01)` 软复位；`bl` 为 `nullptr` 时跳过背光引脚操作。模块不分配整帧显存，按 SPI 底层收发缓冲的较小值自动以偶数字节分块发送，保证像素字节边界完整且出错时释放片选。

模块提供以下公共方法：

- `LibXR::ErrorCode Init()`：执行硬复位或软复位并初始化控制器，成功后点亮可选背光。
- `LibXR::ErrorCode SetRotation(Rotation rotation)`：在帧间切换显示方向并自动更新 240×320 显存偏移。
- `LibXR::ErrorCode WriteRect(uint16_t x, uint16_t y, uint16_t width, uint16_t height, const uint8_t* pixels, size_t size)`：阻塞写入大端序 RGB565 矩形像素数据。
- `LibXR::ErrorCode FillRect(uint16_t x, uint16_t y, uint16_t width, uint16_t height, uint16_t rgb565)`：零堆分配纯色填充矩形区域。
- `LibXR::ErrorCode FillScreen(uint16_t rgb565)`：以单一 RGB565 颜色清屏。
- `LibXR::ErrorCode SetSleep(bool sleep)` / `SetDisplayOn(bool on)` / `SetInvert(bool invert)` / `SetBacklight(bool on)`：电源、反色与背光控制。
- `uint16_t Width() const` / `uint16_t Height() const` / `Rotation GetRotation() const` / `bool IsReady() const`：查询当前逻辑分辨率、方向与就绪状态。
- `static constexpr uint16_t Color565(uint8_t r, uint8_t g, uint8_t b)`：8 位 RGB 转 RGB565 辅助函数。

ST7789 drives a Sitronix ST7789 TFT display over four-wire SPI, supporting 0°/90°/180°/270° rotation, asymmetric panel offsets (such as 135×240, 172×320, 240×240, and 240×320 panels), RGB/BGR subpixel order, inversion, sleep, optional backlight control, and synchronous RGB565 rectangle writes and solid fills.

With `auto_init` set to `false` (default), the constructor only binds peripherals without blocking; a single display task calls `Init()` to reset and initialize the panel (~260 ms of delays). When `rst` is `nullptr`, `SWRESET (0x01)` is used instead of a hardware reset pulse; when `bl` is `nullptr`, backlight writes are skipped. The module allocates no framebuffer, chunks transfers to even byte lengths bounded by the smaller of the SPI RX and TX buffers, and always releases chip select on error.

The Module provides the following public methods:

- `LibXR::ErrorCode Init()`: reset and initialize the controller, enabling the optional backlight on success.
- `LibXR::ErrorCode SetRotation(Rotation rotation)`: change orientation between frames and recompute 240×320 RAM offsets.
- `LibXR::ErrorCode WriteRect(uint16_t x, uint16_t y, uint16_t width, uint16_t height, const uint8_t* pixels, size_t size)`: synchronously write big-endian RGB565 pixel bytes.
- `LibXR::ErrorCode FillRect(uint16_t x, uint16_t y, uint16_t width, uint16_t height, uint16_t rgb565)`: zero-heap solid rectangle fill.
- `LibXR::ErrorCode FillScreen(uint16_t rgb565)`: clear the entire viewport with a solid RGB565 color.
- `LibXR::ErrorCode SetSleep(bool sleep)` / `SetDisplayOn(bool on)` / `SetInvert(bool invert)` / `SetBacklight(bool on)`: power, inversion, and backlight controls.
- `uint16_t Width() const` / `uint16_t Height() const` / `Rotation GetRotation() const` / `bool IsReady() const`: query viewport geometry, orientation, and readiness.
- `static constexpr uint16_t Color565(uint8_t r, uint8_t g, uint8_t b)`: convert 8-bit RGB channels to RGB565.

## 2. 构造接口 / Constructor

```cpp
ST7789(LibXR::SPI& spi, LibXR::GPIO& cs, LibXR::GPIO& dc,
       LibXR::GPIO* rst, LibXR::GPIO* bl,
       const Param& param = {.width = 135,
                             .height = 240,
                             .x_offset = 52,
                             .y_offset = 40,
                             .rotation = Rotation::DEG_270,
                             .bgr = false,
                             .invert = true,
                             .backlight_active_high = true,
                             .spi_timeout_ms = 100,
                             .auto_init = false});
```

依赖：

- `spi`：专用 `LibXR::SPI` 总线（推荐 SPI 模式 0），取自 BSP 的硬件注册（`XR_REGISTER`）。
- `cs`：低有效片选 `LibXR::GPIO`。
- `dc`：数据/命令选择 `LibXR::GPIO`（低为命令，高为数据）。
- `rst`：可选低有效硬件复位 `LibXR::GPIO*`；未接复位脚时在配置中填写 `nullptr`。
- `bl`：可选背光控制 `LibXR::GPIO*`；硬件常亮或由 PWM 外部控制时填写 `nullptr`。

配置参数（`Param`）：

- `width`、`height`：方向 0 下的原生分辨率，默认 135 × 240，须满足 `width + x_offset <= 240` 且 `height + y_offset <= 320`。
- `x_offset`、`y_offset`：方向 0 下可见区域在 240 × 320 显存中的起点偏移，默认 (52, 40)。
- `rotation`：初始方向枚举（`ST7789::Rotation::DEG_0` / `DEG_90` / `DEG_180` / `DEG_270`），默认 `DEG_270`。
- `bgr`：是否启用 BGR 顺序，默认 `false`。
- `invert`：是否开启颜色反色，默认 `true`。
- `backlight_active_high`：背光引脚高有效为 `true`，低有效为 `false`，默认 `true`。
- `spi_timeout_ms`：单次 SPI 分块传输超时（ms），默认 100；0 按 100 处理。
- `auto_init`：为 `true` 时在构造函数中执行 `Init()`，默认 `false`。

Dependencies:

- `spi`: dedicated `LibXR::SPI` bus (SPI mode 0 recommended), taken from the BSP's Registration (`XR_REGISTER`).
- `cs`: active-low chip select `LibXR::GPIO`.
- `dc`: data/command select `LibXR::GPIO` (low for command, high for data).
- `rst`: optional active-low reset `LibXR::GPIO*`; write `nullptr` when using software reset.
- `bl`: optional backlight `LibXR::GPIO*`; write `nullptr` when hardware-tied or externally controlled.

Configuration parameters (`Param`):

- `width`, `height`: native panel dimensions at `DEG_0`, default 135 × 240; must satisfy `width + x_offset <= 240` and `height + y_offset <= 320`.
- `x_offset`, `y_offset`: column and row offsets in 240 × 320 RAM at `DEG_0`, default (52, 40).
- `rotation`: initial orientation (`ST7789::Rotation::DEG_0` / `DEG_90` / `DEG_180` / `DEG_270`), default `DEG_270`.
- `bgr`: enable BGR subpixel order when `true`, default `false`.
- `invert`: enable display inversion when `true`, default `true`.
- `backlight_active_high`: backlight polarity (`true` for active-high), default `true`.
- `spi_timeout_ms`: timeout per SPI chunk in ms, default 100; 0 is treated as 100.
- `auto_init`: call `Init()` inside the constructor when `true`, default `false`.

## 3. Topic

无 / None

## 4. 配置示例 / Configuration Example

`xrobot instance add xiaoshuaijie/ST7789` 写入的实例，外设名称填写为 BSP 通过 `XR_REGISTER` 注册的名称，未使用的可选引脚填写 `nullptr`：

An instance written by `xrobot instance add xiaoshuaijie/ST7789`, with registered BSP peripheral names and `nullptr` for unused optional pins:

```yaml
modules:
  - module: xiaoshuaijie/ST7789
    id: st7789_0
    args:
      - spi: lcd_spi
      - cs: lcd_cs
      - dc: lcd_dc
      - rst: lcd_rst
      - bl: nullptr
      - param:
          width: 135
          height: 240
          x_offset: 52
          y_offset: 40
          rotation: ST7789::Rotation::DEG_270
          bgr: false
          invert: true
          backlight_active_high: true
          spi_timeout_ms: 100
          auto_init: false
```

## 5. 依赖与硬件 / Dependencies and Hardware

依赖：LibXR（C++20）。

硬件：一片四线 SPI 连接的 ST7789 屏幕，BSP 注册一路 SPI 与 2–4 个推挽输出 GPIO（`cs`、`dc` 必选，`rst`、`bl` 可选）。SPI 单次可用收发缓冲均须至少 2 字节（建议 480 字节以上以单次发送一整行 240 px）；LibXR v2.0.1 双缓冲模式下底层缓冲起始地址按 `size_t` 对齐且总长度为 `2 × alignof(size_t)` 的倍数。

Dependencies: LibXR (C++20).

Hardware: a four-wire SPI ST7789 panel with one SPI bus and 2–4 push-pull output GPIOs registered by the BSP (`cs` and `dc` required; `rst` and `bl` optional). Active SPI RX and TX buffers must each hold at least 2 bytes (480 bytes or more recommended to transfer a 240-pixel scanline in one chunk); under LibXR v2.0.1 double-buffering, align backing buffers to `size_t` and size them as multiples of `2 × alignof(size_t)`.
