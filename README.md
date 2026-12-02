# EZ SteamVR Desktop View

A small SteamVR overlay that shows your Windows desktop as a floating panel whenever no VR game is
running, the way Virtual Desktop does. It is meant for SteamVR with the dashboard turned off
(`"dashboard": { "enableDashboard": false }`), where you would otherwise look at an empty space.

- The panel appears about 1.2 m in front of you when SteamVR starts.
- It hides while a VR game is running and comes back, re-centred in front of you, when the game quits.
- It follows SteamVR's recenter: after a recenter it is placed straight ahead again.
- Distance, size, curvature and height are adjusted live from a small settings window.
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
bin\EZSteamVRDesktopView.exe --install
```

SteamVR's own "start with SteamVR" list is run by the dashboard, so it does nothing while the
dashboard is disabled. `--install` therefore adds a Windows logon entry
(`HKCU\...\CurrentVersion\Run\EZSteamVRDesktopView`) that runs `EZSteamVRDesktopView.exe --watch`, and starts it
now. The watcher checks every two seconds for SteamVR, attaches the panel while SteamVR runs, and
waits again after SteamVR closes. It never starts SteamVR and never keeps it running. If SteamVR is
running, `--install` also adds the app to SteamVR's app list so it shows under its own name.

`--uninstall` stops the watcher and removes the logon entry (and the SteamVR app list entry, if
SteamVR is running). Running `bin\EZSteamVRDesktopView.exe` with no options attaches once to a running
SteamVR.

`--install` and `--uninstall` stop the running watcher, so run `--uninstall` before rebuilding and
`--install` again afterwards.

## Test helper

`build\tests\Release\scene_probe.exe [seconds]` acts as a minimal VR game for that long, to check
the panel hides and comes back. `scene_probe.exe --recenter` resets SteamVR's seated position the
way SteamVR's recenter does, to check the panel follows.

## Settings window

While SteamVR runs, EZ SteamVR Desktop View has a tray icon. Click it, or press Ctrl+Alt+Shift+S, to open the
settings window. The window stays on top, so you see it on the panel itself and can adjust with the
mouse while wearing the headset. Every change shows at once and is saved when you let go of a slider.

- **Distance**, **Width**, **Curvature**, **Height**: sliders.
- **Curve around me**: sets the curvature so the panel bends around your head at its current distance.
- **Recenter**: places the panel straight ahead of where you look.
- **Monitor**: which monitor to show.
- **Keep showing while a VR game runs**.
- **Reset to defaults** (keeps the monitor choice).

Closing the window only hides it: click the tray icon to bring it back. Right-click the tray icon
for Recenter, Show / hide panel, and Quit. Quit stops the program until the next Windows logon; run
`bin\EZSteamVRDesktopView.exe --install` to start it again sooner.

## Keys

| Keys | Action |
|---|---|
| Ctrl+Alt+Shift+S | Open the settings window |
| Ctrl+Alt+Shift+R | Re-centre the panel in front of you |
| Ctrl+Alt+Shift+D | Show or hide the panel (also during a game); resets when a game starts or quits |

## Settings file

The settings window writes `bin\EZSteamVRDesktopView.ini`. Edits made by hand apply the next time SteamVR
starts.

| Key | Default | Meaning |
|---|---|---|
| `monitor` | `-1` | `-1` = primary monitor, `0`, `1`, ... = that monitor on the headset's GPU |
| `distance` | `1.2` | Metres in front of your head |
| `width` | `1.8` | Panel width in metres |
| `curvature` | `0.15` | `0` flat to `1` full cylinder |
| `height` | `0.0` | Metres above (+) or below (-) eye height |
| `show_during_games` | `0` | `1` keeps the panel visible while a game runs |

## Log

`%LOCALAPPDATA%\EZSteamVRDesktopView\EZSteamVRDesktopView.log`, rewritten on each start.

## Limits

- Captures one monitor, which must be on the same GPU as the headset.
- A monitor set to portrait orientation is shown unrotated.
- HDR desktops are captured as SDR.

## License

MIT, see [LICENSE](LICENSE). The OpenVR SDK that the build fetches is Valve's, under its own BSD
licence (copied next to the program as `openvr_LICENSE.txt`). SteamVR is a trademark of Valve
Corporation; this project is not affiliated with Valve.
