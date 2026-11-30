#pragma once
// What is on the screen right now: the contract between `ui_model` (which decides it) and
// `screen_render` (which draws it). Plain data, no behavior. Architecture 3.4.1 and 5.4.
#include <array>
#include <cstddef>
#include <cstdint>

namespace xbike {

// Display geometry: SSD1306, 128 x 64, one bit per pixel.
inline constexpr int kDisplayWidth = 128;
inline constexpr int kDisplayHeight = 64;
// Framebuffer layout: row-major, 16 bytes per row, most significant bit = leftmost pixel, 1 = lit.
// (The display adapter converts to the controller's own layout.)
inline constexpr std::size_t kFramebufferBytes =
    static_cast<std::size_t>(kDisplayWidth / 8) * static_cast<std::size_t>(kDisplayHeight);
using Framebuffer = std::array<std::uint8_t, kFramebufferBytes>;

enum class UiScreen : std::uint8_t {
  Off,          // nothing drawn, display asleep
  Ride,         // level, cadence, power, battery, connection
  LevelPrompt,  // "LEVEL?" at the start of a ride: the level inverted
  Info,         // firmware version, battery voltage, reset reason, address tail
  LowBattery,   // "LOW BATTERY"
  CheckLevel,   // "CHECK LEVEL": the trust machine is in CONFLICT
  Boot,         // the boot mark: the product name, briefly, after power-on (dimmed)
  Celebrate,    // two raised hands, for about 2 s in place of the ride screen (hands on the grips, FW3.14)
};

// Frames of the short animations (UiView::boot_step, UiView::connected_step, UiView::celebrate_step). The
// celebration's steps show its four pictures (rise, up, then two that alternate); screen_render maps a step to its
// picture.
inline constexpr std::uint8_t kBootSteps = 4;
inline constexpr std::uint8_t kConnectedSteps = 2;
inline constexpr std::uint8_t kCelebrateSteps = 8;

enum class UiBrightness : std::uint8_t { Off, Dim, Full };

// Everything `screen_render` needs. `ui_model` fills it; the renderer never looks elsewhere.
struct UiView {
  UiScreen screen = UiScreen::Off;
  UiBrightness brightness = UiBrightness::Off;

  std::uint8_t level = 0;          // 1..16, or 0 = no level stored (drawn as "--")
  std::uint16_t cadence_rpm = 0;   // 0..250
  std::uint16_t power_w = 0;       // valid only when power_valid
  bool power_valid = false;        // false: draw "--" instead of a number
  bool safe_mode = false;          // draw "SAFE" where power would be

  std::uint8_t battery_percent = 0;  // 0..100
  bool charging = false;
  bool ble_connected = false;

  // Motion (a few frames, each a real frame): the step of the boot mark (Boot only, 0..kBootSteps - 1), of
  // the "connected" confirmation (0 = not shown, 1..kConnectedSteps; on the screens with the status strip) and of
  // the celebration (Celebrate only, 0..kCelebrateSteps - 1).
  std::uint8_t boot_step = 0;
  std::uint8_t connected_step = 0;
  std::uint8_t celebrate_step = 0;

  // Burn-in protection: the whole picture is moved by this offset (each 0 or 1).
  std::uint8_t shift_x = 0;
  std::uint8_t shift_y = 0;

  // Info screen only.
  std::array<char, 16> fw_version{};   // NUL-terminated, may be cut
  std::uint16_t battery_mv = 0;
  std::uint8_t reset_reason = 0;       // raw code, drawn as a number
  std::uint16_t address_tail = 0;      // last two bytes of the Bluetooth address
  std::uint8_t bootloader_countdown_s = 0;  // > 0: "UPDATE IN n" while both buttons stay held
};

}  // namespace xbike
