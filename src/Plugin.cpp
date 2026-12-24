#include <juce_audio_processors/juce_audio_processors.h>
#include "Cable.h"
#include "Loopback.h"
#include "Stream.h"

using namespace juce;
constexpr Tuning initialTuning{100,100,0};

struct Selection {
    enum Mode { cables, systemMix, off, cablesOff };
    Mode mode = systemMix;
    StringArray names;
    bool enabled() const { return mode == systemMix || mode == cables; }
    bool fromCables() const { return mode == cables || mode == cablesOff; }
    void setSource(bool cable, bool on) {
        mode = cable ? (on ? cables : cablesOff) : (on ? systemMix : off);
    }
    bool operator==(const Selection&) const = default;
};

class Processor final : public AudioProcessor, private Timer {
public:
    Processor() : AudioProcessor(BusesProperties()
        .withInput("Mic", AudioChannelSet::stereo(), true)
        .withOutput("Out", AudioChannelSet::stereo(), true)) {
        for (auto* control : controls) addParameter(control);
        startTimer(100);
    }
    ~Processor() override { stopTimer(); }
    AudioParameterInt* const controls[3] {
        new AudioParameterInt({"voice", 1}, "Voice Preservation", 0, 100, initialTuning.voice),
        new AudioParameterInt({"sensitivity", 1}, "Double-Talk Sensitivity", 0, 100, initialTuning.sensitivity),
        new AudioParameterInt({"suppression", 1}, "Echo Suppression", 0, 100, initialTuning.suppression)
    };
    Tuning tuning() const { return {controls[0]->get(), controls[1]->get(), controls[2]->get()}; }
    void setTuning(Tuning t, bool gesture) {
        const int values[]{t.voice, t.sensitivity, t.suppression};
        for (int i=0; i<3; ++i) {
            auto& param = *controls[i];
            if (param.get() == values[i]) continue;
            if (gesture) param.beginChangeGesture();
            param = values[i];
            if (gesture) param.endChangeGesture();
        }
    }
    bool isBusesLayoutSupported(const BusesLayout& l) const override {
        auto in = l.getMainInputChannelSet();
        return in == l.getMainOutputChannelSet() &&
            (in == AudioChannelSet::mono() || in == AudioChannelSet::stereo());
    }
    Selection selected() {
        ScopedLock guard(lock);
        return selection;
    }
    void select(Selection next) {
        ScopedLock guard(lock);
        for (int i=next.names.size(); --i>=0;)
            if (!Cable::allowed(next.names[i])) next.names.remove(i);
        next.names.removeDuplicates(true);
        selection = next;
        updateMode();
    }
    void prepareToPlay(double rate, int) override {
        active = false;
        for (auto& m : meters) m = 0;
        supported = rate == 48000;
        stream = supported ? std::make_unique<Stream>() : nullptr;
        setLatencySamples(stream ? Stream::latency : 0);
        {
            SpinLock::ScopedLockType guard(inputLock);
            for (auto* queue : queues) queue->clear();
        }
        systemAudio.queue.clear();
        ScopedLock guard(lock);
        running = supported && !isNonRealtime();
        updateMode();
    }
    void releaseResources() override {
        ScopedLock guard(lock);
        running = false;
        updateMode();
        active = false;
        for (auto& m : meters) m = 0;
        stream.reset();
    }
    void processBlock(AudioBuffer<float>& audio, MidiBuffer&) override {
        ScopedNoDenormals noDenormals;
        if (!stream || !audio.getNumChannels() || !audio.getNumSamples()) return;
        if (const auto gen = systemAudio.generation.load(); gen != generation) {
            generation = gen;
            systemAudio.queue.clear();
            stream->resetReference();
        }
        auto peak = [&] { return audio.getMagnitude(0, 0, audio.getNumSamples()); };
        // Same release time for variable cable callbacks and 10 ms APO blocks.
        const auto decay = std::pow(.94f, audio.getNumSamples()/480.f);
        meters[0] = jmax(peak(), meters[0].load() * decay);
        const auto process = [&](std::span<Reference* const> sources, bool loopback) {
            stream->process(sources, audio.getWritePointer(0),
                            audio.getNumChannels()>1 ? audio.getWritePointer(1) : nullptr,
                            audio.getNumSamples(), tuning(), loopback);
        };
        if (systemAudio.running && systemAudio.online) {
            Reference* input[]{&systemAudio.queue};
            process(input, true);
        } else {
            SpinLock::ScopedTryLockType guard(inputLock);
            if (guard.isLocked() && inputsChanged) {
                stream->resetReference();
                inputsChanged = false;
            }
            if (guard.isLocked() && useCables) process(queues, false);
            else process({}, false);
        }
        meters[1] = jmax(stream->level, meters[1].load() * decay);
        meters[2] = jmax(peak(), meters[2].load() * decay);
        active = stream->active;
    }
    void getStateInformation(MemoryBlock& data) override {
        MemoryOutputStream out(data, false);
        const auto choice = selected();
        out.writeString(choice.names[0]);
        for (auto* control : controls) out.writeByte((char) control->get());
        out.writeByte((char) choice.mode);
        // The first two strings keep the original layout. Append any others.
        out.writeString(choice.names[1]);
        for (int i=2; i<choice.names.size(); ++i) out.writeString(choice.names[i]);
    }
    void setStateInformation(const void* data, int bytes) override {
        if (!data || bytes <= 0 || bytes > 65536) return;
        auto* start = static_cast<const char*>(data);
        auto* end = static_cast<const char*>(std::memchr(start, 0, bytes));
        if (!end || !CharPointer_UTF8::isValidString(start, int(end-start))) return;
        // Versions 0.1 and 0.2 stored only the null-terminated device name.
        auto* values = reinterpret_cast<const uint8*>(end+1);
        const auto remaining = bytes - (end+1-start);
        Tuning t = balanced;
        if (remaining >= 3 && values[0] <= 100 && values[1] <= 100 && values[2] <= 100)
            t = {values[0], values[1], values[2]};
        else if (remaining != 0) return;
        Selection choice{Selection::cables};
        const auto first = String::fromUTF8(start, int(end-start));
        if (first.isNotEmpty()) choice.names.add(first);
        if (remaining > 3) {
            if (remaining < 5 || values[3] > Selection::cablesOff) return;
            choice.mode = Selection::Mode(values[3]);
            for (auto* next = end+5; next < start+bytes;) {
                const auto* stop = static_cast<const char*>(std::memchr(next, 0, start+bytes-next));
                if (!stop || !CharPointer_UTF8::isValidString(next, int(stop-next))) return;
                if (stop != next) choice.names.add(String::fromUTF8(next, int(stop-next)));
                next = stop+1;
            }
        } else if (first.isEmpty()) choice.mode = Selection::off;
        select(choice);
        setTuning(t, false);
    }
    const String getName() const override { return "Mic Echo Canceller"; }
    bool hasEditor() const override { return true; }
    AudioProcessorEditor* createEditor() override;
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const String getProgramName(int) override { return {}; }
    void changeProgramName(int, const String&) override {}
    std::atomic<int> connectedCables{0};
    bool russian = SystemStats::getUserLanguage()=="ru";
    Loopback systemAudio;
    std::atomic<float> meters[3]{};
    std::atomic<bool> supported{false}, active{false};
private:
    std::unique_ptr<Stream> stream;
    unsigned generation = 0;
    CriticalSection lock;
    Selection selection;
    bool running = false;
    std::atomic<bool> useCables{false};
    void updateMode() {
        useCables = running && selection.mode == Selection::cables;
        systemAudio.running = running && selection.mode == Selection::systemMix;
    }
    std::vector<std::unique_ptr<Cable>> devices;
    SpinLock inputLock;
    std::vector<Reference*> queues;
    bool inputsChanged = false;
    void timerCallback() override {
        // Open and retire devices on the message thread. Publish only live queues;
        // the audio thread never waits for device discovery or shutdown.
        const auto wanted = useCables ? selected().names : StringArray{};
        std::vector<std::unique_ptr<Cable>> next;
        std::vector<Reference*> live;
        for (const auto& name : wanted) {
            auto it = std::find_if(devices.begin(), devices.end(),
                [&](const auto& d) { return d && d->name == name; });
            next.push_back(it == devices.end() ? std::make_unique<Cable>(name) : std::move(*it));
            if (next.back()->online) live.push_back(&next.back()->queue);
        }
        if (live != queues) {
            SpinLock::ScopedLockType guard(inputLock);
            queues.swap(live);
            connectedCables = int(queues.size());
            inputsChanged = true;
        }
        devices.swap(next);
    }
};

#include "Panel.h"

AudioProcessorEditor* Processor::createEditor() { return new Panel(*this); }
AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new Processor(); }
