; Recurve for Windows, with Equalizer APO's own installer inside.
; iscc /DAppVersion=0.4.0 /DDist=<folder> recurve.iss
#define Apo "EqualizerAPO-x64-1.4.2.exe"

[Setup]
AppId={{6E3F6C63-6F0B-4E0B-9C0E-4E1B7B0C2A51}
AppName=Recurve
AppVersion={#AppVersion}
AppPublisher=b8z-io
AppPublisherURL=https://github.com/b8z-io/recurve
DefaultDirName={autopf}\Recurve
DisableProgramGroupPage=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.17763
OutputDir=.
OutputBaseFilename=Recurve-{#AppVersion}-Setup
SetupIconFile=..\src\windows\recurve.ico
UninstallDisplayIcon={app}\recurve.exe
LicenseFile=..\LICENSE
Compression=lzma2
SolidCompression=yes
WizardStyle=modern

[Files]
Source: "{#Dist}\*"; DestDir: "{app}"; Flags: recursesubdirs ignoreversion

[Icons]
Name: "{autoprograms}\Recurve"; Filename: "{app}\recurve.exe"

[Run]
Filename: "{app}\{#Apo}"; StatusMsg: "Installing Equalizer APO, which plays the correction..."; Check: NeedsApo; Flags: waituntilterminated
Filename: "{app}\recurve.exe"; Description: "Open Recurve"; Flags: nowait postinstall skipifsilent runasoriginaluser

[Messages]
WelcomeLabel2=This installs Recurve, which measures your room and corrects it.%n%nIt also installs Equalizer APO, a free program that applies the correction to everything Windows plays. When that shows a list of devices, tick the output you listen to (your DAC), then OK. Restart Windows when it asks.

[Code]
function NeedsApo: Boolean;
begin
  Result := not RegValueExists(HKLM64, 'SOFTWARE\EqualizerAPO', 'InstallPath');
end;

// Equalizer APO stays, but stops playing a correction nobody can edit.
procedure CurUninstallStepChanged(Step: TUninstallStep);
var
  Folder: String;
begin
  if (Step = usUninstall) and RegQueryStringValue(HKLM64, 'SOFTWARE\EqualizerAPO', 'ConfigPath', Folder) then
    if FileExists(Folder + '\recurve.txt') then
      SaveStringToFile(Folder + '\recurve.txt', '# Recurve was removed.' + #13#10, False);
end;
