#pragma once

#include "space/plugin/FactoryPreset.h"

#include <juce_audio_processors/juce_audio_processors.h>

namespace space::plugin
{

// Общая обвязка для всех синтов серии: шины, сохранение состояния,
// sample-accurate разбор MIDI.
//
// Sample-accurate: в одном аудиоблоке (скажем, 512 сэмплов) MIDI-события
// приходят с точным смещением внутри блока. Если обработать их все в начале
// блока, ноты будут "квантоваться" по размеру буфера (джиттер до ~10 мс).
// Поэтому блок режется на куски между событиями: отрендерили до события,
// применили событие, рендерим дальше.
class SynthProcessorBase : public juce::AudioProcessor
{
public:
    explicit SynthProcessorBase(juce::AudioProcessorValueTreeState::ParameterLayout layout);

    // --- juce::AudioProcessor ---
    void prepareToPlay(double sampleRate, int maximumExpectedSamplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) final;

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    // Пресеты отдаются хосту как "программы" — Bitwig показывает их списком.
    int getNumPrograms() override { return juce::jmax(1, static_cast<int>(presets.size())); }
    int getCurrentProgram() override { return currentPreset; }
    void setCurrentProgram(int index) override;
    const juce::String getProgramName(int index) override;
    void changeProgramName(int, const juce::String&) override {}

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    juce::AudioProcessorValueTreeState& getState() noexcept { return state; }

protected:
    // Вызывается вне аудиопотока: здесь можно аллоцировать.
    virtual void prepareEngine(double sampleRate, int maxBlockSize) = 0;

    // Всё ниже — в аудиопотоке: никаких аллокаций, локов, файлов, логов.
    virtual void beginBlock(int numSamples) = 0; // прочитать параметры
    virtual void renderSegment(juce::AudioBuffer<float>& buffer, int start, int numSamples) = 0;

    virtual void onNoteOn(int note, float velocity) = 0;
    virtual void onNoteOff(int note) = 0;
    virtual void onController(int /*cc*/, int /*value*/) {}
    virtual void onPitchBend(int /*value14bit*/) {}
    virtual void onChannelPressure(int /*value*/) {}
    virtual void onAllNotesOff() = 0;

    // Версии с номером MIDI-канала (1..16). По умолчанию канал игнорируется;
    // синты, которым он важен (Relax: каналы "тел"), переопределяют их.
    virtual void onNoteOnChannel(int /*channel*/, int note, float velocity) { onNoteOn(note, velocity); }
    virtual void onNoteOffChannel(int /*channel*/, int note) { onNoteOff(note); }
    virtual void onControllerChannel(int /*channel*/, int cc, int value) { onController(cc, value); }
    virtual void onPitchBendChannel(int /*channel*/, int value14bit) { onPitchBend(value14bit); }

    // Вызывается из конструктора наследника.
    void setFactoryPresets(std::vector<FactoryPreset> list) { presets = std::move(list); }

    juce::AudioProcessorValueTreeState state;

private:
    std::vector<FactoryPreset> presets;
    int currentPreset = 0;
    static constexpr const char* kPresetProperty = "factoryPreset";

    void handleMidi(const juce::uint8* data, int size);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SynthProcessorBase)
};

} // namespace space::plugin
