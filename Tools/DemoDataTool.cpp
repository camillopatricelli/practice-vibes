// Developer tool: writes a set of made-up shared topics (.pvtopic) and student groups to try the sharing features.
// Usage: DemoDataTool <output folder> [--library <library folder>]
//   <output folder>  gets one sub-folder per kind of topic, a README.txt, groups.xml and files to locate.
//   --library        also merges the demo groups (and their sends) into <library>/.students/groups.xml.
// Ids are fixed (derived from names), so running it again makes files that update the same topics on import.

#include "../Source/Library.h"
#include "../Source/StudentGroups.h"
#include "../Source/Take.h"
#include "../Source/TopicShare.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_events/juce_events.h>

#include <iostream>
#include <list>

using namespace pv;

namespace
{
    juce::String u8 (const char* utf8)     { return juce::String (juce::CharPointer_UTF8 (utf8)); }

    /** The same id every run. */
    juce::String fixedId (const juce::String& key)
    {
        const auto text = "practice-vibes-demo:" + key;
        const juce::uint64 halves[2] { (juce::uint64) text.hashCode64(), (juce::uint64) (text + "#2").hashCode64() };
        return juce::Uuid (reinterpret_cast<const juce::uint8*> (halves)).toDashedString();
    }

    const juce::Time now = juce::Time::getCurrentTime();
    juce::Time daysAgo (double days)        { return now - juce::RelativeTime::days (days); }
    juce::Time daysAhead (double days)      { return now + juce::RelativeTime::days (days); }

    //==============================================================================
    // Audio: a few bars of plucked chords over a click, so loops and markers have something to sit on.

    double midiToHz (int note)    { return 440.0 * std::pow (2.0, (note - 69) / 12.0); }

    bool writeBacking (const juce::File& file, double bpm, const std::vector<std::vector<int>>& chords, int bars,
                       double humanise = 0.0, juce::int64 seed = 1)
    {
        constexpr double rate = 22050.0;
        const auto beat = 60.0 / bpm;
        const auto length = (int) (bars * 4 * beat * rate) + (int) rate;
        juce::AudioBuffer<float> audio (1, length);
        audio.clear();
        juce::Random random (seed);
        auto* out = audio.getWritePointer (0);

        auto pluck = [&] (double startSeconds, double hz, float gain, double decay)
        {
            const auto start = juce::jmax (0, (int) (startSeconds * rate));

            for (int i = 0; start + i < length && i < (int) (rate * 2.5); ++i)
            {
                const auto t = i / rate;
                const auto env = std::exp (-t * decay) * juce::jmin (1.0, t * 400.0);
                const auto phase = juce::MathConstants<double>::twoPi * hz * t;
                out[start + i] += gain * (float) (env * (std::sin (phase) + 0.4 * std::sin (2.0 * phase) + 0.15 * std::sin (3.0 * phase)));
            }
        };

        for (int bar = 0; bar < bars; ++bar)
        {
            const auto& chord = chords[(size_t) bar % chords.size()];

            for (int b = 0; b < 4; ++b)
            {
                const auto t = (bar * 4 + b) * beat;
                const auto jitter = humanise * (random.nextDouble() - 0.5);
                pluck (t, b == 0 ? 1760.0 : 1320.0, 0.08f, 60.0);                   // click

                if (b == 0 || b == 2)                                                // strum on 1 and 3
                    for (size_t n = 0; n < chord.size(); ++n)
                        pluck (t + jitter + 0.012 * (double) n, midiToHz (chord[n]), 0.12f, 2.5);
            }
        }

        audio.applyGain (0.8f / juce::jmax (0.01f, audio.getMagnitude (0, length)));
        file.deleteFile();
        std::unique_ptr<juce::OutputStream> stream (file.createOutputStream());

        if (stream == nullptr)
            return false;

        juce::WavAudioFormat wav;
        auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions{}.withSampleRate (rate)
                                                                                      .withNumChannels (1)
                                                                                      .withBitsPerSample (16));
        return writer != nullptr && writer->writeFromAudioSampleBuffer (audio, 0, length);
    }

    // A few progressions (MIDI notes per bar).
    const std::vector<std::vector<int>> bluesA  { {45, 52, 57, 61}, {45, 52, 57, 61}, {50, 57, 62, 66}, {45, 52, 57, 61},
                                                  {50, 57, 62, 66}, {50, 57, 62, 66}, {45, 52, 57, 61}, {45, 52, 57, 61},
                                                  {52, 59, 64, 68}, {50, 57, 62, 66}, {45, 52, 57, 61}, {52, 59, 64, 68} };
    const std::vector<std::vector<int>> popG    { {43, 47, 50, 55}, {40, 47, 52, 55}, {48, 52, 55, 60}, {50, 54, 57, 62} };
    const std::vector<std::vector<int>> minorAm { {45, 52, 57, 60}, {41, 48, 53, 57}, {48, 52, 55, 60}, {43, 50, 55, 59} };
    const std::vector<std::vector<int>> jazzG   { {45, 52, 55, 60}, {50, 54, 57, 60}, {43, 47, 50, 54}, {48, 52, 55, 59},
                                                  {42, 48, 52, 57}, {47, 51, 54, 57}, {40, 47, 52, 55}, {40, 47, 52, 55} };
    const std::vector<std::vector<int>> greensl { {45, 52, 57, 60}, {43, 50, 55, 59}, {41, 48, 53, 57}, {40, 47, 52, 56} };

    //==============================================================================
    // Building topics in a scratch library, then exporting them.

    struct DemoTopic
    {
        Topic topic;
        juce::StringArray included;     // file names that go into the .pvtopic (the rest are left out)
        juce::String from;              // "Your name" of the sender
        PracticeSummary summary;        // students only
        juce::String sendAsId;          // group sends
    };

    class Builder
    {
    public:
        explicit Builder (const juce::File& scratchRoot) : root (scratchRoot)   { root.createDirectory(); }

        DemoTopic& start (const juce::String& key, const juce::String& title, const juce::String& tags, double createdDaysAgo)
        {
            auto& d = topics.emplace_back();
            d.topic.id = fixedId (key);
            d.topic.title = title;
            d.topic.tags = parseTags (tags);
            d.topic.created = daysAgo (createdDaysAgo);
            d.topic.folder = root.getChildFile (juce::String (topics.size()) + " " + key);
            d.topic.folder.deleteRecursively();
            d.topic.folder.createDirectory();
            return d;
        }

        static void link (DemoTopic& d, const juce::String& title, const juce::String& url, const juce::String& notes = {})
        {
            Resource r;
            r.id = fixedId (d.topic.id + url);
            r.title = title;
            r.url = url;
            r.description = notes;
            r.added = d.topic.created;
            d.topic.resources.push_back (r);
        }

        static Resource& addFileResource (DemoTopic& d, const juce::String& fileName, const juce::String& title,
                                          const juce::String& notes, bool include)
        {
            Resource r;
            r.id = r.fileName = fileName;
            r.title = title;
            r.description = notes;
            r.added = d.topic.created;
            d.topic.resources.push_back (r);

            if (include)
                d.included.add (fileName);

            return d.topic.resources.back();
        }

        static void text (DemoTopic& d, const juce::String& fileName, const juce::String& title, const juce::String& content)
        {
            d.topic.folder.getChildFile (fileName).replaceWithText (content, false, false, "\r\n");
            addFileResource (d, fileName, title, {}, true);
        }

        static void song (DemoTopic& d, const juce::String& fileName, const juce::String& title, const juce::String& notes,
                          double bpm, const std::vector<std::vector<int>>& chords, int bars, bool include = true)
        {
            writeBacking (d.topic.folder.getChildFile (fileName), bpm, chords, bars);
            addFileResource (d, fileName, title, notes, include);
        }

        /** A recorded take on one of the topic's songs (the take has its details in ".takes"). */
        static void take (DemoTopic& d, const juce::String& what, const juce::String& songFile, double bpm,
                          const std::vector<std::vector<int>>& chords, int bars, double recordedDaysAgo, juce::int64 seed)
        {
            const auto when = daysAgo (recordedDaysAgo);
            const auto fileName = TakeInfo::makeFileName (when, what) + ".wav";
            const auto file = d.topic.folder.getChildFile (fileName);
            writeBacking (file, bpm, chords, bars, 0.06, seed);

            TakeInfo info;
            info.recorded = when;
            info.lengthSeconds = bars * 4 * 60.0 / bpm;
            info.topicId = d.topic.id;
            info.songPath = songFile;
            info.songName = juce::File::createFileWithoutCheckingPath (songFile).getFileNameWithoutExtension();
            info.save (file);

            auto& r = addFileResource (d, fileName, fileName.upToLastOccurrenceOf (".", false, false), {}, true);
            r.added = when;
        }

        static void mark (DemoTopic& d, const juce::String& fileName, double start, double end, const juce::String& text,
                          double speed = 0.0, double semitones = 0.0)
        {
            SongMark m;
            m.id = fixedId (d.topic.id + fileName + juce::String (start) + text);
            m.fileName = fileName;
            m.start = start;
            m.end = end;
            m.speed = speed;
            m.semitones = semitones;
            m.text = text;
            m.added = d.topic.created;
            d.topic.marks.push_back (m);
        }

        static void assign (DemoTopic& d, const juce::String& goal, double bpm, int minutes, double lessonInDays)
        {
            d.topic.assignment.goal = goal;
            d.topic.assignment.targetBpm = bpm;
            d.topic.assignment.minutesPerDay = minutes;
            d.topic.assignment.nextLesson = lessonInDays > 0 ? daysAhead (lessonInDays) : juce::Time();
        }

        static PracticeSummary summary (std::vector<double> weeklyMinutes, int sessions, double bpm0, double bpm1,
                                        double speed0, double speed1, int streak)
        {
            PracticeSummary s;
            s.made = daysAgo (0.2);
            s.sessions = sessions;
            s.firstBpm = bpm0;  s.lastBpm = bpm1;
            s.firstSpeed = speed0;  s.lastSpeed = speed1;
            s.streakDays = streak;

            for (auto m : weeklyMinutes)
            {
                s.weeklySeconds.push_back (m * 60.0);
                s.totalSeconds += m * 60.0;
            }

            return s;
        }

        /** Exports every topic started so far into `folder` and forgets them. */
        bool exportAll (const juce::File& folder)
        {
            folder.createDirectory();
            auto ok = true;

            for (auto& d : topics)
            {
                Library::topicToXml (d.topic)->writeTo (d.topic.folder.getChildFile (Library::topicFileName));
                Topic loaded;                      // as the app sees it (takes recognised from ".takes")
                Library::loadTopic (d.topic.folder, loaded);

                TopicShare::ExportOptions options;
                options.includedFiles = d.included;
                options.senderName = d.from;
                options.summary = d.summary;
                options.sendAsId = d.sendAsId;

                auto name = d.topic.title;

                if (d.from.isNotEmpty())
                    name << " - from " << d.from;

                const auto target = folder.getChildFile (juce::File::createLegalFileName (name) + TopicShare::extension);
                const auto result = TopicShare::write (loaded, options, target);

                std::cout << (result.wasOk() ? "  wrote " : "  FAILED ") << target.getFileName()
                          << (result.wasOk() ? "" : (": " + result.getErrorMessage()).toStdString()) << std::endl;
                ok = ok && result.wasOk();
            }

            topics.clear();
            return ok;
        }

        juce::File root;
        std::list<DemoTopic> topics;
    };

    //==============================================================================
    // The cast (made-up first names, nothing else about them).

    const juce::String teacherName = "Laura (guitar teacher)";
    const juce::String bandmateName = "Jamie (bandmate)";

    struct DemoGroup { const char* key; const char* name; juce::StringArray members; };

    const std::vector<DemoGroup> demoGroups {
        { "group-quartet",   "Tuesday Quartet",      { "Anna", "Marco", "Luca", "Giulia" } },
        { "group-beginners", "Saturday Beginners",   { "Sofia", "Tommaso", "Elena" } },
        { "group-jazz",      "Jazz Combo",           { "Davide", "Chiara", "Pietro", "Marco" } },
        { "group-rock",      "Rock Band Workshop",   { "Luca", "Tommaso", "Pietro" } },
        { "group-duo",       "Fingerstyle Duo",      { "Elena", "Chiara" } },
    };

    //==============================================================================

    void personalTopics (Builder& b, const juce::File& out)
    {
        std::cout << "1 - personal topics" << std::endl;

        {
            auto& d = b.start ("personal-blues", "Blues shuffle in A", "blues, rhythm", 40);
            d.topic.description = "12-bar shuffle in A. Keep the right hand loose, accent the backbeat.\nGoal: play along at 100 bpm without stopping.";
            Builder::song (d, "Shuffle in A backing.wav", "Shuffle in A backing", "My own backing track, 12 bars.", 96, bluesA, 12);
            Builder::mark (d, "Shuffle in A backing.wav", 10.0, 20.0, "IV chord bars 5-8: switch to the D shape early", 0.85);
            Builder::mark (d, "Shuffle in A backing.wav", 22.5, 0.0, "turnaround starts here");
            Builder::link (d, "Shuffle rhythm lesson", "https://www.youtube.com/watch?v=dQw4w9WgXcQ&t=45", "Watch from 0:45");
        }
        {
            auto& d = b.start ("personal-warmup", "Daily warm-up: chromatic and spider", "technique, warm-up", 60);
            d.topic.description = "Five minutes before anything else.\n1-2-3-4 on every string, then the spider walk. Alternate picking, metronome on.";
            Builder::text (d, "Warm-up routine.txt", "Warm-up routine",
                           "1. Chromatic 1-2-3-4, frets 1-4, all strings up and down (60 -> 100 bpm)\n"
                           "2. Spider walk: 1-3 / 2-4 across strings\n"
                           "3. Legato: hammer-ons 5-7-8 on each string\n"
                           "4. Stretch: 1-5 on the G string, slowly\n");
        }
        {
            auto& d = b.start ("personal-ear", "Ear training: intervals", "ear training, theory", 25);
            d.topic.noGuitar = true;
            d.topic.description = "Ten minutes a day, no guitar (the practice clock runs on time, not on input).\nThirds and sixths first, then fourths and fifths.";
            Builder::link (d, "Interval trainer", "https://www.musictheory.net/exercises/ear-interval");
            Builder::link (d, "Reference songs for intervals", "https://en.wikipedia.org/wiki/Interval_(music)");
        }
        {
            auto& d = b.start ("personal-pentatonic", "Minor pentatonic: the five boxes", "scales, improvisation", 15);
            d.topic.description = "A minor pentatonic in all five positions, then connect them along the neck.";
            Builder::song (d, "Am vamp 90 bpm.wav", "Am vamp 90 bpm", "Am - F - C - G, loop it.", 90, minorAm, 8);
            Builder::mark (d, "Am vamp 90 bpm.wav", 0.0, 10.6, "Whole vamp: improvise in box 1, then box 2", 1.0);
            Builder::mark (d, "Am vamp 90 bpm.wav", 0.0, 10.6, "Same vamp a tone up (B minor)", 1.0, 2.0);
        }
        {
            auto& d = b.start ("personal-arpeggi", u8 ("Arpeggi \xe2\x80\x93 \xc3\x89tude n. 1"), u8 ("fingerstyle, classical, \xc3\xa9tude"), 8);
            d.topic.description = u8 ("p-i-m-a arpeggios on open chords. Title with accents and a dash to check UTF-8 (\xc3\xa0 \xc3\xa8 \xc3\xb2 \xc3\xbc).");
            Builder::song (d, "Etude 1 slow.wav", "Etude 1 slow", {}, 70, popG, 8);
            Builder::mark (d, "Etude 1 slow.wav", 6.9, 13.7, "Bars 3-4: the C chord change", 0.75);
        }

        b.exportAll (out);
    }

    /** The teacher's own lesson topics (imported as a teacher: a ready-made teaching library). The student returns
        below come back with the same ids. */
    void teacherLibrary (Builder& b, const juce::File& out)
    {
        std::cout << "2 - teacher's lesson topics" << std::endl;

        {
            auto& d = b.start ("lesson-strumming", "Lesson: strumming patterns", "lesson, rhythm, beginner", 30);
            d.topic.description = "Down-down-up-up-down-up over G - Em - C - D.\nCount out loud, keep the arm moving on the missed strokes.";
            Builder::song (d, "G Em C D 80 bpm.wav", "G Em C D 80 bpm", "Play along: 4 bars, loops nicely.", 80, popG, 8);
            Builder::mark (d, "G Em C D 80 bpm.wav", 0.0, 12.0, "Start here at 80 %", 0.8);
            Builder::mark (d, "G Em C D 80 bpm.wav", 9.0, 0.0, "the D chord: lift the third finger early");
            Builder::assign (d, "Pattern 1 clean over the whole loop, then pattern 2", 90, 15, 0);
        }
        {
            auto& d = b.start ("lesson-blues", "Lesson: 12-bar blues and the turnaround", "lesson, blues", 28);
            d.topic.description = "The 12-bar form in A, then the classic turnaround in bars 11-12.\nThe backing is the student's own copy (left out of the file): it reconnects by name and size.";
            Builder::song (d, "Shuffle in A backing.wav", "Shuffle in A backing", "Left out: imports find the copy from 'Blues shuffle in A'.", 96, bluesA, 12, false);
            Builder::text (d, "Turnaround tab.txt", "Turnaround tab",
                           "e|----------------|---------------|\n"
                           "B|----------------|---------------|\n"
                           "G|-------5---4----|-3-2-----------|\n"
                           "D|-----7---6---5--|-------2-------|\n"
                           "A|-0--------------|-----------0---|\n"
                           "E|----------------|---------------|\n");
            Builder::mark (d, "Shuffle in A backing.wav", 27.5, 30.0, "Turnaround (bars 11-12)", 0.7);
            Builder::assign (d, "Know the form by heart; turnaround at 80 bpm", 80, 20, 0);
        }
        {
            auto& d = b.start ("lesson-chordmelody", "Lesson: chord melody on a jazz standard", "lesson, jazz, advanced", 21);
            d.topic.description = "Melody on top, shell voicings underneath. The recording is a commercial track: it stays out of the file, the student points to their own copy once.";
            Builder::song (d, "Practice song - Medium Swing.wav", "Practice song - Medium Swing", "Left out of the file: locate it from 'files to locate'.", 120, jazzG, 8, false);
            Builder::song (d, "Changes only 100 bpm.wav", "Changes only 100 bpm", "ii-V-I backing, no melody.", 100, jazzG, 8);
            Builder::mark (d, "Changes only 100 bpm.wav", 0.0, 9.6, "A section, first 4 bars", 0.8);
            Builder::link (d, "Shell voicings explained", "https://en.wikipedia.org/wiki/Shell_voicing");
            Builder::assign (d, "First A section with shells, melody on the top string", 100, 25, 0);
        }
        {
            auto& d = b.start ("lesson-fingerpicking", "Lesson: Travis picking", "lesson, fingerstyle", 14);
            d.topic.description = "Alternating thumb on the bass strings, fingers on the off-beats. Start with C and G.";
            Builder::song (d, "Travis picking C-G 70 bpm.wav", "Travis picking C-G 70 bpm", {}, 70, popG, 8);
            Builder::text (d, "Picking pattern.txt", "Picking pattern", "Thumb: 5-4-5-4 (C), 6-4-6-4 (G)\nIndex on the 'and' of 2, middle on the 'and' of 4.\n");
            Builder::mark (d, "Travis picking C-G 70 bpm.wav", 0.0, 6.9, "Thumb only first", 0.7);
            Builder::assign (d, "Thumb steady for 2 minutes; then add the index", 70, 10, 0);
        }
        {
            auto& d = b.start ("lesson-theory", "Lesson: reading rhythms", "lesson, theory, reading", 10);
            d.topic.noGuitar = true;
            d.topic.description = "Quarter notes, eighths, rests. Clap and count before playing.";
            Builder::text (d, "Rhythm sheet 1.txt", "Rhythm sheet 1", "1  2  3  4  | 1 & 2 & 3  4  | 1  2 & 3 & 4  | (rest) 2  3  4\n");
            Builder::link (d, "Rhythm reading exercises", "https://www.musictheory.net/exercises/rhythm");
            Builder::assign (d, "Clap sheet 1 with the metronome", 70, 10, 0);
        }

        b.exportAll (out);
    }

    /** Lessons a student receives from their teacher (imported as a student). Other ids than the teacher library,
        so both can sit in one library. */
    void fromTeacher (Builder& b, const juce::File& out, bool updated)
    {
        std::cout << (updated ? "3b - updated lessons from the teacher" : "3 - lessons from the teacher") << std::endl;
        {
            auto& d = b.start ("student-lesson-1", "Week 1: open chords and changes", "lesson, beginner", 20);
            d.from = teacherName;
            d.topic.description = "Change between G, C and D without stopping the strum. One-minute changes: count how many you make.";
            Builder::song (d, "G C D practice loop.wav", "G C D practice loop", "Play along at 80 % first.", 80, popG, 8);
            Builder::mark (d, "G C D practice loop.wav", 0.0, 12.0, "Whole loop at 80 %", 0.8);
            Builder::mark (d, "G C D practice loop.wav", 3.0, 0.0, "C to G: keep the third finger down");

            if (updated)
            {
                Builder::mark (d, "G C D practice loop.wav", 6.0, 12.0, "New: second half, full speed", 1.0);
                Builder::assign (d, "Full speed now; 40 changes a minute", 90, 15, 6);
            }
            else
            {
                Builder::assign (d, "30 changes a minute, G-C and C-D", 80, 15, 3);
            }
        }
        {
            auto& d = b.start ("student-lesson-2", "Week 2: barre chord F", "lesson, beginner, barre", 13);
            d.from = teacherName;
            d.topic.description = "The F barre: thumb behind the neck, roll the first finger slightly. It takes weeks, that's normal.";
            Builder::text (d, "Barre chord tips.txt", "Barre chord tips", "- Press near the fret\n- Check each string one by one\n- Rest after 2 minutes\n");
            Builder::link (d, "Barre chords without pain", "https://www.youtube.com/watch?v=dQw4w9WgXcQ");
            Builder::assign (d, updated ? "F to C, 20 changes a minute" : "Hold F for 10 seconds, all strings ringing", 0, 10, updated ? 7 : 4);
        }
        {
            auto& d = b.start ("student-lesson-3", "Song: practice song with a left-out recording", "lesson, song", 9);
            d.from = teacherName;
            d.topic.description = "The recording isn't in the file (a commercial song): point to your own copy once, from 'files to locate'.";
            Builder::song (d, "Practice song - Medium Swing.wav", "Practice song - Medium Swing", {}, 120, jazzG, 8, false);
            Builder::mark (d, "Practice song - Medium Swing.wav", 0.0, 8.0, "Intro, learn this first", 0.75);
            Builder::assign (d, "Intro and first verse", 0, 20, 3);
        }
        {
            auto& d = b.start ("student-lesson-4", "Exercise: alternate picking", "lesson, technique", 6);
            d.from = teacherName;
            d.topic.description = "Strict down-up. Start at 60 bpm, add 4 bpm when it's clean three times in a row.";
            Builder::song (d, "Picking drill 60 bpm.wav", "Picking drill 60 bpm", {}, 60, minorAm, 4);
            Builder::assign (d, "Clean at 80 bpm", updated ? 88 : 80, 10, updated ? 6 : 3);
        }
        {
            auto& d = b.start ("student-lesson-5", "Ear training homework", "lesson, ear training", 3);
            d.from = teacherName;
            d.topic.noGuitar = true;
            d.topic.description = "Sing the root, then find it on the guitar. Ten songs from the list.";
            Builder::link (d, "Interval trainer", "https://www.musictheory.net/exercises/ear-interval");
            Builder::assign (d, "Major vs minor thirds: 9 out of 10", 0, 10, updated ? 7 : 3);
        }

        b.exportAll (out);
    }

    /** Students sending the teacher's lessons back (imported as a teacher): same ids as the teacher library, so the
        import updates those topics, with takes, new marks and a practice summary. */
    void fromStudents (Builder& b, const juce::File& out)
    {
        std::cout << "4 - topics sent back by students" << std::endl;

        {
            auto& d = b.start ("lesson-strumming", "Lesson: strumming patterns", "lesson, rhythm, beginner", 30);
            d.from = "Sofia";
            d.topic.description = "Down-down-up-up-down-up over G - Em - C - D.\nCount out loud, keep the arm moving on the missed strokes.";
            Builder::song (d, "G Em C D 80 bpm.wav", "G Em C D 80 bpm", "Play along: 4 bars, loops nicely.", 80, popG, 8, false);
            Builder::take (d, "G Em C D 80 bpm", "G Em C D 80 bpm.wav", 80, popG, 8, 1.5, 11);
            Builder::mark (d, "G Em C D 80 bpm.wav", 9.0, 12.0, "Sofia: I lose the pattern on the D chord", 0.8);
            Builder::assign (d, "Pattern 1 clean over the whole loop, then pattern 2", 90, 15, 0);
            d.summary = Builder::summary ({ 0, 0, 0, 0, 35, 60, 75, 90 }, 14, 70, 86, 0.8, 1.0, 5);
        }
        {
            auto& d = b.start ("lesson-blues", "Lesson: 12-bar blues and the turnaround", "lesson, blues", 28);
            d.from = "Marco Bianchi";        // full name typed: matches "Marco" in the groups
            d.topic.description = "The 12-bar form in A, then the classic turnaround in bars 11-12.\nThe backing is the student's own copy (left out of the file): it reconnects by name and size.";
            Builder::song (d, "Shuffle in A backing.wav", "Shuffle in A backing", "Left out: imports find the copy from 'Blues shuffle in A'.", 96, bluesA, 12, false);
            Builder::take (d, "Turnaround", "Shuffle in A backing.wav", 96, bluesA, 12, 2.0, 22);
            Builder::take (d, "Turnaround second try", "Shuffle in A backing.wav", 96, bluesA, 12, 0.5, 23);
            Builder::mark (d, "Shuffle in A backing.wav", 27.5, 30.0, "Turnaround (bars 11-12)", 0.7);
            Builder::assign (d, "Know the form by heart; turnaround at 80 bpm", 80, 20, 0);
            d.summary = Builder::summary ({ 20, 25, 0, 40, 45, 30, 50, 65 }, 21, 60, 78, 0.7, 0.9, 3);
        }
        {
            auto& d = b.start ("lesson-chordmelody", "Lesson: chord melody on a jazz standard", "lesson, jazz, advanced", 21);
            d.from = "Chiara";
            d.topic.description = "Melody on top, shell voicings underneath. The recording is a commercial track: it stays out of the file, the student points to their own copy once.";
            Builder::song (d, "Practice song - Medium Swing.wav", "Practice song - Medium Swing", "Left out of the file: locate it from 'files to locate'.", 120, jazzG, 8, false);
            Builder::song (d, "Changes only 100 bpm.wav", "Changes only 100 bpm", "ii-V-I backing, no melody.", 100, jazzG, 8, false);
            Builder::text (d, "My voicings.txt", "My voicings (Chiara)", "Am7: x0555x\nD7: x5453x\nGmaj7: 3x443x\nI'm not sure about the F#m7b5.\n");
            Builder::mark (d, "Changes only 100 bpm.wav", 4.8, 9.6, "Chiara: bars 3-4, which voicing?", 0.7);
            Builder::assign (d, "First A section with shells, melody on the top string", 100, 25, 0);
            d.summary = Builder::summary ({ 50, 45, 60, 70, 55, 80, 90, 100 }, 30, 72, 100, 0.75, 1.0, 9);
        }
        {
            auto& d = b.start ("lesson-fingerpicking", "Lesson: Travis picking", "lesson, fingerstyle", 14);
            d.from = "Elena";
            d.topic.description = "Alternating thumb on the bass strings, fingers on the off-beats. Start with C and G.";
            Builder::song (d, "Travis picking C-G 70 bpm.wav", "Travis picking C-G 70 bpm", {}, 70, popG, 8, false);
            Builder::take (d, "Travis picking", "Travis picking C-G 70 bpm.wav", 70, popG, 8, 1.0, 44);
            Builder::assign (d, "Thumb steady for 2 minutes; then add the index", 70, 10, 0);
            // No summary: Elena didn't tick it.
        }
        {
            auto& d = b.start ("student-own-song", "My song idea (verse riff)", "songwriting", 4);
            d.from = "Tommaso";
            d.topic.description = "A riff I wrote, can we work on it in the next lesson? (A brand-new topic from a student, not one of yours.)";
            Builder::take (d, "Verse riff", {}, 110, minorAm, 8, 0.8, 55);
            Builder::link (d, "The song that inspired it", "https://www.youtube.com/watch?v=dQw4w9WgXcQ");
            d.summary = Builder::summary ({ 0, 0, 0, 0, 0, 0, 30, 45 }, 6, 0, 0, 0, 0, 2);
        }

        b.exportAll (out);
    }

    /** A lesson sent to the Tuesday Quartet as one file, and the members sending it back (needs the demo groups,
        whose sends record that id); plus a per-member send to the Jazz Combo. */
    void groupLesson (Builder& b, const juce::File& out, const juce::File& outReturns, StudentGroups& groups)
    {
        std::cout << "5 - group lessons (5a) and returns (5b)" << std::endl;
        const auto quartet = fixedId ("group-quartet");
        const auto jazz = fixedId ("group-jazz");
        const auto groupTopic = fixedId ("group-greensleeves");
        const auto groupFileId = fixedId ("group-greensleeves-send-quartet");

        auto fill = [] (DemoTopic& d, bool withParts)
        {
            d.topic.description = "Greensleeves (traditional) in four parts. Everyone learns the melody, then your part.";
            Builder::song (d, "Greensleeves backing 90 bpm.wav", "Greensleeves backing 90 bpm", {}, 90, greensl, 8, withParts);

            if (withParts)
                Builder::text (d, "Parts.txt", "Parts", "Part 1 (Anna): melody\nPart 2 (Marco): harmony a third below\nPart 3 (Luca): arpeggios\nPart 4 (Giulia): bass line\n");

            Builder::mark (d, "Greensleeves backing 90 bpm.wav", 0.0, 10.7, "A section", 0.85);
            Builder::assign (d, "Your part with the backing at 85 %", 90, 15, 0);
        };

        // The teacher's topic (import as a teacher first).
        {
            auto& d = b.start ("group-greensleeves", "Ensemble: Greensleeves in four parts", "lesson, ensemble", 12);
            fill (d, true);
        }

        // The Jazz Combo topic (sent one file per member).
        const auto jazzTopic = fixedId ("group-jazz-blues");
        {
            auto& d = b.start ("group-jazz-blues", "Combo: jazz blues in F", "lesson, ensemble, jazz", 9);
            d.topic.description = "Jazz blues in F: everyone comps, then trade fours.";
            Builder::song (d, "F blues backing 120 bpm.wav", "F blues backing 120 bpm", {}, 120, bluesA, 12);
            Builder::assign (d, "Comp with 3-note voicings; one chorus of solo", 120, 20, 0);
        }

        b.exportAll (out);

        // Members sending back the one-file-for-everyone send (Giulia hasn't yet).
        const char* returns[][2] = { { "Anna", "Anna: melody fine, bar 6 is hard" }, { "Marco", "Marco: harmony line, I recorded it" },
                                     { "Luca", "Luca: arpeggios at 70 % for now" } };
        juce::int64 seed = 70;

        for (auto& r : returns)
        {
            auto& d = b.start ("group-greensleeves", "Ensemble: Greensleeves in four parts", "lesson, ensemble", 12);
            fill (d, false);
            d.from = r[0];
            d.sendAsId = groupFileId;
            Builder::take (d, juce::String ("Greensleeves ") + r[0], "Greensleeves backing 90 bpm.wav", 90, greensl, 8, 1.0, ++seed);
            Builder::mark (d, "Greensleeves backing 90 bpm.wav", 6.0, 0.0, r[1]);
            d.summary = Builder::summary ({ 0, 0, 0, 0, 0, 20, 35, 30.0 + 5.0 * (double) (seed - 70) }, 8, 70, 85, 0.7, 0.85, 2);
        }

        GroupSend send;
        send.sharedId = groupFileId;
        send.groupId = quartet;
        send.topicId = groupTopic;
        send.sent = daysAgo (10);
        groups.sends.push_back (send);

        // Jazz Combo: one file per member (each has its own id); Davide and Chiara sent theirs back.

        for (auto& member : demoGroups[2].members)
        {
            GroupSend s;
            s.sharedId = fixedId ("group-jazz-blues-send-" + member);
            s.groupId = jazz;
            s.topicId = jazzTopic;
            s.member = member;
            s.sent = daysAgo (8);
            groups.sends.push_back (s);

            if (member != "Davide" && member != "Chiara")
                continue;

            auto& d = b.start ("group-jazz-blues", "Combo: jazz blues in F", "lesson, ensemble, jazz", 9);
            d.topic.description = "Jazz blues in F: everyone comps, then trade fours.";
            d.from = member;
            d.sendAsId = s.sharedId;
            Builder::song (d, "F blues backing 120 bpm.wav", "F blues backing 120 bpm", {}, 120, bluesA, 12, false);
            Builder::take (d, "Solo chorus " + member, "F blues backing 120 bpm.wav", 120, bluesA, 12, 0.7, ++seed);
            Builder::assign (d, "Comp with 3-note voicings; one chorus of solo", 120, 20, 0);
            d.summary = Builder::summary ({ 0, 0, 0, 0, 0, 0, 40, 55 }, 7, 100, 112, 0.9, 1.0, 3);
        }

        b.exportAll (outReturns);
    }

    /** Peer sharing: no teacher, no assignment (imported as a regular player). */
    void fromBandmates (Builder& b, const juce::File& out)
    {
        std::cout << "6 - topics from a bandmate" << std::endl;

        {
            auto& d = b.start ("band-setlist", "Band: Saturday gig setlist", "band, gig", 5);
            d.from = bandmateName;
            d.topic.description = "Order of the set and the keys we play them in. Capo notes in the text file.";
            Builder::text (d, "Setlist.txt", "Setlist", "1. Opener (E, capo 0)\n2. Slow one (G, capo 2)\n3. Shuffle in A\n4. Closer (D)\n");
            Builder::link (d, "Rehearsal recording (cloud drive)", "https://example.com/rehearsal");
        }
        {
            auto& d = b.start ("band-arrangement", "Band: our arrangement of the shuffle", "band, blues", 4);
            d.from = bandmateName;
            d.topic.description = "Intro is 4 bars of drums, then the riff twice. Stop on bar 12 of the last chorus.";
            Builder::song (d, "Shuffle in A backing.wav", "Shuffle in A backing", "Left out (you have it).", 96, bluesA, 12, false);
            Builder::song (d, "Rehearsal take.wav", "Rehearsal take", "Sunday's rehearsal, phone recording.", 96, bluesA, 12);
            Builder::mark (d, "Rehearsal take.wav", 25.0, 30.0, "the stop: watch the drummer", 0.9);
        }

        b.exportAll (out);
    }

    void writeGroups (const juce::File& out, StudentGroups& groups)
    {
        for (auto& g : demoGroups)
            groups.groups.push_back ({ fixedId (g.key), g.name, g.members });

        // groups.xml lives in <library>/.students: written next to the topics too, to copy by hand.
        const auto staging = out.getChildFile ("library-files");
        groups.save (staging);
        std::cout << "  wrote " << StudentGroups::fileFor (staging).getFullPathName() << std::endl;
    }

    /** Imports the folders, in order, into a fresh library the way the Import dialog would, and prints each preview. */
    bool checkImports (const juce::File& scratchLibrary, const juce::Array<juce::File>& folders, const StudentGroups* groups,
                       const juce::File& toLocate)
    {
        scratchLibrary.deleteRecursively();
        scratchLibrary.createDirectory();

        if (groups != nullptr)
            groups->save (scratchLibrary);

        Library library (scratchLibrary);
        library.rescan();
        auto ok = true;

        for (auto& folder : folders)
        {
            std::cout << "  [" << folder.getFileName() << "]" << std::endl;

            for (auto& file : folder.findChildFiles (juce::File::findFiles, false, juce::String ("*") + TopicShare::extension))
            {
                juce::String error;
                auto package = TopicShare::open (file, error);

                if (package == nullptr)
                {
                    std::cout << "    FAILED to open " << file.getFileName() << ": " << error << std::endl;
                    ok = false;
                    continue;
                }

                TopicShare::ImportAs as;
                as.student = package->senderName;

                if (groups != nullptr)
                    if (const auto* send = groups->findSend (package->topic.id))
                        if (const auto* g = groups->find (send->groupId))
                        {
                            as.groupId = g->id;
                            as.student = send->member.isNotEmpty() ? send->member : g->findMember (package->senderName);
                        }

                TopicShare::LocatedFiles located;

                for (auto& [name, size] : package->sizes)
                    if (! package->isIncluded (name) && toLocate.getChildFile (name).existsAsFile())
                        located[name] = toLocate.getChildFile (name);

                const auto preview = TopicShare::preview (library, *package, TopicShare::Mode::update, located, as);
                juce::String topicId;
                const auto result = TopicShare::apply (library, *package, TopicShare::Mode::update, located, topicId, as);
                library.rescan();

                std::cout << "    " << (result.wasOk() ? "" : "FAILED ") << file.getFileNameWithoutExtension()
                          << (as.student.isNotEmpty() ? " (as " + as.student + (as.groupId.isNotEmpty() ? ", group copy)" : ")") : juce::String())
                          << "\n      " << preview.summary().replace ("\n", " ") << std::endl;
                ok = ok && result.wasOk();
            }
        }

        std::cout << "  -> " << library.getTopics().size() << " topics in the library" << std::endl;
        return ok;
    }

    /** Adds the demo groups and sends to the library's groups (the user's own are kept). */
    bool mergeIntoLibrary (const juce::File& library, const StudentGroups& demo)
    {
        auto existing = StudentGroups::load (library);
        const auto file = StudentGroups::fileFor (library);

        if (file.existsAsFile())
            file.copyFileTo (file.getSiblingFile ("groups.before-demo.xml"));

        int addedGroups = 0, addedSends = 0;

        for (auto& g : demo.groups)
            if (existing.find (g.id) == nullptr)
            {
                existing.groups.push_back (g);
                ++addedGroups;
            }

        for (auto& s : demo.sends)
            if (existing.findSend (s.sharedId) == nullptr)
            {
                existing.sends.push_back (s);
                ++addedSends;
            }

        const auto ok = existing.save (library);
        std::cout << (ok ? "Merged into " : "FAILED to write ") << file.getFullPathName() << ": " << addedGroups
                  << " groups, " << addedSends << " sends added" << std::endl;
        return ok;
    }
}

int main (int argc, char* argv[])
{
    juce::ScopedJuceInitialiser_GUI juce;   // AAC encoders (unused here) and message manager for JUCE helpers
    juce::StringArray args;

    for (int i = 1; i < argc; ++i)
        args.add (juce::String (juce::CharPointer_UTF8 (argv[i])));

    if (args.isEmpty())
    {
        std::cout << "Usage: DemoDataTool <output folder> [--library <library folder>]" << std::endl;
        return 1;
    }

    const auto out = juce::File::getCurrentWorkingDirectory().getChildFile (args[0]);
    juce::File library;

    if (const auto i = args.indexOf ("--library"); i >= 0 && i + 1 < args.size())
        library = juce::File::getCurrentWorkingDirectory().getChildFile (args[i + 1]);

    out.createDirectory();
    const juce::TemporaryFile scratchHolder;
    const auto scratch = scratchHolder.getFile();
    Builder b (scratch);
    StudentGroups groups;

    personalTopics (b, out.getChildFile ("1 Personal topics (import as a player)"));
    teacherLibrary (b, out.getChildFile ("2 Teacher lesson topics (import as a teacher)"));
    fromTeacher (b, out.getChildFile ("3 Lessons from the teacher (import as a student)"), false);
    fromTeacher (b, out.getChildFile ("3b Updated lessons from the teacher (import after 3)"), true);
    fromStudents (b, out.getChildFile ("4 Sent back by students (import as a teacher, after 2)"));
    groupLesson (b, out.getChildFile ("5a Group lessons (import as a teacher, needs the demo groups)"),
                 out.getChildFile ("5b Sent back by group members (import as a teacher, after 5a)"), groups);
    fromBandmates (b, out.getChildFile ("6 From a bandmate (import as a player)"));
    writeGroups (out, groups);

    // Recordings the shared files leave out, to point to with Locate...
    const auto toLocate = out.getChildFile ("Files to locate");
    toLocate.createDirectory();
    writeBacking (toLocate.getChildFile ("Practice song - Medium Swing.wav"), 120, jazzG, 8);

    // Import everything as the owner would: a player / student library, and a teacher library with the groups.
    auto dir = [&] (const char* prefix) { return out.findChildFiles (juce::File::findDirectories, false, juce::String (prefix) + " *")[0]; };
    std::cout << "Check: player / student library" << std::endl;
    auto checked = checkImports (scratch.getChildFile ("student library"), { dir ("1"), dir ("3"), dir ("3b"), dir ("6") }, nullptr, toLocate);
    std::cout << "Check: teacher library" << std::endl;
    checked = checkImports (scratch.getChildFile ("teacher library"), { dir ("1"), dir ("2"), dir ("4"), dir ("5a"), dir ("5b") }, &groups, toLocate) && checked;
    scratch.deleteRecursively();

    if (! checked)
        return 1;

    if (library != juce::File())
        return mergeIntoLibrary (library, groups) ? 0 : 1;

    return 0;
}
