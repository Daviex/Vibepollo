/**
 * @file src/platform/windows/xr_microphone.cpp
 * @brief Decode mono Opus into the VB-CABLE render endpoint chosen by the host.
 */
#include "src/xr_microphone.h"
#include "src/logging.h"

#include <winsock2.h>
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>
#include <opus/opus.h>
#include <memory>
#include <string_view>

namespace xr_mic {
  namespace {
    using Microsoft::WRL::ComPtr;

    // This property key is also defined in the Windows capture translation unit.
    constexpr PROPERTYKEY friendly_name {{0xa45c254e, 0xdf1c, 0x4efd, {0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0}}, 14};

    ComPtr<IMMDevice> cable_input() {
      ComPtr<IMMDeviceEnumerator> enumerator;
      ComPtr<IMMDeviceCollection> endpoints;
      UINT count = 0;
      if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator))) ||
          FAILED(enumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &endpoints)) ||
          FAILED(endpoints->GetCount(&count))) {
        return {};
      }
      for (UINT i = 0; i < count; ++i) {
        ComPtr<IMMDevice> endpoint;
        ComPtr<IPropertyStore> props;
        PROPVARIANT name {};
        if (FAILED(endpoints->Item(i, &endpoint)) ||
            FAILED(endpoint->OpenPropertyStore(STGM_READ, &props))) {
          continue;
        }
        const bool match = SUCCEEDED(props->GetValue(friendly_name, &name)) && name.vt == VT_LPWSTR &&
                           name.pwszVal && std::wstring_view(name.pwszVal) == L"CABLE Input (VB-Audio Virtual Cable)";
        PropVariantClear(&name);
        if (match) {
          return endpoint;
        }
      }
      return {};
    }

    bool play(queue_t &queue) {
      auto endpoint = cable_input();
      ComPtr<IAudioClient> client;
      ComPtr<IAudioRenderClient> render;
      WAVEFORMATEX format {WAVE_FORMAT_PCM, 1, sample_rate, sample_rate * 2, 2, 16, 0};
      UINT32 capacity = 0;
      const DWORD flags = AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
      if (!endpoint || FAILED(endpoint->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                                                 reinterpret_cast<void **>(client.GetAddressOf()))) ||
          FAILED(client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, 800000, 0, &format, nullptr)) ||
          FAILED(client->GetService(IID_PPV_ARGS(&render))) || FAILED(client->GetBufferSize(&capacity)) ||
          capacity < frame_samples) {
        return false;
      }

      int status = OPUS_OK;
      std::unique_ptr<OpusDecoder, decltype(&opus_decoder_destroy)> decoder {
        opus_decoder_create(sample_rate, 1, &status), opus_decoder_destroy};
      if (!decoder || status != OPUS_OK || FAILED(client->Start())) {
        return false;
      }
      BOOST_LOG(info) << "XR: microphone routed to VB-CABLE";
      std::array<opus_int16, frame_samples> pcm {};
      while (const auto packet = queue.next()) {
        if (!enabled.load() || clock::now() - packet->arrival > std::chrono::milliseconds(100) ||
            opus_packet_get_nb_channels(packet->opus.data()) != 1 ||
            opus_packet_get_nb_samples(packet->opus.data(), packet->size, sample_rate) != frame_samples ||
            opus_decode(decoder.get(), packet->opus.data(), packet->size, pcm.data(), frame_samples, 0) != frame_samples) {
          continue;
        }
        UINT32 padding = 0;
        if (FAILED(client->GetCurrentPadding(&padding))) {
          return false;
        }
        if (padding > capacity - frame_samples) {
          continue;
        }
        BYTE *buffer = nullptr;
        if (FAILED(render->GetBuffer(frame_samples, &buffer))) {
          return false;
        }
        std::memcpy(buffer, pcm.data(), sizeof(pcm));
        if (FAILED(render->ReleaseBuffer(frame_samples, 0))) {
          return false;
        }
      }
      client->Stop();
      return true;
    }
  }  // namespace

  receiver_t::receiver_t():
      worker([this] {
        const auto hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        const bool ok = SUCCEEDED(hr) && play(queue);
        if (SUCCEEDED(hr)) {
          CoUninitialize();
        }
        if (!ok) {
          BOOST_LOG(warning) << "XR: microphone unavailable, check the VB-CABLE render endpoint";
          queue.close();
        }
      }) {}

  receiver_t::~receiver_t() {
    queue.close();
  }
}  // namespace xr_mic
