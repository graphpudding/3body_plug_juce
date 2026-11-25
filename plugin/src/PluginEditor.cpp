#include "PluginEditor.h"

ThreeBodySynthEditor::ThreeBodySynthEditor (ThreeBodySynthProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p)
{
    addAndMakeVisible (webView);
    setResizable (true, true);
    setResizeLimits (600, 450, 2560, 1600);
    setSize (1000, 720);

    // Load the built web UI via the resource provider (or dev server origin).
    webView.goToURL (webView.getResourceProviderRoot());

    // Push transport state to JS at ~20 Hz.
    startTimerHz (20);
}

ThreeBodySynthEditor::~ThreeBodySynthEditor()
{
    stopTimer();
}

void ThreeBodySynthEditor::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colours::black);
}

void ThreeBodySynthEditor::resized()
{
    webView.setBounds (getLocalBounds());
}

void ThreeBodySynthEditor::timerCallback()
{
    juce::DynamicObject::Ptr obj = new juce::DynamicObject();
    obj->setProperty ("bpm", processorRef.hostBpm.load (std::memory_order_relaxed));
    obj->setProperty ("isPlaying", processorRef.hostIsPlaying.load (std::memory_order_relaxed));
    obj->setProperty ("ppqPosition", processorRef.hostPpqPosition.load (std::memory_order_relaxed));

    webView.emitEventIfBrowserIsVisible ("transportUpdate", juce::var (obj.get()));
}

void ThreeBodySynthEditor::handleRequestState()
{
    juce::DynamicObject::Ptr obj = new juce::DynamicObject();
    obj->setProperty ("json", processorRef.getUIState());
    webView.emitEventIfBrowserIsVisible ("stateRestore", juce::var (obj.get()));
}

juce::File ThreeBodySynthEditor::getWebRootDirectory() const
{
    auto pluginFile = juce::File::getSpecialLocation (
        juce::File::SpecialLocationType::currentApplicationFile);

    // <binary>/../../web  → Contents/web/
    auto webDir = pluginFile.getParentDirectory()
                      .getParentDirectory()
                      .getChildFile ("web");
    if (webDir.isDirectory())
        return webDir;

    // <bundle>/Contents/web/ (pluginFile is the .vst3 itself)
    webDir = pluginFile.getChildFile ("Contents").getChildFile ("web");
    if (webDir.isDirectory())
        return webDir;

    // sibling <parent>/web/
    webDir = pluginFile.getParentDirectory().getChildFile ("web");
    if (webDir.isDirectory())
        return webDir;

    // three levels up (build-dir layout)
    webDir = pluginFile.getParentDirectory()
                 .getParentDirectory()
                 .getParentDirectory()
                 .getChildFile ("web");
    if (webDir.isDirectory())
        return webDir;

    // fallback: source tree (development only)
    return juce::File (__FILE__)
        .getParentDirectory()   // src/
        .getParentDirectory()   // plugin/
        .getChildFile ("web");
}

std::optional<juce::WebBrowserComponent::Resource>
ThreeBodySynthEditor::getResource (const juce::String& url)
{
    auto urlToRetrieve = url == "/" ? juce::String { "index.html" }
                                    : url.fromFirstOccurrenceOf ("/", false, false);

    auto webRoot = getWebRootDirectory();
    auto file = webRoot.getChildFile (urlToRetrieve);

    if (file.existsAsFile())
    {
        juce::MemoryBlock data;
        file.loadFileAsData (data);

        auto ext = file.getFileExtension().trimCharactersAtStart (".");
        auto mime = juce::String (getMimeForExtension (ext));

        std::vector<std::byte> bytes (data.getSize());
        std::memcpy (bytes.data(), data.getData(), data.getSize());

        return juce::WebBrowserComponent::Resource { std::move (bytes), mime };
    }

    // SPA fallback: extension-less paths → index.html
    if (! urlToRetrieve.contains ("."))
    {
        auto indexFile = webRoot.getChildFile ("index.html");
        if (indexFile.existsAsFile())
        {
            juce::MemoryBlock data;
            indexFile.loadFileAsData (data);

            std::vector<std::byte> bytes (data.getSize());
            std::memcpy (bytes.data(), data.getData(), data.getSize());

            return juce::WebBrowserComponent::Resource { std::move (bytes),
                                                         juce::String { "text/html" } };
        }
    }

    return std::nullopt;
}

const char* ThreeBodySynthEditor::getMimeForExtension (const juce::String& extension)
{
    static const std::unordered_map<juce::String, const char*> mimeMap =
    {
        { "html",  "text/html"                },
        { "htm",   "text/html"                },
        { "js",    "text/javascript"          },
        { "mjs",   "text/javascript"          },
        { "css",   "text/css"                 },
        { "json",  "application/json"         },
        { "png",   "image/png"                },
        { "jpg",   "image/jpeg"               },
        { "jpeg",  "image/jpeg"               },
        { "gif",   "image/gif"                },
        { "svg",   "image/svg+xml"            },
        { "ico",   "image/vnd.microsoft.icon" },
        { "woff",  "font/woff"                },
        { "woff2", "font/woff2"               },
        { "ttf",   "font/ttf"                 },
        { "map",   "application/json"         },
        { "wasm",  "application/wasm"         },
        { "txt",   "text/plain"               }
    };

    if (auto it = mimeMap.find (extension.toLowerCase()); it != mimeMap.end())
        return it->second;

    return "application/octet-stream";
}
