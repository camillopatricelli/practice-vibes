#include "MainComponent.h"
#include "TopicShare.h"
#include "LibraryPanel.h"
#include "LinksPanel.h"
#include "LooperPanel.h"
#include "FretboardPanel.h"
#include "PracticePanel.h"
#include "PracticeViews.h"
#include "RigPanel.h"
#include "TodayPanel.h"
#include "TunerPanel.h"
#include "YouTubePlayer.h"
#include "Icons.h"
#include "Theme.h"
#include "WebView.h"
#include "AppPaths.h"
#include "Localisation.h"
#include "BluetoothMidiView.h"
#include "AboutPanel.h"
#include <AppIconData.h>

namespace pv
{

namespace
{
    /** Sets one attribute in ui.xml, keeping the others. */
    void saveUiSetting (const juce::Identifier& name, const juce::var& value)
    {
        auto ui = juce::parseXML (getUiSettingsFile());

        if (ui == nullptr || ! ui->hasTagName ("UI"))
            ui = std::make_unique<juce::XmlElement> ("UI");

        ui->setAttribute (name, value.toString());
        ui->writeTo (getUiSettingsFile());
    }
}

//==============================================================================
/** The "Log" tab: everything the app writes to its log, plus a copy button
    (handy on the iPad, where there's no debugger).
*/
class MainComponent::LogPanel final : public juce::Component,
                                      private juce::ChangeListener,
                                      private juce::Timer
{
public:
    explicit LogPanel (AppLog& l) : appLog (l)
    {
        logView.setMultiLine (true);
        logView.setReadOnly (true);
        logView.setScrollbarsShown (true);
        logView.setCaretVisible (false);
        logView.setFont (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 13.0f, juce::Font::plain));
        logView.setColour (juce::TextEditor::backgroundColourId, theme::panel());
        addAndMakeVisible (logView);

        pathLabel.setText (tr ("Log file: {path}", appLog.getFile().getFullPathName()), juce::dontSendNotification);
        pathLabel.setColour (juce::Label::textColourId, theme::text().withAlpha (0.6f));
        pathLabel.setMinimumHorizontalScale (0.5f);
        addAndMakeVisible (pathLabel);

        copyButton.onClick = [this] { juce::SystemClipboard::copyTextToClipboard (appLog.getText()); };
        addAndMakeVisible (copyButton);

        appLog.addChangeListener (this);
        startTimerHz (10);
    }

    ~LogPanel() override
    {
        appLog.removeChangeListener (this);
    }

    void paint (juce::Graphics& g) override { g.fillAll (theme::background()); }

    void resized() override
    {
        auto area = getLocalBounds().reduced (12, 8);
        auto bottom = area.removeFromBottom (44);
        copyButton.setBounds (bottom.removeFromRight (160).reduced (3));
        pathLabel.setBounds (bottom);
        logView.setBounds (area);
    }

private:
    void changeListenerCallback (juce::ChangeBroadcaster*) override { dirty = true; }

    void timerCallback() override
    {
        if (dirty && isShowing())
        {
            dirty = false;
            logView.setText (appLog.getText(), false);
            logView.moveCaretToEnd();
        }
    }

    AppLog& appLog;
    juce::TextEditor logView;
    juce::Label pathLabel;
    juce::TextButton copyButton { tr ("Copy log") };
    bool dirty = true;
};

//==============================================================================
/** Full-window panel used for plugin UIs and the audio settings. */
class MainComponent::Overlay final : public juce::Component,
                                     private juce::ComponentListener
{
public:
    Overlay()
    {
        title.setFont (theme::displayFont (21.0f, "SemiBold"));
        title.setColour (juce::Label::textColourId, theme::text());
        addAndMakeVisible (title);
        addAndMakeVisible (closeButton);
        closeButton.onClick = [this] { if (onClose) onClose(); };
    }

    ~Overlay() override { hide(); }

    void show (const juce::String& titleText, std::unique_ptr<juce::Component> newContent)
    {
        hide();
        content = std::move (newContent);
        title.setText (titleText, juce::dontSendNotification);
        addAndMakeVisible (*content);
        content->addComponentListener (this);
        setVisible (true);
        toFront (true);
        resized();
    }

    void hide()
    {
        if (content != nullptr)
            content->removeComponentListener (this);

        content.reset();
        setVisible (false);
    }

    std::function<void()> onClose;

    juce::Component* getContent() const noexcept    { return content.get(); }

    void paint (juce::Graphics& g) override
    {
        const auto opaque = content != nullptr && (bool) content->getProperties()["fillOverlay"];
        g.fillAll (opaque ? theme::background() : theme::isDark() ? juce::Colours::black.withAlpha (0.88f) : theme::background().withAlpha (0.94f));
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced (12);
        auto header = area.removeFromTop (44);
        closeButton.setBounds (header.removeFromRight (110).reduced (2));
        title.setBounds (header);
        area.removeFromTop (8);
        contentArea = area;
        layoutContent();
    }

private:
    void layoutContent()
    {
        if (content == nullptr || laying)
            return;

        const juce::ScopedValueSetter<bool> svs (laying, true);

        if (auto* editor = dynamic_cast<juce::AudioProcessorEditor*> (content.get()))
        {
            if (editor->isResizable())
                editor->setBounds (contentArea);
            else
                editor->setCentrePosition (contentArea.getCentre());
        }
        else if (content->getProperties()["fillOverlay"])
        {
            content->setBounds (contentArea);   // document / web viewer
        }
        else
        {
            // Dialogs may ask for another size with the overlayWidth / overlayHeight properties.
            const auto& props = content->getProperties();
            const int w = props.getWithDefault ("overlayWidth", 720);
            const int h = props.getWithDefault ("overlayHeight", 640);
            content->setBounds (contentArea.withSizeKeepingCentre (juce::jmin (w, contentArea.getWidth()),
                                                                   juce::jmin (h, contentArea.getHeight())));
        }
    }

    void componentMovedOrResized (juce::Component&, bool, bool wasResized) override
    {
        if (wasResized)
            layoutContent();   // a plugin UI resized itself: re-centre it
    }

    juce::Label title;
    juce::TextButton closeButton { tr ("Close") };
    std::unique_ptr<juce::Component> content;
    juce::Rectangle<int> contentArea;
    bool laying = false;
};

//==============================================================================
MainComponent::MainComponent (AppEngine& e, AppLog& appLog)
    : engine (e)
{
    titleLabel.setText (JUCE_APPLICATION_NAME_STRING, juce::dontSendNotification);
    titleLabel.setFont (theme::displayFont (22.0f, "Bold"));
    titleLabel.setColour (juce::Label::textColourId, theme::text());
    addAndMakeVisible (titleLabel);

    // Scaled down once (high-quality resampling) to 4x the drawn size: sharp on every display density.
    {
        auto full = juce::ImageCache::getFromMemory (AppIconData::AppIcondesktop1024_png, AppIconData::AppIcondesktop1024_pngSize);
        const int px = iconSize * 4;
        if (full.isValid())
            appIcon = full.rescaled (px, px, juce::Graphics::highResamplingQuality);
    }

    for (auto* b : { &recordButton, &tunerButton, &audioSettingsButton, &bluetoothButton, &saveButton, &practisingButton })
        addAndMakeVisible (*b);

    addChildComponent (teachingButton);
    addChildComponent (sceneButton);
    sceneButton.setTooltip (tr ("Rig scene: tap to switch the sound. The footswitch switches scenes in Scene mode (hold D)."));
    sceneButton.onClick = [this] { showSceneMenu(); };
    teachingButton.onClick = [this] { setTeaching (! teaching); };

    practisingButton.setTooltip (tr ("What you're practising: played time is logged to this topic (see the Today tab)"));
    practisingButton.onClick = [this] { showPractisingMenu(); };

    audioSettingsButton.onClick = [this] { openAudioSettings(); };
    tunerButton.onClick = [this] { toggleTuner(); };
    tunerButton.setTooltip (tr ("Chromatic tuner (a footswitch can open and close it too)"));
    engine.onToggleTuner = [this] { toggleTuner(); };
    recordButton.onClick = [this] { toggleRecording(); };
    recordButton.setTooltip (tr ("Record yourself (your instrument after the rig) into the topic you're practising. "
                             "Open the take later to hear it over the song, in step. A footswitch can do this too."));
    engine.onToggleRecording = [this] { toggleRecording(); };
    engine.onToggleStem = [this] (int stem)
    {
        if (practicePanel != nullptr)
            juce::Logger::writeToLog ("Footswitch: " + practicePanel->toggleStem (stem));
    };
    // MIDI keyboard notes count as playing (from the chosen MIDI input; the footswitch's messages never reach here).
    engine.onMidiNoteOn = [this] (const juce::String& source)
    {
        if (practiceInputSettings.midiNoteCounts (source, practiceInputSettings.get (practiceInput.name)))
            tracker.midiNotePlayed();
    };
    engine.onSaveState = [this]
    {
        if (libraryPanel != nullptr)
            libraryPanel->flush();

        tracker.flush();
    };

    bluetoothButton.onClick = [this] { openBluetoothMidi(); };

    saveButton.onClick = [this] { engine.saveState(); };

    // Top bar icons (as in the mock-up): Tuner keeps its label; settings, Bluetooth and Save are icon-only.
    icons::setIcon (tunerButton, icons::Icon::tuner, false);
    audioSettingsButton.setTooltip (tr ("Audio settings (devices, theme, Log tab)"));
    icons::setIcon (audioSettingsButton, icons::Icon::gear, true);
    if (bluetoothButton.getTooltip().isEmpty())
        bluetoothButton.setTooltip (tr ("Bluetooth MIDI (pair a footswitch)"));
    icons::setIcon (bluetoothButton, icons::Icon::bluetooth, true);
    if (saveButton.getTooltip().isEmpty())
        saveButton.setTooltip (tr ("Save (settings, rig and session)"));
    icons::setIcon (saveButton, icons::Icon::save, true);

    todayPanel = std::make_unique<TodayPanel> (tracker, session);
    practicePanel = std::make_unique<PracticePanel> (*engine.player, *engine.metronome);
    libraryPanel = std::make_unique<LibraryPanel>();
    linksPanel = std::make_unique<LinksPanel>();
    looperPanel = std::make_unique<LooperPanel> (engine);
    fretboardPanel = std::make_unique<FretboardPanel>();
    rigPanel = std::make_unique<RigPanel> (engine);
    logPanel = std::make_unique<LogPanel> (appLog);

    rigPanel->showOverlay = [this] (const juce::String& title, std::unique_ptr<juce::Component> c) { showOverlay (title, std::move (c)); };
    rigPanel->hideOverlay = [this] { closeOverlay(); };
    looperPanel->showOverlay = [this] (const juce::String& title, std::unique_ptr<juce::Component> c) { showOverlay (title, std::move (c)); };
    looperPanel->hideOverlay = [this] { closeOverlay(); };
    libraryPanel->showOverlay = [this] (const juce::String& title, std::unique_ptr<juce::Component> c) { showOverlay (title, std::move (c)); };
    libraryPanel->hideOverlay = [this] { closeOverlay(); };
    libraryPanel->onOpenAudio = [this] (const juce::File& file) { openAudioFile (file); };
    libraryPanel->onOpenYouTube = [this] (const YouTubeLink& link, const juce::String& title) { openYouTube (link, title); };
    linksPanel->showOverlay = [this] (const juce::String& title, std::unique_ptr<juce::Component> c) { showOverlay (title, std::move (c)); };
    linksPanel->hideOverlay = [this] { closeOverlay(); };
    linksPanel->onOpenYouTube = [this] (const YouTubeLink& link, const juce::String& title) { openYouTube (link, title); };
    linksPanel->onChooseLibrary = [this] { showTab (libraryPanel.get()); };

    // Practice log: opening something from a topic makes it the topic you're practising.
    libraryPanel->onLibraryOpened = [this] { libraryOpened(); };
    libraryPanel->onTopicsChanged = [this] { todayPanel->refresh(); updatePractisingButton(); practicePanel->refreshMarks(); };

    // Sharing: the sender name (this device only), "I teach", and the user's practice on the topic (offered, opt-in).
    libraryPanel->isTeacher = [this] { return teacherSetting; };
    libraryPanel->getShareContext = [this] (const juce::String& topicId)
    {
        ShareContext context;
        context.teacher = teacherSetting;

        if (auto ui = juce::parseXML (getUiSettingsFile()))
            context.senderName = ui->getStringAttribute ("senderName");

        if (practiceLog != nullptr && ! teacherSetting)
        {
            tracker.flush();
            context.summary = TopicShare::makeSummary (*practiceLog, topicId, juce::Time::getCurrentTime());
        }

        context.onNameChanged = [] (const juce::String& name) { saveUiSetting ("senderName", name); };
        return context;
    };

    // Song marks (markers, saved loops, comments on takes) live in the file's topic.
    practicePanel->getMarks = [this] (const juce::File& file) -> std::optional<std::vector<SongMark>>
    {
        if (auto* lib = libraryPanel->getLibrary())
            if (const auto* t = lib->findTopicForFile (file))
                return t->marksFor (file.getFileName());

        return std::nullopt;
    };
    auto editMarks = [this] (const juce::File& file, std::function<void (Topic&)> change)
    {
        if (auto* lib = libraryPanel->getLibrary())
            if (const auto* found = lib->findTopicForFile (file))
                if (auto* t = lib->findTopic (found->id))
                {
                    change (*t);
                    lib->saveTopic (*t);
                    libraryPanel->checkForChanges();
                }
    };
    practicePanel->saveMark = [editMarks] (const juce::File& file, const SongMark& m) { editMarks (file, [m] (Topic& t) { t.setMark (m); }); };
    practicePanel->removeMark = [editMarks] (const juce::File& file, const juce::String& id) { editMarks (file, [id] (Topic& t) { t.removeMark (id); }); };
    libraryPanel->onPractise = [this] (const juce::String& id) { practiseTopic (id); };
    libraryPanel->onShowHistory = [this] (const juce::String& id) { showTopicHistory (id); };
    libraryPanel->onTopicOpened = [this] (const juce::String& id)
    {
        if (auto* lib = libraryPanel->getLibrary())
            if (auto* t = lib->findTopic (id))
                tracker.setActiveTopic (t->id, t->title);

        updatePractisingButton();
    };

    todayPanel->getLibrary = [this] { return libraryPanel->getLibrary(); };
    todayPanel->onPractise = [this] (const juce::String& id) { practiseTopic (id); };
    todayPanel->onShowHistory = [this] (const juce::String& id) { showTopicHistory (id); };
    todayPanel->onEditEntry = [this] (const juce::String& id) { editLogEntry (id, {}); };
    todayPanel->onAddTime = [this] (const juce::String& id) { addLogTime (id, {}); };
    todayPanel->onShowAllHistory = [this] { showTopicHistory (TopicHistory::allTopicsId); };
    practicePanel->onSongPicked = [this] (const juce::URL& url) { offerAddToInbox (url); };

    // Ear training, theory...: those topics are timed on the clock instead of from the guitar input.
    tracker.isNoGuitarTopic = [this] (const juce::String& id)
    {
        auto* lib = libraryPanel->getLibrary();
        auto* t = lib != nullptr ? lib->findTopic (id) : nullptr;
        return t != nullptr && t->noGuitar;
    };
    todayPanel->getCandidates = [this] (const juce::String& tag) { return rotationCandidates (tag); };
    todayPanel->getRotationTags = [this] { return rotationTags(); };
    todayPanel->onPlanSession = [this] (const juce::String& tag) { openSessionPlanner (tag); };
    todayPanel->getSavedPlans = [this]
    {
        std::vector<std::pair<juce::String, juce::String>> result;

        if (auto* plans = savedPlans())
            for (auto& p : plans->getPlans())
                result.push_back ({ p.id, p.name });

        return result;
    };
    todayPanel->onStartPlan = [this] (const juce::String& id) { startSavedPlan (id); };
    todayPanel->onEditPlan = [this] (const juce::String& id) { openSessionPlanner ({}, id); };
    todayPanel->onSessionNext = [this] { sessionNext(); };
    todayPanel->onSessionExtend = [this] { sessionExtend(); };
    todayPanel->onSessionEnd = [this] { sessionEnd(); };
    todayPanel->onSessionDismiss = [this] { session.dismiss(); updatePractisingButton(); };
    todayPanel->onShowTopic = [this] (const juce::String& id)
    {
        libraryPanel->selectTopic (id);
        showTab (libraryPanel.get());
    };
    todayPanel->onBecameVisible = [this]
    {
        libraryPanel->checkForChanges();

        if (practiceLog != nullptr)
            practiceLog->reload();
    };

    tracker.captureSetup = [this]
    {
        auto s = practicePanel->captureSetup();

        if (s.songPath.isNotEmpty())
            s.songPath = PracticeSetup::portablePath (juce::File (s.songPath),
                                                      libraryPanel->getLibrary() != nullptr ? libraryPanel->getLibrary()->getRoot() : juce::File());
        return s;
    };
    tracker.onSaved = [this] { if (todayPanel->isShowing()) todayPanel->refresh(); };

    tabs.setTabBarDepth (42);
    tabs.setOutline (0);
    tabs.addTab (tr ("Today"), theme::background(), todayPanel.get(), false);
    tabs.addTab (tr ("Practice"), theme::background(), practicePanel.get(), false);
    tabs.addTab (tr ("Topics"), theme::background(), libraryPanel.get(), false);
    tabs.addTab (tr ("Links"), theme::background(), linksPanel.get(), false);
    tabs.addTab (tr ("Looper"), theme::background(), looperPanel.get(), false);
    tabs.addTab (tr ("Fretboard"), theme::background(), fretboardPanel.get(), false);
    tabs.addTab (tr ("Rig"), theme::background(), rigPanel.get(), false);
    addAndMakeVisible (tabs);

    // TabbedComponent brings the new panel to front *with* keyboard focus. A panel that doesn't take the focus
    // itself passes it to its first focusable child: on the Topics and Links tabs that's a text box, and the
    // iPad keyboard popped up on every visit. Panels keep the focus themselves; text boxes get it when tapped.
    for (auto* panel : std::initializer_list<juce::Component*> { todayPanel.get(), practicePanel.get(), libraryPanel.get(),
                                                                linksPanel.get(), looperPanel.get(), fretboardPanel.get(), rigPanel.get(), logPanel.get() })
        if (panel != nullptr)
            panel->setWantsKeyboardFocus (true);

    // The Log tab is for troubleshooting: off unless switched on in the audio settings.
    if (auto ui = juce::parseXML (getUiSettingsFile()))
    {
        setLogTabShown (ui->getBoolAttribute ("showLogTab", false));
        teacherSetting = ui->getBoolAttribute ("teacher", false);   // not setTeacherSetting(): no layout before every child exists
    }

    updateTeachingButton();

    youtube = std::make_unique<YouTubePlayer>();
    addChildComponent (*youtube);
    practicePanel->setYouTubePlayer (youtube.get());
    practicePanel->onCompactRequested = [this]
    {
        youTubeAutoCompact = false;
        youtube->setCompact (true);
        youtube->setBounds (lastCompactBounds.isEmpty() ? defaultCompactBounds() : lastCompactBounds);
        layoutYouTube();
    };
    youtube->onExpand = [this]
    {
        lastCompactBounds = youtube->getBounds();
        youtube->setCompact (false);
        youTubeAutoCompact = false;
        closeOverlay();
        showTab (practicePanel.get());
        layoutYouTube();
    };
    youtube->onClose = [this]
    {
        practicePanel->closeYouTube();
        layoutYouTube();
    };

    overlay = std::make_unique<Overlay>();
    overlay->onClose = [this] { closeOverlay(); };
    addChildComponent (*overlay);

    libraryOpened();   // the Topics tab opened the saved library folder before the callbacks were set
    tabs.setCurrentTabIndex (0);

   #if JUCE_DEBUG
    // Debug builds: PV_START_TAB=<index> opens that tab at start (screenshots without clicking).
    if (const auto startTab = juce::SystemStats::getEnvironmentVariable ("PV_START_TAB", {}); startTab.isNotEmpty())
        tabs.setCurrentTabIndex (juce::jlimit (0, tabs.getNumTabs() - 1, startTab.getIntValue()));
   #endif
    startTimerHz (10);

    // Theme switch: the look and feel refreshes every window; the tab panels not on screen aren't in a window.
    theme::addListener (this, [this] (const theme::Palette& oldPalette)
    {
        for (auto* panel : std::initializer_list<juce::Component*> { todayPanel.get(), practicePanel.get(), libraryPanel.get(),
                                                                    linksPanel.get(), looperPanel.get(), fretboardPanel.get(), rigPanel.get(), logPanel.get() })
        {
            if (panel != nullptr && panel->getParentComponent() == nullptr)
            {
                theme::refreshComponents (*panel, oldPalette);
                panel->sendLookAndFeelChange();
            }
        }

        for (int i = 0; i < tabs.getNumTabs(); ++i)
            tabs.setTabBackgroundColour (i, theme::background());

        if (auto* window = findParentComponentOfClass<juce::ResizableWindow>())
            window->setBackgroundColour (theme::background());

        repaint();
    });
}

MainComponent::~MainComponent()
{
    theme::removeListener (this);
    stopTimer();

    if (engine.recorder->isRecording())
        stopRecording (true);   // keep what was recorded

    engine.onToggleRecording = nullptr;
    engine.onToggleStem = nullptr;
    engine.onMidiNoteOn = nullptr;
    tracker.finish();
    tracker.onSaved = nullptr;
    tracker.captureSetup = nullptr;
    libraryPanel->onLibraryOpened = nullptr;
    libraryPanel->onTopicsChanged = nullptr;
    libraryPanel->isTeacher = nullptr;
    libraryPanel->getShareContext = nullptr;
    practicePanel->getMarks = nullptr;
    practicePanel->saveMark = nullptr;
    practicePanel->removeMark = nullptr;
    libraryPanel->onTopicOpened = nullptr;
    engine.onToggleTuner = nullptr;
    engine.onSaveState = nullptr;
    closeOverlay();
    tabs.clearTabs();
}

//==============================================================================
void MainComponent::paint (juce::Graphics& g)
{
    g.fillAll (theme::background());

    if (appIcon.isValid() && ! iconBounds.isEmpty())
    {
        g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
        g.drawImage (appIcon, iconBounds.toFloat(), juce::RectanglePlacement::centred);
    }
}

void MainComponent::resized()
{
    auto area = getLocalBounds();

   #if JUCE_IOS
    if (auto* display = juce::Desktop::getInstance().getDisplays().getDisplayForRect (getScreenBounds()))
        area = display->safeAreaInsets.subtractedFrom (area);
   #endif

    overlay->setBounds (area);

    auto top = area.removeFromTop (52).reduced (12, 4);
    const auto iconButton = [&top] (juce::Component& b) { b.setBounds (top.removeFromRight (50).withSizeKeepingCentre (42, 42)); };
    iconButton (saveButton);
    iconButton (bluetoothButton);
    iconButton (audioSettingsButton);
    top.removeFromRight (4);
    tunerButton.setBounds (top.removeFromRight (112).reduced (4));
    recordButton.setBounds (top.removeFromRight (juce::jlimit (96, 140, top.getWidth() / 6)).reduced (4));

    if (teachingButton.isVisible())
        teachingButton.setBounds (top.removeFromRight (teaching ? 210 : 120).reduced (4));

    if (sceneButton.isVisible())
        sceneButton.setBounds (top.removeFromRight (juce::jlimit (110, 170, top.getWidth() / 6)).reduced (4));

    practisingButton.setBounds (top.removeFromRight (juce::jlimit (150, 320, top.getWidth() - 180)).reduced (4));
    iconBounds = top.removeFromLeft (iconSize + 6).withSizeKeepingCentre (iconSize, iconSize);
    titleLabel.setBounds (top);

    tabs.setBounds (area);
    layoutYouTube();
}

//==============================================================================
void MainComponent::timerCallback()
{
    layoutYouTube();
    tickTracker();
    updateRecordButton();
    updateSceneButton();
}

void MainComponent::openSharedTopic (const juce::File& file)
{
    closeOverlay();
    showTab (libraryPanel.get());
    libraryPanel->importSharedTopic (file);
}

void MainComponent::showTab (juce::Component* content)
{
    for (int i = 0; i < tabs.getNumTabs(); ++i)
        if (tabs.getTabContentComponent (i) == content)
            tabs.setCurrentTabIndex (i);
}

bool MainComponent::isTabShowing (juce::Component* content) const
{
    return tabs.getCurrentContentComponent() == content;
}

void MainComponent::openYouTube (const YouTubeLink& link, const juce::String& title)
{
    youtube->load (link, title);
    youtube->setCompact (false);
    youTubeAutoCompact = false;
    practicePanel->showYouTube();
    showTab (practicePanel.get());
    layoutYouTube();
}

//==============================================================================
void MainComponent::libraryOpened()
{
    tracker.setLog (nullptr);
    practiceLog.reset();
    tracker.setActiveTopic ({}, {});   // topic ids belong to the old library
    linksPanel->setLibraryRoot (libraryPanel->getLibrary() != nullptr ? libraryPanel->getLibrary()->getRoot() : juce::File());

    if (auto* lib = libraryPanel->getLibrary())
    {
        practiceLog = std::make_unique<PracticeLog> (lib->getRoot().getChildFile (".practice"), PracticeLog::getThisDeviceId());
        tracker.setLog (practiceLog.get());
    }

    todayPanel->refresh();
    updatePractisingButton();
}

void MainComponent::practiseTopic (const juce::String& topicId)
{
    auto* lib = libraryPanel->getLibrary();
    auto* topic = lib != nullptr ? lib->findTopic (topicId) : nullptr;

    if (topic == nullptr)
        return;

    tracker.setActiveTopic (topic->id, topic->title);
    updatePractisingButton();
    closeOverlay();

    // Bring back what was on screen the last time (on any device).
    if (const auto* last = practiceLog != nullptr ? practiceLog->latestSetupFor (topicId) : nullptr)
    {
        const auto setup = last->setup;

        if (setup.youTubeId.isNotEmpty() && webViewAvailable())
        {
            YouTubeLink link;
            link.videoId = setup.youTubeId;
            link.startSeconds = setup.loopOn && setup.loopEnd > setup.loopStart ? setup.loopStart : 0.0;
            openYouTube (link, setup.youTubeTitle);
            practicePanel->applySetup (setup);
            return;
        }

        if (setup.songPath.isNotEmpty())
        {
            const auto file = PracticeSetup::resolvePath (setup.songPath, lib->getRoot());

            if (file.existsAsFile())
            {
                lastSongFile = file;   // restoring: don't switch topic because of where the song lives

                if (practicePanel->getSongFile() == file && ! practicePanel->isYouTubeMode())
                    practicePanel->applySetup (setup);
                else
                    practicePanel->loadSong (juce::URL (file), setup);

                showTab (practicePanel.get());
                return;
            }
        }

        if (setup.metronome)
        {
            practicePanel->applySetup (setup);
            showTab (practicePanel.get());
            return;
        }
    }

    // First time: open its first song or video, or else show the topic itself.
    if (! libraryPanel->openFirstMedia (topicId))
    {
        libraryPanel->selectTopic (topicId);
        showTab (libraryPanel.get());
    }
}

void MainComponent::tickTracker()
{
    const auto nowMs = juce::Time::getMillisecondCounterHiRes();
    const auto seconds = lastTrackerTick > 0.0 ? (nowMs - lastTrackerTick) / 1000.0 : 0.0;
    lastTrackerTick = nowMs;

    // A song from a topic's folder (opened from anywhere) makes that topic the one you're practising.
    if (const auto songFile = practicePanel->getSongFile(); songFile != lastSongFile)
    {
        lastSongFile = songFile;

        if (auto* lib = libraryPanel->getLibrary(); lib != nullptr && songFile != juce::File())
            if (auto* topic = lib->findTopicForFile (songFile))
                tracker.setActiveTopic (topic->id, topic->title);
    }

    PracticeTracker::Activity activity;
    activity.songPlaying = practicePanel->isMediaPlaying();
    activity.speed = practicePanel->getMediaSpeed();
    activity.metronomeRunning = engine.metronome->isRunning();
    activity.bpm = engine.metronome->getCurrentBpm();
    activity.looperActive = ! engine.looper->isEmpty();
    activity.songName = practicePanel->getMediaName();

    if (--practiceInputCountdown <= 0)
    {
        practiceInputCountdown = 10;   // once a second
        updatePracticeInput();
    }

    if (teaching)
    {
        // A lesson: nothing is timed or logged (the input meter's peak is still taken, so it doesn't pile up).
        engine.chain->getInputStage().takeActivityPeak();

        if (--practisingButtonCountdown <= 0)
            updatePractisingButton();

        return;
    }

    tracker.tick (seconds, engine.chain->getInputStage().takeActivityPeak(), activity, juce::Time::getCurrentTime());

    // The slot's clock counts only time spent playing. Time's up: a soft chime (no forced move: you go on when ready).
    if (session.tick (tracker.getLastTickPlayedSeconds()))
    {
        engine.metronome->requestChime();
        updatePractisingButton();
    }

    if (--practisingButtonCountdown <= 0)
        updatePractisingButton();
}

void MainComponent::updatePracticeInput (bool force)
{
    const auto key = getInputKey (engine.deviceManager);

    if (key == practiceInputKey && ! force)
        return;

    if (key != practiceInputKey)
    {
        practiceInputKey = key;
        practiceInput = classifyInput (engine.deviceManager);

        juce::Logger::writeToLog ("Practice input: " + (practiceInput.kind == InputKind::none ? juce::String ("none")
                                                        : "\"" + practiceInput.name + "\" = "
                                                              + (practiceInput.kind == InputKind::microphone ? "microphone" : "audio interface"))
                                  + " (" + practiceInput.reason + ")");
    }

    const auto timing = practiceInputSettings.get (practiceInput.name);
    const auto startButton = usesStartButton (practiceInput, timing);

    if (countsAudioLevel (timing) != tracker.doesAudioLevelCount())
    {
        tracker.setAudioLevelCounts (countsAudioLevel (timing));
        juce::Logger::writeToLog (countsAudioLevel (timing) ? "Practice is timed from the input level and MIDI notes"
                                                            : "Practice is timed from MIDI notes only");
    }

    if (startButton != tracker.isStartButtonMode())
    {
        tracker.setStartButtonMode (startButton);
        juce::Logger::writeToLog (startButton ? "Practice is timed with Start / Pause (Today tab)" : "Practice is timed from the input automatically");
        updatePractisingButton();

        if (todayPanel != nullptr && todayPanel->isShowing())
            todayPanel->refresh();
    }
}

void MainComponent::updatePractisingButton()
{
    practisingButtonCountdown = 10;   // once a second
    const auto active = tracker.getActiveTopicId().isNotEmpty();
    auto text = active ? tracker.getActiveTopicTitle() : tr ("Free practice");

    if (active && tracker.getActiveSeconds() >= 30.0)
        text << "  -  " << formatPracticeDuration (tracker.getActiveSeconds());

    if (const auto* slot = session.getCurrent())
    {
        const auto n = (int) session.getSlots().size();
        text = juce::String (session.getIndex() + 1) + "/" + juce::String (n) + "  " + slot->title + "  -  "
             + formatClock (juce::jmax (0.0, session.getRemainingSeconds()))
             + (session.isPaused() ? "  " + (tracker.isStartButtonMode() && tracker.isPaused() ? tr ("(paused: Start on the Today tab)")
                                             : tracker.isTimedByHand() ? tr ("(paused: Resume on the Today tab)") : tr ("(paused: play to continue)"))
                                   : juce::String());

        if (session.isTimeUp())
            text = session.getNext() != nullptr ? tr ("Time's up - next: {title}", session.getNext()->title)
                                                : tr ("Time's up - finish the session");
    }

    juce::String prefix;

    if (tracker.isTimedByHand())
        prefix = (tracker.isPaused() ? tr ("(paused)") : tr ("(timing)")) + " ";
    else if (tracker.isPlaying() && ! session.isTimeUp())
        prefix = tr ("(playing)") + " ";

    if (teaching)
    {
        prefix = tr ("Lesson:") + " ";
        text = active ? tracker.getActiveTopicTitle() : tr ("no topic");
        text << "  " << tr ("(not logged)");
    }

    practisingButton.setButtonText (prefix + text);

    if (session.isRunning() && session.isTimeUp())
    {
        practisingButton.setColour (juce::TextButton::buttonColourId, theme::highlight());
        practisingButton.setColour (juce::TextButton::textColourOffId, theme::onAccent());
    }
    else
    {
        practisingButton.removeColour (juce::TextButton::textColourOffId);

        if (active)
            practisingButton.setColour (juce::TextButton::buttonColourId, theme::accent());
        else
            practisingButton.removeColour (juce::TextButton::buttonColourId);
    }
}

void MainComponent::setTeaching (bool on)
{
    if (on == teaching)
        return;

    if (on)
        tracker.finish();   // your own practice so far is saved and closed; the lesson starts a clean slate

    const auto lessonTopic = tracker.getActiveTopicId();
    teaching = on;
    juce::Logger::writeToLog (on ? "Teaching mode on: practice is not logged" : "Teaching mode off: practice is logged again");
    updateTeachingButton();
    updatePractisingButton();
    resized();

    if (todayPanel != nullptr && todayPanel->isShowing())
        todayPanel->refresh();

    // The lesson is over: sending the topic is usually the next thing to do.
    if (! on && lessonTopic.isNotEmpty())
        offerToShareLesson (lessonTopic);
}

void MainComponent::offerToShareLesson (const juce::String& topicId)
{
    auto* lib = libraryPanel->getLibrary();
    const auto* topic = lib != nullptr ? lib->findTopic (topicId) : nullptr;

    if (topic == nullptr)
        return;

    juce::AlertWindow::showAsync (juce::MessageBoxOptions{}.withIconType (juce::MessageBoxIconType::QuestionIcon)
                                      .withTitle (tr ("Lesson over"))
                                      .withMessage (tr ("Send {title} to your student?", quoted (topic->title)))
                                      .withButton (tr ("Share..."), 1).withButton (tr ("Not now"), 0)
                                      .withAssociatedComponent (this),
                                  [safe = SafePointer<MainComponent> (this), topicId] (int result)
    {
        if (safe == nullptr || result != 1)
            return;

        safe->showTab (safe->libraryPanel.get());
        safe->libraryPanel->selectTopic (topicId);
        safe->libraryPanel->shareTopic (topicId);
    });
}

void MainComponent::setTeacherSetting (bool on)
{
    teacherSetting = on;

    if (! on)
        setTeaching (false);

    updateTeachingButton();
    resized();
}

void MainComponent::updateTeachingButton()
{
    teachingButton.setVisible (teacherSetting);
    teachingButton.setButtonText (teaching ? tr ("Teaching: tap to stop") : tr ("Teaching"));
    teachingButton.setTooltip (teaching ? tr ("Lesson mode is on: nothing goes to your practice log. Tap when the lesson is over.")
                                        : tr ("Start a lesson: the app works as usual but nothing goes to your practice log"));

    if (teaching)
    {
        teachingButton.setColour (juce::TextButton::buttonColourId, theme::good());
        teachingButton.setColour (juce::TextButton::textColourOffId, theme::onAccent());
    }
    else
    {
        teachingButton.removeColour (juce::TextButton::buttonColourId);
        teachingButton.removeColour (juce::TextButton::textColourOffId);
    }
}

void MainComponent::showPractisingMenu()
{
    juce::PopupMenu menu;

    if (session.isRunning())
    {
        if (const auto* next = session.getNext())
            menu.addItem (tr ("Next topic: {title}", next->title), [this] { sessionNext(); });
        else
            menu.addItem (tr ("Finish the session"), [this] { sessionNext(); });

        menu.addItem (tr ("5 more minutes"), [this] { sessionExtend(); });
        menu.addItem (tr ("End the session"), [this] { sessionEnd(); });
        menu.addSeparator();
    }

    menu.addItem (tr ("Open the Today tab"), [this] { showTab (todayPanel.get()); });

    if (tracker.getActiveTopicId().isNotEmpty())
        menu.addItem (tr ("Stop practising \"{title}\"", tracker.getActiveTopicTitle()), [this]
        {
            tracker.setActiveTopic ({}, {});
            updatePractisingButton();
            todayPanel->refresh();
        });

    if (auto* lib = libraryPanel->getLibrary())
    {
        juce::PopupMenu topics;

        for (auto& t : lib->getTopics())
            if (t.inRotation)
                topics.addItem (t.title, true, t.id == tracker.getActiveTopicId(), [this, id = t.id] { practiseTopic (id); });

        menu.addSeparator();

        if (topics.getNumItems() > 0)
        {
            menu.addSubMenu (tr ("Practise a rotation topic"), topics);

            if (! session.isRunning())
            {
                menu.addItem (tr ("Plan a session..."), [this] { openSessionPlanner ({}); });

                if (auto* plans = savedPlans(); plans != nullptr && ! plans->getPlans().empty())
                {
                    juce::PopupMenu planMenu;

                    for (auto& p : plans->getPlans())
                        planMenu.addItem (p.name, [this, id = p.id] { startSavedPlan (id); });

                    menu.addSubMenu (tr ("Start a saved plan"), planMenu);
                }
            }
        }
        else
        {
            menu.addItem (tr ("No topics in the practice rotation yet"), false, false, [] {});
        }
    }

    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&practisingButton));
}

juce::Rectangle<int> MainComponent::defaultCompactBounds() const
{
    const auto w = YouTubePlayer::compactVideoWidth + 2;
    const auto h = YouTubePlayer::compactVideoHeight + YouTubePlayer::compactBarHeight + 1;
    return { getWidth() - w - 16, getHeight() - h - 16, w, h };
}

//==============================================================================
std::vector<PlanCandidate> MainComponent::rotationCandidates (const juce::String& tag)
{
    std::vector<PlanCandidate> result;

    if (auto* lib = libraryPanel->getLibrary())
    {
        const auto now = juce::Time::getCurrentTime();

        for (auto& t : lib->getTopics())
            if (t.inRotation && t.matchesTag (tag))
                result.push_back ({ t.id, t.title.isNotEmpty() ? t.title : tr ("(untitled)"),
                                    neglectWeight (practiceLog != nullptr ? practiceLog->summarise (t.id).last : juce::Time(), now) });
    }

    return result;
}

juce::StringArray MainComponent::rotationTags()
{
    juce::StringArray tags;

    if (auto* lib = libraryPanel->getLibrary())
    {
        for (auto& t : lib->getTopics())
        {
            if (! t.inRotation)
                continue;

            for (auto& tag : t.tags)
                if (! hasTag (tags, tag))
                    tags.add (tag);

            for (auto& r : t.resources)
                for (auto& tag : r.tags)
                    if (! hasTag (tags, tag))
                        tags.add (tag);
        }
    }

    tags.sortNatural();
    return tags;
}

PlanList* MainComponent::savedPlans()
{
    auto* lib = libraryPanel->getLibrary();

    if (lib == nullptr)
    {
        planList.reset();
        return nullptr;
    }

    const auto file = lib->getRoot().getChildFile (PlanList::folderName).getChildFile (PlanList::fileName);

    if (planList == nullptr || planList->getFile() != file)
        planList = std::make_unique<PlanList> (lib->getRoot());
    else
        planList->reloadIfChanged();

    return planList.get();
}

juce::String MainComponent::topicTitle (const juce::String& topicId)
{
    auto* lib = libraryPanel->getLibrary();
    auto* topic = lib != nullptr && topicId.isNotEmpty() ? lib->findTopic (topicId) : nullptr;

    if (topic == nullptr)
        return {};

    return topic->title.isNotEmpty() ? topic->title : juce::String ("(untitled)");
}

void MainComponent::openSessionPlanner (const juce::String& tag, const juce::String& planId)
{
    auto planner = std::make_unique<SessionPlanner> ([this] (const juce::String& t) { return rotationCandidates (t); },
                                                     [this] (const juce::String& id) { return topicTitle (id); },
                                                     savedPlans(), rotationTags(), planMinutes, tag, planId);
    planner->onCancel = [this]
    {
        juce::MessageManager::callAsync ([safe = SafePointer<MainComponent> (this)]
        {
            if (safe != nullptr)
            {
                safe->closeOverlay();
                safe->todayPanel->refresh();   // plans may have been saved, renamed or deleted
            }
        });
    };
    planner->onStart = [this] (std::vector<SessionSlot> slots, int minutes, const juce::String&)
    {
        planMinutes = minutes;

        // Not from inside the planner's own button click: starting closes (deletes) the planner.
        juce::MessageManager::callAsync ([safe = SafePointer<MainComponent> (this), slots]
        {
            if (safe != nullptr)
                safe->startSession (slots);
        });
    };
    showOverlay (tr ("Plan a practice session"), std::move (planner));
}

void MainComponent::startSavedPlan (const juce::String& planId)
{
    auto* plans = savedPlans();
    const auto* plan = plans != nullptr ? plans->find (planId) : nullptr;

    if (plan == nullptr)
        return;

    juce::Random random;
    const auto all = slotsFromPlan (*plan, [this] (const juce::String& id) { return topicTitle (id); },
                                    [this] (const juce::String& t) { return rotationCandidates (t); }, random);
    auto playable = playableSlots (all);

    if (playable.empty() || playable.size() < all.size())
    {
        // Something is missing: show the plan so it can be fixed (or started without those slots).
        openSessionPlanner ({}, planId);
        return;
    }

    startSession (playable);
}

void MainComponent::startSession (std::vector<SessionSlot> slots)
{
    closeOverlay();

    if (slots.empty())
        return;

    session.start (slots);
    practiseTopic (slots.front().topicId);
    updatePractisingButton();
    todayPanel->refresh();
}

void MainComponent::sessionNext()
{
    if (session.next())
    {
        if (const auto* slot = session.getCurrent())
            practiseTopic (slot->topicId);
    }
    else
    {
        showTab (todayPanel.get());   // the session is over: the Today tab shows the summary
    }

    updatePractisingButton();
    todayPanel->refresh();
}

void MainComponent::sessionExtend()
{
    session.extend (5);
    updatePractisingButton();
}

void MainComponent::sessionEnd()
{
    session.stop();
    updatePractisingButton();
    todayPanel->refresh();
}

void MainComponent::showTopicHistory (const juce::String& topicId)
{
    if (topicId == TopicHistory::allTopicsId)
    {
        showAllHistory();
        return;
    }

    auto* lib = libraryPanel->getLibrary();
    auto* topic = lib != nullptr ? lib->findTopic (topicId) : nullptr;

    if (topic == nullptr || practiceLog == nullptr)
        return;

    tracker.flush();   // include what you're playing right now

    std::vector<TakeRow> takes;

    for (auto& r : topic->resources)
    {
        if (! r.isTake)
            continue;

        TakeRow row;
        row.file = topic->getFile (r);
        row.when = row.file.getCreationTime();
        row.title = tr ("no backing");

        if (const auto info = TakeInfo::load (row.file))
        {
            if (info->recorded != juce::Time())
                row.when = info->recorded;

            row.seconds = info->lengthSeconds;

            if (info->songName.isNotEmpty() && info->timeline.usesSong())
                row.title = info->songName;
            else if (info->youTubeTitle.isNotEmpty())
                row.title = info->youTubeTitle + " (YouTube)";
        }

        takes.push_back (row);
    }

    auto history = std::make_unique<TopicHistory> (*practiceLog, topicId, std::move (takes));
    history->onOpenTake = [this] (const juce::File& f)
    {
        // Not from inside the history's own click: opening closes (deletes) the overlay.
        juce::MessageManager::callAsync ([safe = SafePointer<MainComponent> (this), f]
        {
            if (safe != nullptr)
            {
                safe->closeOverlay();
                safe->openAudioFile (f);
            }
        });
    };
    history->onEditEntry = [this, topicId] (const juce::String& entryId)
    {
        // Not from inside the history's own click: showing the editor deletes the history overlay.
        juce::MessageManager::callAsync ([safe = SafePointer<MainComponent> (this), entryId, topicId]
        {
            if (safe != nullptr)
                safe->editLogEntry (entryId, topicId);
        });
    };
    history->onAddTime = [this, topicId]
    {
        juce::MessageManager::callAsync ([safe = SafePointer<MainComponent> (this), topicId]
        {
            if (safe != nullptr)
                safe->addLogTime (topicId, topicId);
        });
    };
    showOverlay (tr ("History: {title}", topic->title), std::move (history));
}

void MainComponent::showAllHistory()
{
    if (practiceLog == nullptr)
        return;

    tracker.flush();   // include what you're playing right now

    std::map<juce::String, juce::String> titles;

    if (auto* lib = libraryPanel->getLibrary())
        for (auto& t : lib->getTopics())
            titles[t.id] = t.title.isNotEmpty() ? t.title : tr ("(untitled)");

    const juce::String allId (TopicHistory::allTopicsId);
    auto history = std::make_unique<TopicHistory> (*practiceLog, allId, std::vector<TakeRow> {}, titles);

    history->onShowTopic = [this] (const juce::String& id)
    {
        // Not from inside the history's own click: showing another history deletes this one.
        juce::MessageManager::callAsync ([safe = SafePointer<MainComponent> (this), id]
        {
            if (safe != nullptr)
                safe->showTopicHistory (id);
        });
    };
    history->onEditEntry = [this, allId] (const juce::String& entryId)
    {
        juce::MessageManager::callAsync ([safe = SafePointer<MainComponent> (this), entryId, allId]
        {
            if (safe != nullptr)
                safe->editLogEntry (entryId, allId);
        });
    };
    history->onAddTime = [this, allId]
    {
        juce::MessageManager::callAsync ([safe = SafePointer<MainComponent> (this), allId]
        {
            if (safe != nullptr)
                safe->addLogTime ({}, allId);
        });
    };
    showOverlay (tr ("History: all topics"), std::move (history));
}

void MainComponent::editLogEntry (const juce::String& entryId, const juce::String& historyTopicId)
{
    if (practiceLog == nullptr)
        return;

    tracker.flush();
    const auto* entry = practiceLog->find (entryId);

    if (entry == nullptr)
        return;

    const auto* current = tracker.getCurrent();
    auto editor = std::make_unique<EntryEditor> (*entry, current != nullptr && current->id == entryId, logTopicChoices());
    auto* editorPtr = editor.get();

    auto done = [this, historyTopicId]
    {
        juce::MessageManager::callAsync ([safe = SafePointer<MainComponent> (this), historyTopicId]
        {
            if (safe == nullptr)
                return;

            safe->todayPanel->refresh();

            if (historyTopicId.isNotEmpty())
                safe->showTopicHistory (historyTopicId);
            else
                safe->closeOverlay();
        });
    };

    editor->onCancel = done;
    editor->onSave = [this, entryId, editorPtr, done] (juce::Time start, double played, const juce::String& note)
    {
        const auto topicId = editorPtr->getTopicId();
        const auto* before = practiceLog != nullptr ? practiceLog->find (entryId) : nullptr;
        const auto moved = before != nullptr && before->topicId != topicId;

        if (practiceLog != nullptr)
            practiceLog->editEntry (entryId, start, played, note, std::make_pair (topicId, editorPtr->getTopicTitle()));

        juce::Logger::writeToLog ("Practice log: entry corrected (" + formatPracticeDuration (played)
                                  + (moved ? (topicId.isEmpty() ? ", moved to free practice" : ", moved to another topic") : "")
                                  + ")");
        done();
    };
    editor->onDelete = [this, entryId, done]
    {
        if (practiceLog != nullptr)
            practiceLog->deleteEntry (entryId);

        juce::Logger::writeToLog ("Practice log: entry deleted");
        done();
    };

    showOverlay (tr ("Practice entry"), std::move (editor));
}

void MainComponent::offerAddToInbox (const juce::URL& song)
{
    auto* lib = libraryPanel->getLibrary();

    if (lib == nullptr)
        return;

    const auto original = song.isLocalFile() ? song.getLocalFile() : juce::File();

    if (original != juce::File() && original.isAChildOf (lib->getRoot()))
        return;   // already in the library

    const auto key = song.toString (false);

    if (inboxDeclined.contains (key))
        return;

    const auto name = original != juce::File() ? original.getFileName() : juce::URL::removeEscapeChars (song.getFileName());
    auto options = juce::MessageBoxOptions{}
                       .withIconType (juce::MessageBoxIconType::QuestionIcon)
                       .withTitle (tr ("Add to your library?"))
                       .withMessage (tr ("\"{name}\" isn't in your library folder.\n\n"
                                         "Add a copy to the Topics Inbox? It then syncs to your other devices, and its stems "
                                         "are kept next to it (stems you already made for it move along).", name))
                       .withButton (tr ("Add to Inbox"), 1)
                       .withButton (tr ("Not now"), 0)
                       .withAssociatedComponent (this);

    juce::AlertWindow::showAsync (options, [safe = SafePointer<MainComponent> (this), song, original, key, name] (int result)
    {
        if (safe == nullptr)
            return;

        if (result != 1)
        {
            safe->inboxDeclined.add (key);
            return;
        }

        auto* library = safe->libraryPanel->getLibrary();

        if (library == nullptr)
            return;

        if (safe->practicePanel->isSeparatingStems())
            juce::Logger::writeToLog ("Stems are still being made: they stay in the app's data folder for the original file");

        const auto copy = library->addToInbox (song);

        if (copy == juce::File())
        {
            juce::Logger::writeToLog ("Could not copy " + name + " into the library");
            safe->practicePanel->showNote (tr ("Could not copy the song into the library (details in the log)"));
            return;
        }

        juce::Logger::writeToLog ("Song added to the Inbox: " + copy.getFullPathName());

        // The loaded song now is the copy (unless another song was opened meanwhile).
        if (safe->practicePanel->getSongFile() == original)
            safe->practicePanel->songCopiedTo (copy);

        safe->practicePanel->showNote (tr ("Added to the Inbox: move it into a topic from the Topics tab"));
        safe->libraryPanel->checkForChanges();
    });
}

std::vector<std::pair<juce::String, juce::String>> MainComponent::logTopicChoices() const
{
    auto* lib = libraryPanel->getLibrary();

    if (lib == nullptr)
        return {};

    std::vector<std::pair<juce::String, juce::String>> choices { { {}, tr ("Free practice") } }, topics;

    for (auto& t : lib->getTopics())
        topics.push_back ({ t.id, t.title.isNotEmpty() ? t.title : tr ("(untitled)") });

    std::sort (topics.begin(), topics.end(), [] (const auto& a, const auto& b) { return a.second.compareNatural (b.second) < 0; });
    choices.insert (choices.end(), topics.begin(), topics.end());
    return choices;
}

void MainComponent::addLogTime (const juce::String& topicId, const juce::String& historyTopicId)
{
    auto* lib = libraryPanel->getLibrary();

    if (practiceLog == nullptr || lib == nullptr)
        return;

    PracticeEntry defaults;
    const auto now = juce::Time::getCurrentTime();
    defaults.start = juce::Time (now.getYear(), now.getMonth(), now.getDayOfMonth(), now.getHours(), now.getMinutes(), 0, 0, true);
    std::vector<std::pair<juce::String, juce::String>> choices;

    if (topicId.isNotEmpty())
    {
        if (auto* t = lib->findTopic (topicId))
        {
            defaults.topicId = t->id;
            defaults.topicTitle = t->title;
        }
    }
    else
    {
        defaults.topicId = tracker.getActiveTopicId();
        choices = logTopicChoices();
    }

    auto editor = std::make_unique<EntryEditor> (EntryEditor::NewEntry {}, defaults, std::move (choices));
    auto* editorPtr = editor.get();

    auto done = [this, historyTopicId]
    {
        juce::MessageManager::callAsync ([safe = SafePointer<MainComponent> (this), historyTopicId]
        {
            if (safe == nullptr)
                return;

            safe->todayPanel->refresh();

            if (historyTopicId.isNotEmpty())
                safe->showTopicHistory (historyTopicId);
            else
                safe->closeOverlay();
        });
    };

    editor->onCancel = done;
    editor->onSave = [this, editorPtr, done] (juce::Time start, double played, const juce::String& note)
    {
        PracticeEntry e;
        e.id = juce::Uuid().toDashedString();
        e.topicId = editorPtr->getTopicId();
        e.topicTitle = e.topicId.isNotEmpty() ? editorPtr->getTopicTitle() : juce::String();
        e.start = start;
        e.end = start + juce::RelativeTime::seconds (played);
        e.playedSeconds = played;
        e.note = note;
        e.manual = true;

        if (auto* lib = libraryPanel->getLibrary())
            if (auto* t = lib->findTopic (e.topicId))
                e.noGuitar = t->noGuitar;

        if (practiceLog != nullptr)
            practiceLog->save (e);

        juce::Logger::writeToLog ("Practice log: " + formatPracticeDuration (played) + " added by hand"
                                  + (e.topicTitle.isNotEmpty() ? " to " + e.topicTitle : juce::String()));
        done();
    };

    showOverlay (tr ("Add practice time"), std::move (editor));
}

void MainComponent::layoutYouTube()
{
    if (youtube == nullptr || overlay == nullptr || practicePanel == nullptr)
        return;

    if (! youtube->hasVideo() || ! practicePanel->isYouTubeMode())
    {
        youtube->setVisible (false);
        return;
    }

    const auto practiceShowing = isTabShowing (practicePanel.get()) && ! overlay->isVisible();
    auto compact = youtube->isCompact();

    // Leaving the Practice tab while the video plays: keep it going in the floating player.
    if (! compact && ! practiceShowing && youtube->getState().playing)
    {
        compact = true;
        youTubeAutoCompact = true;
    }

    // ...and dock it again when coming back, unless you asked for the compact player yourself.
    if (compact && youTubeAutoCompact && practiceShowing)
    {
        compact = false;
        youTubeAutoCompact = false;
    }

    if (compact != youtube->isCompact())
    {
        if (! compact)
            lastCompactBounds = youtube->getBounds();

        youtube->setCompact (compact);

        if (compact)
            youtube->setBounds (lastCompactBounds.isEmpty() ? defaultCompactBounds() : lastCompactBounds);
    }

    if (compact)
    {
        // Keep it inside the window (after a resize, for instance).
        auto b = youtube->getBounds();
        b = b.constrainedWithin (getLocalBounds());

        if (b != youtube->getBounds())
            youtube->setBounds (b);

        if (! youtube->isVisible())
        {
            youtube->setVisible (true);
            youtube->toFront (false);
        }
    }
    else if (practiceShowing)
    {
        const auto area = getLocalArea (practicePanel.get(), practicePanel->getVideoArea());

        if (youtube->getBounds() != area)
            youtube->setBounds (area);

        youtube->setVisible (! area.isEmpty());
    }
    else
    {
        youtube->setVisible (false);   // paused on another tab or under an overlay
    }
}

//==============================================================================
juce::File MainComponent::takeFolder() const
{
    // The topic you're practising, else the library's Inbox, else a Recordings folder next to the Loops.
    if (auto* lib = libraryPanel->getLibrary())
    {
        if (auto* topic = lib->findTopic (tracker.getActiveTopicId()))
            return topic->folder;

        return lib->getRoot();
    }

   #if JUCE_IOS
    return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("Recordings");
   #else
    return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("Practice Vibes").getChildFile ("Recordings");
   #endif
}

void MainComponent::toggleRecording()
{
    if (engine.recorder->isRecording())
        stopRecording();
    else
        startRecording();
}

void MainComponent::startRecording()
{
    auto* device = engine.deviceManager.getCurrentAudioDevice();

    if (device == nullptr || device->getActiveInputChannels().isZero())
    {
        recordMessage = tr ("No audio input");
        recordMessageCountdown = 30;
        juce::Logger::writeToLog ("Can't record a take: no audio input is open (see Audio settings)");
        return;
    }

    recordingFolder = takeFolder();
    recordingFile = recordingFolder.getChildFile (TakeInfo::folderName)
                                   .getChildFile ("recording-" + juce::Uuid().toDashedString().substring (0, 8) + ".flac");

    // What you're playing along to (for the file name and for replaying in step later).
    recordingInfo = {};
    recordingInfo.recorded = juce::Time::getCurrentTime();
    recordingInfo.topicId = tracker.getActiveTopicId();
    recordingDemo = teaching;

    if (practicePanel->isYouTubeMode())
    {
        const auto setup = practicePanel->captureSetup();
        recordingInfo.youTubeId = setup.youTubeId;
        recordingInfo.youTubeTitle = setup.youTubeTitle;
    }
    else if (practicePanel->getSongFile() != juce::File())
    {
        auto* lib = libraryPanel->getLibrary();
        recordingInfo.songPath = PracticeSetup::portablePath (practicePanel->getSongFile(), lib != nullptr ? lib->getRoot() : juce::File());
        recordingInfo.songName = practicePanel->getSongFile().getFileName();
    }

    juce::String error;

    if (! engine.recorder->start (recordingFile, device->getCurrentSampleRate(), engine.looper->getCompensationSamples(), error))
    {
        recordMessage = tr ("Can't record");
        recordMessageCountdown = 30;
        juce::Logger::writeToLog ("Can't record a take: " + error);
        return;
    }

    juce::Logger::writeToLog ("Recording a take into " + recordingFolder.getFullPathName()
                              + " (latency compensation " + juce::String (engine.looper->getCompensationSamples()) + " samples)");
    updateRecordButton();
}

void MainComponent::stopRecording (bool waitForFile)
{
    auto result = engine.recorder->stop();

    if (result.file == juce::File())
        return;

    if (engine.recorder->hasDroppedAudio())
        juce::Logger::writeToLog ("Warning: the disk didn't keep up while recording - the take has gaps");

    // Very short takes are usually accidental presses: not worth a resource in the topic.
    constexpr double minimumTakeSeconds = 10.0;

    if (result.seconds < minimumTakeSeconds)
    {
        result.file.deleteFile();
        recordMessage = tr ("Too short: < {seconds} s", (int) minimumTakeSeconds);
        recordMessageCountdown = 30;
        juce::Logger::writeToLog ("Take not saved: " + juce::String (result.seconds, 1) + " s is under the "
                                  + juce::String ((int) minimumTakeSeconds) + " s minimum");
        updateRecordButton();
        return;
    }

    recordingInfo.lengthSeconds = result.seconds;
    recordingInfo.timeline = std::move (result.timeline);

    // Only name a song the take actually played along to.
    const auto what = recordingInfo.timeline.usesSong() ? recordingInfo.songName : recordingInfo.youTubeTitle;
    auto base = TakeInfo::makeFileName (recordingInfo.recorded, what);

    if (recordingDemo && base.startsWith ("Take "))
        base = "Demo " + base.substring (5);    // recorded during a lesson: the teacher's demo
    const auto folder = recordingFolder;
    auto uniqueFile = [folder, base] (const juce::String& extension)
    {
        auto f = folder.getChildFile (base + extension);

        for (int n = 2; f.exists(); ++n)
            f = folder.getChildFile (base + " (" + juce::String (n) + ")" + extension);

        return f;
    };

    // Recorded as FLAC (safe in real time), kept as a small AAC .m4a: encoding takes a moment, so off the UI thread
    // (except when the app is closing).
    auto finish = [recorded = result.file, target = uniqueFile (".m4a"), flacTarget = uniqueFile (".flac"), info = recordingInfo]
    {
        auto saved = target;
        auto converted = Recorder::convertToAac (recorded, target);

        if (converted.wasOk())
        {
            recorded.deleteFile();
        }
        else
        {
            target.deleteFile();
            saved = recorded.moveFileTo (flacTarget) ? flacTarget : recorded;   // keep it rather than lose it
        }

        info.save (saved);
        return std::make_pair (saved, converted);
    };

    auto report = [this, seconds = result.seconds, usesSong = recordingInfo.timeline.usesSong(),
                   songName = recordingInfo.songName] (const juce::File& saved, const juce::Result& converted)
    {
        if (converted.failed())
            juce::Logger::writeToLog ("Could not make an .m4a of the take (" + converted.getErrorMessage() + "): kept as FLAC");

        juce::Logger::writeToLog ("Saved take " + saved.getFileName() + " (" + juce::String (seconds, 1) + " s, "
                                  + juce::String (saved.getSize() / 1024) + " KB"
                                  + (usesSong ? ", in step with " + songName : juce::String()) + ") to "
                                  + saved.getParentDirectory().getFullPathName());
        recordMessage = tr ("Take saved");
        recordMessageCountdown = 30;
        libraryPanel->checkForChanges();
        updateRecordButton();
    };

    if (waitForFile)
    {
        const auto [saved, converted] = finish();
        report (saved, converted);
        return;
    }

    recordMessage = tr ("Saving...");
    recordMessageCountdown = 600;
    updateRecordButton();

    juce::Thread::launch ([finish, report, safe = SafePointer<MainComponent> (this)]
    {
        const auto [saved, converted] = finish();

        juce::MessageManager::callAsync ([safe, report, saved = saved, converted = converted]
        {
            if (safe != nullptr)
                report (saved, converted);
        });
    });
}

void MainComponent::updateRecordButton()
{
    juce::String text;
    bool showsRec = false;

    if (engine.recorder->isRecording())
    {
        const auto seconds = juce::roundToInt (engine.recorder->getRecordedSeconds());
        text = juce::String (juce::CharPointer_UTF8 ("\xe2\x96\xa0 ")) + juce::String (seconds / 60) + ":"
             + juce::String (seconds % 60).paddedLeft ('0', 2);
        recordButton.setColour (juce::TextButton::buttonColourId, theme::record());
        recordButton.setColour (juce::TextButton::textColourOffId, juce::Colours::white);
    }
    else
    {
        recordButton.removeColour (juce::TextButton::buttonColourId);
        recordButton.setColour (juce::TextButton::textColourOffId, theme::record());   // a red "Rec"

        if (recordMessageCountdown > 0)
        {
            --recordMessageCountdown;
            text = recordMessage;
        }
        else
        {
            text = tr ("Rec");       // with the red dot icon
            showsRec = true;
        }
    }

    icons::setIcon (recordButton, showsRec ? icons::Icon::record : icons::Icon::none, false);

    if (recordButton.getButtonText() != text)
        recordButton.setButtonText (text);
}

void MainComponent::updateSceneButton()
{
    auto& chain = *engine.chain;
    const auto sceneMode = engine.footswitch->getMode() == Footswitch::sceneMode;
    const auto visible = chain.hasSavedScenes() || sceneMode;

    if (sceneButton.isVisible() != visible)
    {
        sceneButton.setVisible (visible);
        resized();
    }

    if (! visible)
        return;

    const auto current = chain.getCurrentScene();
    const auto text = current >= 0 ? juce::String (current + 1) + "  " + chain.getSceneName (current) : tr ("Scenes");

    if (sceneButton.getButtonText() != text)
        sceneButton.setButtonText (text);

    if (sceneButton.getToggleState() != sceneMode)
        sceneButton.setToggleState (sceneMode, juce::dontSendNotification);     // lit = the pedal plays scenes
}

void MainComponent::showSceneMenu()
{
    auto& chain = *engine.chain;
    juce::PopupMenu menu;

    for (int i = 0; i < PluginChain::numScenes; ++i)
        menu.addItem (juce::String (i + 1) + "  " + (chain.isSceneSaved (i) ? chain.getSceneName (i) : tr ("empty")),
                      chain.isSceneSaved (i), chain.getCurrentScene() == i,
                      [this, i] { engine.chain->recallScene (i); });

    menu.addSeparator();
    menu.addSectionHeader (tr ("Footswitch"));

    for (auto mode : { Footswitch::looperMode, Footswitch::sceneMode })
        menu.addItem (Footswitch::modeName (mode), true, engine.footswitch->getMode() == mode,
                      [this, mode] { engine.footswitch->setMode (mode); });

    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (sceneButton));
}

void MainComponent::openAudioFile (const juce::File& file)
{
    if (const auto info = TakeInfo::load (file))
    {
        if (info->timeline.usesSong() && info->songPath.isNotEmpty())
        {
            auto* lib = libraryPanel->getLibrary();
            const auto song = PracticeSetup::resolvePath (info->songPath, lib != nullptr ? lib->getRoot() : juce::File());

            if (song.existsAsFile())
            {
                practicePanel->openTake (song, file, *info);
                showTab (practicePanel.get());
                return;
            }

            juce::Logger::writeToLog ("The take's song (" + info->songPath + ") wasn't found: playing the take on its own");
        }
    }

    practicePanel->loadSong (juce::URL (file));
    showTab (practicePanel.get());
}

//==============================================================================
void MainComponent::openAudioSettings()
{
    auto selector = std::make_unique<juce::AudioDeviceSelectorComponent> (engine.deviceManager,
                                                                          0, 8,    // inputs
                                                                          0, 8,    // outputs
                                                                          true,    // MIDI inputs
                                                                          false, false, false);

    // The selector's own "Bluetooth MIDI" button opens JUCE's dialogue: send it to ours instead (async: the
    // settings overlay, button included, is replaced by the Bluetooth one).
   #if JUCE_IOS
    {
        std::function<void (juce::Component&)> rewire = [&] (juce::Component& c)
        {
            for (auto* child : c.getChildren())
            {
                if (auto* b = dynamic_cast<juce::TextButton*> (child); b != nullptr && b->getButtonText().containsIgnoreCase ("Bluetooth"))    // JUCE's TRANS ("Bluetooth MIDI"): translations must keep "Bluetooth"
                    b->onClick = [safe = juce::Component::SafePointer<MainComponent> (this)]
                    {
                        juce::MessageManager::callAsync ([safe] { if (safe != nullptr) safe->openBluetoothMidi(); });
                    };

                rewire (*child);
            }
        };

        rewire (*selector);
    }
   #endif

    // A card: "Display" (theme, Log tab) on top, so the theme menu has room to open downwards,
    // then "Audio and MIDI" with JUCE's device selector.
    struct Settings final : public juce::Component,
                            private juce::Timer
    {
        Settings (std::unique_ptr<juce::Component> s, bool logShown, std::function<void (bool)> onLog,
                  std::function<InputInfo()> getInput, std::function<PracticeTiming (const juce::String&)> getTiming,
                  std::function<void (const juce::String&, PracticeTiming)> setTiming,
                  std::function<juce::StringArray()> getMidiInputs, std::function<juce::String()> getMidiDevice,
                  std::function<void (const juce::String&)> setMidiDevice,
                  bool teacher, std::function<void (bool)> onTeacher, std::function<void()> onAbout)
            : selector (std::move (s)), currentInput (std::move (getInput)), timingFor (std::move (getTiming)),
              onTiming (std::move (setTiming)), midiInputs (std::move (getMidiInputs)), midiDeviceFor (std::move (getMidiDevice)),
              onMidiDevice (std::move (setMidiDevice))
        {
            aboutButton.setTooltip (tr ("Version, licences, links and diagnostic info"));
            aboutButton.onClick = std::move (onAbout);
            addAndMakeVisible (aboutButton);

            // Which MIDI input's notes count as playing (a MIDI keyboard; the footswitch's messages never count).
            midiLabel.setText (tr ("MIDI notes"), juce::dontSendNotification);
            midiLabel.setJustificationType (juce::Justification::centredRight);
            addAndMakeVisible (midiLabel);
            midiBox.setTooltip (tr ("Notes played on a MIDI keyboard count as practice time, like sound on the input. "
                                "Choose one device if other MIDI gear (a pad, a sequencer) sends notes too."));
            midiBox.onChange = [this]
            {
                const auto id = midiBox.getSelectedId();

                if (id == 1)
                    onMidiDevice (PracticeInputSettings::anyMidi);
                else if (id == 2)
                    onMidiDevice (PracticeInputSettings::noMidi);
                else if (id > 2 && id - 3 < shownMidiInputs.size())
                    onMidiDevice (shownMidiInputs[id - 3]);
            };
            addAndMakeVisible (midiBox);

            // Practice log: how time is counted from this input (a microphone hears the room too).
            timingLabel.setText (tr ("Practice log"), juce::dontSendNotification);
            timingLabel.setJustificationType (juce::Justification::centredRight);
            addAndMakeVisible (timingLabel);

            timingBox.setTooltip (tr ("How practice time is counted with this input. A microphone also hears talking and "
                                  "other room noise, so by default it counts only between Start and Pause (Today tab)."));
            timingBox.onChange = [this]
            {
                if (shownInput.name.isNotEmpty() && timingBox.getSelectedId() > 0)
                    onTiming (shownInput.name, (PracticeTiming) (timingBox.getSelectedId() - 1));
            };
            addAndMakeVisible (timingBox);

            timingInfo.setColour (juce::Label::textColourId, theme::text().withAlpha (0.6f));
            timingInfo.setFont (juce::FontOptions (13.0f));
            timingInfo.setMinimumHorizontalScale (0.7f);
            addAndMakeVisible (timingInfo);

            updateTiming();
            updateMidi();
            startTimer (500);   // follows device changes made in the selector below

            getProperties().set ("overlayWidth", 760);
            getProperties().set ("overlayHeight", 970);

            displayHeader.setText (tr ("Display"), juce::dontSendNotification);
            audioHeader.setText (tr ("Audio and MIDI"), juce::dontSendNotification);
            for (auto* h : { &displayHeader, &audioHeader })
            {
                theme::styleHeader (*h);
                h->setColour (juce::Label::textColourId, theme::text());
                addAndMakeVisible (*h);
            }

            addAndMakeVisible (*selector);
            logToggle.setToggleState (logShown, juce::dontSendNotification);
            logToggle.setTooltip (tr ("A tab with everything the app writes to its log, for troubleshooting"));
            logToggle.onClick = [this, onLog] { onLog (logToggle.getToggleState()); };
            addAndMakeVisible (logToggle);

            teacherToggle.setToggleState (teacher, juce::dontSendNotification);
            teacherToggle.setTooltip (tr ("Shows a Teaching switch in the top bar: during a lesson the app works as usual "
                                      "but nothing goes to your practice log"));
            teacherToggle.onClick = [this, onTeacher] { onTeacher (teacherToggle.getToggleState()); };
            addAndMakeVisible (teacherToggle);

            themeLabel.setText (tr ("Theme"), juce::dontSendNotification);
            themeLabel.setJustificationType (juce::Justification::centredRight);
            addAndMakeVisible (themeLabel);

            // Ids: 1 + theme::Mode
            themeBox.addItem (tr ("Dark"), 1 + (int) theme::Mode::dark);
            themeBox.addItem (tr ("Light"), 1 + (int) theme::Mode::light);
           #if JUCE_MAC || JUCE_IOS
            themeBox.addItem (tr ("Follow the system (Appearance setting)"), 1 + (int) theme::Mode::system);
           #elif JUCE_LINUX
            themeBox.addItem (tr ("Follow the system (desktop colour scheme)"), 1 + (int) theme::Mode::system);
           #else
            themeBox.addItem (tr ("Follow the system (Windows app mode)"), 1 + (int) theme::Mode::system);
           #endif
            themeBox.setSelectedId (1 + (int) theme::getMode(), juce::dontSendNotification);
            themeBox.onChange = [this]
            {
                const auto mode = (theme::Mode) (themeBox.getSelectedId() - 1);
                saveUiSetting ("theme", theme::modeName (mode));
                theme::setMode (mode);
            };
            addAndMakeVisible (themeBox);

            // Language: id 1 = follow the device, then one id per available language. Applies at the next start.
            languageLabel.setText (tr ("Language"), juce::dontSendNotification);
            languageLabel.setJustificationType (juce::Justification::centredRight);
            addAndMakeVisible (languageLabel);

            const auto languages = i18n::availableLanguages (getAppDataFolder());
            languageCodes = languages.getAllKeys();
            languageBox.addItem (tr ("Device language"), 1);

            for (int i = 0; i < languageCodes.size(); ++i)
                languageBox.addItem (languages[languageCodes[i]], i + 2);

            juce::String chosen;

            if (auto ui = juce::parseXML (getUiSettingsFile()))
                chosen = ui->getStringAttribute ("language");

            languageBox.setSelectedId (chosen.isEmpty() || ! languageCodes.contains (chosen) ? 1 : languageCodes.indexOf (chosen) + 2,
                                       juce::dontSendNotification);
            languageBox.setTooltip (tr ("The language of the app. Words musicians use everywhere (Looper, Loop) and note names stay as they are."));
            languageBox.onChange = [this]
            {
                const auto id = languageBox.getSelectedId();
                saveUiSetting ("language", id >= 2 ? languageCodes[id - 2] : juce::String());
                languageInfo.setText (tr ("Restart the app to apply the new language."), juce::dontSendNotification);
            };
            addAndMakeVisible (languageBox);

            languageInfo.setColour (juce::Label::textColourId, theme::text().withAlpha (0.6f));
            languageInfo.setFont (juce::FontOptions (13.0f));
            languageInfo.setMinimumHorizontalScale (0.7f);
            addAndMakeVisible (languageInfo);
        }

        void paint (juce::Graphics& g) override
        {
            theme::paintCard (g, getLocalBounds().toFloat().reduced (1.0f));
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (20, 16);
            auto headerRow = r.removeFromTop (30);
            aboutButton.setBounds (headerRow.removeFromRight (juce::jmin (220, headerRow.getWidth() / 2)));
            displayHeader.setBounds (headerRow);
            r.removeFromTop (6);

            auto row = r.removeFromTop (40).reduced (0, 4);
            logToggle.setBounds (row.removeFromRight (juce::jmin (180, row.getWidth() / 4)));
            teacherToggle.setBounds (row.removeFromRight (juce::jmin (110, row.getWidth() / 4)));
            row.removeFromRight (12);
            themeLabel.setBounds (row.removeFromLeft (110));
            row.removeFromLeft (10);
            themeBox.setBounds (row.removeFromLeft (juce::jmin (340, row.getWidth())));

            auto languageRow = r.removeFromTop (40).reduced (0, 4);
            languageLabel.setBounds (languageRow.removeFromLeft (110));
            languageRow.removeFromLeft (10);
            languageBox.setBounds (languageRow.removeFromLeft (juce::jmin (340, languageRow.getWidth())));
            languageRow.removeFromLeft (12);
            languageInfo.setBounds (languageRow);

            r.removeFromTop (18);
            audioHeader.setBounds (r.removeFromTop (30));
            r.removeFromTop (6);

            auto timingRow = r.removeFromTop (40).reduced (0, 4);
            timingLabel.setBounds (timingRow.removeFromLeft (110));
            timingRow.removeFromLeft (10);
            timingBox.setBounds (timingRow.removeFromLeft (juce::jmin (420, timingRow.getWidth())));
            timingInfo.setBounds (r.removeFromTop (22).withTrimmedLeft (120));

            auto midiRow = r.removeFromTop (40).reduced (0, 4);
            midiLabel.setBounds (midiRow.removeFromLeft (110));
            midiRow.removeFromLeft (10);
            midiBox.setBounds (midiRow.removeFromLeft (juce::jmin (420, midiRow.getWidth())));
            r.removeFromTop (8);

            selector->setBounds (r);
        }

        void timerCallback() override   { updateTiming(); updateMidi(); }

        void updateMidi()
        {
            auto inputs = midiInputs();
            const auto chosen = midiDeviceFor();

            if (chosen.isNotEmpty() && chosen != PracticeInputSettings::noMidi && ! inputs.contains (chosen))
                inputs.add (chosen);    // remembered while unplugged

            if (inputs == shownMidiInputs && chosen == shownMidiDevice && midiBox.getNumItems() > 0)
                return;

            shownMidiInputs = inputs;
            shownMidiDevice = chosen;
            midiBox.clear (juce::dontSendNotification);
            midiBox.addItem (tr ("From any MIDI input"), 1);
            midiBox.addItem (tr ("Don't count MIDI notes"), 2);

            for (int i = 0; i < inputs.size(); ++i)
                midiBox.addItem (midiInputs().contains (inputs[i]) ? tr ("Only from {device}", inputs[i]) : tr ("Only from {device} (not connected)", inputs[i]), i + 3);

            midiBox.setSelectedId (chosen == PracticeInputSettings::anyMidi ? 1
                                   : chosen == PracticeInputSettings::noMidi ? 2
                                   : inputs.indexOf (chosen) + 3, juce::dontSendNotification);
        }

        void updateTiming()
        {
            const auto info = currentInput();

            if (info.kind == shownInput.kind && info.name == shownInput.name && timingBox.getNumItems() > 0)
                return;

            shownInput = info;
            timingBox.clear (juce::dontSendNotification);

            if (info.kind == InputKind::none)
            {
                timingBox.setTextWhenNothingSelected (tr ("No audio input open"));
                timingBox.setEnabled (false);
                timingInfo.setText (tr ("MIDI keyboard notes still count as playing"), juce::dontSendNotification);
                return;
            }

            const auto mic = info.kind == InputKind::microphone;
            timingBox.addItem (mic ? tr ("Default for this input: with Start / Pause") : tr ("Default for this input: automatic"), 1 + (int) PracticeTiming::byInputType);
            timingBox.addItem (tr ("Automatic: count the time I play"), 1 + (int) PracticeTiming::automatic);
            timingBox.addItem (tr ("Only between Start and Pause (Today tab)"), 1 + (int) PracticeTiming::startButton);
            timingBox.addItem (tr ("Only MIDI keyboard notes (ignore the sound)"), 1 + (int) PracticeTiming::midiNotes);
            timingBox.setSelectedId (1 + (int) timingFor (info.name), juce::dontSendNotification);
            timingBox.setEnabled (true);
            timingInfo.setText (mic ? tr ("\"{name}\" looks like a microphone: it hears the room too", info.name)
                                    : tr ("\"{name}\" looks like an audio interface", info.name),
                                juce::dontSendNotification);
        }

        std::function<InputInfo()> currentInput;
        std::function<PracticeTiming (const juce::String&)> timingFor;
        std::function<void (const juce::String&, PracticeTiming)> onTiming;
        InputInfo shownInput;
        juce::Label timingLabel, timingInfo;
        juce::ComboBox timingBox;
        std::function<juce::StringArray()> midiInputs;
        std::function<juce::String()> midiDeviceFor;
        std::function<void (const juce::String&)> onMidiDevice;
        juce::StringArray shownMidiInputs;
        juce::String shownMidiDevice;
        juce::Label midiLabel;
        juce::ComboBox midiBox;

        juce::Label displayHeader, audioHeader;
        std::unique_ptr<juce::Component> selector;
        juce::ToggleButton logToggle { tr ("Show the Log tab") }, teacherToggle { tr ("I teach") };
        juce::TextButton aboutButton { tr ("About Practice Vibes") };
        juce::Label themeLabel;
        juce::ComboBox themeBox;
        juce::Label languageLabel, languageInfo;
        juce::ComboBox languageBox;
        juce::StringArray languageCodes;
    };

    showOverlay (tr ("Audio settings"), std::make_unique<Settings> (std::move (selector), isLogTabShown(),
                                                               [this] (bool shown)
                                                               {
                                                                   setLogTabShown (shown);
                                                                   saveUiSetting ("showLogTab", shown);
                                                               },
                                                               [this]
                                                               {
                                                                   updatePracticeInput();
                                                                   return practiceInput;
                                                               },
                                                               [this] (const juce::String& name) { return practiceInputSettings.get (name); },
                                                               [this] (const juce::String& name, PracticeTiming timing)
                                                               {
                                                                   practiceInputSettings.set (name, timing);
                                                                   updatePracticeInput (true);
                                                               },
                                                               [this] { return engine.midi->getEnabledInputNames(); },
                                                               [this] { return practiceInputSettings.getMidiDevice(); },
                                                               [this] (const juce::String& name)
                                                               {
                                                                   practiceInputSettings.setMidiDevice (name);
                                                                   juce::Logger::writeToLog ("Practice timing MIDI notes: "
                                                                       + (name == PracticeInputSettings::anyMidi ? juce::String ("any input")
                                                                          : name == PracticeInputSettings::noMidi ? juce::String ("off") : name));
                                                               },
                                                               teacherSetting,
                                                               [this] (bool on)
                                                               {
                                                                   setTeacherSetting (on);
                                                                   saveUiSetting ("teacher", on);
                                                               },
                                                               [safe = juce::Component::SafePointer<MainComponent> (this)]
                                                               {
                                                                   // Async: the About card replaces this overlay, button included.
                                                                   juce::MessageManager::callAsync ([safe] { if (safe != nullptr) safe->openAbout(); });
                                                               }));
}

void MainComponent::openAbout()
{
    showOverlay (tr ("About Practice Vibes"), std::make_unique<AboutPanel> ([this]
    {
        juce::String info = "Audio: ";

        if (auto* device = engine.deviceManager.getCurrentAudioDevice())
            info << device->getTypeName() << " / " << device->getName() << ", "
                 << juce::String (device->getCurrentSampleRate(), 0) << " Hz, "
                 << device->getCurrentBufferSizeSamples() << " samples, "
                 << device->getActiveInputChannels().countNumberOfSetBits() << " in / "
                 << device->getActiveOutputChannels().countNumberOfSetBits() << " out";
        else
            info << "no device open";

        return info;
    }));
}

bool MainComponent::isLogTabShown() const
{
    for (int i = 0; i < tabs.getNumTabs(); ++i)
        if (tabs.getTabContentComponent (i) == logPanel.get())
            return true;

    return false;
}

void MainComponent::setLogTabShown (bool shown)
{
    if (shown == isLogTabShown())
        return;

    if (shown)
    {
        tabs.addTab (tr ("Log"), theme::background(), logPanel.get(), false);
        return;
    }

    for (int i = tabs.getNumTabs(); --i >= 0;)
        if (tabs.getTabContentComponent (i) == logPanel.get())
        {
            if (tabs.getCurrentTabIndex() == i)
                tabs.setCurrentTabIndex (0);

            tabs.removeTab (i);
        }
}

namespace
{
    /** Desktop without a pairing window of its own (Windows, Linux): explains where the footswitch is paired,
        with a shortcut to that system page where there is one, instead of a button that seems to do nothing. */
    struct BluetoothMidiInfo final : juce::Component
    {
        BluetoothMidiInfo()
        {
            getProperties().set ("overlayWidth", 560);
            getProperties().set ("overlayHeight", 240);

            header.setText (tr ("Pair a Bluetooth MIDI device"), juce::dontSendNotification);
            theme::styleHeader (header);
            header.setColour (juce::Label::textColourId, theme::text());
            addAndMakeVisible (header);

            body.setText (
                         #if JUCE_WINDOWS
                          tr ("Windows pairs Bluetooth devices itself. Switch the footswitch on, then add it in "
                              "Windows Settings > Bluetooth & devices. Once it's paired, it shows up under MIDI inputs "
                              "in the audio settings."),
                         #else
                          tr ("Pair the footswitch in the system's Bluetooth settings. Once it's paired, it shows up "
                              "under MIDI inputs in the audio settings."),
                         #endif
                          juce::dontSendNotification);
            body.setFont (theme::textFont (16.0f));
            body.setColour (juce::Label::textColourId, theme::text());
            body.setJustificationType (juce::Justification::topLeft);
            body.setMinimumHorizontalScale (1.0f);
            addAndMakeVisible (body);

           #if JUCE_WINDOWS
            openButton.setColour (juce::TextButton::buttonColourId, theme::accent());
            openButton.setColour (juce::TextButton::textColourOffId, theme::onAccent());
            openButton.onClick = [] { juce::URL ("ms-settings:bluetooth").launchInDefaultBrowser(); };
            addAndMakeVisible (openButton);
           #endif
        }

        void paint (juce::Graphics& g) override
        {
            theme::paintCard (g, getLocalBounds().toFloat().reduced (1.0f));
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (24, 18);
            header.setBounds (r.removeFromTop (30));
            r.removeFromTop (8);
            if (openButton.isVisible())
                openButton.setBounds (r.removeFromBottom (44).removeFromLeft (240));
            body.setBounds (r.reduced (0, 4));
        }

        juce::Label header, body;
        juce::TextButton openButton { tr ("Open Bluetooth settings") };
    };
}

void MainComponent::openBluetoothMidi()
{
    // iPad: the system's device list in our own overlay card, themed like the rest of the app.
    if (auto view = createBluetoothMidiView())
    {
        showOverlay (tr ("Bluetooth MIDI"), std::move (view));
        return;
    }

    // Mac: JUCE's window with the system's device list.
    if (juce::BluetoothMidiDevicePairingDialogue::isAvailable())
    {
        juce::BluetoothMidiDevicePairingDialogue::open();
        return;
    }

    // Windows: pairing happens in Windows Settings.
    showOverlay (tr ("Bluetooth MIDI"), std::make_unique<BluetoothMidiInfo>());
}

void MainComponent::toggleTuner()
{
    if (overlay->isVisible() && dynamic_cast<TunerPanel*> (overlay->getContent()) != nullptr)
        closeOverlay();
    else
        showOverlay (tr ("Tuner"), std::make_unique<TunerPanel> (engine));
}

void MainComponent::showOverlay (const juce::String& title, std::unique_ptr<juce::Component> content)
{
    overlay->show (title, std::move (content));
}

void MainComponent::closeOverlay()
{
    if (overlay != nullptr)
        overlay->hide();
}

} // namespace pv
