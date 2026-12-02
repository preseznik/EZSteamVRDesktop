# VR Desktop View

A small SteamVR overlay that shows your Windows desktop as a floating panel whenever no VR game is
running, the way Virtual Desktop does. It is meant for SteamVR with the dashboard turned off
(`"dashboard": { "enableDashboard": false }`), where you would otherwise look at an empty space.

- The panel appears about 2 m in front of you when SteamVR starts.
- It hides while a VR game is running and comes back, re-centred in front of you, when the game quits.
- It shows the monitor and the mouse pointer. You use your normal mouse and keyboard; the controllers
  do not interact with it.
- It stops capturing while hidden, so it costs nothing during games.

## Build

Needs Visual Studio with the C++ x64 tools and PowerShell 7.

```powershell
pwsh tools/build.ps1
```

The first build fetches Valve's OpenVR SDK (v2.15.6, BSD licence) into `.deps/openvr`. The program
lands in `bin/`.

## Start it with SteamVR

```powershell
bin\VRDesktopView.exe --install
```

SteamVR's own "start with SteamVR" list is run by the dashboard, so it does nothing while the
dashboard is disabled. `--install` therefore adds a Windows logon entry
(`HKCU\...\CurrentVersion\Run\VRDesktopView`) that runs `VRDesktopView.exe --watch`, and starts it
now. The watcher checks every two seconds for SteamVR, attaches the panel while SteamVR runs, and
waits again after SteamVR closes. It never starts SteamVR and never keeps it running. If SteamVR is
running, `--install` also adds the app to SteamVR's app list so it shows under its own name.

`--uninstall` stops the watcher and removes the logon entry (and the SteamVR app list entry, if
SteamVR is running). Running `bin\VRDesktopView.exe` with no options attaches once to a running
SteamVR.

`--install` and `--uninstall` stop the running watcher, so run `--uninstall` before rebuilding and
`--install` again afterwards.

## Test helper

`build\tests\Release\scene_probe.exe [seconds]` acts as a minimal VR game for that long, to check
the panel hides and comes back.

## Keys

| Keys | Action |
|---|---|
| Ctrl+Alt+Shift+R | Re-centre the panel in front of you |
| Ctrl+Alt+Shift+D | Show or hide the panel (also during a game); resets when a game starts or quits |

## Settings

`bin\VRDesktopView.ini` is written on first run. Changes apply the next time it starts.

| Key | Default | Meaning |
|---|---|---|
| `monitor` | `-1` | `-1` = primary monitor, `0`, `1`, ... = that monitor on the headset's GPU |
| `distance` | `2.0` | Metres in front of your head |
| `width` | `2.6` | Panel width in metres |
| `curvature` | `0.15` | `0` flat to `1` full cylinder |
| `height` | `0.0` | Metres above (+) or below (-) eye height |
| `show_during_games` | `0` | `1` keeps the panel visible while a game runs |

## Log

`%LOCALAPPDATA%\VRDesktopView\VRDesktopView.log`, rewritten on each start.

## Limits

- Captures one monitor, which must be on the same GPU as the headset.
- A monitor set to portrait orientation is shown unrotated.
- HDR desktops are captured as SDR.
