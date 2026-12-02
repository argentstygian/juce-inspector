// jinspect example: a two-tab notes app wired up for the inspector.
//
// What an app does to support jinspect:
//   1. jinspect_add(<target>) in CMake (see example/CMakeLists.txt).
//   2. setComponentID on everything a script needs to find.
//   3. A jinspect::Inspector member, plus actions in place of file dialogs and any app state worth
//      reading.
#include <juce_gui_basics/juce_gui_basics.h>
#include <jinspect/jinspect.h>

class NotesPage final : public juce::Component
{
public:
    NotesPage()
    {
        setComponentID ("notes");

        editor.setComponentID ("notes.editor");
        editor.setMultiLine (true);
        editor.setReturnKeyStartsNewLine (true);
        editor.setTextToShowWhenEmpty ("Type a note...", juce::Colours::grey);
        editor.onTextChange = [this] { setSaved (false, {}); };
        addAndMakeVisible (editor);

        saveButton.setComponentID ("notes.saveButton");
        saveButton.onClick = [this] { chooseFileAndSave(); };
        addAndMakeVisible (saveButton);

        status.setComponentID ("notes.statusLabel");
        addAndMakeVisible (status);
        setSaved (false, {});
    }

    /** What the save dialog's callback calls, and what the inspector's notes.saveTo action calls. */
    bool saveTo (const juce::File& file)
    {
        if (! file.replaceWithText (editor.getText()))
        {
            status.setText ("Couldn't save to " + file.getFullPathName(), juce::dontSendNotification);
            return false;
        }

        setSaved (true, file);
        return true;
    }

    juce::var describe() const
    {
        auto state = juce::DynamicObject::Ptr (new juce::DynamicObject());
        state->setProperty ("characters", editor.getText().length());
        state->setProperty ("saved", saved);
        state->setProperty ("file", savedTo.getFullPathName());
        return state.get();
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced (12);
        auto bottom = area.removeFromBottom (28);
        saveButton.setBounds (bottom.removeFromRight (100));
        bottom.removeFromRight (8);
        status.setBounds (bottom);
        area.removeFromBottom (8);
        editor.setBounds (area);
    }

private:
    void setSaved (bool isSaved, const juce::File& file)
    {
        saved = isSaved;
        savedTo = file;
        status.setText (isSaved ? "Saved to " + file.getFullPathName() : juce::String ("Not saved"),
                        juce::dontSendNotification);
    }

    void chooseFileAndSave()
    {
        chooser = std::make_unique<juce::FileChooser> ("Save note",
                                                       juce::File::getSpecialLocation (juce::File::userDocumentsDirectory),
                                                       "*.txt");

        chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
                              [this] (const juce::FileChooser& fc)
                              {
                                  if (const auto file = fc.getResult(); file != juce::File())
                                      saveTo (file);
                              });
    }

    juce::TextEditor editor;
    juce::TextButton saveButton { "Save..." };
    juce::Label status;
    std::unique_ptr<juce::FileChooser> chooser;
    bool saved = false;
    juce::File savedTo;
};

class SettingsPage final : public juce::Component
{
public:
    SettingsPage()
    {
        setComponentID ("settings");

        volumeLabel.setComponentID ("settings.volumeLabel");
        volumeLabel.attachToComponent (&volume, true);
        volume.setComponentID ("settings.volume");
        volume.setRange (0.0, 1.0, 0.01);
        volume.setValue (0.5, juce::dontSendNotification);
        addAndMakeVisible (volume);

        sizeLabel.setComponentID ("settings.sizeLabel");
        sizeLabel.attachToComponent (&size, true);
        size.setComponentID ("settings.size");
        size.addItemList ({ "Small", "Medium", "Large" }, 1);
        size.setSelectedId (2, juce::dontSendNotification);
        addAndMakeVisible (size);

        wrap.setComponentID ("settings.wrap");
        wrap.setToggleState (true, juce::dontSendNotification);
        addAndMakeVisible (wrap);
    }

    juce::var describe() const
    {
        auto state = juce::DynamicObject::Ptr (new juce::DynamicObject());
        state->setProperty ("volume", volume.getValue());
        state->setProperty ("size", size.getText());
        state->setProperty ("wrap", wrap.getToggleState());
        return state.get();
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced (12);
        area.removeFromLeft (80);  // room for the attached labels
        volume.setBounds (area.removeFromTop (28));
        area.removeFromTop (8);
        size.setBounds (area.removeFromTop (28).withWidth (160));
        area.removeFromTop (8);
        wrap.setBounds (area.removeFromTop (28));
    }

private:
    juce::Slider volume { juce::Slider::LinearHorizontal, juce::Slider::TextBoxRight };
    juce::Label volumeLabel { {}, "Volume" };
    juce::ComboBox size;
    juce::Label sizeLabel { {}, "Size" };
    juce::ToggleButton wrap { "Wrap lines" };
};

class MainComponent final : public juce::Component
{
public:
    MainComponent()
    {
        setComponentID ("main");

        tabs.setComponentID ("main.tabs");
        tabs.addTab ("Notes", juce::Colours::transparentBlack, &notes, false);
        tabs.addTab ("Settings", juce::Colours::transparentBlack, &settings, false);

        auto& bar = tabs.getTabbedButtonBar();
        bar.setComponentID ("main.tabBar");
        bar.getTabButton (0)->setComponentID ("main.tab.notes");
        bar.getTabButton (1)->setComponentID ("main.tab.settings");
        addAndMakeVisible (tabs);

        // The names only exist in Debug builds; in Release, Inspector is an empty stub.
       #if JINSPECT_ENABLED
        inspector.addAction ("notes.saveTo", [this] (const juce::var& args)
        {
            const auto file = jinspect::fileArg (args, "file");

            if (! notes.saveTo (file))
                throw jinspect::Error { "couldn't write " + file.getFullPathName() };

            return juce::var();
        }, "Save the note, as if the file was picked in the Save dialog. Args: file");

        inspector.addState ("notes", [this] { return notes.describe(); });
        inspector.addState ("settings", [this] { return settings.describe(); });
       #endif

        setSize (520, 360);
    }

    void resized() override { tabs.setBounds (getLocalBounds()); }

private:
    NotesPage notes;
    SettingsPage settings;
    juce::TabbedComponent tabs { juce::TabbedButtonBar::TabsAtTop };

    jinspect::Inspector inspector;  // last, so it is destroyed first
};

class MainWindow final : public juce::DocumentWindow
{
public:
    explicit MainWindow (const juce::String& name)
        : DocumentWindow (name,
                          juce::Desktop::getInstance().getDefaultLookAndFeel().findColour (juce::ResizableWindow::backgroundColourId),
                          DocumentWindow::allButtons)
    {
        setUsingNativeTitleBar (true);
        setContentOwned (new MainComponent(), true);
        setResizable (true, true);
        centreWithSize (getWidth(), getHeight());
        setVisible (true);
    }

    void closeButtonPressed() override { juce::JUCEApplication::getInstance()->systemRequestedQuit(); }
};

class ExampleApplication final : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override { return JUCE_APPLICATION_NAME_STRING; }
    const juce::String getApplicationVersion() override { return JUCE_APPLICATION_VERSION_STRING; }

    void initialise (const juce::String&) override { window = std::make_unique<MainWindow> (getApplicationName()); }
    void shutdown() override { window.reset(); }

private:
    std::unique_ptr<MainWindow> window;
};

START_JUCE_APPLICATION (ExampleApplication)
