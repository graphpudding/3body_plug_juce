#pragma once

// CLAP-выход 3Body MIDI: те же ноты, но подтяжка — не pitch bend, а note expression
// «Tuning» в полутонах. У хоста нет диапазона бенда, который надо совпадать.
//
// На канале может держаться несколько нот (созвучие тела в режиме Channels, аккорд Space):
// каждая нота — свой note id, бенд канала → tuning всех нот этого канала.
// RPN/CC не переводим.

#include <JuceHeader.h>
#include <clap/events.h>

class ClapNoteTranslator
{
public:
    void reset()
    {
        for (auto& c : chans) c = {};
        nextId = 0;
    }

    // midi — то, что processBlock положил в буфер; offset — сдвиг блока у обёртки.
    void translate (const clap_output_events* out, const juce::MidiBuffer& midi, int offset, int bendRange)
    {
        for (const auto meta : midi)
        {
            const auto m = meta.getMessage();
            const int ch = m.getChannel() - 1;
            if (ch < 0 || ch > 15) continue;
            auto& c = chans[(size_t) ch];
            const auto time = (uint32_t) juce::jmax (0, meta.samplePosition + offset);

            if (m.isNoteOn())
            {
                const int key = m.getNoteNumber();
                if (c.id[key] >= 0) noteOff (out, c, ch, key, time);
                c.id[key] = nextId++;
                clap_event_note e {};
                header (e.header, sizeof (e), CLAP_EVENT_NOTE_ON, time);
                e.note_id = c.id[key]; e.port_index = 0; e.channel = (int16_t) ch; e.key = (int16_t) key;
                e.velocity = m.getVelocity() / 127.0;
                out->try_push (out, &e.header);
                tuning (out, c, ch, key, time); // бенд приходит до ноты — сразу выставить высоту
            }
            else if (m.isNoteOff())
            {
                const int key = m.getNoteNumber();
                if (c.id[key] >= 0) noteOff (out, c, ch, key, time);
            }
            else if (m.isPitchWheel())
            {
                c.semis = (m.getPitchWheelValue() - 8192) / 8192.0 * bendRange;
                for (int key = 0; key < 128; ++key)
                    if (c.id[key] >= 0) tuning (out, c, ch, key, time);
            }
        }
    }

private:
    struct Chan
    {
        Chan() { std::fill (std::begin (id), std::end (id), -1); }
        int32_t id[128];       // note id держащейся ноты, −1 — не держится
        double semis = 0;
    };

    static void header (clap_event_header& h, uint32_t size, uint16_t type, uint32_t time)
    {
        h.size = size; h.time = time; h.space_id = CLAP_CORE_EVENT_SPACE_ID; h.type = type; h.flags = 0;
    }

    static void tuning (const clap_output_events* out, const Chan& c, int ch, int key, uint32_t time)
    {
        clap_event_note_expression e {};
        header (e.header, sizeof (e), CLAP_EVENT_NOTE_EXPRESSION, time);
        e.expression_id = CLAP_NOTE_EXPRESSION_TUNING;
        e.note_id = c.id[key]; e.port_index = 0; e.channel = (int16_t) ch; e.key = (int16_t) key;
        e.value = c.semis;
        out->try_push (out, &e.header);
    }

    static void noteOff (const clap_output_events* out, Chan& c, int ch, int key, uint32_t time)
    {
        clap_event_note e {};
        header (e.header, sizeof (e), CLAP_EVENT_NOTE_OFF, time);
        e.note_id = c.id[key]; e.port_index = 0; e.channel = (int16_t) ch; e.key = (int16_t) key;
        e.velocity = 0;
        out->try_push (out, &e.header);
        c.id[key] = -1;
    }

    std::array<Chan, 16> chans {};
    int32_t nextId = 0;
};
