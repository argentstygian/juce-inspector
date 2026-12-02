<#
.SYNOPSIS
    Client for jinspect, the debug-only JUCE GUI inspector. Reads and drives a running app.

.DESCRIPTION
    Finds a running app through the files it writes to <temp>/jinspect/<app>-<pid>.json, then sends
    one command over HTTP to 127.0.0.1 with that file's bearer token and prints the JSON result.
    Exit code 0 on success, 1 when the app reports an error, 2 when no app can be reached.

    Targets: "#id" or "id" (getComponentID), "/0/1/2" (a path from tree output), or the selector
    switches -Name -Class -Kind -Text -TextContains -Path -Within -Index -VisibleOnly.

.EXAMPLE
    jinspect.ps1 tree -Outline                          # every window, one line per component
    jinspect.ps1 get notes.statusLabel                  # one component's properties
    jinspect.ps1 find -Kind button -Text Save           # every match
    jinspect.ps1 click main.tab.settings
    jinspect.ps1 set notes.editor "hello"               # text, slider value, combo item, tab...
    jinspect.ps1 call notes.saveTo file=C:\tmp\n.txt    # app-registered action
    jinspect.ps1 state                                  # app-registered state
    jinspect.ps1 wait -Prop notes.saved -Equals true    # poll app state
    jinspect.ps1 wait notes.statusLabel -Prop text -Regex '^Saved'
    jinspect.ps1 snapshot -Out C:\tmp\window.png        # PNG of the main window
    jinspect.ps1 raw '{"cmd":"help"}'
#>
[CmdletBinding(PositionalBinding = $false)]
param(
    [Parameter(Position = 0)] [string] $Command = 'help',
    [Parameter(Position = 1)] [string] $Target,
    [Parameter(Position = 2, ValueFromRemainingArguments = $true)] [string[]] $Rest,

    # Selector fields (all given must match).
    [string] $Name, [string] $Class, [string] $Kind, [string] $Text, [string] $TextContains,
    [string] $Path, [string] $Within, [int] $Index = -1, [switch] $VisibleOnly,

    # tree / get
    [int] $Depth = -1, [switch] $Internals,

    # wait
    [string] $Prop, [string] $Equals, [string] $NotEquals, [string] $Contains, [string] $Regex,
    [string] $Exists, [int] $Timeout = -1,

    # snapshot
    [string] $Out, [double] $Scale = 0,

    # call: arguments as a JSON object, instead of key=value pairs
    [string] $ArgsJson,

    # act on disabled, hidden or read-only components
    [switch] $Force,

    # which app: by process id or app name (default: the most recently started)
    [int] $AppPid = 0, [string] $App,
    [int] $ConnectTimeout = 10000,

    # output: one line per component (tree, get, find, windows), or JSON on one line
    [switch] $Outline, [switch] $Compact
)

$ErrorActionPreference = 'Stop'
try { [Console]::OutputEncoding = [Text.Encoding]::UTF8 } catch { }

function Get-TokenDirectory { Join-Path ([IO.Path]::GetTempPath()) 'jinspect' }

function Get-Apps {
    $dir = Get-TokenDirectory
    if (-not (Test-Path $dir)) { return @() }
    $apps = @()
    foreach ($file in Get-ChildItem $dir -Filter '*.json' -File) {
        try { $info = Get-Content $file.FullName -Raw | ConvertFrom-Json } catch { continue }
        if (-not (Get-Process -Id $info.pid -ErrorAction SilentlyContinue)) {
            Remove-Item $file.FullName -ErrorAction SilentlyContinue   # left by a crashed app
            continue
        }
        $apps += $info
    }
    return $apps
}

function Find-App {
    $deadline = (Get-Date).AddMilliseconds($ConnectTimeout)
    while ($true) {
        $apps = @(Get-Apps | Where-Object { (-not $AppPid -or $_.pid -eq $AppPid) -and (-not $App -or $_.app -eq $App) })
        if ($apps.Count -gt 0) { return $apps | Sort-Object started -Descending | Select-Object -First 1 }
        if ((Get-Date) -gt $deadline) {
            [Console]::Error.WriteLine("jinspect: no running app with the inspector found in $(Get-TokenDirectory). Is it a Debug build, and is JINSPECT_DISABLE unset?")
            exit 2
        }
        Start-Sleep -Milliseconds 200
    }
}

function Send-Command($info, [hashtable] $body) {
    Add-Type -AssemblyName System.Net.Http
    $handler = [System.Net.Http.HttpClientHandler]::new()
    $handler.UseProxy = $false
    $client = [System.Net.Http.HttpClient]::new($handler)
    $waitMs = if ($body.ContainsKey('timeout')) { [int] $body.timeout } else { 10000 }
    $client.Timeout = [TimeSpan]::FromMilliseconds($waitMs + 30000)

    $json = $body | ConvertTo-Json -Depth 20 -Compress
    $request = [System.Net.Http.HttpRequestMessage]::new([System.Net.Http.HttpMethod]::Post, "http://127.0.0.1:$($info.port)/")
    $request.Headers.Authorization = [System.Net.Http.Headers.AuthenticationHeaderValue]::new('Bearer', $info.token)
    $request.Content = [System.Net.Http.ByteArrayContent]::new([Text.Encoding]::UTF8.GetBytes($json))
    $request.Content.Headers.ContentType = [System.Net.Http.Headers.MediaTypeHeaderValue]::Parse('application/json; charset=utf-8')

    try { $response = $client.SendAsync($request).GetAwaiter().GetResult() }
    catch {
        [Console]::Error.WriteLine("jinspect: can't reach $($info.app) (pid $($info.pid)) on port $($info.port): $($_.Exception.GetBaseException().Message)")
        exit 2
    }

    $text = [Text.Encoding]::UTF8.GetString($response.Content.ReadAsByteArrayAsync().GetAwaiter().GetResult())
    return @{ Status = [int] $response.StatusCode; Text = $text }
}

function Get-Selector {
    $fields = [ordered] @{}
    if ($Name) { $fields.name = $Name }
    if ($Class) { $fields.class = $Class }
    if ($Kind) { $fields.kind = $Kind }
    if ($Text) { $fields.text = $Text }
    if ($TextContains) { $fields.textContains = $TextContains }
    if ($Path) { $fields.path = $Path }
    if ($Within) { $fields.within = $Within }
    if ($Index -ge 0) { $fields.index = $Index }
    if ($VisibleOnly) { $fields.visibleOnly = $true }
    if ($fields.Count -eq 0) { if ($Target) { return $Target } else { return $null } }
    if ($Target) { if ($Target.StartsWith('/')) { $fields.path = $Target.Substring(1) } else { $fields.id = $Target.TrimStart('#') } }
    return $fields
}

function Format-Line($node) {
    $class = ($node.class -replace '^juce::', '')
    $line = "/$($node.path) $class"
    if ($node.id) { $line += " #$($node.id)" }
    if ($null -ne $node.text -and "$($node.text)" -ne '') {
        $t = "$($node.text)" -replace "`r?`n", '\n'
        if ($t.Length -gt 70) { $t = $t.Substring(0, 67) + '...' }
        $line += " `"$t`""
    }
    $flags = @()
    if (-not $node.visible) { $flags += 'hidden' } elseif (-not $node.showing) { $flags += 'not-showing' }
    if (-not $node.enabled) { $flags += 'disabled' }
    if ($node.focused) { $flags += 'focused' }
    if ($node.kind -eq 'tab' -and $node.isFrontTab) { $flags += 'front' }
    if ($node.kind -in 'toggle', 'button', 'tab' -and $node.toggleState) { $flags += 'on' }
    if ($node.kind -eq 'slider') { $flags += "value=$($node.value) [$($node.min)..$($node.max)]" }
    if ($node.kind -eq 'tabbedComponent') { $flags += "current=$($node.currentTabIndex)" }
    if ($node.truncated) { $flags += "TRUNCATED($($node.textWidth)px in $($node.availableWidth)px x $($node.maxLines) lines)" }
    if ($node.textColour -and $node.kind -eq 'label') { $flags += $node.textColour }
    if ($flags) { $line += '  [' + ($flags -join ', ') + ']' }
    return $line
}

function Write-Outline($node, [int] $indent = 0) {
    if ($node -is [array]) { foreach ($n in $node) { Write-Outline $n $indent }; return }
    ('  ' * $indent) + (Format-Line $node)
    if ($node.children) { foreach ($child in $node.children) { Write-Outline $child ($indent + 1) } }
    elseif ($node.childCount -gt 0 -and $node.kind -in 'component', 'window', 'tabbedComponent') { ('  ' * ($indent + 1)) + "... $($node.childCount) children" }
}

# ---------------------------------------------------------------------------------------------
if ($Command -eq 'apps') {
    $apps = @(Get-Apps)
    if ($apps.Count -eq 0) { 'No running apps with the inspector.'; exit 0 }
    $apps | ForEach-Object { "$($_.app)  pid=$($_.pid)  port=$($_.port)  started=$($_.started)  $($_.exe)" }
    exit 0
}

$body = @{}

switch ($Command) {
    { $_ -in 'help', 'ping', 'windows', 'actions', 'quit' } { $body.cmd = $Command }
    { $_ -in 'tree', 'get', 'find', 'click', 'focus', 'snapshot' } {
        $body.cmd = $Command
        $selector = Get-Selector
        if ($null -ne $selector) { $body.target = $selector }
        if ($Depth -ge 0) { $body.depth = $Depth }
        if ($Internals) { $body.internals = $true }
        if ($VisibleOnly -and $Command -eq 'tree') { $body.visibleOnly = $true }
        if ($Force) { $body.force = $true }
        if ($Out) { $body.file = [IO.Path]::GetFullPath($Out) }
        if ($Scale -gt 0) { $body.scale = $Scale }
    }
    'set' {
        if (-not $Rest -or $Rest.Count -lt 1) { [Console]::Error.WriteLine('usage: jinspect.ps1 set <target> <value>'); exit 1 }
        $body.cmd = 'set'; $body.target = Get-Selector; $body.value = $Rest[0]
        if ($Force) { $body.force = $true }
    }
    'call' {
        $body.cmd = 'call'; $body.action = $Target
        if ($ArgsJson) { $body.args = $ArgsJson | ConvertFrom-Json }
        elseif ($Rest) {
            $callArgs = [ordered] @{}
            foreach ($pair in $Rest) {
                $k, $v = $pair -split '=', 2
                $callArgs[$k] = $v
            }
            $body.args = $callArgs
        }
    }
    'state' { $body.cmd = 'state'; if ($Target) { $body.name = $Target } }
    'wait' {
        $body.cmd = 'wait'
        $selector = Get-Selector
        if ($null -ne $selector) { $body.target = $selector }
        if ($Prop) { $body.prop = $Prop }
        if ($PSBoundParameters.ContainsKey('Equals')) { $body.equals = $Equals }
        if ($PSBoundParameters.ContainsKey('NotEquals')) { $body.notEquals = $NotEquals }
        if ($PSBoundParameters.ContainsKey('Contains')) { $body.contains = $Contains }
        if ($PSBoundParameters.ContainsKey('Regex')) { $body.matches = $Regex }
        if ($PSBoundParameters.ContainsKey('Exists')) { $body.exists = ($Exists -in 'true', '1', 'yes') }
    }
    'raw' { $body = @{}; ($Target | ConvertFrom-Json).PSObject.Properties | ForEach-Object { $body[$_.Name] = $_.Value } }
    default { [Console]::Error.WriteLine("jinspect: unknown command '$Command'. Commands: apps help ping windows tree get find click set focus snapshot actions call state wait quit raw"); exit 1 }
}

if ($Timeout -ge 0) { $body.timeout = $Timeout }
if (-not $Compact -and -not $Outline) { $body.pretty = $true }

$info = Find-App
$response = Send-Command $info $body

if ($response.Status -ne 200) {
    $message = try { ($response.Text | ConvertFrom-Json).error } catch { $response.Text }
    [Console]::Error.WriteLine("jinspect: $message")
    exit 1
}

if ($Outline) { Write-Outline ($response.Text | ConvertFrom-Json) }
else { $response.Text }
exit 0
