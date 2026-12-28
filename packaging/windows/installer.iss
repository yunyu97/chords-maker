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

var
  RemovedVer: String;             { what was uninstalled, for the last page }
  RemovePage: TOutputProgressWizardPage;

function OldName(const Ver: String): String;
begin
  Result := 'Chords Maker';
  if Ver <> '' then Result := Result + ' ' + Ver;
end;

function VerySilent: Boolean;
var
  i: Integer;
begin
  Result := False;
  for i := 1 to ParamCount do
    if CompareText(ParamStr(i), '/VERYSILENT') = 0 then Result := True;
end;

procedure InitializeWizard;
begin
  RemovePage := CreateOutputProgressPage('Uninstalling the earlier version',
    'Setup removes the Chords Maker that is already on this computer, then installs version {#AppVersion}.');
end;

{ the "Ready to Install" page says what is going to be uninstalled }
function UpdateReadyMemo(Space, NewLine, MemoUserInfoInfo, MemoDirInfo, MemoTypeInfo, MemoComponentsInfo, MemoGroupInfo, MemoTasksInfo: String): String;
var
  Root: Integer;
  Cmd, Ver: String;
begin
  Result := '';
  if FindOld(Root, Cmd, Ver) then
    Result := 'Earlier version, uninstalled first:' + NewLine + Space + OldName(Ver) + NewLine
      + Space + ExtractFileDir(RemoveQuotes(Cmd)) + NewLine + NewLine;
  Result := Result + 'New version:' + NewLine + Space + 'Chords Maker {#AppVersion}';
  if MemoDirInfo <> '' then Result := Result + NewLine + NewLine + MemoDirInfo;
  if MemoGroupInfo <> '' then Result := Result + NewLine + NewLine + MemoGroupInfo;
  if MemoTasksInfo <> '' then Result := Result + NewLine + NewLine + MemoTasksInfo;
end;

{ Uninstalls every earlier copy. The page in this window says what is happening, and the old
  version's own uninstaller shows its progress window; it asks nothing. }
function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  Root, Code, Tries: Integer;
  Cmd, Ver, Flags: String;
begin
  Result := '';
  if not FindOld(Root, Cmd, Ver) then Exit;
  if VerySilent then Flags := '/VERYSILENT' else Flags := '/SILENT';
  Tries := 0;
  RemovePage.SetText('', '');
  RemovePage.SetProgress(0, 3);
  RemovePage.Show;
  try
    while FindOld(Root, Cmd, Ver) and (Tries < 3) do
    begin
      Tries := Tries + 1;
      Log('Removing the earlier Chords Maker ' + Ver + ': ' + Cmd);
      RemovePage.SetText('Uninstalling ' + OldName(Ver) + '...', ExtractFileDir(RemoveQuotes(Cmd)));
      RemovePage.SetProgress(1, 3);
      if not VerySilent then Sleep(1000);
      if not Exec(RemoveQuotes(Cmd), Flags + ' /SUPPRESSMSGBOXES /NORESTART', '', SW_SHOW, ewWaitUntilTerminated, Code) then
      begin
        Result := 'The earlier ' + OldName(Ver) + ' could not be removed (' + SysErrorMessage(Code) + '). Please uninstall it from Settings > Apps, then run this setup again.';
        Exit;
      end;
      Sleep(500);   { the uninstaller finishes deleting itself }
      RemovedVer := OldName(Ver);
      RemovePage.SetText(RemovedVer + ' has been uninstalled.', 'Next: installing version {#AppVersion}');
      RemovePage.SetProgress(3, 3);
      if not VerySilent then Sleep(1500);
    end;
    if FindOld(Root, Cmd, Ver) then
      Result := 'The earlier ' + OldName(Ver) + ' is still installed. Please uninstall it from Settings > Apps, then run this setup again.';
  finally
    RemovePage.Hide;
  end;
end;

procedure CurPageChanged(CurPageID: Integer);
begin
  if (CurPageID = wpFinished) and (RemovedVer <> '') then
    WizardForm.FinishedLabel.Caption := RemovedVer + ' was uninstalled and Chords Maker {#AppVersion} is now installed.' + #13#10#13#10 + WizardForm.FinishedLabel.Caption;
end;
