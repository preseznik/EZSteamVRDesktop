; EZ SteamVR Desktop View installer, built by tools/package.ps1 (Inno Setup 7).
; Installs for the current user only (no administrator rights), registers the logon watcher with
; --install, and is what the in-app updater downloads and runs with /SILENT.
#ifndef Stage
  #error Stage must point to the staged EZSteamVRDesktop folder
#endif
#ifndef PackageVersion
  #error PackageVersion must be supplied by tools/package.ps1
#endif

[Setup]
AppId={{A96861FA-785E-4BC8-8456-7FAF7402AADD}
AppName=EZ SteamVR Desktop View
AppVersion={#PackageVersion}
AppVerName=EZ SteamVR Desktop View {#PackageVersion}
AppPublisher=preseznik
AppPublisherURL=https://github.com/preseznik/EZSteamVRDesktop
AppSupportURL=https://github.com/preseznik/EZSteamVRDesktop/issues
AppUpdatesURL=https://github.com/preseznik/EZSteamVRDesktop/releases
VersionInfoVersion={#PackageVersion}
DefaultDirName={localappdata}\Programs\EZSteamVRDesktop
DisableDirPage=auto
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
OutputDir={#Stage}\..
OutputBaseFilename=EZSteamVRDesktop-{#PackageVersion}-Setup
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
SetupIconFile=..\src\app.ico
UninstallDisplayIcon={app}\EZSteamVRDesktop.exe
UninstallDisplayName=EZ SteamVR Desktop View
; The running copy is stopped in PrepareToInstall; --install starts the new one.
CloseApplications=no
SetupLogging=yes

[Messages]
FinishedLabelNoIcons=EZ SteamVR Desktop View is installed. It starts with Windows and shows your desktop whenever SteamVR runs; its settings are in the tray icon while SteamVR runs.

[Files]
Source: "{#Stage}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Run]
; Logon entry, SteamVR app list (when SteamVR runs) and the watcher, which attaches at once if SteamVR runs.
Filename: "{app}\EZSteamVRDesktop.exe"; Parameters: "--install"; Flags: runhidden waituntilterminated; StatusMsg: "Starting EZ SteamVR Desktop View..."

[UninstallRun]
Filename: "{app}\EZSteamVRDesktop.exe"; Parameters: "--uninstall"; Flags: runhidden waituntilterminated; RunOnceId: "Unregister"

[UninstallDelete]
Type: files; Name: "{app}\EZSteamVRDesktop.ini"
Type: filesandordirs; Name: "{localappdata}\EZSteamVRDesktop"

[Code]
// Stops the running copy of any version, wherever it was installed, so its files can be replaced.
function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  ResultCode: Integer;
begin
  Exec(ExpandConstant('{sys}\taskkill.exe'), '/F /IM EZSteamVRDesktop.exe', '', SW_HIDE, ewWaitUntilTerminated, ResultCode);
  Result := '';
end;
