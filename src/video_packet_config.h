/**
 * @file src/video_packet_config.h
 * @brief Video transport settings owned by one RTSP connection.
 */
#pragma once

#include <string>
#include <unordered_map>

namespace config {
  enum class xr_profile_e { none, balanced, resilient };

  struct video_packet_config_t {
    bool adaptive = false;
    int batch_kib = 64;
    int fec_percentage = 20;
    xr_profile_e profile = xr_profile_e::none;
  };

  video_packet_config_t video_packet_config_for_session(
    const std::unordered_map<std::string, std::string> &app_overrides,
    const std::unordered_map<std::string, std::string> &client_overrides
  );
}  // namespace config
