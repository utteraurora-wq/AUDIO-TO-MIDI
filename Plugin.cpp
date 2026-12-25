#include <juce_audio_utils/juce_audio_utils.h>
#include <array>
#include <atomic>
#include <bitset>
#include <vector>

using Notes = std::bitset<128>;

struct Event { double seconds; int note; juce::uint8 velocity; }; // velocity 0 = note off

class NoteCatcher : public juce::AudioProcessor
{
public:
    NoteCatcher() : AudioProcessor (BusesProperties()
        .withInput ("In", juce::AudioChannelSet::stereo())
        .withOutput ("Out", juce::AudioChannelSet::stereo()))
    {
        addParameter (gate = new juce::AudioParameterFloat ({"gate", 1}, "Gate (dB)", -70.0f, -10.0f, -45.0f));
        addParameter (chords = new juce::AudioParameterBool ({"chords", 1}, "Chord mode", false));
        events.resize (100000);
    }

    void prepareToPlay (double sr, int) override
    {
        rate = sr;
        tauMax = (int) (sr / 40.0);                  // lowest note about E1
        window = (int) (sr * 0.025);
        history.assign ((size_t) juce::jmax (8192, window + tauMax), 0.0f);
        frame = history;
        diff.assign ((size_t) tauMax + 1, 0.0f);
        filled = 0; held.reset(); candidate.reset(); stable = 0;
    }
    void releaseResources() override {}

    void processBlock (juce::AudioBuffer<float>& audio, juce::MidiBuffer& midi) override
    {
        juce::ScopedNoDenormals noDenormals;
        midi.clear();
        if (clearRequested.exchange (false)) { count = 0; clock = 0; }
        const bool rec = recording;
        if (rec && ! wasRecording)                    // capture notes already sounding
            for (int n = 0; n < 128; ++n) if (held[(size_t) n]) store (n, velocity, 0);
        if (! rec && wasRecording)                    // close open notes
            for (int n = 0; n < 128; ++n) if (held[(size_t) n]) store (n, 0, 0);
        wasRecording = rec;

        if (auto* ph = getPlayHead())
            if (auto pos = ph->getPosition())
                if (auto t = pos->getBpm()) bpm = *t;

        const int channels = getTotalNumInputChannels();
        for (int i = 0; i < audio.getNumSamples(); ++i)
        {
            float x = 0;
            for (int c = 0; c < channels; ++c) x += audio.getSample (c, i);
            history[(size_t) write] = x / (float) juce::jmax (1, channels);
            write = (write + 1) % (int) history.size();
            if (++filled >= 512) { filled = 0; analyse (midi, i); }
            if (rec) ++clock;
        }
    }                                                 // audio passes through untouched

    // Writes the take as a standard MIDI file
    bool writeMidi (const juce::File& file) const
    {
        const int total = count;
        if (total == 0) return false;
        const double tempo = bpm;
        juce::MidiMessageSequence seq;
        seq.addEvent (juce::MidiMessage::tempoMetaEvent ((int) (60000000.0 / tempo)));
        Notes open; double last = 0;
        for (int i = 0; i < total; ++i)
        {
            const auto& e = events[(size_t) i];
            last = e.seconds * tempo / 60.0 * 960.0;
            open[(size_t) e.note] = e.velocity > 0;
            seq.addEvent (e.velocity > 0 ? juce::MidiMessage::noteOn (1, e.note, e.velocity).withTimeStamp (last)
                                         : juce::MidiMessage::noteOff (1, e.note).withTimeStamp (last));
        }
        for (int n = 0; n < 128; ++n)
            if (open[(size_t) n]) seq.addEvent (juce::MidiMessage::noteOff (1, n).withTimeStamp (last + 480));
        juce::MidiFile mf;
        mf.setTicksPerQuarterNote (960);
        mf.addTrack (seq);
        file.deleteFile();
        juce::FileOutputStream out (file);
        return out.openedOk() && mf.writeTo (out);
    }

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "NoteCatcher"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return true; }
    double getTailLengthSeconds() const override { return 0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock& m) override
    {
        juce::MemoryOutputStream s (m, false);
        s.writeFloat (*gate); s.writeBool (*chords);
    }
    void setStateInformation (const void* d, int size) override
    {
        juce::MemoryInputStream s (d, (size_t) size, false);
        *gate = s.readFloat(); *chords = s.readBool();
    }

    juce::AudioParameterFloat* gate;
    juce::AudioParameterBool* chords;
    std::atomic<bool> recording { false }, clearRequested { false };
    std::atomic<int> count { 0 }, shownNote { -1 }, shownChord { -1 };

private:
    void store (int note, juce::uint8 vel, int latency)
    {
        const int n = count;
        if (n >= (int) events.size()) return;
        events[(size_t) n] = { juce::jmax (0.0, (double) (clock - latency) / rate), note, vel };
        count = n + 1;
    }

    // YIN pitch detector, returns a MIDI note or -1
    int detectPitch()
    {
        const float* x = frame.data() + frame.size() - (size_t) (window + tauMax);
        double running = 0;
        const int tauMin = (int) (rate / 1500.0);
        for (int tau = 1; tau <= tauMax; ++tau)
        {
            float sum = 0;
            for (int j = 0; j < window; ++j) { const float d = x[j] - x[j + tau]; sum += d * d; }
            running += sum;
            diff[(size_t) tau] = running > 0 ? (float) (sum * tau / running) : 1.0f;
        }
        for (int tau = tauMin; tau < tauMax; ++tau)
            if (diff[(size_t) tau] < 0.15f)
            {
                while (tau + 1 < tauMax && diff[(size_t) tau + 1] < diff[(size_t) tau]) ++tau;
                const float a = diff[(size_t) tau - 1], b = diff[(size_t) tau], c = diff[(size_t) tau + 1];
                const float den = a - 2 * b + c;
                const double t = tau + (den != 0 ? 0.5 * (a - c) / den : 0.0);
                return juce::jlimit (0, 127, juce::roundToInt (69 + 12 * std::log2 (rate / t / 440.0)));
            }
        return -1;
    }

    // Chroma (Goertzel) matched against triads. Returns type*12+root, or -1
    int detectChord()
    {
        std::array<double, 12> chroma {};
        const int n = 8192, start = (int) frame.size() - n;
        for (int note = 40; note <= 84; ++note)
        {
            const double f = 440.0 * std::pow (2.0, (note - 69) / 12.0);
            const double k = 2 * std::cos (juce::MathConstants<double>::twoPi * f / rate);
            double s1 = 0, s2 = 0;
            for (int i = 0; i < n; ++i)
            {
                const double hann = 0.5 - 0.5 * std::cos (juce::MathConstants<double>::twoPi * i / (n - 1));
                const double s = frame[(size_t) (start + i)] * hann + k * s1 - s2;
                s2 = s1; s1 = s;
            }
            chroma[(size_t) (note % 12)] += std::sqrt (juce::jmax (0.0, s1 * s1 + s2 * s2 - k * s1 * s2));
        }
        double energy = 0;
        for (auto v : chroma) energy += v * v;
        double best = 0.7; int result = -1;           // minimum similarity
        for (int type = 0; type < 2; ++type)
            for (int root = 0; root < 12; ++root)
            {
                const double sum = chroma[(size_t) root]
                                 + chroma[(size_t) ((root + (type == 0 ? 4 : 3)) % 12)]
                                 + chroma[(size_t) ((root + 7) % 12)];
                const double score = sum / std::sqrt (3.0 * energy + 1e-12);
                if (score > best) { best = score; result = type * 12 + root; }
            }
        return result;
    }

    void analyse (juce::MidiBuffer& midi, int offset)
    {
        const size_t size = history.size();
        for (size_t i = 0; i < size; ++i) frame[i] = history[((size_t) write + i) % size];
        double power = 0;
        for (int i = 0; i < 1024; ++i) power += juce::square ((double) frame[size - 1 - (size_t) i]);
        const float rms = (float) std::sqrt (power / 1024);
        const bool loud = juce::Decibels::gainToDecibels (rms) > gate->get();
        const bool attack = loud && rms > lastRms * 2.0f;   // re-struck note
        lastRms = rms;

        Notes wanted;
        const bool chordMode = *chords;
        int note = -1, chord = -1;
        if (loud && chordMode && (chord = detectChord()) >= 0)
        {
            const int root = 48 + chord % 12;
            wanted.set ((size_t) root);
            wanted.set ((size_t) (root + (chord < 12 ? 4 : 3)));
            wanted.set ((size_t) (root + 7));
        }
        else if (loud && ! chordMode && (note = detectPitch()) >= 0)
            wanted.set ((size_t) note);

        stable = wanted == candidate ? stable + 1 : 1;
        candidate = wanted;
        const int latency = chordMode ? 4096 : window + tauMax;

        if (attack && held.any()) apply ({}, midi, offset, latency);
        if (stable >= 3)
        {
            velocity = (juce::uint8) juce::jlimit (1, 127, (int) (std::sqrt (rms) * 200));
            apply (wanted, midi, offset, latency);
            shownNote = note; shownChord = chord;
        }
    }

    void apply (const Notes& wanted, juce::MidiBuffer& midi, int offset, int latency)
    {
        for (int n = 0; n < 128; ++n)
        {
            const bool on = wanted[(size_t) n];
            if (on == held[(size_t) n]) continue;
            midi.addEvent (on ? juce::MidiMessage::noteOn (1, n, velocity) : juce::MidiMessage::noteOff (1, n), offset);
            if (wasRecording) store (n, on ? velocity : (juce::uint8) 0, latency);
        }
        held = wanted;
    }

    std::vector<float> history, frame, diff;
    std::vector<Event> events;
    Notes held, candidate;
    double rate = 44100;
    std::atomic<double> bpm { 120 };
    juce::int64 clock = 0;
    int write = 0, filled = 0, stable = 0, tauMax = 0, window = 0;
    float lastRms = 0;
    juce::uint8 velocity = 100;
    bool wasRecording = false;
};

class Editor : public juce::AudioProcessorEditor,
               public juce::DragAndDropContainer,
               private juce::Timer
{
public:
    explicit Editor (NoteCatcher& p) : AudioProcessorEditor (p), proc (p)
    {
        for (auto* c : std::initializer_list<juce::Component*> { &display, &record, &clear, &chordMode, &gate, &drag })
            addAndMakeVisible (c);
        display.setJustificationType (juce::Justification::centred);
        display.setFont (juce::FontOptions (48.0f));
        record.setClickingTogglesState (true);
        record.setToggleState (p.recording, juce::dontSendNotification);
        record.setColour (juce::TextButton::buttonOnColourId, juce::Colours::darkred);
        record.onClick = [this] { proc.recording = record.getToggleState(); };
        clear.onClick = [this] { proc.clearRequested = true; };
        chordMode.setToggleState (*p.chords, juce::dontSendNotification);
        chordMode.onClick = [this] { *proc.chords = chordMode.getToggleState(); };
        gate.setRange (-70, -10, 1);
        gate.setValue (*p.gate, juce::dontSendNotification);
        gate.setTextValueSuffix (" dB gate");
        gate.onValueChange = [this] { *proc.gate = (float) gate.getValue(); };
        drag.setText ("Drag from here to the Piano roll", juce::dontSendNotification);
        drag.setJustificationType (juce::Justification::centred);
        drag.setColour (juce::Label::outlineColourId, juce::Colours::orange);
        drag.addMouseListener (this, false);
        setSize (420, 280);
        startTimerHz (20);
    }
    void paint (juce::Graphics& g) override { g.fillAll (juce::Colour (0xff20232a)); }
    void resized() override
    {
        auto r = getLocalBounds().reduced (12);
        display.setBounds (r.removeFromTop (80));
        auto row = r.removeFromTop (36);
        record.setBounds (row.removeFromLeft (130).reduced (2));
        clear.setBounds (row.removeFromLeft (100).reduced (2));
        chordMode.setBounds (row.reduced (8, 2));
        gate.setBounds (r.removeFromTop (44));
        drag.setBounds (r.reduced (4, 12));
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (e.eventComponent != &drag || isDragAndDropActive() || proc.recording) return;
        auto file = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("NoteCatcher.mid");
        if (proc.writeMidi (file))
            performExternalDragDropOfFiles ({ file.getFullPathName() }, false, this);
    }
private:
    void timerCallback() override
    {
        static const char* names[] = { "C","C#","D","D#","E","F","F#","G","G#","A","A#","B" };
        const int n = proc.shownNote, c = proc.shownChord;
        juce::String text = "-";
        if (c >= 0) text = juce::String (names[c % 12]) + (c < 12 ? " major" : " minor");
        else if (n >= 0) text = juce::String (names[n % 12]) + juce::String (n / 12 - 1);
        display.setText (text, juce::dontSendNotification);
    }
    NoteCatcher& proc;
    juce::Label display, drag;
    juce::TextButton record { "Record" }, clear { "Clear" };
    juce::ToggleButton chordMode { "Chord mode" };
    juce::Slider gate;
};

juce::AudioProcessorEditor* NoteCatcher::createEditor() { return new Editor (*this); }
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new NoteCatcher(); }
