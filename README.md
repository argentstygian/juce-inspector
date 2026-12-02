# juce-inspector (jinspect)

A debug-only hook for [JUCE](https://juce.com/) GUI apps. It lets a script, or an AI agent working in a
terminal, read the live component tree and drive the UI over a localhost HTTP/JSON endpoint. It needs no
screenshots, no synthetic mouse or keyboard input and no native file dialogs, and it keeps working while
the PC is locked. Release builds contain none of it.

```
> jinspect.ps1 tree -Outline
/0 MainWindow "jinspect example"
  /0/0 MainComponent #main
    /0/0/0 TabbedComponent #main.tabs "Settings"  [current=1]
      /0/0/0/0 TabbedComponent::ButtonBar #main.tabBar
        /0/0/0/0/0 TabBarButton #main.tab.notes "Notes"
        /0/0/0/0/2 TabBarButton #main.tab.settings "Settings"  [front, on]
      /0/0/0/1 SettingsPage #settings
        /0/0/0/1/0 Slider #settings.volume "0.50"  [value=0.5 [0..1]]
        /0/0/0/1/2 ComboBox #settings.size "Medium"
        /0/0/0/1/4 ToggleButton #settings.wrap "Wrap lines"  [on]
```

What's here:

- [`jinspect/`](jinspect/): the JUCE module (`jinspect.h` and `jinspect.cpp`, with internals in
  `detail/`). It depends only on `juce_gui_basics` and is portable C++17.
- [`jinspect.cmake`](jinspect.cmake): `jinspect_add(<target> [CONFIGS Debug ...])`.
- [`client/jinspect.ps1`](client/jinspect.ps1): the command-line client (Windows PowerShell 5.1 or
  PowerShell 7). Plain curl works too.
- [`example/`](example/): a small two-tab app wired up for the inspector, and `smoke-test.ps1`, which
  drives it.

## Why not UI Automation?

Windows UI Automation (UIA) can read a JUCE app through JUCE's accessibility support with no app changes.
Checked against a JUCE 8.0.17 app on Windows 11:

| What | Through UIA? |
|---|---|
| Label text, TextEditor contents, slider value and range | Yes |
| Button enabled state, pressing a button | Yes |
| **Which tab is active** | **No.** Tab buttons appear as plain Invoke buttons with no selection state. |
| The inactive tab's contents | No (JUCE removes them from the hierarchy) |
| Stable IDs | No. JUCE builds AutomationId from the chain of *titles*, so it changes when a label's text changes, and `getComponentID()` isn't exposed. |
| Text colour, truncation, fonts | No |
| App state (busy flags, a player's position) | No |
| Loading or saving a file | Only by driving the native file dialog |
| Pixels | Only by screen capture (fails when locked, scaled) |

jinspect is compiled into the app, so it reads the real `juce::Component` objects. It can report all of
the above, call the app's own functions in place of file dialogs, and render any component with
`createComponentSnapshot`. For JUCE apps you can't rebuild, UIA is still the fallback.

## Adding it to an app

After JUCE is available and the app target exists:

```cmake
include(FetchContent)
FetchContent_Declare(jinspect
    GIT_REPOSITORY https://github.com/argentstygian/juce-inspector.git
    GIT_TAG        main)
FetchContent_MakeAvailable(jinspect)   # defines jinspect_add()

jinspect_add(MyApp)                    # live in Debug, compiled out elsewhere
# jinspect_add(MyApp CONFIGS NONE)     # linked but never live (keeps the #include working)
```

Or copy the repo in and `include(path/to/juce-inspector/jinspect.cmake)`.

```cpp
#include <jinspect/jinspect.h>

class MainComponent : public juce::Component
{
    // ... other members ...
    jinspect::Inspector inspector;     // last member, so it is destroyed first
};

MainComponent::MainComponent()
{
    saveButton.setComponentID ("main.saveButton");    // stable IDs for anything a script touches

   #if JINSPECT_ENABLED                                // keeps the names out of Release binaries
    inspector.addAction ("document.open", [this] (const juce::var& args)
    {
        openFile (jinspect::fileArg (args, "file"));  // what the file dialog's callback would call
        return juce::var();
    }, "Open a file. Args: file");

    inspector.addState ("document", [this] { return juce::var (document.getName()); });
   #endif
}
```

Actions and state providers run on the message thread. Throw `jinspect::Error { "..." }` from an action
to send the client an error. `Inspector` is an empty inline stub when `JINSPECT_ENABLED` is 0, so creating
one needs no `#if`. [`example/Main.cpp`](example/Main.cpp) shows all of this in one file.

At run time, setting the environment variable `JINSPECT_DISABLE=1` stops a Debug build from listening. On
start-up the app logs (to the debugger output) the port it listens on and where its token file is.

## Building the example

You need CMake 3.25 or later and a JUCE-supported compiler; the presets are for Visual Studio 2022.

```powershell
cmake --preset vs2022
cmake --build --preset debug
pwsh example/smoke-test.ps1
```

CMake downloads JUCE 8.0.17 the first time. To use a JUCE checkout you already have, add
`-DFETCHCONTENT_SOURCE_DIR_JUCE=C:/path/to/JUCE` to the first command. The smoke test launches the Debug
example, types and saves a note through an action, switches tabs, sets a slider, a combo box and a toggle,
checks the app's own state, takes a snapshot and quits.

## Client

The client works in Windows PowerShell 5.1 and PowerShell 7. It finds the app by its token file, sends one
command, and prints JSON. The exit code is 0 on success, 1 when the app reports an error (the message goes
to stderr), and 2 when no app is reachable.

```powershell
$j = "client\jinspect.ps1"
& $j apps                                     # running apps that have the inspector
& $j tree -Outline                            # whole UI, one line per component
& $j tree notes -Depth 1                      # JSON for one subtree
& $j get notes.statusLabel                    # one component, JSON
& $j find -Class TextButton -Text "Save..."
& $j click main.tab.settings
& $j set notes.editor "hello"                 # TextEditor/Label text
& $j set settings.volume 0.8                  # Slider value
& $j set main.tabs Settings                   # TabbedComponent tab, by name or index
& $j call notes.saveTo file=C:\tmp\note.txt   # app-registered action
& $j state                                    # all app-defined state
& $j wait -Prop notes.saved -Equals true -Timeout 5000
& $j wait notes.statusLabel -Prop text -Regex '^Saved'
& $j snapshot -Out C:\tmp\window.png          # main window; or give a target
& $j quit
```

**Targets** are `#id` or `id` (`getComponentID()`), `/0/0/1/3` (a path from tree output), or the selector
switches `-Name -Class -Kind -Text -TextContains -Path -Within -Index -VisibleOnly`, which all have to
match. `-Class` matches the full name (`juce::TextButton`) or its last part (`TextButton`). `-Kind` is one
of `button toggle tab label textEditor slider comboBox tabbedComponent window component`. Commands that
act on one component fail with the list of matches when a target is ambiguous.

**Pick an app** with `-AppPid` or `-App "<app name>"`. Without either, the client uses the most recently
started one. It waits up to `-ConnectTimeout` ms (10 s) for an app to appear, so it can be run straight
after `Start-Process`.

**Output.** By default the client prints pretty JSON. `-Compact` prints JSON on one line, and `-Outline`
prints one line per component, which is the cheapest way to look around.

## Protocol

Each request is a `POST /` with a JSON object such as `{"cmd": "get", "target": "notes.statusLabel"}` and
the header `Authorization: Bearer <token>`. If it succeeds, the response is `200` with the result as the
body. If it fails, the response is `422` with `{"error": "..."}`. Add `"pretty": true` for indented JSON.
The port and token are in `<temp>/jinspect/<app>-<pid>.json`, so plain curl works too:

```powershell
$info = Get-Content "$env:TEMP\jinspect\jinspect example-<pid>.json" | ConvertFrom-Json
curl.exe -s -H "Authorization: Bearer $($info.token)" -d '{\"cmd\":\"get\",\"target\":\"main.tabs\"}' "http://127.0.0.1:$($info.port)/"
```

| cmd | Arguments | What it does |
|---|---|---|
| `ping` | | App name, version, pid, JUCE version, registered actions and state. |
| `help` | | The command list. |
| `windows` | | Top-level windows, without children. |
| `tree` | `[target] [depth] [internals] [visibleOnly]` | The tree of every window, or of `target`. |
| `get` | `target [depth=0]` | One component. |
| `find` | selector | Every match, without children. |
| `click` | `target [force]` | `Button::triggerClick()`, then waits until `onClick` and anything it posted have run. |
| `set` | `target value [force]` | Slider value, TextEditor or Label text, ComboBox item (text or ID), toggle state, TabbedComponent tab (name or index), or selecting a tab button. |
| `focus` | `target` | `grabKeyboardFocus()`. |
| `snapshot` | `[target] [file] [scale]` | `createComponentSnapshot` to PNG. The default target is the main window, the default scale is the display's, and the default file is under `<temp>/jinspect/snapshots`. |
| `actions` / `call` | `action [args]` | List or run app-registered actions. |
| `state` | `[name]` | App-registered state. |
| `wait` | `[target] [prop] equals\|notEquals\|contains\|matches\|exists [timeout]` | Polls every 50 ms until the condition holds. `prop` is a dotted path into the target's JSON, or into the app state when there is no target. The default timeout is 10 s. |
| `quit` | | `systemRequestedQuit()`, as if the window's close button was pressed. |

`click` and `set` refuse disabled, hidden or read-only components unless `force` is given, because a user
couldn't use them either. They return the component as it is after the action.

**Each component** reports `path`, `class`, `kind`, `id`, `name`, `title`, `tooltip`, `bounds` (relative to
the parent), `screenBounds`, `visible`, `enabled` (including parents), `showing`, `focused`, `childCount`
and `children`. Type-specific properties:

- **Label:** `text`, `textColour`, `font`, `editable`, plus `truncated`, `textWidth`, `availableWidth`,
  `linesUsed` and `maxLines`. These come from laying the text out exactly as the stock `drawLabel` does,
  so a label that only shows "…" reports `truncated: true`.
- **TextEditor:** `text`, `readOnly`, `multiLine`, `placeholder`, `caret`, `textColour`.
- **Button:** `text`, `toggleState`, `clickingTogglesState`, `radioGroup`. A `TabBarButton` also has
  `tabIndex` and `isFrontTab`.
- **Slider:** `value`, `text`, `min`, `max`, `interval`, and `minValue`/`maxValue` for two-value sliders.
- **ComboBox:** `text`, `selectedId`, `selectedIndex`, `items`.
- **TabbedComponent:** `currentTabIndex`, `currentTabName`, and `tabs` (each with `index`, `name`,
  `isFrontTab` and `backgroundColour`).
- **Window:** `activeWindow`, `minimised`, `fullScreen`.

By default the tree stops at widgets (a slider's text box and a text editor's viewport are left out).
Pass `-Internals` to include them. JUCE's `TabbedComponent` takes the inactive tabs' content out of the
hierarchy, so a page only appears while its tab is showing. App actions still work either way.

## Security

The inspector can do anything the UI can, and app actions can write files, so it is kept to the local user
of a developer build:

- **Debug only.** It is compiled in only where `JINSPECT_ENABLED=1` (Debug, through `jinspect_add`).
  Release builds contain no listener code or strings. `JINSPECT_DISABLE=1` turns it off at run time.
- **Loopback only.** It binds `127.0.0.1` (not `0.0.0.0`) on a port the OS picks.
- **Token.** It needs a 256-bit bearer token from `std::random_device`, compared in constant time. The
  token is in `<temp>/jinspect/<app>-<pid>.json`, which only the user can read. (On macOS and Linux the
  file is `chmod 600` and the folder `700`.) The file is written under a temporary name and renamed, and
  is deleted on exit. The client removes files left behind by crashed apps.
- **No browsers.** It refuses any request with an `Origin` header (every cross-site browser POST has
  one) and any `Host` other than `127.0.0.1:<port>` or `localhost:<port>`. This blocks CSRF and DNS
  rebinding from web pages. The `Authorization` header also forces a CORS preflight, which gets a 404.
- **Bounded.** It serves one connection at a time, with 32 KB of headers and 8 MB of body at most, and
  10 s to send a request. Every message-thread call times out (10 s by default) instead of hanging if the
  UI is blocked.
- Anyone who can read your temp folder or attach a debugger to the process can already control it. The
  inspector adds nothing on top of that.

To check a Release build, search the binary: `Select-String -Path <app>.exe -Pattern 'Bearer'` finds
nothing in Release and a match in Debug.

## Notes

- Tested with JUCE 8.0.17 on Windows 11 (MSVC, `/W4`, no warnings). The module is cross-platform JUCE
  code, but the POSIX parts (token-file permissions, `getpid`, demangling) haven't been tested yet.
- Truncation detection mirrors `LookAndFeel_V2::drawLabel`, which V3 and V4 inherit. A look-and-feel that
  overrides `drawLabel` may lay text out differently.
- `click` uses `Button::triggerClick()`, which JUCE posts asynchronously. The server waits for the
  message queue to drain past it before replying, so the result shows the state after `onClick`.

## Licence

MIT; see [LICENSE](LICENSE). JUCE itself is dual-licensed under AGPLv3 and a commercial licence; see
[JUCE's licence](https://juce.com/legal/juce-8-licence/).
