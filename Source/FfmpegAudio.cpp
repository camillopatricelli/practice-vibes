#include "FfmpegAudio.h"

#include <juce_audio_formats/juce_audio_formats.h>

namespace pv::FfmpegAudio
{

bool handlesExtension (const juce::String& extension)
{
    return isAvailable()
        && juce::StringArray { ".m4a", ".aac", ".mp4", ".m4b", ".3gp" }.contains (extension.toLowerCase());
}

#if JUCE_LINUX || JUCE_BSD

namespace
{
    /** The ffmpeg executable on the PATH (or in the usual places), or an empty File. */
    juce::File findFfmpeg()
    {
        juce::StringArray folders;
        folders.addTokens (juce::SystemStats::getEnvironmentVariable ("PATH", {}), ":", {});
        folders.addArray ({ "/usr/bin", "/usr/local/bin", "/bin", "/snap/bin" });
        folders.removeEmptyStrings();

        for (const auto& folder : folders)
        {
            const auto candidate = juce::File::createFileWithoutCheckingPath (folder).getChildFile ("ffmpeg");

            if (juce::File::isAbsolutePath (folder) && candidate.existsAsFile() && candidate.hasReadAccess())
                return candidate;
        }

        return {};
    }

    const juce::File& ffmpeg()
    {
        static const juce::File file = []
        {
            auto found = findFfmpeg();
            juce::Logger::writeToLog (found.existsAsFile() ? "AAC / M4A files: using " + found.getFullPathName()
                                                           : juce::String ("AAC / M4A files: ffmpeg not found (sudo apt install ffmpeg)"));
            return found;
        }();

        return file;
    }

    /** Runs ffmpeg with these arguments and waits for it. Its error output becomes the failure message. */
    juce::Result run (const juce::StringArray& arguments)
    {
        if (! isAvailable())
            return juce::Result::fail ("ffmpeg is not installed (sudo apt install ffmpeg)");

        juce::StringArray command { ffmpeg().getFullPathName(), "-nostdin", "-hide_banner", "-loglevel", "error", "-y" };
        command.addArray (arguments);

        juce::ChildProcess process;

        if (! process.start (command, juce::ChildProcess::wantStdErr))
            return juce::Result::fail ("can't start ffmpeg");

        const auto output = process.readAllProcessOutput().trim();   // returns once ffmpeg has finished
        process.waitForProcessToFinish (10000);
        const auto exitCode = process.getExitCode();

        if (exitCode != 0)
            return juce::Result::fail ("ffmpeg failed (" + juce::String ((int) exitCode) + ")"
                                       + (output.isNotEmpty() ? ": " + output.fromLastOccurrenceOf ("\n", false, false) : juce::String()));

        return juce::Result::ok();
    }

    juce::File temporaryWav()
    {
        return juce::File::getSpecialLocation (juce::File::tempDirectory)
                   .getNonexistentChildFile ("practice-vibes-ffmpeg", ".wav", false);
    }
}

bool isAvailable()     { return ffmpeg().existsAsFile(); }

juce::Result decodeFile (const juce::File& file, juce::AudioBuffer<float>& stereo, double& sampleRate)
{
    const auto wavFile = temporaryWav();
    const juce::ScopeGuard removeWav { [&] { wavFile.deleteFile(); } };

    // 32-bit float WAV, two channels: no loss, and JUCE reads it directly.
    if (auto r = run ({ "-i", file.getFullPathName(), "-vn", "-ac", "2", "-c:a", "pcm_f32le", "-f", "wav", wavFile.getFullPathName() });
        r.failed())
        return r;

    juce::WavAudioFormat wav;
    std::unique_ptr<juce::AudioFormatReader> reader (wav.createReaderFor (wavFile.createInputStream().release(), true));

    if (reader == nullptr || reader->lengthInSamples <= 0 || reader->sampleRate <= 0)
        return juce::Result::fail ("ffmpeg's output can't be read");

    if (reader->lengthInSamples > std::numeric_limits<int>::max())
        return juce::Result::fail ("the file is too long");

    stereo.setSize (2, (int) reader->lengthInSamples);
    reader->read (&stereo, 0, stereo.getNumSamples(), 0, true, true);

    if (reader->numChannels == 1)
        stereo.copyFrom (1, 0, stereo, 0, 0, stereo.getNumSamples());

    sampleRate = reader->sampleRate;
    return juce::Result::ok();
}

juce::Result writeAacFile (const juce::File& file, const juce::AudioBuffer<float>& audio, double sampleRate, int kbps)
{
    const auto channels = juce::jlimit (1, 2, audio.getNumChannels());
    const auto wavFile = temporaryWav();
    const juce::ScopeGuard removeWav { [&] { wavFile.deleteFile(); } };

    {
        std::unique_ptr<juce::OutputStream> stream (wavFile.createOutputStream());

        if (stream == nullptr)
            return juce::Result::fail ("can't write a temporary file");

        juce::WavAudioFormat wav;
        auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions{}.withSampleRate (sampleRate)
                                                                                    .withNumChannels (channels)
                                                                                    .withBitsPerSample (32));

        if (writer == nullptr || ! writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples()))
            return juce::Result::fail ("can't write a temporary file");
    }

    file.deleteFile();

    // ffmpeg's own AAC encoder (LGPL). "faststart" puts the index first, like the Windows and Apple encoders.
    auto r = run ({ "-i", wavFile.getFullPathName(), "-c:a", "aac", "-b:a", juce::String (kbps) + "k",
                    "-movflags", "+faststart", "-f", "mp4", file.getFullPathName() });

    if (r.failed())
        file.deleteFile();

    return r;
}

#else

bool isAvailable()     { return false; }

juce::Result decodeFile (const juce::File&, juce::AudioBuffer<float>&, double&)
{
    return juce::Result::fail ("not supported on this platform");
}

juce::Result writeAacFile (const juce::File&, const juce::AudioBuffer<float>&, double, int)
{
    return juce::Result::fail ("not supported on this platform");
}

#endif

} // namespace pv::FfmpegAudio
