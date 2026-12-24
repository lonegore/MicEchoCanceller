#include <juce_audio_processors/juce_audio_processors.h>

using namespace juce;

// Exercise the public editor and processor interfaces without opening audio devices.
int main(int argc, char** argv) {
    ScopedJuceInitialiser_GUI gui;
    std::unique_ptr<AudioProcessor> plugin(createPluginFilter());
    plugin->setNonRealtime(true);
    plugin->prepareToPlay(48000, 256);
    if (plugin->getLatencySamples()!=2400) return 1;
    MemoryBlock defaults;
    plugin->getStateInformation(defaults);
    MemoryInputStream initial(defaults,false);
    if (initial.readString().isNotEmpty() || initial.readByte()!=100 || initial.readByte()!=100 ||
        initial.readByte()!=0 || initial.readByte()!=1) return 25;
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
    editor->setVisible(true);
    auto snapshot = [&](const File& path) {
        const auto image = editor->createComponentSnapshot(editor->getLocalBounds());
        MemoryOutputStream png;
        return PNGImageFormat().writeImageToStream(image, png)
            && path.replaceWithData(png.getData(), png.getDataSize());
    };
    if (argc==2 && !snapshot(File(String::fromUTF8(argv[1])))) return 10;
    auto button = [&](const char* id) {
        return dynamic_cast<TextButton*>(editor->findChildWithID(id));
    };
    auto* language = button("language");
    auto* power = button("power");
    auto* cables = button("source");
    if (!power || !language || !cables || !button("windows") || !button("cables")
        || !button("auto") || button("auto")->isVisible()) return 5;
    Viewport* menu = nullptr;
    for (auto* child : editor->getChildren()) {
        if (dynamic_cast<Slider*>(child)) return 11;
        if (auto* view = dynamic_cast<Viewport*>(child)) menu = view;
    }
    if (!menu || !power->getToggleState() || !cables->isVisible()) return 12;
    for (auto id : {"windows","cables"}) {
        Component& tab = *button(id);
        if (!tab.getWantsKeyboardFocus()) return 28;
        auto focusMark = [&] {
            const auto image = editor->createComponentSnapshot(editor->getLocalBounds());
            return image.getPixelAt(tab.getBounds().getCentreX(),tab.getBottom()-5);
        };
        const auto plain = focusMark();
        tab.focusGained(Component::focusChangedByTabKey);
        if (focusMark()==plain) return 29;
        tab.focusLost(Component::focusChangedByMouseClick);
        if (focusMark()!=plain) return 30;
        tab.focusGained(Component::focusChangedByMouseClick);
        button(id)->onClick();
        const auto image = editor->createComponentSnapshot(editor->getLocalBounds());
        const auto area = tab.getBounds();
        if (!button(id)->getToggleState() || focusMark()!=plain ||
            image.getPixelAt(area.getX(),area.getY())!=Colour(0xff101010) ||
            image.getPixelAt(area.getCentreX(),area.getBottom()-1)!=Colour(0xffa9cb38)) return 31;
        tab.focusLost(Component::focusChangedByTabKey);
    }
    auto picture = [&](const String& name) {
        return argc!=2 || snapshot(File(String::fromUTF8(argv[1])).getSiblingFile(
            "mec-"+name+"-"+language->getButtonText().substring(0,2)+".png"));
    };
    for (int i=0; i<2; ++i) {
        const auto text = power->getButtonText();
        if (!picture("selected")) return 14;
        cables->onClick();
        if (!picture("list")) return 15;
        cables->onClick();
        power->onClick();
        if (power->getToggleState() || power->getButtonText()==text || !picture("off")) return 16;
        plugin->getStateInformation(restored);
        button("windows")->onClick();
        if (cables->isVisible() || power->getToggleState()) return 18;
        power->onClick();
        if (!picture("windows")) return 20;
        plugin->setStateInformation(restored.getData(),int(restored.getSize()));
        language->onClick();
        if (!cables->isVisible() || power->getToggleState()) return 21;
        power->onClick();
        plugin->getStateInformation(restored);
        if (restored!=state || text==power->getButtonText()) return 22;
    }
    plugin->getParameters()[0]->setValueNotifyingHost(.35f);
    language->onClick();
    if (!button("auto")->isVisible()) return 23;
    button("auto")->onClick();
    plugin->getStateInformation(restored);
    if (restored!=state || button("auto")->isVisible()) return 24;
    cables->onClick();
    if (!menu->isVisible()) return 17;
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
    language->onClick();
    const auto chosen = language->getButtonText();
    editor.reset();
    editor.reset(plugin->createEditor());
    if (!button("language") || button("language")->getButtonText()!=chosen) return 19;
    editor.reset();
    plugin->releaseResources();
    MidiBuffer midi;
    AudioBuffer<float> audio(2,480);
    for (double rate : {44100.,48000.,48000.}) {
        plugin->prepareToPlay(rate,480);
        const int delay = rate==48000 ? 2400 : 0;
        if (plugin->getLatencySamples()!=delay) return 26;
        for (int n=0; n<9; ++n) {
            audio.clear();
            if (!n) audio.setSample(0,0,.2f);
            plugin->processBlock(audio,midi);
            for (int i=0; i<480; ++i)
                if (audio.getSample(0,i)!=(n*480+i==delay ? .2f : 0.f) || audio.getSample(1,i)!=0.f) return 27;
        }
        plugin->releaseResources();
    }
    return 0;
}
