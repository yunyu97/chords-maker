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

[Code]
{ An earlier Chords Maker (any version, per-user or for all users, in any folder) is removed
  before the new one is installed, so only one copy is left. }
const
  UninstKey = 'Software\Microsoft\Windows\CurrentVersion\Uninstall\{6C1E4B0A-8F55-4E5B-9C35-2B7B2A5E7C11}_is1';

function FindOld(var Root: Integer; var Cmd, Ver: String): Boolean;
var
  Roots: array[0..2] of Integer;
  i: Integer;
begin
  Roots[0] := HKCU; Roots[1] := HKLM64; Roots[2] := HKLM32;
  Result := False;
  for i := 0 to 2 do
  begin
    if (Roots[i] = HKLM64) and not IsWin64 then Continue;
    if RegQueryStringValue(Roots[i], UninstKey, 'UninstallString', Cmd) then
    begin
      Root := Roots[i];
      if not RegQueryStringValue(Roots[i], UninstKey, 'DisplayVersion', Ver) then Ver := '';
      Result := True;
      Exit;
    end;
  end;
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  Root, Code, Tries: Integer;
  Cmd, Ver: String;
begin
  Result := '';
  Tries := 0;
  while FindOld(Root, Cmd, Ver) and (Tries < 3) do
  begin
    Tries := Tries + 1;
    Log('Removing the earlier Chords Maker ' + Ver + ': ' + Cmd);
    WizardForm.PreparingLabel.Caption := 'Removing the earlier Chords Maker ' + Ver + '...';
    if not Exec(RemoveQuotes(Cmd), '/VERYSILENT /SUPPRESSMSGBOXES /NORESTART', '', SW_HIDE, ewWaitUntilTerminated, Code) then
    begin
      Result := 'The earlier Chords Maker ' + Ver + ' could not be removed (' + SysErrorMessage(Code) + '). Please uninstall it from Settings > Apps, then run this setup again.';
      Exit;
    end;
    Sleep(500);   { the uninstaller finishes deleting itself }
  end;
  if FindOld(Root, Cmd, Ver) then
    Result := 'The earlier Chords Maker ' + Ver + ' is still installed. Please uninstall it from Settings > Apps, then run this setup again.';
end;
