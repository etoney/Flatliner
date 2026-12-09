#include "PluginProcessor.h"
#include "Rebel.h"
#include "PluginEditor.h"
#include "FlatlinerARA.h"

#ifndef JucePlugin_VersionString
 #define JucePlugin_VersionString "dev"
#endif

FlatlinerProcessor::FlatlinerProcessor()
    : AudioProcessor (BusesProperties().withInput ("Input", juce::AudioChannelSet::stereo(), true)
                                       .withOutput ("Output", juce::AudioChannelSet::stereo(), true)
                                       .withInput ("Music (Sidechain)", juce::AudioChannelSet::stereo(), false)),
      apvts (*this, nullptr, "Flatliner", createLayout())
{

    juce::StringArray ids { "target", "range", "speed", "gate", "lookahead", "music", "output", "ride", "follow" };
    link = std::make_unique<Link> ("flatliner", "Flatliner", JucePlugin_VersionString, apvts, ids);
    link->onSetByMaster = [this] (const juce::StringArray&) { currentPresetName = "Set by The Master"; ++presetVersion; };
    link->onOtherMessage = [this] (const juce::var& m)
    {
        if (m.getProperty ("type", "").toString() == "measure-reset") histReset = true;   // The Master's RESET: listen again
    };
    link->extraStatus = [this]
    {
        auto v = levelStats();
        if (auto* o = v.getDynamicObject()) o->setProperty ("track", getTrackName());
        return v;
    };
}

juce::AudioProcessorValueTreeState::ParameterLayout FlatlinerProcessor::createLayout()
{
    using namespace juce;
    std::vector<std::unique_ptr<RangedAudioParameter>> p;
    auto dbAttr = AudioParameterFloatAttributes().withLabel ("dB")
        .withStringFromValueFunction ([] (float v, int) { return (v > 0.04f ? "+" : "") + String (v, 1) + " dB"; });
    auto pctAttr = AudioParameterFloatAttributes().withLabel ("%")
        .withStringFromValueFunction ([] (float v, int) { return String (roundToInt (v)) + "%"; });
    auto msAttr = AudioParameterFloatAttributes().withLabel ("ms")
        .withStringFromValueFunction ([] (float v, int) { return roundToInt (v) == 0 ? String ("OFF") : String (roundToInt (v)) + " ms"; });

    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { "target", 1 },    "Target",    NormalisableRange<float> (-40.0f, 0.0f, 0.1f),  -18.0f, dbAttr));
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { "range", 1 },     "Range",     NormalisableRange<float> (0.0f, 18.0f, 0.1f),     6.0f, dbAttr));
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { "speed", 1 },     "Speed",     NormalisableRange<float> (0.0f, 100.0f, 1.0f),   50.0f, pctAttr));
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { "gate", 1 },      "Gate",      NormalisableRange<float> (-80.0f, -20.0f, 0.1f), -55.0f, dbAttr));
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { "lookahead", 1 }, "Lookahead", NormalisableRange<float> (0.0f, 50.0f, 1.0f),    10.0f, msAttr));
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { "music", 1 },     "Music",     NormalisableRange<float> (0.0f, 100.0f, 1.0f),    0.0f, pctAttr));
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { "output", 1 },    "Output",    NormalisableRange<float> (-12.0f, 12.0f, 0.1f),   0.0f, dbAttr));
    p.push_back (std::make_unique<AudioParameterBool>  (ParameterID { "ride", 1 },      "Ride",      true));
    p.push_back (std::make_unique<AudioParameterBool>  (ParameterID { "follow", 1 },    "Follow Sections", true));
    p.push_back (cdrebel::makeParam());
    return { p.begin(), p.end() };
}

flat::Params FlatlinerProcessor::currentParams() const
{
    auto v = [this] (const char* id) { return apvts.getRawParameterValue (id)->load(); };
    flat::Params p;
    p.targetDb = v ("target");
    p.rangeDb = v ("range");
    p.speed = v ("speed") * 0.01f;
    p.gateDb = v ("gate");
    p.lookaheadMs = v ("lookahead");
    p.music = v ("music") * 0.01f;
    p.follow = v ("follow") > 0.5f;
    p.outputDb = v ("output");
    p.ride = v ("ride") > 0.5f;
    return p;
}

bool FlatlinerProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto in = layouts.getMainInputChannelSet(), out = layouts.getMainOutputChannelSet();
    if (in != out) return false;
    if (in != juce::AudioChannelSet::mono() && in != juce::AudioChannelSet::stereo()) return false;
    const auto sc = layouts.getChannelSet (true, 1);
    return sc.isDisabled() || sc == juce::AudioChannelSet::mono() || sc == juce::AudioChannelSet::stereo();
}

void FlatlinerProcessor::releaseResources()
{
   #if JucePlugin_Enable_ARA
    releaseResourcesForARA();
   #endif
}

FlatlinerProcessor::AraView FlatlinerProcessor::araView() const
{
    if (testView != nullptr) return *testView;
    AraView v;
   #if JucePlugin_Enable_ARA
    if (! isBoundToARA()) return v;
    v.bound = true;
    if (auto* r = getPlaybackRenderer<FlatRenderer>())
    {
        const auto pv = r->currentView();
        v.clips = r->numSources(); v.analysis = pv.analysis; v.plan = pv.plan; v.playPos = pv.playPos;
    }
   #endif
    return v;
}

void FlatlinerProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
   #if JucePlugin_Enable_ARA
    prepareToPlayForARA (sampleRate, samplesPerBlock, getMainBusNumOutputChannels(), getProcessingPrecision());
    if (isBoundToARA()) { engine.prepare (sampleRate, samplesPerBlock); reportedLatency = 0; setLatencySamples (0); return; }   // ARA: no lookahead needed
   #endif
    engine.prepare (sampleRate, samplesPerBlock);
    const auto p = currentParams();
    engine.setParams (p, true);
    reportedLatency = engine.getLatency();
    setLatencySamples (reportedLatency);
}

void FlatlinerProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
    const int n = buffer.getNumSamples();

   #if JucePlugin_Enable_ARA
    // ARA: the clip comes from the take itself, through the planned fader
    if (isBoundToARA())
    {
        if (auto* r = getPlaybackRenderer<FlatRenderer>()) r->setParams (currentParams());
        auto mb = getBusBuffer (buffer, false, 0);
        if (! processBlockForARA (mb, isRealtime(), getPlayHead())) {}
        // the meters: the take's level and the planned fader where playback is
        const auto v = araView();
        if (v.analysis != nullptr && v.plan != nullptr && v.playPos >= 0)
        {
            const auto step = (size_t) juce::jmax ((long long) 0, v.playPos / juce::jmax (1, v.analysis->hop));
            if (step < v.analysis->levelDb.size())
            {
                const float g = v.plan->gainAt (v.playPos);
                engine.voiceDb.store (v.analysis->levelDb[step]); engine.faderDb.store (g);
                engine.lineDb.store (v.plan->lineDb[juce::jmin (step, v.plan->lineDb.size() - 1)]);
            }
        }
        float pk = 0; for (int c = 0; c < mb.getNumChannels(); ++c) pk = juce::jmax (pk, mb.getMagnitude (c, 0, n));
        engine.outPeak.store (juce::jmax (engine.outPeak.load(), pk));
        double outPow = 0;
        for (int c = 0; c < mb.getNumChannels(); ++c) for (int i = 0; i < n; ++i) outPow += (double) mb.getSample (c, i) * mb.getSample (c, i);
        link->env.addPowers (outPow / juce::jmax (1, mb.getNumChannels() * n), outPow / juce::jmax (1, mb.getNumChannels() * n), n);
        return;
    }
   #endif

    auto mainBus = getBusBuffer (buffer, true, 0);
    const int chs = mainBus.getNumChannels();

    int scChs = 0;
    juce::AudioBuffer<float> scBus;
    if (auto* b = getBus (true, 1); b != nullptr && b->isEnabled())
    {
        scBus = getBusBuffer (buffer, true, 1);
        scChs = scBus.getNumChannels();
    }
    scConnected.store (scChs > 0);

    // what comes in: the level histogram The Master reads, and the fingerprint
    if (histReset.exchange (false)) { for (auto& b : hist) b = 0; winPow = 0; winCount = 0; }
    winLen = juce::jmax (1, (int) (getSampleRate() > 0 ? getSampleRate() * 0.1 : 4800.0));
    double inPow = 0;
    for (int i = 0; i < n; ++i)
    {
        double x = 0;
        for (int c = 0; c < chs; ++c) x += (double) mainBus.getSample (c, i) * mainBus.getSample (c, i);
        x /= juce::jmax (1, chs);
        inPow += x; winPow += x;
        if (++winCount >= winLen)
        {
            const double db = 10.0 * std::log10 (std::max (1e-20, winPow / winCount));
            if (db > -100.0) ++hist[(size_t) juce::jlimit (0, kHistBins - 1, (int) ((db + 100.0) * 2.0))];
            winPow = 0; winCount = 0;
        }
    }
    inPow /= juce::jmax (1, n);

    engine.setParams (currentParams());
    engine.process (mainBus.getArrayOfWritePointers(), chs, scChs > 0 ? scBus.getArrayOfReadPointers() : nullptr, scChs, n);
    double outPow = 0;
    for (int c = 0; c < chs; ++c) for (int i = 0; i < n; ++i) outPow += (double) mainBus.getSample (c, i) * mainBus.getSample (c, i);
    link->env.addPowers (inPow, outPow / juce::jmax (1, chs * n), n);
    if (engine.getLatency() != reportedLatency)
    {
        reportedLatency = engine.getLatency();
        setLatencySamples (reportedLatency);
    }
}

//==============================================================================
int FlatlinerProcessor::getNumPrograms() { return (int) flat::factoryPresets().size(); }

const juce::String FlatlinerProcessor::getProgramName (int index)
{
    return juce::isPositiveAndBelow (index, getNumPrograms()) ? flat::factoryPresets()[(size_t) index].name : "";
}

void FlatlinerProcessor::resetToDefaults()
{
    for (auto* p : getParameters())
        if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (p))
            if (rp->getParameterID() != "rebel") rp->setValueNotifyingHost (rp->getDefaultValue());   // a preset never changes REBEL
}

// The HOST's program change. Some hosts (seen in Fender Studio Pro, also reported for Cubase, Live and Bitwig) send a
// program change right after they restore a saved session, with whatever "Program" value they remembered, which
// wiped the restored settings and put the plugin back on an old preset. So a host program change that comes within a
// few seconds of a session restore, or that asks for the preset that's already current, is ignored: the saved session
// always wins. The host is told the real current preset instead. (Same fix as Torment 1.15.1.)
void FlatlinerProcessor::setCurrentProgram (int index)
{
    if (index == currentProgram) return;
    if (stateRestoredAtMs != 0 && juce::Time::getMillisecondCounter() - stateRestoredAtMs < 3000)
    {
        triggerAsyncUpdate();
        return;
    }
    loadProgram (index);
}

void FlatlinerProcessor::handleAsyncUpdate()
{
    updateHostDisplay (juce::AudioProcessorListener::ChangeDetails().withProgramChanged (true));
}

void FlatlinerProcessor::loadProgram (int index)
{
    triggerAsyncUpdate();   // keep the host's "Program" in step, so it never remembers a stale one
    if (! juce::isPositiveAndBelow (index, getNumPrograms())) return;
    currentProgram = index;
    currentPresetName = flat::factoryPresets()[(size_t) index].name;
    resetToDefaults();
    for (auto& [id, v] : flat::factoryPresets()[(size_t) index].values)
        if (auto* rp = apvts.getParameter (id))
            rp->setValueNotifyingHost (rp->convertTo0to1 (v));
    ++presetVersion;
}

juce::File FlatlinerProcessor::getUserPresetFolder()
{
    auto base = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory); // ~/Library on macOS, %APPDATA% on Windows
   #if JUCE_MAC
    base = base.getChildFile ("Application Support");
   #endif
    return base.getChildFile ("Castle Danger").getChildFile ("Flatliner").getChildFile ("Presets");
}

juce::Array<juce::File> FlatlinerProcessor::getUserPresets()
{
    auto files = getUserPresetFolder().findChildFiles (juce::File::findFiles, false, "*.flatliner");
    std::sort (files.begin(), files.end(), [] (const juce::File& a, const juce::File& b)
               { return a.getFileNameWithoutExtension().compareNatural (b.getFileNameWithoutExtension()) < 0; });
    return files;
}

juce::File FlatlinerProcessor::fileForPresetName (const juce::String& name)
{
    return getUserPresetFolder().getChildFile (juce::File::createLegalFileName (name.trim()) + ".flatliner");
}

bool FlatlinerProcessor::saveUserPreset (const juce::String& rawName)
{
    const auto name = rawName.trim();
    if (name.isEmpty()) return false;
    const auto file = fileForPresetName (name);
    if (! file.getParentDirectory().createDirectory()) return false;

    juce::XmlElement xml ("FlatlinerPreset");
    xml.setAttribute ("name", name);
    xml.setAttribute ("pluginVersion", JucePlugin_VersionString);
    for (auto* p : getParameters())
        if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (p))
        {
            auto* e = xml.createNewChildElement ("PARAM");
            e->setAttribute ("id", rp->getParameterID());
            e->setAttribute ("value", (double) rp->convertFrom0to1 (rp->getValue()));
        }
    if (! xml.writeTo (file)) return false;
    currentPresetName = name;
    ++presetVersion;
    return true;
}

bool FlatlinerProcessor::loadUserPreset (const juce::File& file)
{
    auto xml = juce::XmlDocument::parse (file);
    if (xml == nullptr || ! xml->hasTagName ("FlatlinerPreset")) return false;
    resetToDefaults(); // so parameters added in later versions behave sensibly
    for (auto* e : xml->getChildWithTagNameIterator ("PARAM"))
        if (auto* rp = apvts.getParameter (e->getStringAttribute ("id")))
            rp->setValueNotifyingHost (rp->convertTo0to1 ((float) e->getDoubleAttribute ("value")));
    currentPresetName = xml->getStringAttribute ("name", file.getFileNameWithoutExtension());
    ++presetVersion;
    return true;
}

void FlatlinerProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    state.setProperty ("program", currentProgram, nullptr);
    state.setProperty ("presetName", currentPresetName, nullptr);
    if (auto xml = state.createXml()) copyXmlToBinary (*xml, destData);
}

void FlatlinerProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    stateRestoredAtMs = juce::jmax ((juce::uint32) 1, juce::Time::getMillisecondCounter());   // see setCurrentProgram
    triggerAsyncUpdate();
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
        if (xml->hasTagName (apvts.state.getType()))
        {
            auto vt = juce::ValueTree::fromXml (*xml);
            currentProgram = vt.getProperty ("program", 0);
            currentPresetName = vt.getProperty ("presetName", getProgramName (currentProgram)).toString();
            apvts.replaceState (vt);
            ++presetVersion;
        }
}

juce::var FlatlinerProcessor::levelStats() const
{
    // ARA: the whole take is already read, no listening pass needed
    if (const auto v = araView(); v.bound && v.analysis != nullptr)
    {
        auto* o = new juce::DynamicObject();
        int active = 0; for (auto d : v.analysis->levelDb) if (d > v.analysis->p90 - 40.0f) ++active;
        o->setProperty ("seconds", active * flat::kHopSeconds);
        o->setProperty ("p10", v.analysis->p10); o->setProperty ("p50", v.analysis->p50); o->setProperty ("p90", v.analysis->p90);
        o->setProperty ("floorDb", v.analysis->floorDb);
        o->setProperty ("ara", true);
        return juce::var (o);
    }
    std::array<int, kHistBins> h {};
    int total = 0, top = -1;
    for (int b = 0; b < kHistBins; ++b) { h[(size_t) b] = hist[(size_t) b].load(); total += h[(size_t) b]; if (h[(size_t) b] > 0) top = b; }
    auto* o = new juce::DynamicObject();
    auto dbOf = [] (int b) { return -100.0 + (b + 0.5) * 0.5; };
    // the parts that are singing / playing: within 40 dB of the loudest
    const int lo = juce::jmax (0, top - 80);
    int active = 0; for (int b = lo; b <= top && top >= 0; ++b) active += h[(size_t) b];
    auto pct = [&] (double q, int from, int count)
    {
        int need = (int) std::ceil (q * count), acc = 0;
        for (int b = from; b < kHistBins; ++b) { acc += h[(size_t) b]; if (acc >= std::max (1, need)) return dbOf (b); }
        return dbOf (top);
    };
    o->setProperty ("seconds", active * 0.1);
    if (active > 0)
    {
        o->setProperty ("p10", pct (0.10, lo, active));
        o->setProperty ("p50", pct (0.50, lo, active));
        o->setProperty ("p90", pct (0.90, lo, active));
        o->setProperty ("floorDb", pct (0.05, 0, total));   // the gaps between phrases
    }
    return juce::var (o);
}

juce::AudioProcessorEditor* FlatlinerProcessor::createEditor() { return new FlatlinerEditor (*this); }

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new FlatlinerProcessor(); }

#if JucePlugin_Enable_ARA
const ARA::ARAFactory* JUCE_CALLTYPE createARAFactory()
{
    return juce::ARADocumentControllerSpecialisation::createARAFactory<FlatDocumentController>();
}
#endif
