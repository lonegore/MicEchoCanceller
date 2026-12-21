#include <juce_audio_processors/juce_audio_processors.h>

using namespace juce;

// Exercise the public editor and processor interfaces without opening audio devices.
int main() {
    ScopedJuceInitialiser_GUI gui;
    std::unique_ptr<AudioProcessor> plugin(createPluginFilter());
    plugin->setNonRealtime(true);
    plugin->prepareToPlay(48000, 256);
    if (plugin->getLatencySamples()!=2400) return 1;
    const String first = "Chat (Virtual Audio Cable)";
    const String second = "Music (Virtual Audio Cable)";
    const String third = "Game (Virtual Audio Cable)";
    MemoryBlock state;
    MemoryOutputStream data(state,false);
    data.writeString(first);
    plugin->setStateInformation(data.getData(),int(data.getDataSize()));
    if (plugin->getParameters()[0]->getValue()!=.6f) return 2;
    data.writeByte(100);
    data.writeByte(100);
    data.writeByte(0);
    data.writeByte(0);
    data.writeString(second);
    data.writeString(third);
    plugin->setStateInformation(data.getData(),int(data.getDataSize()));
    MemoryBlock restored;
    plugin->getStateInformation(restored);
    data.flush();
    if (restored!=state) return 3;
    plugin->setStateInformation(state.getData(),int(state.getSize())-1);
    plugin->getStateInformation(restored);
    if (restored!=state) return 4;

    std::unique_ptr<AudioProcessorEditor> editor(plugin->createEditor());
    int hints = 0;
    Viewport* menu = nullptr;
    for (auto* child : editor->getChildren()) {
        if (auto* title = dynamic_cast<Label*>(child); title && title->getTooltip().isNotEmpty()) ++hints;
        if (auto* button = dynamic_cast<TextButton*>(child); button && button->getTitle()=="Select reference cables")
            button->onClick();
        if (auto* view = dynamic_cast<Viewport*>(child)) menu = view;
    }
    if (hints!=3 || !menu || !menu->isVisible()) return 5;
    auto* box = dynamic_cast<ToggleButton*>(menu->getViewedComponent()->findChildWithID(second));
    if (!box || !box->getToggleState()) return 6;
    box->setToggleState(false,sendNotificationSync);
    plugin->getStateInformation(restored);
    if (!menu->isVisible() || restored==state) return 7;
    box->setToggleState(true,sendNotificationSync);
    plugin->getStateInformation(restored);
    MemoryInputStream saved(restored,false);
    if (saved.readString()!=first) return 8;
    saved.skipNextBytes(4);
    if (saved.readString()!=third || saved.readString()!=second) return 9;
    editor.reset();
    plugin->releaseResources();
    return 0;
}
