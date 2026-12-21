#pragma once

class Panel final : public AudioProcessorEditor, private Timer {
    inline static const Colour white{0xffeceef2}, grey{0xffa3a6ae}, black{0xff0c0d10};
    inline static const Colour accent{0xffc6c9d0};
    static Font font(float size, bool bold = false) {
        return Font(FontOptions("Segoe UI", size, bold ? Font::bold : Font::plain));
    }
    static void glow(Graphics& g, float x, float y, float radius, float intensity) {
        g.setGradientFill(ColourGradient(accent.withAlpha(intensity), x, y,
            accent.withAlpha(0.f), x+radius, y, true));
        g.fillEllipse(x-radius, y-radius, radius*2, radius*2);
    }
    struct MenuStyle final : LookAndFeel_V4 {
        MenuStyle() {
            setColour(TextButton::textColourOffId, white);
            setColour(TextButton::textColourOnId, accent);
            setColour(ToggleButton::textColourId, white);
            setColour(ToggleButton::tickColourId, accent);
            setColour(ToggleButton::tickDisabledColourId, grey);
            setColour(TooltipWindow::backgroundColourId, Colour(0xff202020));
            setColour(TooltipWindow::textColourId, white);
            setColour(TooltipWindow::outlineColourId, Colour(0xff606060));
            setColour(ScrollBar::thumbColourId, grey);
        }
        Font getTextButtonFont(TextButton&, int) override { return font(15, true); }
        void drawButtonBackground(Graphics& g, Button& b, const Colour&, bool over, bool down) override {
            const auto r = b.getLocalBounds().toFloat().reduced(.5f);
            const bool on = b.getToggleState();
            const auto base = Colour(0xff191a1e);
            g.setColour(on ? base.interpolatedWith(accent,over ? .18f : .11f)
                           : over ? Colour(0xff242529) : base);
            g.fillRoundedRectangle(r, 7);
            g.setColour(down || b.hasKeyboardFocus(false) ? accent : on ? accent.withAlpha(.65f) :
                        over ? grey : Colour(0xff333439));
            g.drawRoundedRectangle(r, 7, 1);
        }
        int getSliderThumbRadius(Slider&) override { return 12; }
        void drawLinearSlider(Graphics& g, int x, int y, int w, int h, float pos, float, float,
                              Slider::SliderStyle, Slider& slider) override {
            const auto cy = y + h*.5f;
            const bool over = slider.isMouseOverOrDragging() || slider.hasKeyboardFocus(false);
            g.setColour(Colour(0xff33353b));
            g.fillRoundedRectangle(float(x), cy-1.5f, float(w), 3, 1.5f);
            g.setColour(accent.withAlpha(.82f));
            if (pos>x) g.fillRoundedRectangle(float(x), cy-1.5f, pos-x, 3, 1.5f);
            glow(g, pos, cy, 12, over ? .5f : .20f);
            g.setColour(over ? white : accent);
            g.fillEllipse(pos-5.f, cy-5.f, 10, 10);
        }
    } style;
    struct CableButton final : TextButton {
        void paintButton(Graphics& g, bool over, bool down) override {
            const auto area = getLocalBounds().toFloat().reduced(.5f);
            g.setColour(Colour(0xff191a1e));
            g.fillRoundedRectangle(area, 8);
            g.setColour(over || down || getToggleState() || hasKeyboardFocus(false) ? accent : Colour(0xff34353a));
            g.drawRoundedRectangle(area, 8, 1);
            g.setColour(white);
            g.setFont(font(16));
            g.drawText(getButtonText(), 14, 0, getWidth()-56, getHeight(), Justification::centredLeft);
            const float x = float(getWidth()-22), dy = getToggleState() ? -2.5f : 2.5f;
            g.drawLine(x-5,21-dy,x,21+dy,1.7f);
            g.drawLine(x,21+dy,x+5,21-dy,1.7f);
        }
    } source;
    struct CableList final : Component {
        OwnedArray<ToggleButton> items;
    } list;
    struct CableMenu final : Viewport {
        void paint(Graphics& g) override {
            g.setColour(Colour(0xff1c1d22));
            g.fillRoundedRectangle(getLocalBounds().toFloat(),7);
        }
    } menu;
    TooltipWindow tips{this, 450};
    struct Meter {
        float db = -72, peak = -72, hold = 0;
        void update(float gain, float dt) {
            const auto target = Decibels::gainToDecibels(gain, -72.f);
            db += (target-db) * (1.f - std::exp(-dt * (target > db ? 40.f : 8.f)));
            if (std::abs(target-db) < .05f) db = target;
            hold -= dt;
            if (db >= peak) { peak = db; hold = .38f; }
            else if (hold <= 0) peak = jmax(db, peak - 24.f*dt);
        }
    } meters[3];
    Processor& p;
    TextButton modes[3];
    static constexpr Tuning presets[]{original, balanced, initialTuning};
    TextButton buttons[3];
    Slider sliders[3];
    Label labels[3];
    std::unique_ptr<SliderParameterAttachment> attachments[3];
    Selection shown{Selection::off};
    bool connected = false, partial = false;
    void choose(Selection next) {
        p.select(next);
        p.updateHostDisplay(AudioProcessor::ChangeDetails().withNonParameterStateChanged(true));
        advance(0);
    }
    static String label(const String& name) {
        return name.upToFirstOccurrenceOf(" (Virtual Audio Cable)", false, true);
    }
    void showMenu(bool open) {
        source.setToggleState(open, dontSendNotification);
        menu.setVisible(open);
        if (!open) return;
        auto devices = Cable::names();
        const auto choice = p.selected();
        list.items.clear();
        const int available = devices.size();
        for (const auto& name : choice.names) devices.addIfNotAlreadyThere(name);
        for (int i=0; i<devices.size(); ++i) {
            const auto name = devices[i];
            auto* item = list.items.add(new ToggleButton(label(name)+(i>=available ? " (offline)" : "")));
            item->setComponentID(name);
            item->setBounds(10, i*36+4, 420, 36);
            item->setToggleState(choice.names.contains(name), dontSendNotification);
            item->onClick = [this, name, item] {
                auto next = p.selected();
                if (item->getToggleState()) next.names.addIfNotAlreadyThere(name);
                else next.names.removeString(name);
                choose(next);
            };
            list.addAndMakeVisible(item);
        }
        if (devices.isEmpty()) {
            auto* empty = list.items.add(new ToggleButton("No Virtual Audio Cable inputs found"));
            empty->setEnabled(false);
            empty->setBounds(10,4,420,36);
            list.addAndMakeVisible(empty);
        }
        const int height = list.items.size()*36+8;
        list.setSize(440,height);
        menu.setBounds(24,178,452,jmin(height,260));
        menu.setViewPosition(0,0);
        menu.toFront(false);
    }
    void mouseDown(const MouseEvent& e) override {
        if (menu.isVisible() && e.originalComponent!=&source && !menu.isParentOf(e.originalComponent)
            && e.originalComponent!=&menu) showMenu(false);
    }
    bool keyPressed(const KeyPress& key) override {
        if (menu.isVisible() && key==KeyPress::escapeKey) {
            showMenu(false);
            source.grabKeyboardFocus();
            return true;
        }
        return false;
    }
    double previous = Time::getMillisecondCounterHiRes();
    float phase = 0, light = 0;
    bool active = false;
    void timerCallback() override {
        const auto now = Time::getMillisecondCounterHiRes();
        advance(jlimit(.001f, .1f, float(now-previous)*.001f));
        previous = now;
    }
    void drawMeter(Graphics& g, int row, const char* name) {
        const int cy = 184 + 39*row;
        const auto& m = meters[row];
        g.setColour(white);
        g.setFont(font(16, true));
        g.drawText(name, 24, cy-12, 72, 24, Justification::centredLeft);
        g.setFont(Font(FontOptions("Consolas", 16, Font::plain)));
        g.drawText(String(jmax(-72.f,m.db), 1), 401, cy-12, 52, 24, Justification::centredRight);
        g.setColour(grey);
        g.setFont(font(13));
        g.drawText("dB", 459, cy-12, 23, 24, Justification::centredLeft);

        constexpr float x = 106, width = 288;
        const float amount = jlimit(0.f, 1.f, (m.db+72)/72);
        const float tip = x + width*amount;
        if (amount > 0) {
            ColourGradient haze(accent.withAlpha(0.f), x, cy-16.f, accent.withAlpha(0.f), x, cy+16.f, false);
            haze.addColour(.5, accent.withAlpha(.1f*amount));
            g.setGradientFill(haze);
            g.fillRect(x, cy-16.f, tip-x, 32.f);
            glow(g, tip-3, float(cy), 17, .24f*amount);
        }
        for (int i=0; i<48; ++i) {
            const float lit = jlimit(0.f, 1.f, amount*48-i);
            const auto colour = accent.interpolatedWith(white, i/94.f).withMultipliedBrightness(.68f+i/160.f);
            g.setColour(Colour(0xff2b2d32).interpolatedWith(colour, lit));
            g.fillRoundedRectangle(x+i*6, cy-5.5f, 4, 11, 1.f);
        }
        if (m.peak > -72) {
            const float marker = x + width*jmin(1.f,(m.peak+72)/72) - 2;
            g.setColour(white);
            g.fillRoundedRectangle(marker, cy-7.f, 2, 14, 1);
        }
    }
public:
    explicit Panel(Processor& proc) : AudioProcessorEditor(proc), p(proc) {
        setSize(500, 594);
        setOpaque(true);
        setLookAndFeel(&style);
        addMouseListener(this,true);
        source.setTitle("Select reference cables");
        source.setBounds(24,135,452,42);
        source.onClick = [this] { showMenu(!menu.isVisible()); };
        addChildComponent(source);
        menu.setViewedComponent(&list,false);
        menu.setScrollBarsShown(true,false);
        menu.setScrollBarThickness(10);
        addChildComponent(menu);
        const char* modeNames[]{"Cables", "Full System", "Off"};
        const char* names[]{"Original", "Balanced", "Guided"};
        const char* presetTips[]{
            "Standard AEC3 settings. Use as a baseline.\nБазовые настройки AEC3 для сравнения.",
            "Moderate voice protection and echo suppression.\nУмеренная защита голоса и подавление эха.",
            "Protects soft syllables during playback. Some echo may remain.\nСохраняет тихие слоги на фоне звука. Часть эха может остаться."};
        const char* controlTips[]{
            "Raise to keep speech clear. Above 60%, Guided protects weak syllables.\nПовысь для разборчивости речи. Выше 60% Guided защищает тихие слоги.",
            "Raise if your voice fades when others speak. More echo may pass.\nПовысь, если голос пропадает при одновременной речи. Может пройти больше эха.",
            "Raise to reduce residual echo. High values can dull speech. 0% keeps AEC on.\nПовысь, если слышно эхо. Голос может стать глуше. При 0% AEC работает."};
        for (int i=0; i<3; ++i) {
            auto& mode = modes[i];
            mode.setButtonText(modeNames[i]);
            mode.setBounds(24+154*i, 91, 144, 34);
            mode.onClick = [this, i] {
                auto next = p.selected();
                next.mode = Selection::Mode(i);
                choose(next);
            };
            addAndMakeVisible(mode);
            auto& button = buttons[i];
            button.setButtonText(names[i]);
            button.setTooltip(String::fromUTF8(presetTips[i]));
            button.setBounds(24+154*i, 374, 144, 34);
            button.onClick = [this, i] { p.setTuning(presets[i], true); };
            addAndMakeVisible(button);
            auto& slider = sliders[i];
            slider.setTitle(p.controls[i]->getName(64));
            slider.setTooltip(String::fromUTF8(controlTips[i]));
            slider.setSliderStyle(Slider::LinearHorizontal);
            slider.setTextBoxStyle(Slider::NoTextBox, false, 0, 0);
            slider.setBounds(191, 417+i*41, 234, 38);
            attachments[i] = std::make_unique<SliderParameterAttachment>(*p.controls[i], slider);
            addAndMakeVisible(slider);
            auto& title = labels[i];
            title.setText(slider.getTitle(),dontSendNotification);
            title.setFont(font(16));
            title.setColour(Label::textColourId,white);
            title.setBorderSize({});
            title.setTooltip(slider.getTooltip());
            title.setBounds(24,slider.getY(),167,38);
            addAndMakeVisible(title);
        }
        advance(.025f);
        startTimerHz(40);
    }
    ~Panel() override {
        stopTimer();
        removeMouseListener(this);
        setLookAndFeel(nullptr);
    }
    void advance(float dt) {
        auto choice = p.selected();
        if (shown != choice || !modes[choice.mode].getToggleState()) {
            shown = choice;
            for (int i=0; i<3; ++i) modes[i].setToggleState(i == shown.mode, dontSendNotification);
            source.setVisible(shown.mode == Selection::cables);
            if (!source.isVisible()) showMenu(false);
            StringArray names;
            for (const auto& device : shown.names) names.add(label(device));
            const auto summary = names.joinIntoString(", ");
            source.setButtonText(names.isEmpty() ? "Select cables" : String(names.size())+"   /   "+summary);
            source.setTooltip(summary);
            for (auto* item : list.items)
                item->setToggleState(shown.names.contains(item->getComponentID()),dontSendNotification);
        }
        const auto tuning = p.tuning();
        for (int i=0; i<3; ++i) {
            meters[i].update(p.meters[i].load(), dt);
            buttons[i].setToggleState(tuning == presets[i], dontSendNotification);
        }
        const int online = p.connectedCables.load();
        connected = shown.mode == Selection::systemMix ? p.systemAudio.online.load() :
                    shown.mode == Selection::cables && online>0;
        partial = shown.mode == Selection::cables && connected && online<shown.names.size();
        active = p.active && connected && p.supported;
        phase = std::fmod(phase + dt*3.f, MathConstants<float>::twoPi);
        light += (float(active)-light)*(1.f-std::exp(-dt*9.f));
        repaint();
    }
    void paint(Graphics& g) override {
        g.fillAll(black);
        g.setColour(Colour(0xff121317));
        g.fillRect(0, 0, getWidth(), 59);
        g.setColour(Colour(0xff28292e));
        g.fillRect(0, 59, getWidth(), 1);
        g.fillRect(24, 336, 452, 1);
        g.fillRect(24, 546, 452, 1);
        const float pulse = .5f + .5f*std::sin(phase);
        glow(g, 39, 30, 30, .1f + .12f*light*pulse);
        g.setColour(accent);
        constexpr float heights[] = {8, 18, 30, 21, 11};
        for (int i=0; i<5; ++i) {
            const float h = heights[i] + light*4*std::sin(phase*2+i*1.7f);
            g.fillRoundedRectangle(25.f+6*i, 30-h*.5f, 3.8f, h, 1.9f);
        }
        g.setColour(white);
        g.setFont(font(24, true));
        g.drawText(p.getName(), 67, 10, 215, 38, Justification::centredLeft);
        g.setColour(grey);
        g.setFont(font(14, true));
        g.drawText("WebRTC AEC3   v1.0", 235, 17, 164, 26, Justification::centredRight);
        g.setColour(Colour(0xff424242));
        g.fillRect(411, 23, 1, 14);
        g.setColour(white);
        g.drawText(p.supported ? "48 kHz" : "Bypass", 415, 17, 61, 26, Justification::centredRight);
        g.setColour(grey);
        g.setFont(Font(FontOptions("Segoe UI", 12, Font::bold).withKerningFactor(.11f)));
        g.drawText("REFERENCE INPUT", 24, 65, 263, 25, Justification::centredLeft);
        if (shown.mode != Selection::cables) {
            Graphics::ScopedSaveState save(g);
            g.setColour(Colour(0xff191a1e));
            g.fillRoundedRectangle(24.f, 135.f, 452.f, 42.f, 8.f);
            g.setFont(font(16, true));
            g.setColour(grey);
            if (shown.mode == Selection::off)
                g.drawText("Unprocessed mic  /  same latency", 34, 135, 432, 42, Justification::centred);
            else {
                g.drawText("Windows output", 38, 135, 140, 42, Justification::centredLeft);
                g.setColour(white);
                const auto name = p.systemAudio.name();
                g.drawText(name.isEmpty() ? "Default" : name, 180, 135, 282, 42, Justification::centredRight);
            }
        }
        g.setOrigin(0, 44);
        g.drawText("VOICE & ECHO", 24, 298, 200, 25, Justification::centredLeft);
        if (!buttons[0].getToggleState() && !buttons[1].getToggleState() && !buttons[2].getToggleState()) {
            g.setColour(white);
            g.drawText("CUSTOM", 360, 298, 116, 25, Justification::centredRight);
        }
        for (int i=0; i<3; ++i) {
            const int y = sliders[i].getY()-44;
            g.setColour(accent);
            g.setFont(Font(FontOptions("Consolas", 16, Font::plain)));
            g.drawText(String(p.controls[i]->get())+"%", 426, y, 50, 38, Justification::centredRight);
        }
        g.setColour(grey);
        g.setFont(Font(FontOptions("Consolas", 12, Font::plain)));
        for (int i=0; i<=6; ++i)
            g.drawText(String(-72+i*12), 90+i*48, 143, 32, 18, Justification::centred);
        drawMeter(g, 0, "Mic");
        drawMeter(g, 1, "Reference");
        drawMeter(g, 2, "Output");
        glow(g, 31, 526, 16, light*(.24f+.29f*pulse));
        g.setColour(active ? accent : grey);
        g.fillEllipse(27.f, 522.f, 8.f, 8.f);
        g.setFont(font(15, true));
        const char* state = !p.supported ? "Bypass: set host to 48 kHz" :
            shown.mode == Selection::off ? "Off: dry microphone" :
            shown.mode == Selection::cables && shown.names.isEmpty() ? "Dry mic: select cables" :
            !connected ? "Dry mic: reference unavailable or opening" :
            partial ? "Some selected cables are unavailable" :
            active ? "AEC active" : "Connected: waiting for playback";
        g.drawText(state, 46, 513, 320, 26, Justification::centredLeft);
        g.setFont(font(14));
        g.setColour(grey);
        if (p.supported)
            g.drawText(String(Stream::latency/48)+" ms", 366, 513, 110, 26, Justification::centredRight);
    }
};
