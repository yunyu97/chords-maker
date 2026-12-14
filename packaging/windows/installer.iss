; Inno Setup script for Chords Maker. Built in CI: iscc /DSrcDir=<install dir> /DAppVersion=x.y.z installer.iss
#ifndef AppVersion
  #define AppVersion "1.0.0"
#endif
[Setup]
AppId={{6C1E4B0A-8F55-4E5B-9C35-2B7B2A5E7C11}
AppName=Chords Maker
AppVersion={#AppVersion}
AppPublisher=yunyu97
AppPublisherURL=https://github.com/yunyu97
DefaultDirName={autopf}\Chords Maker
DefaultGroupName=Chords Maker
UninstallDisplayIcon={app}\chords-maker.exe
OutputBaseFilename=ChordsMaker-windows-setup
SetupIconFile={#SrcDir}\..\chords-maker.ico
Compression=lzma2
SolidCompression=yes
ArchitecturesInstallIn64BitMode=x64compatible
ArchitecturesAllowed=x64compatible
PrivilegesRequiredOverridesAllowed=dialog
WizardStyle=modern
ChangesAssociations=no

[Files]
Source: "{#SrcDir}\*"; DestDir: "{app}"; Flags: recursesubdirs ignoreversion

[Icons]
Name: "{group}\Chords Maker"; Filename: "{app}\chords-maker.exe"
Name: "{group}\Uninstall Chords Maker"; Filename: "{uninstallexe}"
Name: "{autodesktop}\Chords Maker"; Filename: "{app}\chords-maker.exe"; Tasks: desktopicon

[Tasks]
Name: "desktopicon"; Description: "Create a desktop shortcut"; Flags: unchecked

[Run]
Filename: "{app}\chords-maker.exe"; Description: "Start Chords Maker"; Flags: nowait postinstall skipifsilent
