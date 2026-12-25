; SOCOR Diesel Monitoring System installer (Inno Setup 7.1 or newer: 1.5.2 was made with 7.1,
; and an older setup can't continue its uninstall log).
; Built by .github/workflows/release.yml:
;   iscc /DAppVersion=2.0.0 "/DSourceDir=<folder with the .exe>" "/DOutDir=<folder>" installer.iss

#ifndef AppVersion
  #error Pass the version with /DAppVersion=x.y.z
#endif
#ifndef SourceDir
  #define SourceDir "..\dist\Diesel Monitoring System"
#endif
#ifndef OutDir
  #define OutDir "..\dist"
#endif
#define AppName "Diesel Monitoring System"
#define AppExe "Diesel Monitoring System.exe"

[Setup]
; The same AppId and folder as the Python version, so this replaces it. Never change AppId.
AppId={{D7A4BE77-4EE7-4A5B-BF8A-9C0A7F2A61E1}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
AppPublisher=SOCOR Construction Corporation
VersionInfoVersion={#AppVersion}
DefaultDirName={localappdata}\SOCOR\{#AppName}
DefaultGroupName=SOCOR\{#AppName}
PrivilegesRequired=lowest
DisableProgramGroupPage=yes
; The app's single-instance lock: setup asks to close a running copy first.
AppMutex=Local\SOCORDieselMonitoringDesktop
OutputDir={#OutDir}
OutputBaseFilename=Diesel-Monitoring-Setup-{#AppVersion}
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
SetupIconFile=..\resources\icon.ico
UninstallDisplayIcon={app}\{#AppExe}
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible

[Tasks]
Name: "desktopicon"; Description: "Create a &desktop shortcut"; GroupDescription: "Additional shortcuts:"

[InstallDelete]
; Libraries of the Python version, which this version does not use. On a server PC, app.py,
; static and data (the live database) are in this folder too: never delete those.
Type: filesandordirs; Name: "{app}\_internal"

[UninstallDelete]
Type: files; Name: "{app}\app.log"
Type: files; Name: "{app}\app.log.1"
Type: files; Name: "{app}\backend.log"

[Files]
Source: "{#SourceDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{group}\{#AppName}"; Filename: "{app}\{#AppExe}"
Name: "{autodesktop}\{#AppName}"; Filename: "{app}\{#AppExe}"; Tasks: desktopicon

[Run]
Filename: "{app}\{#AppExe}"; Description: "Launch {#AppName}"; Flags: nowait postinstall skipifsilent

[UninstallRun]
; It runs in the tray, and its files can't be removed while it is open.
Filename: "{sys}\taskkill.exe"; Parameters: "/F /IM ""{#AppExe}"""; Flags: runhidden; RunOnceId: "KillSocorDiesel"

; "Start with Windows" is set by the app itself, so there is no autostart entry here.
[Registry]
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueName: "{#AppName}"; ValueType: none; Flags: uninsdeletevalue dontcreatekey
