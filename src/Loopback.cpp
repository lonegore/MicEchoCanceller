#include "Loopback.h"
#include <windows.h>
#include <audioclient.h>
#include <endpointvolume.h>
#include <mmdeviceapi.h>
#include <functiondiscoverykeys_devpkey.h>
#include <wrl/client.h>

namespace {
using Microsoft::WRL::ComPtr;

juce::String defaultOutput(IMMDeviceEnumerator* devices, IMMDevice** device) {
    LPWSTR id = nullptr;
    if (FAILED(devices->GetDefaultAudioEndpoint(eRender, eMultimedia, device)) ||
        FAILED((*device)->GetId(&id))) return {};
    juce::String result(id);
    CoTaskMemFree(id);
    return result;
}

juce::String friendlyName(IMMDevice* device) {
    ComPtr<IPropertyStore> props;
    PROPVARIANT value{};
    juce::String name;
    if (SUCCEEDED(device->OpenPropertyStore(STGM_READ, &props)) &&
        SUCCEEDED(props->GetValue(PKEY_Device_FriendlyName, &value)) && value.vt == VT_LPWSTR)
        name = value.pwszVal;
    PropVariantClear(&value);
    return name;
}

bool readPackets(IAudioCaptureClient* capture, Reference& queue, ULONGLONG& lastPacket) {
    for (;;) {
        UINT32 frames = 0;
        BYTE* data = nullptr;
        DWORD flags = 0;
        const auto hr = capture->GetBuffer(&data, &frames, &flags, nullptr, nullptr);
        if (hr == AUDCLNT_S_BUFFER_EMPTY) return true;
        if (FAILED(hr)) return false;
        if (flags & AUDCLNT_BUFFERFLAGS_DATA_DISCONTINUITY) queue.interrupt();
        lastPacket = GetTickCount64();
        const auto* samples = reinterpret_cast<const float*>(data);
        Echo::Block left{}, right{};
        for (UINT32 pos = 0; pos < frames; pos += Echo::frame) {
            const auto count = juce::jmin<UINT32>(frames-pos, Echo::frame);
            if (!(flags & AUDCLNT_BUFFERFLAGS_SILENT)) {
                for (UINT32 i = 0; i < count; ++i) {
                    left[i] = samples[2*(pos+i)];
                    right[i] = samples[2*(pos+i)+1];
                }
            }
            queue.push(left.data(), right.data(), int(count), true);
        }
        if (FAILED(capture->ReleaseBuffer(frames))) return false;
    }
}
}

void Loopback::run() {
    if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return;
    HANDLE ready = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    do {
        ComPtr<IMMDeviceEnumerator> devices;
        if (!ready || FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr,
                                              CLSCTX_ALL, IID_PPV_ARGS(&devices)))) break;
        ComPtr<IMMDevice> output;
        const auto id = defaultOutput(devices.Get(), &output);
        const auto name = id.isEmpty() ? juce::String() : friendlyName(output.Get());
        {
            juce::ScopedLock guard(lock);
            deviceName = name;
        }
        // A VAC may carry the microphone itself, not the speaker mix.
        if (name.isEmpty() || name.containsIgnoreCase("Virtual Audio Cable")) break;
        ComPtr<IAudioClient> client;
        ComPtr<IAudioCaptureClient> capture;
        ComPtr<IAudioMeterInformation> meter;
        WAVEFORMATEX format{WAVE_FORMAT_IEEE_FLOAT, 2, 48000, 48000*8, 8, 32, 0};
        constexpr DWORD flags = AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK;
        if (FAILED(output->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, &client)) ||
            FAILED(client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, 0, 0, &format, nullptr)) ||
            FAILED(client->SetEventHandle(ready)) ||
            FAILED(client->GetService(IID_PPV_ARGS(&capture))) || FAILED(client->Start())) break;
        output->Activate(__uuidof(IAudioMeterInformation), CLSCTX_ALL, nullptr, &meter);
        ++generation;
        online = true;
        auto check = GetTickCount64();
        auto lastPacket = check;
        while (running && !threadShouldExit()) {
            if (WaitForSingleObject(ready, 40) == WAIT_FAILED || !readPackets(capture.Get(), queue, lastPacket)) break;
            if (GetTickCount64() - check >= 1000) {
                ComPtr<IMMDevice> current;
                if (defaultOutput(devices.Get(), &current) != id) break;
                check = GetTickCount64();
                // Idle playback can legitimately stop producing loopback packets.
                float peak = 0;
                if (check-lastPacket >= 1000 && meter &&
                    SUCCEEDED(meter->GetPeakValue(&peak)) && peak > .00003f) break;
            }
        }
        online = false;
        client->Stop();
    } while (false);
    if (ready) CloseHandle(ready);
    CoUninitialize();
    if (running && !threadShouldExit()) wait(500);
}
