/**
 * @file src/xr_gaze.h
 * @brief Per-session gaze samples and NVENC delta-QP maps for the flat video surface.
 */
#pragma once

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace xr_gaze {
  constexpr std::uint16_t packet_type = 0x5510;
  constexpr std::string_view attribute = "x-ss-video[0].gazeRoi";
  using clock = std::chrono::steady_clock;

  // Only the paired client's override controls eligibility. An absent key preserves
  // opt-in negotiation for existing devices. Unknown explicit values fail closed.
  inline bool device_allows(const std::unordered_map<std::string, std::string> &overrides) {
    const auto it = overrides.find("xr_gaze_roi");
    return it == overrides.end() || it->second == "true" || it->second == "1" || it->second == "enabled";
  }

  inline bool negotiated(bool offered, std::string_view answer, bool encrypted_v2, bool input_only, int format) {
    return offered && answer == "1" && encrypted_v2 && !input_only && (format == 0 || format == 1);
  }

  struct point_t {
    std::uint16_t x, y;
  };

  class state_t {
  public:
    // The control thread writes a single bounded sample. Never log or persist gaze.
    bool receive(std::string_view bytes, clock::time_point now) {
      if (bytes.size() != 8) {
        return false;
      }
      const auto word = [&](int offset) -> std::uint16_t {
        return static_cast<std::uint8_t>(bytes[offset]) |
               (static_cast<std::uint8_t>(bytes[offset + 1]) << 8);
      };
      const auto seq = word(0);
      const auto flags = word(2);
      if (flags > 1) {
        return false;
      }
      std::lock_guard lock(mutex);
      const auto delta = static_cast<std::uint16_t>(seq - sequence);
      if (received && (delta == 0 || delta >= 0x8000)) {
        return false;
      }
      received = true;
      sequence = seq;
      point = flags ? std::optional<point_t> {{word(4), word(6)}} : std::nullopt;
      deadline = now + std::chrono::milliseconds(250);
      return true;
    }

    std::optional<point_t> current(clock::time_point now) {
      std::lock_guard lock(mutex);
      if (now >= deadline) {
        point.reset();
      }
      return point;
    }

  private:
    std::mutex mutex;
    std::optional<point_t> point;
    clock::time_point deadline {};
    std::uint16_t sequence = 0;
    bool received = false;
  };

  // NVENC addresses 16x16 H.264 macroblocks or 32x32 HEVC coding tree blocks.
  // Ease the quality change across the boundary. Keep the rest of the picture
  // neutral so rate control remains responsible for meeting the bitrate budget.
  // True only when the submitted map contains at least one nonzero QP delta.
  inline bool fill_map(std::vector<std::int8_t> &map, unsigned width, unsigned height, int format,
                       const std::optional<point_t> &point) {
    const unsigned block = format == 0 ? 16 : 32;
    const auto cols = (width + block - 1) / block;
    const auto rows = (height + block - 1) / block;
    map.assign(static_cast<std::size_t>(cols) * rows, 0);
    if (!point || !cols || !rows) {
      return false;
    }
    bool active = false;
    const float cx = point->x * (width / 65535.f);
    const float cy = point->y * (height / 65535.f);
    const float radius = std::max(2.f * block, std::min(width, height) * 0.23f);
    const auto radius2 = radius * radius;
    for (unsigned y = 0; y < rows; ++y) {
      const float dy = (y + 0.5f) * block - cy;
      if (dy * dy >= radius2) {
        continue;
      }
      for (unsigned x = 0; x < cols; ++x) {
        const float dx = (x + 0.5f) * block - cx;
        const float d2 = dx * dx + dy * dy;
        if (d2 < radius2) {
          map[y * cols + x] = -static_cast<std::int8_t>(std::min(5.f, 7.f * (1.f - d2 / radius2) + 0.5f));
          active |= map[y * cols + x] != 0;
        }
      }
    }
    return active;
  }
}  // namespace xr_gaze
