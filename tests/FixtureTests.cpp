// SPDX-License-Identifier: GPL-2.0-or-later
#include <yup_audio_formats/yup_audio_formats.h>

#include <gtest/gtest.h>

// The tuba fixtures (PLAN.md §7) are 48 kHz WAVs of at most 20 s.
TEST (Fixtures, TubaClipsAreShort48kWavs)
{
    const yup::File dir (TUBARIG_FIXTURES_DIR);
    const auto files = dir.findChildFiles (yup::File::findFiles, false, "*.wav");
    ASSERT_GE (files.size(), 2);

    yup::WaveAudioFormat wav;
    for (const auto& file : files)
    {
        SCOPED_TRACE (file.getFileName().toStdString());
        auto reader = wav.createReaderFor (file.createInputStream().release());
        ASSERT_NE (reader, nullptr);
        EXPECT_EQ (reader->sampleRate, 48000.0);
        EXPECT_GT (reader->lengthInSamples, 0);
        EXPECT_LE (reader->lengthInSamples, 20 * 48000);
    }
}
