#include "PluginProcessor.h"
#include "PluginEditor.h"

DeepDiveProcessor::DeepDiveProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true))
{
    fifoIn.resize ((size_t) fifo.getTotalSize());
    fifoOut.resize ((size_t) fifo.getTotalSize());
    delayLine.assign (1 << 17, 0.0f);

    if (auto xml = juce::parseXML (settingsFile()))
        recent.addTokens (xml->getStringAttribute ("recent"), "|", "");
    recent.removeEmptyStrings();
}

DeepDiveProcessor::~DeepDiveProcessor()
{
    if (live) live->removeListener (this);
}

juce::File DeepDiveProcessor::settingsFile() const
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("uFx").getChildFile ("DeepDive").getChildFile ("settings.xml");
}

void DeepDiveProcessor::addRecent (const juce::String& path)
{
    recent.removeString (path);
    recent.insert (0, path);
    while (recent.size() > 10) recent.remove (recent.size() - 1);
    juce::XmlElement xml ("DeepDive");
    xml.setAttribute ("recent", recent.joinIntoString ("|"));
    settingsFile().getParentDirectory().createDirectory();
    xml.writeTo (settingsFile());
}

//==================================================================================================================
bool DeepDiveProcessor::isBusesLayoutSupported (const BusesLayout& l) const
{
    const auto in = l.getMainInputChannelSet(), out = l.getMainOutputChannelSet();
    return in == out && (out == juce::AudioChannelSet::stereo() || out == juce::AudioChannelSet::mono());
}

void DeepDiveProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentRate = sampleRate;
    currentBlock = samplesPerBlock;
    const juce::ScopedLock sl (liveLock);
    if (live)
    {
        live->setRateAndBufferSizeDetails (sampleRate, samplesPerBlock);
        live->prepareToPlay (sampleRate, samplesPerBlock);
        liveLatency = live->getLatencySamples();
        liveScratch.setSize (juce::jmax (2, live->getTotalNumInputChannels(), live->getTotalNumOutputChannels()), samplesPerBlock);
    }
    setLatencySamples (live ? live->getLatencySamples() : 0);
    std::fill (delayLine.begin(), delayLine.end(), 0.0f);
}

void DeepDiveProcessor::releaseResources()
{
    const juce::ScopedLock sl (liveLock);
    if (live) live->releaseResources();
}

double DeepDiveProcessor::getTailLengthSeconds() const
{
    return live ? live->getTailLengthSeconds() : 0.0;
}

void DeepDiveProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    const int n = buffer.getNumSamples();
    const int nch = buffer.getNumChannels();

    // test signal, if chosen
    const auto src = (Source) source.load();
    if (src != Source::Input)
    {
        const float g = juce::Decibels::decibelsToGain (generatorDb.load());
        auto* l = buffer.getWritePointer (0);
        if (src == Source::Pink)
        {
            for (int i = 0; i < n; ++i)
            {
                const double w = random.nextFloat() * 2.0 - 1.0;
                auto& b = pinkState;
                b[0] = 0.99886 * b[0] + w * 0.0555179; b[1] = 0.99332 * b[1] + w * 0.0750759;
                b[2] = 0.96900 * b[2] + w * 0.1538520; b[3] = 0.86650 * b[3] + w * 0.3104856;
                b[4] = 0.55000 * b[4] + w * 0.5329522; b[5] = -0.7616 * b[5] - w * 0.0168980;
                const double y = b[0] + b[1] + b[2] + b[3] + b[4] + b[5] + b[6] + w * 0.5362;
                b[6] = w * 0.115926;
                l[i] = (float) (y * 0.11 * 1.73) * g;    // about the set level, RMS
            }
        }
        else if (src == Source::Sine)
        {
            const double inc = juce::MathConstants<double>::twoPi * sineHz.load() / currentRate;
            for (int i = 0; i < n; ++i) { l[i] = g * (float) std::sin (sinePhase); sinePhase = std::fmod (sinePhase + inc, juce::MathConstants<double>::twoPi); }
        }
        else
        {
            const juce::SpinLock::ScopedTryLockType tl (loopLock);
            if (tl.isLocked() && loop.getNumSamples() > 0)
            {
                for (int c = 0; c < nch; ++c)
                {
                    const int lc = juce::jmin (c, loop.getNumChannels() - 1);
                    int p = loopPos;
                    auto* d = buffer.getWritePointer (c);
                    for (int i = 0; i < n; ++i) { d[i] = loop.getSample (lc, p) * g; if (++p >= loop.getNumSamples()) p = 0; }
                }
                loopPos = (loopPos + n) % loop.getNumSamples();
            }
            else buffer.clear();
        }
        if (src != Source::File)
            for (int c = 1; c < nch; ++c) buffer.copyFrom (c, 0, l, n);
    }

    // remember the input (mid) for the live transfer function
    float inMid[4096];
    const int chunk = juce::jmin (n, 4096);
    for (int i = 0; i < chunk; ++i)
        inMid[i] = nch > 1 ? 0.5f * (buffer.getSample (0, i) + buffer.getSample (1, i)) : buffer.getSample (0, i);

    {
        const juce::ScopedTryLock sl (liveLock);
        if (sl.isLocked() && live != nullptr && ! bypassed.load() && n <= liveScratch.getNumSamples())
        {
            liveScratch.clear (0, n);
            const int liveIn = live->getMainBusNumInputChannels(), liveOut = live->getMainBusNumOutputChannels();
            for (int c = 0; c < juce::jmin (liveIn, liveScratch.getNumChannels()); ++c)
                liveScratch.copyFrom (c, 0, buffer, juce::jmin (c, nch - 1), 0, n);
            juce::AudioBuffer<float> view (liveScratch.getArrayOfWritePointers(), liveScratch.getNumChannels(), n);
            live->processBlock (view, midi);
            for (int c = 0; c < nch; ++c)
            {
                if (liveOut > 0) buffer.copyFrom (c, 0, liveScratch, juce::jmin (c, liveOut - 1), 0, n);
                else buffer.clear (c, 0, n);
            }
        }
    }

    // live FIFO: input delayed by the plugin's latency, against the output
    const int lat = bypassed.load() ? 0 : juce::jlimit (0, (int) delayLine.size() - 1, liveLatency.load());
    const int dl = (int) delayLine.size();
    int s1, n1, s2, n2;
    fifo.prepareToWrite (chunk, s1, n1, s2, n2);
    for (int i = 0; i < n1 + n2; ++i)
    {
        delayLine[(size_t) delayPos] = inMid[i];
        const float delayed = delayLine[(size_t) ((delayPos - lat + dl) % dl)];
        delayPos = (delayPos + 1) % dl;
        const float out = nch > 1 ? 0.5f * (buffer.getSample (0, i) + buffer.getSample (1, i)) : buffer.getSample (0, i);
        const int idx = i < n1 ? s1 + i : s2 + (i - n1);
        fifoIn[(size_t) idx] = delayed;
        fifoOut[(size_t) idx] = out;
    }
    fifo.finishedWrite (n1 + n2);
}

int DeepDiveProcessor::readLive (float* in, float* out, int max)
{
    int s1, n1, s2, n2;
    fifo.prepareToRead (max, s1, n1, s2, n2);
    std::copy (fifoIn.begin() + s1, fifoIn.begin() + s1 + n1, in);
    std::copy (fifoOut.begin() + s1, fifoOut.begin() + s1 + n1, out);
    std::copy (fifoIn.begin() + s2, fifoIn.begin() + s2 + n2, in + n1);
    std::copy (fifoOut.begin() + s2, fifoOut.begin() + s2 + n2, out + n1);
    fifo.finishedRead (n1 + n2);
    return n1 + n2;
}

//==================================================================================================================
bool DeepDiveProcessor::loadPlugin (const juce::String& fileOrId, juce::String& error)
{
    jassert (juce::MessageManager::getInstance()->isThisTheMessageThread());
    juce::PluginDescription desc;
    auto a = loader.load (fileOrId, currentRate, currentBlock, error, &desc);
    if (a == nullptr) return false;
    if (a->getBusesLayout().inputBuses.isEmpty())
    {
        error = desc.name + " has no audio input. DeepDive measures effects (instruments can't be fed a test signal).";
        return false;
    }
    auto b = loader.create (desc, currentRate, currentBlock, error);
    if (b == nullptr) return false;

    // stereo if the plugin takes it
    for (auto* inst : { a.get(), b.get() })
    {
        auto layout = inst->getBusesLayout();
        layout.inputBuses.getReference (0) = juce::AudioChannelSet::stereo();
        layout.outputBuses.getReference (0) = juce::AudioChannelSet::stereo();
        for (int i = 1; i < layout.inputBuses.size(); ++i) layout.inputBuses.getReference (i) = juce::AudioChannelSet::disabled();
        inst->setBusesLayout (layout);
    }
    a->setRateAndBufferSizeDetails (currentRate, currentBlock);
    a->prepareToPlay (currentRate, currentBlock);

    {
        const juce::ScopedLock sl (liveLock);
        if (live) live->removeListener (this);
        std::swap (live, a);
        liveScratch.setSize (juce::jmax (2, live->getTotalNumInputChannels(), live->getTotalNumOutputChannels()), juce::jmax (currentBlock, 4096));
        liveLatency = live->getLatencySamples();
    }
    a.reset();       // the old live instance, outside the lock
    live->addListener (this);
    probeDut.reset();
    probe = std::move (b);
    probeDut = std::make_unique<dd::PluginDut> (*probe);
    bDut.reset(); bInstance.reset(); bName = {};
    description = desc;
    pluginPath = fileOrId;
    setLatencySamples (live->getLatencySamples());
    addRecent (fileOrId);
    ++changeCount;
    if (onPluginChanged) onPluginChanged();
    return true;
}

void DeepDiveProcessor::unloadPlugin()
{
    std::unique_ptr<juce::AudioPluginInstance> old;
    {
        const juce::ScopedLock sl (liveLock);
        if (live) live->removeListener (this);
        std::swap (old, live);
    }
    old.reset();
    probeDut.reset(); probe.reset(); bDut.reset(); bInstance.reset();
    description = {};
    pluginPath = {};
    setLatencySamples (0);
    if (onPluginChanged) onPluginChanged();
}

void DeepDiveProcessor::syncProbe()
{
    if (! live || ! probe) return;
    juce::MemoryBlock mb;
    live->getStateInformation (mb);
    probe->setStateInformation (mb.getData(), (int) mb.getSize());
    liveLatency = live->getLatencySamples();
    setLatencySamples (live->getLatencySamples());
}

bool DeepDiveProcessor::snapshotB()
{
    if (! live) return false;
    juce::String err;
    auto b = loader.create (description, currentRate, currentBlock, err);
    if (! b) return false;
    juce::MemoryBlock mb;
    live->getStateInformation (mb);
    b->setStateInformation (mb.getData(), (int) mb.getSize());
    bDut.reset();
    bInstance = std::move (b);
    bDut = std::make_unique<dd::PluginDut> (*bInstance);
    bName = description.name + " (snapshot " + juce::Time::getCurrentTime().formatted ("%H:%M:%S") + ")";
    bIsSnapshot = true;
    return true;
}

bool DeepDiveProcessor::loadB (const juce::String& fileOrId, juce::String& error)
{
    juce::PluginDescription d;
    auto b = loader.load (fileOrId, currentRate, currentBlock, error, &d);
    if (! b) return false;
    bDut.reset();
    bInstance = std::move (b);
    bDut = std::make_unique<dd::PluginDut> (*bInstance);
    bName = d.name;
    bIsSnapshot = false;
    return true;
}

bool DeepDiveProcessor::loadLoop (const juce::File& f, juce::String& error)
{
    juce::AudioFormatManager fm;
    fm.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (f));
    if (! reader) { error = "Can't read " + f.getFileName(); return false; }
    const int len = (int) juce::jmin<juce::int64> (reader->lengthInSamples, (juce::int64) (reader->sampleRate * 120));
    juce::AudioBuffer<float> raw ((int) juce::jlimit (1u, 2u, reader->numChannels), len);
    reader->read (&raw, 0, len, 0, true, raw.getNumChannels() > 1);

    // resample to the current rate
    juce::AudioBuffer<float> res = raw;
    if (std::abs (reader->sampleRate - currentRate) > 1.0)
    {
        const double ratio = reader->sampleRate / currentRate;
        const int outLen = (int) (len / ratio);
        res.setSize (raw.getNumChannels(), outLen);
        for (int c = 0; c < raw.getNumChannels(); ++c)
        {
            juce::LagrangeInterpolator li;
            li.process (ratio, raw.getReadPointer (c), res.getWritePointer (c), outLen);
        }
    }
    {
        const juce::SpinLock::ScopedLockType sl (loopLock);
        loop = std::move (res);
        loopPos = 0;
    }
    loopName = f.getFileName();
    return true;
}

//==================================================================================================================
void DeepDiveProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    juce::XmlElement xml ("DeepDive");
    xml.setAttribute ("plugin", pluginPath);
    xml.setAttribute ("source", source.load());
    xml.setAttribute ("generatorDb", generatorDb.load());
    xml.setAttribute ("sineHz", sineHz.load());
    if (live)
    {
        juce::MemoryBlock mb;
        live->getStateInformation (mb);
        xml.createNewChildElement ("PluginState")->addTextElement (mb.toBase64Encoding());
    }
    if (auto ui = uiState.createXml()) xml.addChildElement (ui.release());
    copyXmlToBinary (xml, dest);
}

void DeepDiveProcessor::setStateInformation (const void* data, int size)
{
    auto xml = getXmlFromBinary (data, size);
    if (! xml || ! xml->hasTagName ("DeepDive")) return;
    source = xml->getIntAttribute ("source", 0);
    generatorDb = (float) xml->getDoubleAttribute ("generatorDb", -18.0);
    sineHz = (float) xml->getDoubleAttribute ("sineHz", 1000.0);
    if (auto* ui = xml->getChildByName ("UI")) uiState = juce::ValueTree::fromXml (*ui);

    const auto path = xml->getStringAttribute ("plugin");
    juce::String state;
    if (auto* ps = xml->getChildByName ("PluginState")) state = ps->getAllSubText();
    if (path.isEmpty()) return;

    auto apply = [this, path, state]
    {
        juce::String err;
        if (loadPlugin (path, err) && state.isNotEmpty())
        {
            juce::MemoryBlock mb;
            if (mb.fromBase64Encoding (state) && live) live->setStateInformation (mb.getData(), (int) mb.getSize());
            syncProbe();
        }
    };
    if (juce::MessageManager::getInstance()->isThisTheMessageThread()) apply();
    else juce::MessageManager::callAsync (apply);
}

juce::AudioProcessorEditor* DeepDiveProcessor::createEditor() { return new DeepDiveEditor (*this); }

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new DeepDiveProcessor(); }
