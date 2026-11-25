#pragma once

#include "PluginProcessor.h"

struct SinglePageBrowser : juce::WebBrowserComponent
{
    using WebBrowserComponent::WebBrowserComponent;

    bool pageAboutToLoad (const juce::String& newURL) override
    {
        return newURL == getResourceProviderRoot();
    }
};

class ThreeBodySynthEditor : public juce::AudioProcessorEditor,
                             private juce::Timer
{
public:
    explicit ThreeBodySynthEditor (ThreeBodySynthProcessor&);
    ~ThreeBodySynthEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;

    std::optional<juce::WebBrowserComponent::Resource>
        getResource (const juce::String& url);

    static const char* getMimeForExtension (const juce::String& extension);
    juce::File getWebRootDirectory() const;

    ThreeBodySynthProcessor& processorRef;

    SinglePageBrowser webView {
        juce::WebBrowserComponent::Options{}
            .withBackend (juce::WebBrowserComponent::Options::Backend::webview2)
            .withWinWebView2Options (
                juce::WebBrowserComponent::Options::WinWebView2{}
                    .withUserDataFolder (
                        juce::File::getSpecialLocation (
                            juce::File::SpecialLocationType::tempDirectory)))
            .withNativeIntegrationEnabled()
            .withNativeFunction ("noteOn",
                [this] (const juce::Array<juce::var>& args, auto complete)
                {
                    if (args.size() >= 2)
                    {
                        const int ch = args.size() >= 3 ? ((int) (double) args[2]) & 0x0f : 0;
                        processorRef.pushRaw (0x90 | ch, (int) (double) args[0], (int) (double) args[1]);
                    }
                    complete ({});
                })
            .withNativeFunction ("noteOff",
                [this] (const juce::Array<juce::var>& args, auto complete)
                {
                    if (args.size() >= 1)
                    {
                        const int ch = args.size() >= 2 ? ((int) (double) args[1]) & 0x0f : 0;
                        processorRef.pushRaw (0x80 | ch, (int) (double) args[0], 0);
                    }
                    complete ({});
                })
            .withNativeFunction ("pitchBend",
                [this] (const juce::Array<juce::var>& args, auto complete)
                {
                    if (args.size() >= 1)
                    {
                        const int v = juce::jlimit (0, 16383, (int) (double) args[0]);
                        const int ch = args.size() >= 2 ? ((int) (double) args[1]) & 0x0f : 0;
                        processorRef.pushRaw (0xe0 | ch, v & 0x7f, (v >> 7) & 0x7f);
                    }
                    complete ({});
                })
            .withNativeFunction ("cc",
                [this] (const juce::Array<juce::var>& args, auto complete)
                {
                    if (args.size() >= 2)
                    {
                        const int ch = args.size() >= 3 ? ((int) (double) args[2]) & 0x0f : 0;
                        processorRef.pushRaw (0xb0 | ch, (int) (double) args[0], (int) (double) args[1]);
                    }
                    complete ({});
                })
            .withNativeFunction ("allNotesOff",
                [this] (const juce::Array<juce::var>&, auto complete)
                {
                    processorRef.panic();
                    complete ({});
                })
            .withNativeFunction ("saveState",
                [this] (const juce::Array<juce::var>& args, auto complete)
                {
                    if (! args.isEmpty() && args[0].isString())
                        processorRef.setUIState (args[0].toString());
                    complete ({});
                })
            .withNativeFunction ("requestState",
                [this] (const juce::Array<juce::var>&, auto complete)
                {
                    handleRequestState();
                    complete ({});
                })
            .withResourceProvider (
                [this] (const auto& url)
                {
                    return getResource (url);
                },
                juce::URL { "http://localhost:5173" }.getOrigin())
    };

    void handleRequestState();

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ThreeBodySynthEditor)
};
