; Tapecut installer (Inno Setup 6). Built by scripts\package.ps1, which passes
; /DAppVersion=... /DStageDir=... /DOutputDir=... and, when signing, /DSign and /Stapecutsign=...

#ifndef AppVersion
  #error AppVersion is not defined; build with scripts\package.ps1
#endif

#define AppName "Tapecut"
#define AppPublisher "Fukuoka Shimin Hall Service, Inc."
#define AppURL "https://apps.fhs.co.jp/tapecut/"
#define AppExeName "Tapecut.exe"

[Setup]
AppId={{3FD3D6C5-2E86-40BA-9769-419425204FA8}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
AppPublisher={#AppPublisher}
AppPublisherURL={#AppURL}
AppSupportURL={#AppURL}
AppUpdatesURL={#AppURL}
AppCopyright=Copyright (C) 2026 TOSHIYA INOUE
VersionInfoVersion={#AppVersion}
VersionInfoCompany={#AppPublisher}
VersionInfoDescription={#AppName} Setup
DefaultDirName={autopf}\{#AppName}
DefaultGroupName={#AppName}
DisableProgramGroupPage=yes
UninstallDisplayIcon={app}\{#AppExeName}
UninstallDisplayName={#AppName}
#ifdef Arm64
ArchitecturesAllowed=arm64
ArchitecturesInstallIn64BitMode=arm64
OutputBaseFilename=Tapecut-{#AppVersion}-arm64-Setup
#else
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
OutputBaseFilename=Tapecut-{#AppVersion}-Setup
#endif
PrivilegesRequired=admin
LicenseFile={#StageDir}\licenses\Tapecut-LICENSE-GPL-3.0.txt
OutputDir={#OutputDir}
SetupIconFile=..\res\app_icon.ico
SolidCompression=yes
Compression=lzma2/ultra64
WizardStyle=modern
CloseApplications=yes
ChangesAssociations=yes
#ifdef Sign
SignTool=tapecutsign
SignedUninstaller=yes
#endif

[Languages]
Name: "japanese"; MessagesFile: "compiler:Languages\Japanese.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[InstallDelete]
; Nothing of the other architecture (x64 <-> ARM64) may stay behind.
Type: files; Name: "{app}\*.dll"
Type: filesandordirs; Name: "{app}\platforms"
Type: filesandordirs; Name: "{app}\styles"
Type: filesandordirs; Name: "{app}\imageformats"
Type: filesandordirs; Name: "{app}\iconengines"
Type: filesandordirs; Name: "{app}\licenses"

[Files]
Source: "{#StageDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Registry]
; Tapecut projects open in Tapecut.
Root: HKA; Subkey: "Software\Classes\.tapecut"; ValueType: string; ValueName: ""; ValueData: "Tapecut.Project"; Flags: uninsdeletevalue
Root: HKA; Subkey: "Software\Classes\Tapecut.Project"; ValueType: string; ValueName: ""; ValueData: "Tapecut project"; Flags: uninsdeletekey
Root: HKA; Subkey: "Software\Classes\Tapecut.Project\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{app}\{#AppExeName},0"
Root: HKA; Subkey: "Software\Classes\Tapecut.Project\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\{#AppExeName}"" ""%1"""

[Icons]
Name: "{autoprograms}\{#AppName}"; Filename: "{app}\{#AppExeName}"
Name: "{autodesktop}\{#AppName}"; Filename: "{app}\{#AppExeName}"; Tasks: desktopicon

[Run]
Filename: "{app}\{#AppExeName}"; Description: "{cm:LaunchProgram,{#AppName}}"; Flags: nowait postinstall skipifsilent
