#include "ST7789.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "linux_timebase.hpp"

#define CHECK(cond)                                                          \
  do                                                                         \
  {                                                                          \
    if (!(cond))                                                             \
    {                                                                        \
      std::fprintf(stderr, "CHECK failed at %s:%d: %s\n", __FILE__, __LINE__, \
                   #cond);                                                   \
      std::abort();                                                          \
    }                                                                        \
  } while (false)

namespace
{

class MockPin : public LibXR::GPIO
{
 public:
  bool level = false;
  int writes = 0;

  bool Read() override { return level; }

  void Write(bool value) override
  {
    level = value;
    ++writes;
  }

  LibXR::ErrorCode EnableInterrupt() override { return LibXR::ErrorCode::NOT_SUPPORT; }

  LibXR::ErrorCode DisableInterrupt() override { return LibXR::ErrorCode::NOT_SUPPORT; }

  LibXR::ErrorCode SetConfig(Configuration) override { return LibXR::ErrorCode::OK; }
};

class MockSPI : public LibXR::SPI
{
 public:
  alignas(size_t) uint8_t tx_buf[16] = {};
  alignas(size_t) uint8_t rx_buf[16] = {};
  MockPin cs;
  MockPin dc;
  MockPin rst;
  MockPin bl;
  std::vector<uint8_t> bytes;
  int fail_at_size = -1;

  MockSPI()
      : LibXR::SPI(LibXR::RawData(rx_buf, sizeof(rx_buf)),
                   LibXR::RawData(tx_buf, sizeof(tx_buf)))
  {
    GetConfig().double_buffer = true;
  }

  LibXR::ErrorCode ReadAndWrite(LibXR::RawData, LibXR::ConstRawData write_data,
                                OperationRW& op, bool in_isr) override
  {
    CHECK(!cs.level);
    CHECK(!in_isr);
    CHECK(write_data.size_ <= 8);
    CHECK(op.type == OperationRW::OperationType::BLOCK);
    if (static_cast<int>(bytes.size()) == fail_at_size)
    {
      return LibXR::ErrorCode::TIMEOUT;
    }
    const auto* ptr = static_cast<const uint8_t*>(write_data.addr_);
    if (!dc.level)
    {
      CHECK(write_data.size_ == 1);
    }
    bytes.insert(bytes.end(), ptr, ptr + write_data.size_);
    return LibXR::ErrorCode::OK;
  }

  LibXR::ErrorCode SetConfig(Configuration) override { return LibXR::ErrorCode::OK; }

  uint32_t GetMaxBusSpeed() const override { return 40000000u; }

  Prescaler GetMaxPrescaler() const override { return Prescaler::DIV_2; }

  LibXR::ErrorCode Transfer(size_t, OperationRW&, bool) override
  {
    return LibXR::ErrorCode::NOT_SUPPORT;
  }

  LibXR::ErrorCode MemWrite(uint16_t, LibXR::ConstRawData, OperationRW&, bool) override
  {
    return LibXR::ErrorCode::NOT_SUPPORT;
  }

  LibXR::ErrorCode MemRead(uint16_t, LibXR::RawData, OperationRW&, bool) override
  {
    return LibXR::ErrorCode::NOT_SUPPORT;
  }
};

}  // namespace

int main()
{
  static LibXR::LinuxTimebase timebase;
  (void)timebase;

  static_assert(ST7789::Color565(0xFF, 0x00, 0x00) == 0xF800);
  static_assert(ST7789::Color565(0x00, 0xFF, 0x00) == 0x07E0);
  static_assert(ST7789::Color565(0x00, 0x00, 0xFF) == 0x001F);

  MockSPI bus;
  ST7789 lcd(bus, bus.cs, bus.dc, &bus.rst, &bus.bl);

  CHECK(!lcd.IsReady());
  CHECK(lcd.SetRotation(ST7789::Rotation::DEG_0) == LibXR::ErrorCode::STATE_ERR);
  CHECK(lcd.Init() == LibXR::ErrorCode::OK);
  CHECK(lcd.IsReady());
  CHECK(bus.cs.level);
  CHECK(bus.rst.level);
  CHECK(bus.bl.level);
  CHECK(lcd.Width() == 240);
  CHECK(lcd.Height() == 135);
  CHECK((bus.bytes ==
         std::vector<uint8_t>{0x11, 0x3A, 0x55, 0x36, 0xA0, 0x21, 0x13, 0x29}));

  // WriteRect validation & transfer
  uint8_t pixels[8] = {0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC, 0xDE, 0xF0};
  bus.bytes.clear();
  CHECK(lcd.WriteRect(239, 134, 2, 2, pixels, sizeof(pixels)) ==
        LibXR::ErrorCode::OUT_OF_RANGE);
  CHECK(lcd.WriteRect(0, 0, 2, 2, pixels, 7) == LibXR::ErrorCode::SIZE_ERR);
  CHECK(lcd.WriteRect(0, 0, 2, 2, nullptr, sizeof(pixels)) ==
        LibXR::ErrorCode::PTR_NULL);
  CHECK(bus.bytes.empty());

  CHECK(lcd.WriteRect(238, 133, 2, 2, pixels, sizeof(pixels)) == LibXR::ErrorCode::OK);
  CHECK((bus.bytes == std::vector<uint8_t>{0x2A, 1, 22, 1, 23, 0x2B, 0, 185, 0, 186,
                                           0x2C, 0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC,
                                           0xDE, 0xF0}));

  // All 4 rotations offsets
  const uint8_t EXPECTED_X[4] = {52, 40, 53, 40};
  const uint8_t EXPECTED_Y[4] = {40, 53, 40, 52};
  for (uint8_t r = 0; r < 4; ++r)
  {
    const auto ROT = static_cast<ST7789::Rotation>(r);
    CHECK(lcd.SetRotation(ROT) == LibXR::ErrorCode::OK);
    CHECK(lcd.GetRotation() == ROT);
    CHECK(lcd.Width() == ((r & 1u) ? 240 : 135));
    CHECK(lcd.Height() == ((r & 1u) ? 135 : 240));
    bus.bytes.clear();
    CHECK(lcd.WriteRect(0, 0, 1, 1, pixels, 2) == LibXR::ErrorCode::OK);
    CHECK(bus.bytes[2] == EXPECTED_X[r]);
    CHECK(bus.bytes[7] == EXPECTED_Y[r]);
  }

  // FillRect check (big-endian RGB565)
  bus.bytes.clear();
  CHECK(lcd.FillRect(0, 0, 2, 1, 0xABCD) == LibXR::ErrorCode::OK);
  CHECK(bus.bytes.size() == 15);
  CHECK(bus.bytes[10] == 0x2C);
  CHECK(bus.bytes[11] == 0xAB && bus.bytes[12] == 0xCD);
  CHECK(bus.bytes[13] == 0xAB && bus.bytes[14] == 0xCD);

  // Full scanline chunked write + CS release on error
  uint8_t line[480] = {};
  bus.bytes.clear();
  CHECK(lcd.WriteRect(0, 0, 240, 1, line, sizeof(line)) == LibXR::ErrorCode::OK);
  CHECK(bus.bytes.size() == 491);

  bus.bytes.clear();
  bus.fail_at_size = 11;
  CHECK(lcd.WriteRect(0, 0, 2, 2, pixels, sizeof(pixels)) == LibXR::ErrorCode::TIMEOUT);
  CHECK(bus.cs.level);
  bus.fail_at_size = -1;

  // Software reset path (rst == nullptr, bl == nullptr)
  bus.bytes.clear();
  ST7789 sw_lcd(bus, bus.cs, bus.dc, nullptr, nullptr);
  CHECK(sw_lcd.Init() == LibXR::ErrorCode::OK);
  CHECK(bus.bytes[0] == 0x01);  // SWRESET

  // Invalid geometry rejected
  ST7789 bad_lcd(bus, bus.cs, bus.dc, nullptr, nullptr,
                 {.width = 240,
                  .height = 240,
                  .x_offset = 10,
                  .y_offset = 0,
                  .rotation = ST7789::Rotation::DEG_0,
                  .bgr = false,
                  .invert = true,
                  .backlight_active_high = true,
                  .spi_timeout_ms = 100,
                  .auto_init = false});
  CHECK(bad_lcd.Init() == LibXR::ErrorCode::ARG_ERR);

  std::puts("ST7789 host tests PASSED");
  return 0;
}
