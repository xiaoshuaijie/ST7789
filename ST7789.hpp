#pragma once

// clang-format off
/* === MODULE MANIFEST V2 ===
module_description: Sitronix ST7789 SPI 彩屏驱动模块，支持 RGB565 窗口与填充写入 / Driver Module for the Sitronix ST7789 SPI TFT display with RGB565 window and fill writes
depends: []
=== END MANIFEST === */
// clang-format on

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>

#include "gpio.hpp"
#include "libxr.hpp"
#include "semaphore.hpp"
#include "spi.hpp"
#include "thread.hpp"

/**
 * @brief Sitronix ST7789 四线 SPI 彩屏驱动模块，由单一显示任务独占调用。
 *        Driver Module for the Sitronix ST7789 four-wire SPI TFT display, owned by a
 *        single display task.
 */
class ST7789
{
 public:
  /**
   * @brief 顺时针旋转方向。
   *        Clockwise display orientation.
   */
  enum class Rotation : uint8_t
  {
    DEG_0 = 0,    ///< 0°（原生方向） / 0 degrees (native)
    DEG_90 = 1,   ///< 顺时针 90° / 90 degrees clockwise
    DEG_180 = 2,  ///< 顺时针 180° / 180 degrees clockwise
    DEG_270 = 3,  ///< 顺时针 270° / 270 degrees clockwise
  };

  /**
   * @brief 屏幕原生几何与显示参数。
   *        Native panel geometry and display parameters.
   */
  struct Param
  {
    uint16_t width;              ///< 方向 0 原生宽度 (px)
                                 ///< Native panel width at DEG_0 (px)
    uint16_t height;             ///< 方向 0 原生高度 (px)
                                 ///< Native panel height at DEG_0 (px)
    uint16_t x_offset;           ///< 方向 0 在 240×320 RAM 中的列起点偏移
                                 ///< Column offset in 240x320 controller RAM at DEG_0
    uint16_t y_offset;           ///< 方向 0 在 240×320 RAM 中的行起点偏移
                                 ///< Row offset in 240x320 controller RAM at DEG_0
    Rotation rotation;           ///< 初始显示方向
                                 ///< Initial display orientation
    bool bgr;                    ///< 为 true 时选择 BGR 子像素顺序，否则 RGB
                                 ///< When true, select BGR subpixel order instead of RGB
    bool invert;                 ///< 为 true 时开启显示反色（IPS 屏通常为 true）
                                 ///< When true, enable display color inversion
    bool backlight_active_high;  ///< 背光使能有效电平，true 表示高电平点亮
                                 ///< Backlight active polarity; true means active-high
    uint32_t
        spi_timeout_ms;  ///< 单次 SPI 分块传输超时 (ms)，0 按 100 处理
                         ///< Timeout per SPI chunk transfer (ms); 0 is treated as 100
    bool auto_init;      ///< 为 true 时在构造函数中执行 Init()（约阻塞 260 ms）
                         ///< When true, run Init() in the constructor (~260 ms blocking)
  };

  /**
   * @brief 构造 ST7789 驱动实例；auto_init 为 false 时仅绑定外设，由显示任务调用 Init()。
   *        Construct ST7789; when auto_init is false, only bind peripherals and let the
   *        display task call Init().
   *
   * @param spi 专用 SPI 总线（推荐模式 0），收发活动缓冲均须至少 2 字节。
   *            Dedicated SPI bus (mode 0 recommended) with active RX/TX buffers >= 2
   * bytes.
   * @param cs 低有效片选 GPIO。
   *           Active-low chip select GPIO.
   * @param dc 数据/命令选择 GPIO（低为命令，高为数据）。
   *           Data/command select GPIO (low for command, high for data).
   * @param rst 可选低有效复位 GPIO；为 nullptr 时使用 SWRESET 软复位。
   *            Optional active-low reset GPIO; nullptr uses SWRESET software reset.
   * @param bl 可选背光控制 GPIO；为 nullptr 时背光由硬件常亮或外部控制。
   *           Optional backlight control GPIO; nullptr when tied by hardware.
   * @param param 屏幕参数。
   *              Panel parameters.
   */
  ST7789(LibXR::SPI& spi, LibXR::GPIO& cs, LibXR::GPIO& dc, LibXR::GPIO* rst,
         LibXR::GPIO* bl,
         const Param& param = {.width = 135,
                               .height = 240,
                               .x_offset = 52,
                               .y_offset = 40,
                               .rotation = Rotation::DEG_270,
                               .bgr = false,
                               .invert = true,
                               .backlight_active_high = true,
                               .spi_timeout_ms = 100,
                               .auto_init = false})
      : param_(param),
        rotation_(param.rotation),
        spi_(std::addressof(spi)),
        cs_(std::addressof(cs)),
        dc_(std::addressof(dc)),
        rst_(rst),
        bl_(bl),
        op_write_(sem_spi_, param.spi_timeout_ms == 0u ? DEFAULT_SPI_TIMEOUT_MS
                                                       : param.spi_timeout_ms)
  {
    if (param_.auto_init)
    {
      (void)Init();
    }
  }

  /**
   * @brief 将 8 位 RGB 颜色打包为 RGB565 像素值。
   *        Pack 8-bit RGB channels into a 16-bit RGB565 color.
   *
   * @param r 红色分量 (0–255)。
   *          Red channel (0–255).
   * @param g 绿色分量 (0–255)。
   *          Green channel (0–255).
   * @param b 蓝色分量 (0–255)。
   *          Blue channel (0–255).
   * @return 16 位 RGB565 颜色值。
   *         16-bit RGB565 color value.
   */
  static constexpr uint16_t Color565(uint8_t r, uint8_t g, uint8_t b)
  {
    return static_cast<uint16_t>((static_cast<uint16_t>(r & 0xF8u) << 8) |
                                 (static_cast<uint16_t>(g & 0xFCu) << 3) |
                                 (static_cast<uint16_t>(b) >> 3));
  }

  /**
   * @brief 复位并初始化 ST7789 控制器（含约 260 ms 延时，仅在任务上下文调用）。
   *        Reset and initialize the ST7789 controller (~260 ms delays; task context
   * only).
   *
   * @return 成功返回 OK；参数越界返回 ARG_ERR；否则返回首个 SPI 错误码。
   *         OK on success; ARG_ERR on invalid geometry; first SPI error otherwise.
   */
  LibXR::ErrorCode Init()
  {
    ready_ = false;
    if (static_cast<uint8_t>(param_.rotation) > 3u || param_.width == 0u ||
        param_.height == 0u ||
        static_cast<uint32_t>(param_.width) + param_.x_offset > RAM_WIDTH ||
        static_cast<uint32_t>(param_.height) + param_.y_offset > RAM_HEIGHT)
    {
      return LibXR::ErrorCode::ARG_ERR;
    }

    cs_->Write(true);
    SetBacklight(false);

    LibXR::ErrorCode ec = LibXR::ErrorCode::OK;
    if (rst_ != nullptr)
    {
      rst_->Write(false);
      LibXR::Thread::Sleep(20);
      rst_->Write(true);
      LibXR::Thread::Sleep(120);
    }
    else
    {
      ec = SendCommand(CMD_SWRESET);
      if (ec != LibXR::ErrorCode::OK)
      {
        return ec;
      }
      LibXR::Thread::Sleep(150);
    }

    ec = SendCommand(CMD_SLPOUT);
    if (ec != LibXR::ErrorCode::OK)
    {
      return ec;
    }
    LibXR::Thread::Sleep(120);

    const uint8_t PIXEL_FMT = 0x55;  // 16-bit/pixel RGB565
    ec = SendCommand(CMD_COLMOD, &PIXEL_FMT, 1);
    if (ec == LibXR::ErrorCode::OK)
    {
      ec = ApplyRotation(param_.rotation);
    }
    if (ec == LibXR::ErrorCode::OK)
    {
      ec = SendCommand(param_.invert ? CMD_INVON : CMD_INVOFF);
    }
    if (ec == LibXR::ErrorCode::OK)
    {
      ec = SendCommand(CMD_NORON);
    }
    if (ec == LibXR::ErrorCode::OK)
    {
      ec = SendCommand(CMD_DISPON);
    }

    ready_ = (ec == LibXR::ErrorCode::OK);
    if (ready_)
    {
      SetBacklight(true);
    }
    return ec;
  }

  /**
   * @brief 帧间切换显示方向并更新窗口偏移。
   *        Change display orientation between frames and update RAM offsets.
   *
   * @param rotation 目标方向。
   *                 Target orientation.
   * @return 成功返回 OK；方向非法返回 ARG_ERR；未初始化返回 STATE_ERR；否则返回 SPI
   * 错误码。 OK on success; ARG_ERR if invalid; STATE_ERR if not ready; SPI error
   * otherwise.
   */
  LibXR::ErrorCode SetRotation(Rotation rotation)
  {
    if (static_cast<uint8_t>(rotation) > 3u)
    {
      return LibXR::ErrorCode::ARG_ERR;
    }
    if (!ready_)
    {
      return LibXR::ErrorCode::STATE_ERR;
    }
    return ApplyRotation(rotation);
  }

  /**
   * @brief 控制休眠状态。
   *        Enter or exit controller sleep mode.
   *
   * @param sleep true 进入休眠，false 退出休眠（退出含 120 ms 等待）。
   *              True to enter sleep, false to wake (includes 120 ms delay on wake).
   * @return 成功返回 OK；未初始化返回 STATE_ERR；否则返回 SPI 错误码。
   *         OK on success; STATE_ERR if not ready; SPI error otherwise.
   */
  LibXR::ErrorCode SetSleep(bool sleep)
  {
    if (!ready_)
    {
      return LibXR::ErrorCode::STATE_ERR;
    }
    const LibXR::ErrorCode EC = SendCommand(sleep ? CMD_SLPIN : CMD_SLPOUT);
    if (EC == LibXR::ErrorCode::OK && !sleep)
    {
      LibXR::Thread::Sleep(120);
    }
    return EC;
  }

  /**
   * @brief 开关显示输出（不改变显存内容）。
   *        Turn panel display output on or off without altering controller RAM.
   *
   * @param on true 打开显示，false 关闭显示。
   *           True to turn display on, false to turn display off.
   * @return 成功返回 OK；未初始化返回 STATE_ERR；否则返回 SPI 错误码。
   *         OK on success; STATE_ERR if not ready; SPI error otherwise.
   */
  LibXR::ErrorCode SetDisplayOn(bool on)
  {
    if (!ready_)
    {
      return LibXR::ErrorCode::STATE_ERR;
    }
    return SendCommand(on ? CMD_DISPON : CMD_DISPOFF);
  }

  /**
   * @brief 运行时切换颜色反色。
   *        Toggle display color inversion at runtime.
   *
   * @param invert true 开启反色，false 关闭反色。
   *               True to enable inversion, false to disable.
   * @return 成功返回 OK；未初始化返回 STATE_ERR；否则返回 SPI 错误码。
   *         OK on success; STATE_ERR if not ready; SPI error otherwise.
   */
  LibXR::ErrorCode SetInvert(bool invert)
  {
    if (!ready_)
    {
      return LibXR::ErrorCode::STATE_ERR;
    }
    return SendCommand(invert ? CMD_INVON : CMD_INVOFF);
  }

  /**
   * @brief 控制可选背光引脚；bl 为 nullptr 时为空操作。
   *        Control the optional backlight GPIO; no-op when bl is nullptr.
   *
   * @param on true 点亮背光，false 关闭背光。
   *           True to enable backlight, false to disable.
   */
  void SetBacklight(bool on)
  {
    if (bl_ != nullptr)
    {
      bl_->Write(param_.backlight_active_high ? on : !on);
    }
  }

  /**
   * @brief 阻塞写入一个 RGB565 矩形区域（高字节在前，行优先紧密排列）。
   *        Synchronously write a packed big-endian RGB565 rectangle.
   *
   * @param x 左上角列坐标 (px)。
   *          Left column coordinate (px).
   * @param y 左上角行坐标 (px)。
   *          Top row coordinate (px).
   * @param width 区域宽度 (px)。
   *              Rectangle width (px).
   * @param height 区域高度 (px)。
   *               Rectangle height (px).
   * @param pixels 像素字节流指针，返回前须保持有效。
   *               Pointer to big-endian RGB565 pixel bytes; must remain valid until
   * return.
   * @param size 字节长度，必须严格等于 width * height * 2。
   *             Byte length; must equal width * height * 2.
   * @return 成功返回 OK；未初始化返回 STATE_ERR；空指针返回 PTR_NULL；越界返回
   * OUT_OF_RANGE； 长度不符返回 SIZE_ERR；否则返回 SPI 错误码并释放片选。 OK on success;
   * STATE_ERR, PTR_NULL, OUT_OF_RANGE, SIZE_ERR, or SPI error with CS released.
   */
  LibXR::ErrorCode WriteRect(uint16_t x, uint16_t y, uint16_t width, uint16_t height,
                             const uint8_t* pixels, size_t size)
  {
    if (!ready_)
    {
      return LibXR::ErrorCode::STATE_ERR;
    }
    if (pixels == nullptr)
    {
      return LibXR::ErrorCode::PTR_NULL;
    }
    if (width == 0u || height == 0u || static_cast<uint32_t>(x) + width > Width() ||
        static_cast<uint32_t>(y) + height > Height())
    {
      return LibXR::ErrorCode::OUT_OF_RANGE;
    }
    if (size != static_cast<size_t>(width) * static_cast<size_t>(height) * 2u)
    {
      return LibXR::ErrorCode::SIZE_ERR;
    }

    LibXR::ErrorCode ec = SetWindow(x, y, width, height);
    if (ec == LibXR::ErrorCode::OK)
    {
      ec = SendCommand(CMD_RAMWR, pixels, size);
    }
    return ec;
  }

  /**
   * @brief 以单一 RGB565 颜色阻塞填充矩形区域（零堆分配）。
   *        Synchronously fill a rectangle with a solid RGB565 color (zero heap
   * allocation).
   *
   * @param x 左上角列坐标 (px)。
   *          Left column coordinate (px).
   * @param y 左上角行坐标 (px)。
   *          Top row coordinate (px).
   * @param width 区域宽度 (px)。
   *              Rectangle width (px).
   * @param height 区域高度 (px)。
   *               Rectangle height (px).
   * @param rgb565 16 位 RGB565 颜色值。
   *               16-bit RGB565 color value.
   * @return 成功返回 OK；未初始化返回 STATE_ERR；越界返回 OUT_OF_RANGE；否则返回 SPI
   * 错误码。 OK on success; STATE_ERR if not ready; OUT_OF_RANGE if clipped; SPI error
   * otherwise.
   */
  LibXR::ErrorCode FillRect(uint16_t x, uint16_t y, uint16_t width, uint16_t height,
                            uint16_t rgb565)
  {
    if (!ready_)
    {
      return LibXR::ErrorCode::STATE_ERR;
    }
    if (width == 0u || height == 0u || static_cast<uint32_t>(x) + width > Width() ||
        static_cast<uint32_t>(y) + height > Height())
    {
      return LibXR::ErrorCode::OUT_OF_RANGE;
    }

    LibXR::ErrorCode ec = SetWindow(x, y, width, height);
    if (ec != LibXR::ErrorCode::OK)
    {
      return ec;
    }

    uint8_t tile[FILL_TILE_BYTES] = {};
    const uint8_t HI = static_cast<uint8_t>(rgb565 >> 8);
    const uint8_t LO = static_cast<uint8_t>(rgb565 & 0xFFu);
    for (size_t i = 0; i < FILL_TILE_BYTES; i += 2u)
    {
      tile[i] = HI;
      tile[i + 1u] = LO;
    }

    size_t remaining = static_cast<size_t>(width) * static_cast<size_t>(height) * 2u;
    cs_->Write(false);
    const uint8_t OPCODE = CMD_RAMWR;
    ec = SendBytes(false, &OPCODE, 1u);
    while (ec == LibXR::ErrorCode::OK && remaining > 0u)
    {
      const size_t BATCH = std::min(remaining, FILL_TILE_BYTES);
      ec = SendBytes(true, tile, BATCH);
      remaining -= BATCH;
    }
    cs_->Write(true);
    return ec;
  }

  /**
   * @brief 以单一 RGB565 颜色清空全屏。
   *        Fill the entire visible viewport with a solid RGB565 color.
   *
   * @param rgb565 16 位 RGB565 颜色值。
   *               16-bit RGB565 color value.
   * @return 操作结果错误码。
   *         Error code of the operation.
   */
  LibXR::ErrorCode FillScreen(uint16_t rgb565)
  {
    return FillRect(0u, 0u, Width(), Height(), rgb565);
  }

  /**
   * @brief 获取当前方向下的可见宽度 (px)。
   *        Get the visible viewport width in the current orientation (px).
   *
   * @return 逻辑宽度 (px)。
   *         Logical width in pixels.
   */
  uint16_t Width() const
  {
    return (static_cast<uint8_t>(rotation_) & 1u) != 0u ? param_.height : param_.width;
  }

  /**
   * @brief 获取当前方向下的可见高度 (px)。
   *        Get the visible viewport height in the current orientation (px).
   *
   * @return 逻辑高度 (px)。
   *         Logical height in pixels.
   */
  uint16_t Height() const
  {
    return (static_cast<uint8_t>(rotation_) & 1u) != 0u ? param_.width : param_.height;
  }

  /**
   * @brief 获取当前生效的显示方向。
   *        Get the active display orientation.
   *
   * @return 当前方向枚举值。
   *         Active rotation enum value.
   */
  Rotation GetRotation() const { return rotation_; }

  /**
   * @brief 查询屏幕是否已成功完成初始化。
   *        Check whether the panel has been initialized.
   *
   * @return 就绪返回 true，否则返回 false。
   *         True when initialized, false otherwise.
   */
  bool IsReady() const { return ready_; }

 private:
  static constexpr uint16_t RAM_WIDTH = 240;
  static constexpr uint16_t RAM_HEIGHT = 320;
  static constexpr uint32_t DEFAULT_SPI_TIMEOUT_MS = 100;
  static constexpr size_t FILL_TILE_BYTES = 128;

  static constexpr uint8_t CMD_SWRESET = 0x01;
  static constexpr uint8_t CMD_SLPIN = 0x10;
  static constexpr uint8_t CMD_SLPOUT = 0x11;
  static constexpr uint8_t CMD_NORON = 0x13;
  static constexpr uint8_t CMD_INVOFF = 0x20;
  static constexpr uint8_t CMD_INVON = 0x21;
  static constexpr uint8_t CMD_DISPOFF = 0x28;
  static constexpr uint8_t CMD_DISPON = 0x29;
  static constexpr uint8_t CMD_CASET = 0x2A;
  static constexpr uint8_t CMD_RASET = 0x2B;
  static constexpr uint8_t CMD_RAMWR = 0x2C;
  static constexpr uint8_t CMD_MADCTL = 0x36;
  static constexpr uint8_t CMD_COLMOD = 0x3A;

  LibXR::ErrorCode SendBytes(bool is_data, const uint8_t* bytes, size_t count)
  {
    dc_->Write(is_data);
    while (count > 0u)
    {
      const size_t LIMIT = std::min(spi_->GetRxBuffer().size_, spi_->GetTxBuffer().size_);
      if (LIMIT < 2u)
      {
        return LibXR::ErrorCode::NO_BUFF;
      }
      const size_t CHUNK = std::min(count, LIMIT & ~size_t{1u});
      const LibXR::ErrorCode EC =
          spi_->Write(LibXR::ConstRawData(bytes, CHUNK), op_write_);
      if (EC != LibXR::ErrorCode::OK)
      {
        return EC;
      }
      bytes += CHUNK;
      count -= CHUNK;
    }
    return LibXR::ErrorCode::OK;
  }

  LibXR::ErrorCode SendCommand(uint8_t opcode, const uint8_t* data = nullptr,
                               size_t size = 0u)
  {
    cs_->Write(false);
    LibXR::ErrorCode ec = SendBytes(false, &opcode, 1u);
    if (ec == LibXR::ErrorCode::OK && size > 0u && data != nullptr)
    {
      ec = SendBytes(true, data, size);
    }
    cs_->Write(true);
    return ec;
  }

  LibXR::ErrorCode SetRange(uint8_t opcode, uint16_t start, uint16_t length)
  {
    const uint16_t END = static_cast<uint16_t>(start + length - 1u);
    const uint8_t RANGE[4] = {
        static_cast<uint8_t>(start >> 8),
        static_cast<uint8_t>(start & 0xFFu),
        static_cast<uint8_t>(END >> 8),
        static_cast<uint8_t>(END & 0xFFu),
    };
    return SendCommand(opcode, RANGE, sizeof(RANGE));
  }

  LibXR::ErrorCode SetWindow(uint16_t x, uint16_t y, uint16_t width, uint16_t height)
  {
    LibXR::ErrorCode ec =
        SetRange(CMD_CASET, static_cast<uint16_t>(x_offset_ + x), width);
    if (ec == LibXR::ErrorCode::OK)
    {
      ec = SetRange(CMD_RASET, static_cast<uint16_t>(y_offset_ + y), height);
    }
    return ec;
  }

  LibXR::ErrorCode ApplyRotation(Rotation rotation)
  {
    static constexpr uint8_t MADCTL_TABLE[4] = {0x00, 0x60, 0xC0, 0xA0};
    const uint8_t IDX = static_cast<uint8_t>(rotation);
    const uint8_t MODE =
        static_cast<uint8_t>(MADCTL_TABLE[IDX] | (param_.bgr ? 0x08u : 0x00u));
    const LibXR::ErrorCode EC = SendCommand(CMD_MADCTL, &MODE, 1u);
    if (EC != LibXR::ErrorCode::OK)
    {
      ready_ = false;
      return EC;
    }

    const uint16_t LEFT = param_.x_offset;
    const uint16_t TOP = param_.y_offset;
    const uint16_t RIGHT = static_cast<uint16_t>(RAM_WIDTH - param_.width - LEFT);
    const uint16_t BOTTOM = static_cast<uint16_t>(RAM_HEIGHT - param_.height - TOP);
    const uint16_t COLUMNS[4] = {LEFT, TOP, RIGHT, BOTTOM};
    const uint16_t ROWS[4] = {TOP, RIGHT, BOTTOM, LEFT};

    x_offset_ = COLUMNS[IDX];
    y_offset_ = ROWS[IDX];
    rotation_ = rotation;
    return LibXR::ErrorCode::OK;
  }

  const Param param_;
  uint16_t x_offset_ = 0;
  uint16_t y_offset_ = 0;
  Rotation rotation_ = Rotation::DEG_270;
  bool ready_ = false;

  LibXR::SPI* spi_ = nullptr;
  LibXR::GPIO* cs_ = nullptr;
  LibXR::GPIO* dc_ = nullptr;
  LibXR::GPIO* rst_ = nullptr;
  LibXR::GPIO* bl_ = nullptr;

  LibXR::Semaphore sem_spi_;
  LibXR::SPI::OperationRW op_write_;
};
