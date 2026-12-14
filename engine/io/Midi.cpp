// SPDX-License-Identifier: GPL-2.0-or-later
#include "Midi.h"

#include <cstdio>

namespace tubarig
{

std::string midiNoteName (int note)
{
    static const char* names[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    if (note < 0 || note > 127)
        return "?";
    return std::string (names[note % 12]) + std::to_string (note / 12 - 2);
}

std::string describeMidi (const MidiInEvent& e)
{
    char text[64];
    const int ch = (e.status & 0x0f) + 1;
    const int d1 = e.data1 & 0x7f, d2 = e.data2 & 0x7f;
    switch (e.status & 0xf0)
    {
        case 0x80: std::snprintf (text, sizeof (text), "ch%d Note Off %s", ch, midiNoteName (d1).c_str()); break;
        case 0x90:
            if (d2 == 0)
                std::snprintf (text, sizeof (text), "ch%d Note Off %s", ch, midiNoteName (d1).c_str());
            else
                std::snprintf (text, sizeof (text), "ch%d Note On %s vel %d", ch, midiNoteName (d1).c_str(), d2);
            break;
        case 0xa0: std::snprintf (text, sizeof (text), "ch%d Poly Press %s = %d", ch, midiNoteName (d1).c_str(), d2); break;
        case 0xb0: std::snprintf (text, sizeof (text), "ch%d CC %d = %d", ch, d1, d2); break;
        case 0xc0: std::snprintf (text, sizeof (text), "ch%d Program %d", ch, d1 + 1); break;
        case 0xd0: std::snprintf (text, sizeof (text), "ch%d Pressure %d", ch, d1); break;
        case 0xe0: std::snprintf (text, sizeof (text), "ch%d Bend %+d", ch, (d1 | (d2 << 7)) - 8192); break;
        default:
            switch (e.status)
            {
                case 0xfa: return "Start";
                case 0xfb: return "Continue";
                case 0xfc: return "Stop";
                case 0xf0: return "SysEx";
                default: std::snprintf (text, sizeof (text), "%02X %02X %02X", e.status, d1, d2); break;
            }
    }
    return text;
}

} // namespace tubarig
