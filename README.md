# EZ SteamVR Desktop View

A small SteamVR overlay that shows your Windows desktop as a floating panel whenever no VR game is
running, the way Virtual Desktop does. It is meant for SteamVR with the dashboard turned off
(`"dashboard": { "enableDashboard": false }`), where you would otherwise look at an empty space.

- The panel appears about 1.2 m in front of you once you put the headset on.
- It hides while a VR game is running and comes back where it was when the game quits.
- It stays where it is in the room when you take the headset off and put it back on. After SteamVR's
  recenter, or a new play area, it is placed straight ahead again once you wear the headset.
- Distance, size, curvature and height are adjusted live from a small settings window.
- It shows the monitor and the mouse pointer. You use your normal mouse and keyboard; the VR
  controllers do not interact with it.
- Its shortcuts can be any key, a mouse button, or a button on any connected game controller, wheel,
  button box or joystick.
- It stops capturing while hidden, so it costs nothing during games.
- It tells you when a new version is out and updates itself with one click.

## Install

Download `EZSteamVRDesktop-<version>-Setup.exe` from the
[releases](https://github.com/preseznik/EZSteamVRDesktop/releases) and run it. It installs for your
Windows user only (no administrator rights) into `%LOCALAPPDATA%\Programs\EZSteamVRDesktop`, starts
with Windows from then on, and shows the panel whenever SteamVR runs. Remove it from Windows' Apps
list. Settings of an earlier copy started from another folder (such as the 1.0 and 1.1 zips) are
taken over.

### Portable

To run it without installing, take `EZSteamVRDesktop-<version>-portable.zip` from the same release
and extract it anywhere. Start `EZSteamVRDesktop.exe` while SteamVR runs to show the panel for that
SteamVR session. To have it start by itself, run `.\EZSteamVRDesktop.exe --install` in that folder:
this only adds a Windows logon entry for that exe (see below), and `--uninstall` removes it again.
Settings stay in `EZSteamVRDesktop.ini` next to the exe.

## Updates

When SteamVR starts (at most every 6 hours) and once a day while it runs, the program asks GitHub
for the newest release of this repository, without signing in and sending nothing but its version
in the User-Agent. When there is a newer one, the tray shows a notification and the settings window
an **Update to X.Y.Z** button with a **What's new** link. Nothing is downloaded until you click it.
A portable copy (any copy without the installer's `unins000.exe` next to it) shows **Download X.Y.Z**
instead, which opens the release page: it is never turned into an installed copy.

Clicking downloads that release's `EZSteamVRDesktop-X.Y.Z-Setup.exe` into
`%LOCALAPPDATA%\EZSteamVRDesktop\updates`, checks it against the SHA-256 digest GitHub keeps for the
asset (it is not run if it differs), and runs it silently: the installer stops this copy, replaces
it and starts the new version, which attaches to SteamVR again within a few seconds. Prereleases
are never offered. `check_updates=0` in the settings file stops the automatic checks; the button
still checks by hand.

## Build

Needs Visual Studio with the C++ x64 tools and PowerShell 7.

```powershell
pwsh tools/build.ps1
```

The first build fetches Valve's OpenVR SDK (v2.15.6, BSD licence) into `.deps/openvr`. The program
lands in `bin/`.

### Release

The version is set in `src/version.h`. `pwsh tools/package.ps1` makes a clean build and writes
`dist/<version>/EZSteamVRDesktop-<version>-Setup.exe`, `EZSteamVRDesktop-<version>-portable.zip` and
`SHA256SUMS.txt` (needs Inno Setup 7 in
`%LOCALAPPDATA%\Programs\Inno Setup 7`). Publish them as a GitHub release tagged `v<version>`, not
marked as a prerelease: the updater only takes the latest release, and only its installer with that
exact name.

## Start it with SteamVR (without the installer)

The installer does this for you. For a copy you built:

```powershell
bin\EZSteamVRDesktop.exe --install
```

SteamVR's own "start with SteamVR" list is run by the dashboard, so it does nothing while the
dashboard is disabled. `--install` therefore adds a Windows logon entry
(`HKCU\...\CurrentVersion\Run\EZSteamVRDesktop`) that runs `EZSteamVRDesktop.exe --watch`, and starts it
now. The watcher checks every two seconds for SteamVR, attaches the panel while SteamVR runs, and
waits again after SteamVR closes. It never starts SteamVR and never keeps it running. If SteamVR is
running, `--install` also adds the app to SteamVR's app list so it shows under its own name.

`--uninstall` stops the watcher and removes the logon entry (and the SteamVR app list entry, if
SteamVR is running). Running `bin\EZSteamVRDesktop.exe` with no options attaches once to a running
SteamVR.

`--install` and `--uninstall` stop the running watcher, so run `--uninstall` before rebuilding and
`--install` again afterwards.

## Test helper

`build\tests\Release\scene_probe.exe [seconds]` acts as a minimal VR game for that long, to check
the panel hides and comes back. `scene_probe.exe --recenter` resets SteamVR's seated position the
way SteamVR's recenter does, to check the panel follows.

`build\tests\Release\shortcuts_probe.exe` checks the shortcuts without SteamVR: `--strings` (settings
file forms), `--devices` (the game controllers it finds), `--ui [seconds]` (the settings window, printing
shortcuts as they fire) and `--auto <bmp>` (picks and fires shortcuts with injected Ctrl+Alt+Shift+F23
and Ctrl+Alt+Shift+mouse back).

`build\tests\Release\update_probe.exe` checks the updater: `--offline` (version rules and which
release assets are accepted), `--check` (asks GitHub now) and `--download <folder>` (downloads the
v1.1.0 zip through the SHA-256-checked path, then refuses it with a wrong digest).

## Settings window

While SteamVR runs, EZ SteamVR Desktop View has a tray icon. Click it, or press Ctrl+Alt+Shift+S, to open the
settings window. The window stays on top, so you see it on the panel itself and can adjust with the
mouse while wearing the headset. Every change shows at once and is saved when you let go of a slider.

- **Distance**, **Width**, **Curvature**, **Height**: sliders.
- **Curve around me**: sets the curvature so the panel bends around your head at its current distance.
- **Recenter**: places the panel straight ahead of where you look.
- **Monitor**: which monitor to show.
- **Keep showing while a VR game runs**.
- **Shortcuts**: click one, then press the key or button to use (see below). **Clear** removes it,
  **Default shortcuts** puts back Ctrl+Alt+Shift+S, R and D.
- **Reset to defaults** (keeps the monitor choice and the shortcuts).

Closing the window only hides it: click the tray icon to bring it back. Right-click the tray icon
for Recenter, Show / hide panel, and Quit. Quit stops the program until the next Windows logon; run
`bin\EZSteamVRDesktop.exe --install` to start it again sooner.

## Shortcuts

| Default | Action |
|---|---|
| Ctrl+Alt+Shift+S | Open the settings window |
| Ctrl+Alt+Shift+R | Re-centre the panel in front of you |
| Ctrl+Alt+Shift+D | Show or hide the panel (also during a game); resets when a game starts or quits |

To change one, click it in the settings window and press what you want to use instead; Esc cancels.
It works whichever program has the focus, also during a VR game. It can be:

- A key, with or without Ctrl, Alt, Shift and Win. Keys that type something (letters, digits, Space,
  Enter) need Ctrl, Alt or Win with them. The key is taken from every other program, so pick one
  nothing else uses; a key another program already uses is shown as "(in use)".
- The middle, back or forward mouse button, with or without modifiers. The click also still reaches
  the program under the pointer.
- A button or D-pad direction on an Xbox controller (also LT and RT), read with XInput.
- A button or hat direction on any other game controller: wheel, button box, joystick or gamepad. The
  shortcut belongs to that controller model, so it keeps working after it is plugged into another
  port. Buttons held down when listening starts (latching switches) are not taken.

A controller shortcut also reaches the game, so pick a button the game does not use.

## Settings file

The settings window writes `bin\EZSteamVRDesktop.ini`. Edits made by hand apply the next time SteamVR
starts.

| Key | Default | Meaning |
|---|---|---|
| `monitor` | `-1` | `-1` = primary monitor, `0`, `1`, ... = that monitor on the headset's GPU |
| `distance` | `1.2` | Metres in front of your head |
| `width` | `1.8` | Panel width in metres |
| `curvature` | `0.15` | `0` flat to `1` full cylinder |
| `height` | `0.0` | Metres above (+) or below (-) eye height |
| `show_during_games` | `0` | `1` keeps the panel visible while a game runs |
| `check_updates` | `1` | `0` stops the automatic update checks |

The shortcuts are under `[shortcuts]` as `open_settings`, `recenter` and `show_hide`, best changed
from the settings window. `none` is no shortcut; a missing or unreadable value is the default.

## Log

`%LOCALAPPDATA%\EZSteamVRDesktop\EZSteamVRDesktop.log`, rewritten on each start.

## Limits

- Captures one monitor, which must be on the same GPU as the headset.
- A monitor set to portrait orientation is shown unrotated.
- HDR desktops are captured as SDR.

## License

MIT, see [LICENSE](LICENSE). The OpenVR SDK that the build fetches is Valve's, under its own BSD
licence (copied next to the program as `openvr_LICENSE.txt`). SteamVR is a trademark of Valve
Corporation; this project is not affiliated with Valve.
