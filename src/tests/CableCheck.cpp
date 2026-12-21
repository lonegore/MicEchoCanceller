#include "Cable.h"
#include "Loopback.h"
#include <windows.h>
#include <cstdio>

// Manual hardware check. Only count blocks; no playback or file I/O.
int main() {
    juce::ScopedJuceInitialiser_GUI gui;
    std::vector<std::unique_ptr<Cable>> cables;
    for (const auto& name : Cable::names()) cables.push_back(std::make_unique<Cable>(name));
    if (cables.empty()) return 1;
    Loopback system;
    std::vector<int> received(cables.size());
    int stereo = 0;
    Echo::Block data{}, right{};
    const auto start = GetTickCount64();
    while (GetTickCount64() - start < 3200) {
        MSG msg;
        while (PeekMessage(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
        if (GetTickCount64()-start > 1500) {
            system.running = true;
        }
        for (size_t i=0; i<cables.size(); ++i)
            if (cables[i]->online && cables[i]->queue.pull(data)) ++received[i];
        if (system.online && system.queue.pull(data, &right)) ++stereo;
        Sleep(5);
    }
    for (size_t i=0; i<cables.size(); ++i)
        std::printf("%s: %d blocks\n", cables[i]->name.toRawUTF8(), received[i]);
    std::printf("System %s: online=%d, %d stereo blocks (may be idle)\n",
                system.name().toRawUTF8(), int(system.online.load()), stereo);
    return *std::min_element(received.begin(),received.end()) < 50 || !system.online;
}
