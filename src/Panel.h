#pragma once

class Panel final : public AudioProcessorEditor, private Timer {
    inline static const Colour background{0xff101010}, panel{0xff151515}, border{0xff303030};
    inline static const Colour accent{0xffa9cb38}, text{0xffd4d4d4}, dim{0xffacacac}, warning{0xffe0a53a};
    static Font font(float size=14, bool bold=false) {
        return Font(FontOptions("Segoe UI",bold ? "Bold" : "Regular",size).withPointHeight(size));
    }
    static void square(Graphics& g, int x, int y, Colour colour) {
        g.setColour(Colours::black);
        g.fillRect(x-1,y-1,12,12);
        g.setGradientFill(ColourGradient::vertical(colour,float(y),colour.darker(.45f),y+10.f));
        g.fillRect(x,y,10,10);
    }
    struct Style final : LookAndFeel_V4 {
        Style() {
            setColour(ScrollBar::thumbColourId,Colour(0xff505050));
            setColour(TooltipWindow::backgroundColourId,Colour(0xff232323));
            setColour(TooltipWindow::textColourId,text);
            setColour(TooltipWindow::outlineColourId,border);
        }
        void drawButtonBackground(Graphics& g, Button& b, const Colour&, bool over, bool down) override {
            const auto id = b.getComponentID();
            if (id=="power" || id=="source") {
                g.setGradientFill(ColourGradient::vertical(over ? Colour(0xff272727) : Colour(0xff232323),0,
                    down ? background : Colour(0xff191919),float(b.getHeight())));
                g.fillRect(b.getLocalBounds());
                g.setColour(border);
                g.drawRect(b.getLocalBounds());
            }
        }
        void drawButtonText(Graphics& g, TextButton& b, bool over, bool) override {
            const auto id = b.getComponentID();
            const bool on = b.getToggleState();
            auto bounds = b.getLocalBounds();
            g.setColour(over ? Colours::white : text);
            g.setFont(font());
            if (id=="source") {
                bounds.reduce(11,0);
                auto arrow = bounds.removeFromRight(18).getCentre().toFloat();
                Path p;
                p.addTriangle(arrow.x-5,arrow.y-2,arrow.x+5,arrow.y-2,arrow.x,arrow.y+3);
                g.fillPath(p);
                g.drawText(b.getButtonText(),bounds,Justification::centredLeft);
                return;
            }
            if (id=="power") {
                Path icon;
                icon.addCentredArc(20,16,6.6f,6.6f,0,.62f,MathConstants<float>::twoPi-.62f,true);
                icon.startNewSubPath(20,8);
                icon.lineTo(20,15);
                g.setColour(on ? accent : dim);
                g.strokePath(icon,PathStrokeType(1.7f,PathStrokeType::curved,PathStrokeType::rounded));
                bounds.removeFromLeft(25);
                g.setColour(over ? Colours::white : text);
            } else if (id=="language" || id=="auto") {
                g.setColour(over || id=="auto" ? accent : dim);
            } else {
                g.setFont(font(14,on));
                g.setColour(on ? accent : over ? Colours::white : dim);
                if (on) g.fillRect(bounds.removeFromBottom(2));
            }
            g.drawText(b.getButtonText(),bounds,Justification::centred);
        }
        void drawToggleButton(Graphics& g, ToggleButton& b, bool over, bool) override {
            if (over || b.hasKeyboardFocus(false)) {
                g.setColour(Colour(0xff252525));
                g.fillRect(b.getLocalBounds());
            }
            if (b.isEnabled()) square(g,12,11,b.getToggleState() ? accent : Colour(0xff484848));
            g.setColour(b.isEnabled() ? text : dim);
            g.setFont(font());
            g.drawText(b.getButtonText(),b.getLocalBounds().withTrimmedLeft(33),Justification::centredLeft);
        }
    } style;
    Processor& p;
    struct Control final : TextButton {
        bool keyboardFocus = false;
        void focusGained(FocusChangeType cause) override {
            keyboardFocus = cause==focusChangedByTabKey;
            TextButton::focusGained(cause);
        }
        void focusLost(FocusChangeType cause) override {
            keyboardFocus = false;
            TextButton::focusLost(cause);
        }
        void mouseDown(const MouseEvent& e) override {
            keyboardFocus = false;
            TextButton::mouseDown(e);
        }
        void paintOverChildren(Graphics& g) override {
            if (keyboardFocus) {
                g.setColour(dim);
                g.fillRect(getWidth()/2-8,getHeight()-5,16,1);
            }
        }
    };
    Control power, windows, cables, source, language, automatic;
    Component list;
    OwnedArray<ToggleButton> items;
    struct CableMenu final : Viewport {
        void paint(Graphics& g) override { g.fillAll(Colour(0xff202020)); }
        void paintOverChildren(Graphics& g) override {
            g.setColour(Colour(0xff454545));
            g.drawRect(getLocalBounds());
        }
    } menu;
    TooltipWindow tips{this,550};
    Selection shown;
    String status, outputName;
    Colour indicator;
    struct Meter { float db=-72, peak=-72, hold=0; } meters[3];
    String tr(const char* en,const char* ru) const {
        return String::fromUTF8(p.russian ? ru : en);
    }
    void choose(Selection next) {
        p.select(next);
        p.updateHostDisplay(AudioProcessor::ChangeDetails().withNonParameterStateChanged(true));
        refresh();
    }
    static String label(const String& name) {
        return name.upToFirstOccurrenceOf(" (Virtual Audio Cable)",false,true);
    }
    void showMenu(bool open) {
        menu.setVisible(open);
        if (!open) return;
        auto devices = p.isNonRealtime() ? shown.names : Cable::names();
        const auto available = devices.size();
        for (const auto& name : shown.names) devices.addIfNotAlreadyThere(name);
        items.clear();
        for (int i=0; i<jmax(1,devices.size()); ++i) {
            const auto name = devices[i];
            const auto title = name.isEmpty() ? tr("No virtual cables found","Виртуальные кабели не найдены") :
                label(name)+(i<available ? String{} : tr(" (offline)"," (недоступен)"));
            auto* item = items.add(new ToggleButton(title));
            item->setComponentID(name);
            item->setEnabled(name.isNotEmpty());
            item->setBounds(0,6+i*32,426,32);
            item->setToggleState(shown.names.contains(name),dontSendNotification);
            item->onClick = [this,item,name] {
                auto next = p.selected();
                if (item->getToggleState()) next.names.addIfNotAlreadyThere(name);
                else next.names.removeString(name);
                choose(next);
            };
            list.addAndMakeVisible(item);
        }
        list.setSize(426,items.size()*32+12);
        menu.setBounds(31,157,438,jmin(108,list.getHeight()));
        menu.setViewPosition(0,0);
        menu.toFront(false);
    }
    void mouseDown(const MouseEvent& e) override {
        if (menu.isVisible() && e.originalComponent!=&source && e.originalComponent!=&menu
            && !menu.isParentOf(e.originalComponent)) showMenu(false);
    }
    bool keyPressed(const KeyPress& key) override {
        if (menu.isVisible() && key==KeyPress::escapeKey) {
            showMenu(false);
            source.grabKeyboardFocus();
            return true;
        }
        return false;
    }
    void refresh() {
        shown = p.selected();
        const bool on = shown.enabled(), vac = shown.fromCables();
        language.setButtonText(p.russian ? "RU  /  EN" : "EN  /  RU");
        language.setTooltip(tr("Switch to Russian","Переключить на английский"));
        power.setToggleState(on,dontSendNotification);
        power.setButtonText(on ? tr("Turn off","Выключить") : tr("Turn on","Включить"));
        power.setTooltip(tr("Toggle echo cancellation. Mic latency stays at 50 ms at 48 kHz.",
                            "Включить или выключить подавление эха. При 48 кГц задержка остаётся 50 мс."));
        windows.setButtonText(tr("Windows output","Выход Windows"));
        cables.setButtonText(tr("Virtual cables","Виртуальные кабели"));
        windows.setTooltip(tr("Use playback on the default Windows output.","Учитывать звук с основного выхода Windows."));
        cables.setTooltip(tr("Only use the selected playback cables.","Учитывать звук только с выбранных кабелей."));
        windows.setToggleState(!vac,dontSendNotification);
        cables.setToggleState(vac,dontSendNotification);
        source.setVisible(vac);
        if (!vac) showMenu(false);
        StringArray names;
        for (const auto& name : shown.names) names.add(label(name));
        source.setButtonText(names.isEmpty() ? tr("Select cables","Выбрать кабели") : names.joinIntoString(", "));
        source.setTooltip(names.isEmpty() ? tr("Select the cables you hear through your speakers.",
            "Выбери кабели, которые слышны в колонках.") : names.joinIntoString("\n"));
        automatic.setButtonText(tr("Use auto mode","Вернуть авторежим"));
        updateLevels();
        repaint();
    }
    void timerCallback() override {
        if (p.selected()!=shown) { showMenu(false); refresh(); return; }
        updateLevels();
    }
    void updateLevels() {
        automatic.setVisible(p.tuning()!=initialTuning);
        const bool vac = shown.fromCables();
        const int connected = vac ? p.connectedCables.load() : int(p.systemAudio.online.load());
        String state;
        auto colour = warning;
        if (!shown.enabled()) { state = tr("Off","Выключено"); colour = Colour(0xff484848); }
        else if (!p.supported) state = tr("Set host to 48 kHz","Нужно 48 кГц");
        else if (vac && shown.names.isEmpty()) state = tr("Select cables","Выбери кабели");
        else if (!connected) state = tr("No source","Нет источника");
        else if (vac && connected<shown.names.size()) state = tr("Missing cable","Нет части кабелей");
        else if (p.active) { state = tr("Processing","Обработка"); colour = accent; }
        else { state = tr("Waiting for sound","Жду звук"); colour = Colour(0xff484848); }
        const auto name = vac || !shown.enabled() ? String{} : p.systemAudio.name();
        if (name!=outputName || state!=status || colour!=indicator) {
            outputName = name;
            status = state;
            indicator = colour;
            repaint();
        }
        for (int i=0; i<3; ++i) {
            auto& m = meters[i];
            const float target = Decibels::gainToDecibels(p.meters[i].load(),-72.f);
            m.db += (target-m.db)*(target>m.db ? .8f : .32f);
            if (std::abs(target-m.db)<.05f) m.db = target;
            if (target>=m.peak) { m.peak=target; m.hold=.4f; }
            else if ((m.hold-=1.f/30)<=0) m.peak = jmax(target,m.peak-.8f);
        }
        repaint(30,169,440,103);
    }
    void meter(Graphics& g,int row,const String& title) {
        const auto& m = meters[row];
        const int y = 179+34*row;
        g.setFont(font());
        g.setColour(text);
        g.drawText(title,31,y-7,94,24,Justification::centredLeft);
        const auto width = [](float db) { return jlimit(0.f,260.f,(db+72.f)*260/72); };
        for (int i=0; i<260; i+=4) {
            g.setColour(i>=width(m.db) ? border : i>=252 ? Colour(0xffe0564a) : i>=236 ? warning : accent);
            g.fillRect(126+i,y,3,10);
        }
        if (m.peak>-72) {
            g.setColour(Colours::white);
            g.fillRect(126+int(width(m.peak))-1,y-1,2,12);
        }
        g.setColour(m.peak>=0 ? warning : dim);
        g.setFont(font(13));
        g.drawText((m.db<=-72 ? String::fromUTF8("−∞") : String(m.db,1))+" dBFS",390,y-7,79,24,Justification::centredRight);
    }
public:
    explicit Panel(Processor& proc) : AudioProcessorEditor(proc), p(proc) {
        setSize(500,326);
        setOpaque(true);
        setLookAndFeel(&style);
        addMouseListener(this,true);
        const auto add = [this](TextButton& b,const String& id,int x,int y,int w,int h) {
            b.setComponentID(id);
            b.setBounds(x,y,w,h);
            b.setMouseCursor(MouseCursor::PointingHandCursor);
            addAndMakeVisible(b);
        };
        add(power,"power",367,15,117,31);
        add(windows,"windows",16,57,142,33);
        add(cables,"cables",158,57,181,33);
        add(source,"source",31,124,438,31);
        add(language,"language",411,287,73,34);
        add(automatic,"auto",193,287,180,34);
        power.onClick = [this] {
            auto next=p.selected();
            next.setSource(next.fromCables(),!next.enabled());
            choose(next);
        };
        for (auto* tab : {&windows,&cables})
            tab->onClick = [this,tab] {
                auto next=p.selected();
                next.setSource(tab==&cables,next.enabled());
                choose(next);
            };
        source.onClick = [this] { showMenu(!menu.isVisible()); };
        language.onClick = [this] { p.russian=!p.russian; refresh(); };
        automatic.onClick = [this] { p.setTuning(initialTuning,true); refresh(); };
        menu.setViewedComponent(&list,false);
        menu.setScrollBarsShown(true,false);
        menu.setScrollBarThickness(8);
        menu.setOpaque(true);
        addChildComponent(menu);
        refresh();
        startTimerHz(30);
    }
    ~Panel() override {
        stopTimer();
        removeMouseListener(this);
        setLookAndFeel(nullptr);
    }
    void paint(Graphics& g) override {
        g.fillAll(background);
        ColourGradient line(Colour(0xff3f8f9a),5,0,Colour(0xffb7b43c),495,0,false);
        line.addColour(.25,Colour(0xff6d5fa8));
        line.addColour(.55,Colour(0xffa8568f));
        line.addColour(.8,Colour(0xffb98544));
        g.setGradientFill(line);
        g.fillRect(5,5,490,2);
        g.setColour(border);
        for (int y : {55,89,285}) g.fillRect(5,y,490,1);
        g.setFont(font(17,true));
        g.setColour(Colours::white);
        g.drawText(p.getName(),16,7,190,48,Justification::centredLeft);
        square(g,209,26,indicator);
        g.setFont(font(13));
        g.setColour(indicator==warning ? warning : dim);
        g.drawText(status,226,7,137,48,Justification::centredLeft);
        g.setColour(panel);
        g.fillRect(16,108,468,165);
        g.setColour(border);
        g.drawRect(16,108,468,165);
        g.setFont(font(14,true));
        const auto title = tr("Speaker audio","Звук колонок");
        const int w = GlyphArrangement::getStringWidthInt(g.getCurrentFont(),title)+10;
        g.setColour(panel);
        g.fillRect(26,100,w,17);
        g.setColour(text);
        g.drawText(title,31,96,w,24,Justification::centredLeft);
        if (!shown.fromCables()) {
            g.setFont(font());
            g.setColour(dim);
            g.drawText(tr("Device","Устройство"),31,124,94,31,Justification::centredLeft);
            g.setColour(text);
            g.drawText(outputName.isEmpty() ? tr("Windows default","По умолчанию в Windows") : outputName,
                       126,124,343,31,Justification::centredLeft);
        }
        meter(g,0,tr("Microphone","Микрофон"));
        meter(g,1,tr("Speakers","Колонки"));
        meter(g,2,tr("Output","Результат"));
        g.setColour(dim);
        g.setFont(font(13));
        g.drawText(p.supported ? tr("48 kHz     |     Latency: 50 ms","48 кГц     |     Задержка: 50 мс")
                               : tr("Bypassed","Без обработки"),16,287,187,34,Justification::centredLeft);
    }
};
