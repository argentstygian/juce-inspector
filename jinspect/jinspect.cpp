#ifdef JINSPECT_H_INCLUDED
 /* When you add this cpp file to your project, you mustn't include it in a file where you've
    already included any other headers - just put it inside a file on its own, possibly with your config
    flags preceding it, but don't include anything else. That also includes avoiding any automatic prefix
    header files that the compiler may be using.
 */
 #error "Incorrect use of JUCE cpp file"
#endif

#include "jinspect.h"

#if JINSPECT_ENABLED

#include <random>
#include <regex>
#include <typeinfo>
#include <vector>

#if JUCE_WINDOWS
 #include <process.h>
#else
 #include <sys/stat.h>
 #include <unistd.h>
#endif

#if ! defined (_MSC_VER) && __has_include (<cxxabi.h>)
 #include <cxxabi.h>
 #define JINSPECT_HAS_CXXABI 1
#else
 #define JINSPECT_HAS_CXXABI 0
#endif

#include "detail/jinspect_Describe.cpp"
#include "detail/jinspect_Http.cpp"

namespace jinspect
{
using namespace juce;
using namespace detail;

namespace
{
    constexpr int protocolVersion = 1;
    constexpr int defaultTimeoutMs = 10000;

    int currentProcessId()
    {
       #if JUCE_WINDOWS
        return (int) _getpid();
       #else
        return (int) getpid();
       #endif
    }

    /** 256 bits from the OS's secure random source. */
    String makeToken()
    {
        std::random_device device;
        uint8 bytes[32];

        for (auto& b : bytes)
            b = (uint8) (device() & 0xff);

        return String::toHexString (bytes, (int) sizeof (bytes), 0);
    }

    void restrictToOwner (const File& f, bool isDirectory)
    {
       #if JUCE_WINDOWS
        ignoreUnused (f, isDirectory);  // %TEMP% is already private to the user.
       #else
        ::chmod (f.getFullPathName().toRawUTF8(), isDirectory ? 0700 : 0600);
       #endif
    }

    bool parseBool (const String& text)
    {
        const auto t = text.trim().toLowerCase();

        if (t == "true" || t == "1" || t == "on" || t == "yes")    return true;
        if (t == "false" || t == "0" || t == "off" || t == "no")   return false;

        fail ("expected true or false, got " + text.quoted());
    }

    bool isNumber (const String& text)
    {
        const auto t = text.trim();
        return t.isNotEmpty() && t.containsOnly ("0123456789.-+eE");
    }

    void checkUsable (Component& c, bool force)
    {
        if (force)
            return;

        if (! c.isEnabled())
            fail (classNameOf (c) + " #" + c.getComponentID() + " is disabled (pass force to act anyway)");

        if (! c.isShowing())
            fail (classNameOf (c) + " #" + c.getComponentID() + " is not showing (pass force to act anyway)");
    }

    void setValue (Component& c, const var& value, bool force)
    {
        const auto text = value.toString();

        if (auto* slider = dynamic_cast<Slider*> (&c))
        {
            if (! isNumber (text))
                fail ("a slider value must be a number, got " + text.quoted());

            slider->setValue (text.getDoubleValue(), sendNotificationSync);
        }
        else if (auto* editor = dynamic_cast<TextEditor*> (&c))
        {
            if (editor->isReadOnly() && ! force)
                fail ("the text editor is read-only (pass force to set it anyway)");

            editor->setText (text, true);
        }
        else if (auto* label = dynamic_cast<Label*> (&c))
        {
            label->setText (text, sendNotificationSync);
        }
        else if (auto* combo = dynamic_cast<ComboBox*> (&c))
        {
            for (int i = 0; i < combo->getNumItems(); ++i)
            {
                if (combo->getItemText (i) == text || (text.containsOnly ("0123456789") && combo->getItemId (i) == text.getIntValue()))
                {
                    combo->setSelectedItemIndex (i, sendNotificationSync);
                    return;
                }
            }

            fail ("the combo box has no item with text or id " + text.quoted());
        }
        else if (auto* tabs = dynamic_cast<TabbedComponent*> (&c))
        {
            auto index = tabs->getTabNames().indexOf (text);

            if (index < 0 && text.containsOnly ("0123456789") && text.isNotEmpty())
                index = text.getIntValue();

            if (! isPositiveAndBelow (index, tabs->getNumTabs()))
                fail ("no tab named or numbered " + text.quoted() + "; tabs are " + tabs->getTabNames().joinIntoString (", "));

            tabs->setCurrentTabIndex (index);
        }
        else if (auto* tab = dynamic_cast<TabBarButton*> (&c))
        {
            if (parseBool (text))
                tab->getTabbedButtonBar().setCurrentTabIndex (tab->getIndex());
        }
        else if (auto* button = dynamic_cast<Button*> (&c))
        {
            button->setToggleState (parseBool (text), sendNotificationSync);
        }
        else
        {
            fail ("don't know how to set a value on a " + classNameOf (c));
        }
    }

    /** The request's target: its "target" member, or selector fields given at the top level. */
    var targetOf (const var& request)
    {
        if (request.hasProperty ("target"))
            return request["target"];

        for (auto key : { "id", "name", "class", "kind", "text", "textContains", "path", "within" })
            if (request.hasProperty (key))
                return request;

        return {};
    }

    var requireTarget (const var& request)
    {
        auto target = targetOf (request);

        if (target.isVoid())
            fail ("this command needs a target, for example {\"id\": \"...\"}");

        return target;
    }

    var describeOne (Component& c, const String& path, int depth = 0)
    {
        DescribeOptions options;
        options.maxDepth = depth;
        return describe (c, path, options);
    }

    Found mainWindow()
    {
        for (auto& top : topLevelComponents())
            if (top.component->isVisible() && dynamic_cast<TopLevelWindow*> (top.component) != nullptr
                && dynamic_cast<TooltipWindow*> (top.component) == nullptr)
                return top;

        fail ("no visible window");
    }

    var makeObject (std::initializer_list<std::pair<const char*, var>> properties)
    {
        auto o = std::make_unique<DynamicObject>();

        for (auto& [key, value] : properties)
            o->setProperty (key, value);

        return var (o.release());
    }
}

//==============================================================================
struct Inspector::Impl final : private Thread
{
    explicit Impl (const String& name) : Thread ("jinspect")
    {
        JUCE_ASSERT_MESSAGE_THREAD

        appName = name;

        if (appName.isEmpty())
            if (auto* app = JUCEApplicationBase::getInstance())
                appName = app->getApplicationName();

        if (appName.isEmpty())
            appName = File::getSpecialLocation (File::currentExecutableFile).getFileNameWithoutExtension();

        if (const auto disable = SystemStats::getEnvironmentVariable ("JINSPECT_DISABLE", {}); disable.isNotEmpty() && disable != "0")
        {
            Logger::writeToLog ("jinspect: not listening (JINSPECT_DISABLE is set)");
            return;
        }

        if (! listener.createListener (0, "127.0.0.1"))
        {
            Logger::writeToLog ("jinspect: couldn't listen on 127.0.0.1");
            return;
        }

        port = listener.getBoundPort();
        token = makeToken();

        const auto directory = File::getSpecialLocation (File::tempDirectory).getChildFile ("jinspect");
        directory.createDirectory();
        restrictToOwner (directory, true);

        tokenFile = directory.getChildFile (File::createLegalFileName (appName) + "-" + String (currentProcessId()) + ".json");
        const auto info = makeObject ({ { "protocol", protocolVersion },
                                        { "app", appName },
                                        { "pid", currentProcessId() },
                                        { "port", port },
                                        { "token", token },
                                        { "exe", File::getSpecialLocation (File::currentExecutableFile).getFullPathName() },
                                        { "started", Time::getCurrentTime().toISO8601 (true) } });

        // Written beside the real name and renamed, so a client never reads half a file and the
        // token is never readable by others, even briefly.
        const auto temporary = tokenFile.withFileExtension ("tmp");
        temporary.create();
        restrictToOwner (temporary, false);

        if (! temporary.replaceWithText (JSON::toString (info)) || ! temporary.moveFileTo (tokenFile))
        {
            Logger::writeToLog ("jinspect: couldn't write " + tokenFile.getFullPathName());
            temporary.deleteFile();
            listener.close();
            tokenFile = File();
            port = 0;
            return;
        }

        startThread();
        Logger::writeToLog ("jinspect: listening on 127.0.0.1:" + String (port) + "; token in " + tokenFile.getFullPathName());
    }

    ~Impl() override
    {
        JUCE_ASSERT_MESSAGE_THREAD

        stopThread (15000);
        listener.close();
        alive.reset();

        if (tokenFile != File())
            tokenFile.deleteFile();
    }

    bool isListening() const noexcept    { return port != 0; }

    //==============================================================================
    struct ActionEntry
    {
        String name, help;
        Action action;
    };

    struct StateEntry
    {
        String name;
        StateProvider provider;
    };

    // Only touched on the message thread.
    std::vector<ActionEntry> actions;
    std::vector<StateEntry> states;

    String appName, token;
    StreamingSocket listener;
    File tokenFile;
    int port = 0;
    std::shared_ptr<bool> alive = std::make_shared<bool> (true);

private:
    //==============================================================================
    void run() override
    {
        while (! threadShouldExit())
        {
            const auto ready = listener.waitUntilReady (true, 100);

            if (ready < 0)
            {
                Logger::writeToLog ("jinspect: the listening socket failed; stopping");
                return;
            }

            if (ready == 0)
                continue;

            if (std::unique_ptr<StreamingSocket> client (listener.waitForNextConnection()); client != nullptr)
                serve (*client);
        }
    }

    void serve (StreamingSocket& client)
    {
        HttpRequest request;

        if (! readRequest (client, *this, request))
            return;

        auto refuse = [&] (int status, const char* statusText, const String& message)
        {
            sendResponse (client, status, statusText, JSON::toString (makeObject ({ { "error", message } }), true));
        };

        // A browser always sends Origin on a cross-site POST, and the Host check stops DNS rebinding.
        if (request.headers.containsKey ("origin"))
            return refuse (403, "Forbidden", "requests from web pages are refused");

        const auto host = request.headers["host"];

        if (host != "127.0.0.1:" + String (port) && host != "localhost:" + String (port))
            return refuse (403, "Forbidden", "unexpected Host header");

        if (! constantTimeEquals (request.headers["authorization"], "Bearer " + token))
            return refuse (401, "Unauthorized", "missing or wrong bearer token");

        if (request.method != "POST" || (request.target != "/" && request.target != "/v1"))
            return refuse (404, "Not Found", "send commands as POST / with a JSON body");

        const auto body = JSON::parse (request.body);

        if (! body.isObject())
            return refuse (400, "Bad Request", "the body must be a JSON object such as {\"cmd\": \"help\"}");

        // Success: 200 and the result itself. Failure: 422 and {"error": "..."}.
        String error;
        var result;

        try
        {
            result = handle (body);
        }
        catch (const Error& e)
        {
            error = e.message.isNotEmpty() ? e.message : String ("failed");
        }
        catch (const std::exception& e)
        {
            error = String ("exception: ") + e.what();
        }

        if (error.isNotEmpty())
            return refuse (422, "Unprocessable Entity", error);

        const auto spacing = (bool) body["pretty"] ? JSON::Spacing::multiLine : JSON::Spacing::none;
        sendResponse (client, 200, "OK", JSON::toString (result, JSON::FormatOptions{}.withSpacing (spacing)));
    }

    //==============================================================================
    /** Runs fn on the message thread and waits for it. Errors thrown there come back here. */
    var onMessageThread (std::function<var()> fn, int timeoutMs = defaultTimeoutMs)
    {
        struct Job
        {
            WaitableEvent done;
            var result;
            String error;
            bool failed = false;
        };

        auto job = std::make_shared<Job>();
        std::weak_ptr<bool> life = alive;

        const auto posted = MessageManager::callAsync ([job, life, fn = std::move (fn)]
        {
            if (life.expired())
            {
                job->failed = true;
                job->error = "the inspector is shutting down";
            }
            else
            {
                try
                {
                    job->result = fn();
                }
                catch (const Error& e)
                {
                    job->failed = true;
                    job->error = e.message;
                }
                catch (const std::exception& e)
                {
                    job->failed = true;
                    job->error = String ("exception: ") + e.what();
                }
            }

            job->done.signal();
        });

        if (! posted)
            fail ("couldn't post to the message thread");

        for (int waited = 0; ! job->done.wait (50.0); waited += 50)
        {
            if (threadShouldExit())
                fail ("the inspector is shutting down");

            if (waited >= timeoutMs)
                fail ("the message thread didn't respond within " + String (timeoutMs) + " ms (is a modal loop blocking it?)");
        }

        if (job->failed)
            fail (job->error);

        return job->result;
    }

    /** Waits until messages posted before now have run, so a click's onClick (which JUCE posts)
        and any change messages it causes have happened before we report back. */
    void settle()
    {
        for (int i = 0; i < 3; ++i)
            onMessageThread ([] { return var(); });
    }

    var stateObject (const String& only)
    {
        auto o = std::make_unique<DynamicObject>();

        for (auto& s : states)
            if (only.isEmpty() || s.name == only)
                o->setProperty (s.name, s.provider());

        if (only.isNotEmpty() && ! o->hasProperty (only))
            fail ("no state named " + only.quoted());

        return var (o.release());
    }

    //==============================================================================
    var handle (const var& request)
    {
        const auto cmd = request["cmd"].toString();

        if (cmd == "ping")        return ping();
        if (cmd == "help")        return help();
        if (cmd == "windows")     return windows();
        if (cmd == "tree")        return tree (request, -1);
        if (cmd == "get")         return tree (request, 0);
        if (cmd == "find")        return find (request);
        if (cmd == "click")       return click (request);
        if (cmd == "set")         return set (request);
        if (cmd == "focus")       return focus (request);
        if (cmd == "snapshot")    return snapshot (request);
        if (cmd == "actions")     return listActions();
        if (cmd == "call")        return call (request);
        if (cmd == "state")       return state (request);
        if (cmd == "wait")        return waitFor (request);
        if (cmd == "quit")        return quit();

        fail ("unknown command " + cmd.quoted() + "; send {\"cmd\": \"help\"} for the list");
    }

    var ping()
    {
        return onMessageThread ([this]
        {
            Array<var> actionNames, stateNames;

            for (auto& a : actions)
                actionNames.add (a.name);

            for (auto& s : states)
                stateNames.add (s.name);

            auto* app = JUCEApplicationBase::getInstance();

            return makeObject ({ { "protocol", protocolVersion },
                                 { "app", appName },
                                 { "version", app != nullptr ? app->getApplicationVersion() : String() },
                                 { "pid", currentProcessId() },
                                 { "juce", SystemStats::getJUCEVersion() },
                                 { "actions", actionNames },
                                 { "state", stateNames } });
        });
    }

    static var help()
    {
        Array<var> list;
        auto add = [&] (const char* cmd, const char* args, const char* about)
        {
            list.add (makeObject ({ { "cmd", cmd }, { "args", args }, { "about", about } }));
        };

        add ("ping", "", "App name, version, pid, JUCE version, registered actions and state.");
        add ("windows", "", "The top-level windows, without children.");
        add ("tree", "[target] [depth] [internals] [visibleOnly]", "The component tree of every window, or of target.");
        add ("get", "target [depth=0]", "One component's properties.");
        add ("find", "selector", "Every component that matches, without children.");
        add ("click", "target [force]", "Button::triggerClick(), then waits for onClick to run. Refuses disabled or hidden buttons unless forced.");
        add ("set", "target value [force]", "Slider value, TextEditor or Label text, ComboBox item, toggle state, or a TabbedComponent's tab (name or index).");
        add ("focus", "target", "grabKeyboardFocus().");
        add ("snapshot", "[target] [file] [scale]", "Renders the component (default: the main window) to a PNG with createComponentSnapshot.");
        add ("actions", "", "App-registered actions.");
        add ("call", "action [args]", "Runs an app-registered action on the message thread.");
        add ("state", "[name]", "App-registered state.");
        add ("wait", "[target] [prop] equals|notEquals|contains|matches|exists [timeout]",
             "Polls until the condition holds. prop is a dotted path into the target's properties, or into the app state if there is no target.");
        add ("quit", "", "Asks the app to quit, as if its window was closed.");
        add ("(selectors)", "id name class kind text textContains path within index visibleOnly",
             "All given fields must match. A string target is \"#id\", \"id\" or \"/path\".");

        return list;
    }

    var windows()
    {
        return onMessageThread ([]
        {
            Array<var> list;

            for (auto& top : topLevelComponents())
                list.add (describeOne (*top.component, top.path));

            return var (list);
        });
    }

    var tree (const var& request, int defaultDepth)
    {
        DescribeOptions options;
        options.maxDepth = request.hasProperty ("depth") ? (int) request["depth"] : defaultDepth;
        options.internals = (bool) request["internals"];
        options.visibleOnly = (bool) request["visibleOnly"];

        auto target = targetOf (request);

        if (defaultDepth == 0 && target.isVoid())
            fail ("get needs a target");

        return onMessageThread ([options, target]
        {
            if (target.isVoid())
            {
                Array<var> list;

                for (auto& top : topLevelComponents())
                    if (! options.visibleOnly || top.component->isVisible())
                        list.add (describe (*top.component, top.path, options));

                return var (list);
            }

            const auto found = findOne (Selector::fromVar (target));
            return describe (*found.component, found.path, options);
        });
    }

    var find (const var& request)
    {
        auto selector = Selector::fromVar (requireTarget (request));

        return onMessageThread ([selector]
        {
            Array<var> list;

            for (auto& found : findAll (selector))
                list.add (describeOne (*found.component, found.path));

            return var (list);
        });
    }

    /** Runs act on the target on the message thread, settles, then describes the target again. */
    template <typename Act>
    var actOn (const var& request, Act act)
    {
        auto selector = Selector::fromVar (requireTarget (request));
        auto target = std::make_shared<Component::SafePointer<Component>>();
        auto path = std::make_shared<String>();

        onMessageThread ([selector, target, path, act]
        {
            const auto found = findOne (selector);
            *target = found.component;
            *path = found.path;
            act (*found.component);
            return var();
        });

        settle();

        return onMessageThread ([target, path]
        {
            if (auto* c = target->getComponent())
                return describeOne (*c, *path);

            return makeObject ({ { "deleted", true } });
        });
    }

    var click (const var& request)
    {
        const bool force = request["force"];

        return actOn (request, [force] (Component& c)
        {
            auto* button = dynamic_cast<Button*> (&c);

            if (button == nullptr)
                fail (classNameOf (c) + " is not a Button");

            checkUsable (c, force);
            button->triggerClick();
        });
    }

    var set (const var& request)
    {
        if (! request.hasProperty ("value"))
            fail ("set needs a value");

        const auto value = request["value"];
        const bool force = request["force"];

        return actOn (request, [value, force] (Component& c)
        {
            checkUsable (c, force);
            setValue (c, value, force);
        });
    }

    var focus (const var& request)
    {
        return actOn (request, [] (Component& c)
        {
            if (! c.getWantsKeyboardFocus())
                fail (classNameOf (c) + " doesn't take keyboard focus");

            c.grabKeyboardFocus();
        });
    }

    var snapshot (const var& request)
    {
        const auto target = targetOf (request);
        const auto requestedScale = request.hasProperty ("scale") ? (float) (double) request["scale"] : 0.0f;

        struct Shot
        {
            Image image;
            String path;
            float scale = 1.0f;
        };

        auto shot = std::make_shared<Shot>();

        onMessageThread ([target, requestedScale, shot]
        {
            const auto found = target.isVoid() ? mainWindow() : findOne (Selector::fromVar (target));
            auto& c = *found.component;
            auto scale = requestedScale;

            if (scale <= 0.0f)
            {
                const auto* display = Desktop::getInstance().getDisplays().getDisplayForRect (c.getScreenBounds());
                scale = display != nullptr ? (float) display->scale : 1.0f;
            }

            shot->image = c.createComponentSnapshot (c.getLocalBounds(), true, scale);
            shot->path = found.path;
            shot->scale = scale;
            return var();
        });

        if (! shot->image.isValid())
            fail ("the component has no area to draw");

        File file;

        if (const auto requested = request["file"].toString(); requested.isNotEmpty())
        {
            if (! File::isAbsolutePath (requested))
                fail ("file must be an absolute path");

            file = File (requested);
        }
        else
        {
            file = File::getSpecialLocation (File::tempDirectory).getChildFile ("jinspect").getChildFile ("snapshots")
                       .getChildFile (File::createLegalFileName (appName) + "-" + Time::getCurrentTime().formatted ("%Y%m%d-%H%M%S")
                                      + "-" + String (Time::getMillisecondCounter() % 1000) + ".png");
        }

        file.getParentDirectory().createDirectory();
        file.deleteFile();

        {
            FileOutputStream stream (file);
            PNGImageFormat png;

            if (! stream.openedOk() || ! png.writeImageToStream (shot->image, stream))
                fail ("couldn't write " + file.getFullPathName());
        }

        return makeObject ({ { "file", file.getFullPathName() },
                             { "width", shot->image.getWidth() },
                             { "height", shot->image.getHeight() },
                             { "scale", shot->scale },
                             { "path", shot->path } });
    }

    var listActions()
    {
        return onMessageThread ([this]
        {
            Array<var> list;

            for (auto& a : actions)
                list.add (makeObject ({ { "name", a.name }, { "help", a.help } }));

            return var (list);
        });
    }

    var call (const var& request)
    {
        const auto name = request["action"].toString();
        const auto args = request["args"];

        auto result = onMessageThread ([this, name, args]
        {
            for (auto& a : actions)
                if (a.name == name)
                    return a.action (args);

            StringArray names;

            for (auto& a : actions)
                names.add (a.name);

            fail ("no action named " + name.quoted() + "; actions are: " + names.joinIntoString (", "));
        });

        settle();
        return result;
    }

    var state (const var& request)
    {
        const auto name = request["name"].toString();
        return onMessageThread ([this, name] { return stateObject (name); });
    }

    var waitFor (const var& request)
    {
        const auto target = targetOf (request);
        const auto prop = request["prop"].toString();
        const auto timeoutMs = jlimit (0, 600000, request.hasProperty ("timeout") ? (int) request["timeout"] : defaultTimeoutMs);

        const bool hasEquals = request.hasProperty ("equals"), hasNotEquals = request.hasProperty ("notEquals");
        const bool hasContains = request.hasProperty ("contains"), hasMatches = request.hasProperty ("matches");
        const bool hasExists = request.hasProperty ("exists");

        if (target.isVoid() && prop.isEmpty())
            fail ("wait needs a target, a prop, or both");

        if (! (hasEquals || hasNotEquals || hasContains || hasMatches || hasExists) && prop.isNotEmpty())
            fail ("wait needs a condition: equals, notEquals, contains, matches or exists");

        const bool wantExists = hasExists ? (bool) request["exists"] : true;
        std::regex pattern;

        if (hasMatches)
        {
            try
            {
                pattern = std::regex (request["matches"].toString().toStdString());
            }
            catch (const std::regex_error& e)
            {
                fail (String ("bad regular expression: ") + e.what());
            }
        }

        const auto started = Time::getMillisecondCounter();
        var last;

        for (;;)
        {
            last = onMessageThread ([this, target, prop]
            {
                if (target.isVoid())
                {
                    const auto value = getPath (stateObject ({}), prop);
                    return makeObject ({ { "exists", ! value.isVoid() }, { "value", value } });
                }

                const auto selector = Selector::fromVar (target);

                if (findAll (selector).isEmpty())
                    return makeObject ({ { "exists", false } });

                const auto found = findOne (selector);  // throws if it's ambiguous
                const auto node = describeOne (*found.component, found.path);
                return makeObject ({ { "exists", true }, { "value", prop.isEmpty() ? var() : getPath (node, prop) }, { "node", node } });
            });

            const bool exists = last["exists"];
            const auto value = last["value"];
            bool met = exists == wantExists;

            if (met && exists && prop.isNotEmpty())
            {
                if (hasEquals)      met = met && value == request["equals"];
                if (hasNotEquals)   met = met && value != request["notEquals"];
                if (hasContains)    met = met && value.toString().contains (request["contains"].toString());
                if (hasMatches)     met = met && std::regex_search (value.toString().toStdString(), pattern);
            }

            const auto elapsed = (int) (Time::getMillisecondCounter() - started);

            if (met)
            {
                if (auto* o = last.getDynamicObject())
                    o->setProperty ("elapsedMs", elapsed);

                return last;
            }

            if (elapsed >= timeoutMs)
                fail ("timed out after " + String (elapsed) + " ms; last saw exists=" + String (exists ? "true" : "false")
                      + (prop.isNotEmpty() ? ", " + prop + "=" + JSON::toString (value, true) : String()));

            if (threadShouldExit())
                fail ("the inspector is shutting down");

            Thread::wait (50.0);
        }
    }

    static var quit()
    {
        MessageManager::callAsync ([]
        {
            if (auto* app = JUCEApplicationBase::getInstance())
                app->systemRequestedQuit();
        });

        return makeObject ({ { "quitting", true } });
    }

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Impl)
};

//==============================================================================
Inspector::Inspector (const String& appName) : impl (std::make_unique<Impl> (appName)) {}
Inspector::~Inspector() = default;

void Inspector::addAction (const String& name, Action action, const String& help)
{
    JUCE_ASSERT_MESSAGE_THREAD
    auto& list = impl->actions;
    list.erase (std::remove_if (list.begin(), list.end(), [&] (auto& a) { return a.name == name; }), list.end());
    list.push_back ({ name, help, std::move (action) });
}

void Inspector::addState (const String& name, StateProvider provider)
{
    JUCE_ASSERT_MESSAGE_THREAD
    auto& list = impl->states;
    list.erase (std::remove_if (list.begin(), list.end(), [&] (auto& s) { return s.name == name; }), list.end());
    list.push_back ({ name, std::move (provider) });
}

bool Inspector::isListening() const noexcept    { return impl->isListening(); }
int Inspector::getPort() const noexcept         { return impl->port; }

} // namespace jinspect

#endif // JINSPECT_ENABLED
