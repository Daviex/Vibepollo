/**
 * @file src/xr_microphone.h
 * @brief Bounded, session-local transport for optional Steam Frame microphone audio.
 */
#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <thread>

namespace xr_mic {
  inline std::atomic_bool enabled {false};
  constexpr std::uint16_t packet_type = 0x5511;
  constexpr std::string_view attribute = "x-ss-audio[0].micOpus";
  constexpr int sample_rate = 48000;
  constexpr int frame_samples = 960;
  using clock = std::chrono::steady_clock;

  // Absence inherits the host master. An explicit grant cannot turn on
  // a disabled host or override a denial from the other layer.
  inline bool allows(const std::unordered_map<std::string, std::string> &overrides) {
    const auto it = overrides.find("xr_microphone");
    return it == overrides.end() || it->second == "true" || it->second == "1" || it->second == "enabled";
  }

  inline bool negotiated(bool offered, std::string_view answer, bool encrypted_v2, bool game, bool can_launch) {
    return offered && answer == "1" && encrypted_v2 && game && can_launch;
  }

  struct packet_t {
    clock::time_point arrival;
    std::array<unsigned char, 400> opus;
    int size;
  };

  // Only the control thread pushes. Decode and device I/O are off that thread.
  class queue_t {
  public:
    bool push(std::string_view payload, clock::time_point now) {
      if (payload.size() < 3 || payload.size() > 402) {
        return false;
      }
      const std::uint16_t seq = static_cast<std::uint8_t>(payload[0]) |
                                (static_cast<std::uint8_t>(payload[1]) << 8);
      std::lock_guard lock(mutex);
      const auto delta = static_cast<std::uint16_t>(seq - last);
      if (closed || (received && (delta == 0 || delta >= 0x8000))) {
        return false;
      }
      last = seq;
      received = true;
      if (count == slots.size()) {
        head = (head + 1) % slots.size();
        --count;
      }
      auto &packet = slots[(head + count++) % slots.size()];
      packet.arrival = now;
      packet.size = static_cast<int>(payload.size() - 2);
      std::memcpy(packet.opus.data(), payload.data() + 2, packet.size);
      available.notify_one();
      return true;
    }

    std::optional<packet_t> next() {
      std::unique_lock lock(mutex);
      available.wait(lock, [&] { return closed || count; });
      if (closed) {
        return std::nullopt;
      }
      auto result = slots[head];
      head = (head + 1) % slots.size();
      --count;
      return result;
    }

    void close() {
      std::lock_guard lock(mutex);
      closed = true;
      count = 0;
      available.notify_all();
    }

  private:
    std::mutex mutex;
    std::condition_variable available;
    std::array<packet_t, 4> slots {};
    std::size_t head = 0;
    std::size_t count = 0;
    std::uint16_t last = 0;
    bool received = false;
    bool closed = false;
  };

#ifdef _WIN32
  // The host never selects the system default device or changes its routing.
  class receiver_t {
  public:
    receiver_t();
    ~receiver_t();
    void receive(std::string_view payload) {
      queue.push(payload, clock::now());
    }

  private:
    queue_t queue;
    std::jthread worker;
  };
#endif
}  // namespace xr_mic
