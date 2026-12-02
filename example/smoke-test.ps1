<#
.SYNOPSIS
    Drives the example app through the jinspect client and checks what it sees (Debug builds only).

.DESCRIPTION
    Launches the Debug example (or attaches to -AppPid), types a note, saves it through an app action
    instead of the file dialog, switches tabs, sets a slider, a combo box and a toggle, takes a snapshot
    and quits. Exits non-zero if any check fails.

.EXAMPLE
    cmake --preset vs2022
    cmake --build --preset debug
    pwsh example/smoke-test.ps1
#>
param(
    [string] $Exe = (Join-Path $PSScriptRoot '..\build\vs2022\example\jinspect_example_artefacts\Debug\jinspect example.exe'),
    [int] $AppPid = 0,
    [string] $WorkDir = (Join-Path ([IO.Path]::GetTempPath()) 'jinspect-smoke-test'),
    [switch] $KeepOpen
)

$ErrorActionPreference = 'Stop'
$client = Join-Path $PSScriptRoot '..\client\jinspect.ps1'

function J {
    $output = & $client @args -AppPid $script:AppPid -Compact 2>&1
    if ($LASTEXITCODE -ne 0) { throw "jinspect $($args -join ' ') failed: $output" }
    return ($output -join "`n") | ConvertFrom-Json
}

function Check([string] $what, [bool] $ok, $detail) {
    if ($ok) { Write-Host "  ok    $what" }
    else { Write-Host "  FAIL  $what  ($detail)" -ForegroundColor Red; $script:failed = $true }
}

New-Item -ItemType Directory -Force $WorkDir | Out-Null
$noteFile = Join-Path $WorkDir 'note.txt'
$snapshot = Join-Path $WorkDir 'settings-tab.png'
Remove-Item $noteFile, $snapshot -ErrorAction SilentlyContinue

if ($AppPid -eq 0) {
    if (-not (Test-Path $Exe)) { throw "No Debug build at $Exe. Build it with: cmake --build --preset debug" }
    $AppPid = (Start-Process -FilePath $Exe -PassThru).Id
    Write-Host "Launched $Exe (pid $AppPid)"
}

$failed = $false
$note = "Hello from jinspect " + (Get-Date -Format 'HH:mm:ss')

$ping = J ping
Write-Host "Connected to $($ping.app) $($ping.version), $($ping.juce)"

Write-Host 'Notes tab'
$before = J get notes.statusLabel
Check 'starts unsaved' ($before.text -eq 'Not saved') $before.text
$edited = J set notes.editor $note
Check 'note typed' ($edited.text -eq $note) $edited.text
J call notes.saveTo "file=$noteFile" | Out-Null
$saved = J wait -Prop notes.saved -Equals true -Timeout 5000
Check 'saved through the action' ((Test-Path $noteFile) -and (Get-Content $noteFile -Raw) -eq $note) $noteFile
$status = J get notes.statusLabel
Check 'status label says saved' ($status.text -match '^Saved to ') $status.text
Check 'status label truncation is reported' ($null -ne $status.truncated) ($status | ConvertTo-Json -Compress)

Write-Host 'Settings tab'
$tab = J click main.tab.settings
Check 'settings tab button is front' ($tab.isFrontTab) $tab.isFrontTab
$tabs = J get main.tabs
Check 'active tab is Settings' ($tabs.currentTabName -eq 'Settings') $tabs.currentTabName
$volume = J set settings.volume 0.8
Check 'slider set' ([math]::Abs($volume.value - 0.8) -lt 1e-9) $volume.value
$size = J set settings.size Large
Check 'combo box set' ($size.text -eq 'Large') $size.text
$wrap = J set settings.wrap false
Check 'toggle set' (-not $wrap.toggleState) $wrap.toggleState
$state = J state settings
Check 'app state agrees' ($state.settings.size -eq 'Large' -and -not $state.settings.wrap) ($state.settings | ConvertTo-Json -Compress)

$shot = J snapshot -Out $snapshot
Check 'window snapshot written' ((Test-Path $snapshot) -and $shot.width -gt 0) "$($shot.file) $($shot.width)x$($shot.height)"

if (-not $KeepOpen) { J quit | Out-Null }

if ($failed) { Write-Host 'FAILED' -ForegroundColor Red; exit 1 }
Write-Host "PASSED. Snapshot: $snapshot"
exit 0
