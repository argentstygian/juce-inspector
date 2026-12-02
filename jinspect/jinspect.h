/*******************************************************************************
 The block below describes the properties of this module, and is read by
 the Projucer and juce_add_module() to automatically generate project code
 that uses it.

 BEGIN_JUCE_MODULE_DECLARATION

  ID:                 jinspect
  vendor:             argentstygian
  version:            0.1.0
  name:               JUCE GUI inspector
  description:        Debug-only localhost hook that lets scripts read and drive a JUCE GUI.
  dependencies:       juce_gui_basics
  minimumCppStandard: 17

 END_JUCE_MODULE_DECLARATION
*******************************************************************************/

#pragma once
#define JINSPECT_H_INCLUDED

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>

/** 1 compiles the inspector in. 0 (the default) leaves an empty stub with no listener, no
    strings and no code, so app code can create an Inspector without #if guards. jinspect.cmake
    sets this to 1 for Debug configurations only. */
#ifndef JINSPECT_ENABLED
 #define JINSPECT_ENABLED 0
#endif

namespace jinspect
{

/** Throw this from an action to report a failure to the client. */
struct Error
{
    juce::String message;
};

/**
    A localhost-only HTTP/JSON endpoint inside a JUCE app, for scripts and agents to read the
    live component tree and drive the UI without screenshots or synthetic input.

    Create one on the message thread (for example as the last member of your main component, so
    it is destroyed first) and register any app-specific actions and state:

    @code
    inspector.addAction ("document.open", [this] (const juce::var& args)
    {
        openDocument (jinspect::fileArg (args, "file"));
        return juce::var();
    }, "Open a file as if it was picked in the file dialog. Args: file");

    inspector.addState ("player", [this] { return player.describe(); });
    @endcode

    The server listens on 127.0.0.1 on a random port and writes the port and a random bearer
    token to <temp>/jinspect/<app>-<pid>.json. Set JINSPECT_DISABLE=1 to stop it listening.
    See README.md for the protocol and the security notes.
*/
class Inspector final
{
public:
    /** Runs on the message thread. args is the JSON object the client sent (or void). */
    using Action = std::function<juce::var (const juce::var& args)>;

    /** Runs on the message thread and returns any JSON-able value. */
    using StateProvider = std::function<juce::var()>;

   #if JINSPECT_ENABLED
    explicit Inspector (const juce::String& appName = {});
    ~Inspector();

    void addAction (const juce::String& name, Action action, const juce::String& help = {});
    void addState (const juce::String& name, StateProvider provider);

    bool isListening() const noexcept;
    int getPort() const noexcept;
   #else
    explicit Inspector (const juce::String& = {}) {}

    void addAction (const juce::String&, Action, const juce::String& = {}) {}
    void addState (const juce::String&, StateProvider) {}

    bool isListening() const noexcept { return false; }
    int getPort() const noexcept { return 0; }
   #endif

private:
   #if JINSPECT_ENABLED
    struct Impl;
    std::unique_ptr<Impl> impl;
   #endif

    JUCE_DECLARE_NON_COPYABLE (Inspector)
};

//==============================================================================
/** Reads a required argument, or throws an Error naming it. */
inline juce::var requireArg (const juce::var& args, const juce::Identifier& name)
{
    if (! args.hasProperty (name))
        throw Error { "missing argument '" + name.toString() + "'" };

    return args[name];
}

/** Reads a required file-path argument, or throws. */
inline juce::File fileArg (const juce::var& args, const juce::Identifier& name)
{
    const auto path = requireArg (args, name).toString();

    if (! juce::File::isAbsolutePath (path))
        throw Error { "'" + name.toString() + "' must be an absolute path, got '" + path + "'" };

    return juce::File (path);
}

} // namespace jinspect
