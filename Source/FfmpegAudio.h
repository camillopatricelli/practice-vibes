#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

namespace pv
{

/** Linux only: decodes and encodes AAC / M4A files with the system's ffmpeg program (run as a separate process,
    found on the PATH; "sudo apt install ffmpeg"). JUCE has no AAC codec on Linux. ffmpeg's own AAC encoder and
    decoder are used (LGPL), never a non-free one. On other platforms isAvailable() is false and the functions fail.
*/
namespace FfmpegAudio
{
    /** True when an ffmpeg executable was found (looked up once). */
    bool isAvailable();

    /** True for extensions (".m4a", ".aac", ...) that should go through ffmpeg. */
    bool handlesExtension (const juce::String& extension);

    /** Decodes the whole file to stereo float (mono is copied to both channels, more channels are mixed down). */
    juce::Result decodeFile (const juce::File& file, juce::AudioBuffer<float>& stereo, double& sampleRate);

    /** Encodes mono or stereo audio as an AAC .m4a file. kbps: 96, 128, 160 or 192. */
    juce::Result writeAacFile (const juce::File& file, const juce::AudioBuffer<float>& audio, double sampleRate, int kbps);
}

} // namespace pv
