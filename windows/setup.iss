; Role: the installer for Windows, made with Inno Setup.
; Receives: build/package/azur, prepared by release/package.sh, and Version on the command line.
; Produces: build/release/azur-VERSION-windows-x64-setup.exe.
;
; It asks for no administrator rights: everything is for the current user. It adds azur to the
; PATH of this user, and the uninstaller puts it back as it was.

[Setup]
; Never change this number: it is how Windows knows that a new version replaces the old one.
AppId={{6F0C6B5E-3B0D-4C39-9C5B-7B8B0E8E1A52}
AppName=Azur
AppVersion={#Version}
AppPublisher=Azzury-dev
AppPublisherURL=https://github.com/Azzury-dev/azur-lang
DefaultDirName={localappdata}\Programs\Azur
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
; Windows 10 version 1903: see azur.manifest.
MinVersion=10.0.18362
ChangesEnvironment=yes
DisableProgramGroupPage=yes
LicenseFile=..\LICENSE
SourceDir=.
OutputDir=..\build\release
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
UninstallDisplayName=Azur {#Version}
UninstallDisplayIcon={app}\azur.exe

; A file that no longer exists in the new version must not stay.
[InstallDelete]
Type: filesandordirs; Name: "{app}\lib"
Type: filesandordirs; Name: "{app}\std"
Type: filesandordirs; Name: "{app}\licenses"
Type: files; Name: "{app}\*.dll"

[Files]
Source: "..\build\package\azur\*"; DestDir: "{app}"; Flags: recursesubdirs ignoreversion

[Messages]
FinishedLabelNoIcons=Azur is installed. Open a new terminal, then type: azur --version

[Code]
const
  KindOfText = 1;          { REG_SZ }
  AnyKindNotExpanded = $1000FFFF;

function RegGetValue(Root: LongWord; Key, Name: String; Flags: LongWord; var Kind: LongWord;
  Data, Size: LongWord): LongInt;
  external 'RegGetValueW@advapi32.dll stdcall';

{ The kind of the value must not change: it says if the % in it have a meaning. }
procedure WritePath(Path: String);
var
  Kind: LongWord;
begin
  if (RegGetValue(HKEY_CURRENT_USER, 'Environment', 'Path', AnyKindNotExpanded, Kind, 0, 0) = 0)
      and (Kind = KindOfText) then
    RegWriteStringValue(HKEY_CURRENT_USER, 'Environment', 'Path', Path)
  else
    RegWriteExpandStringValue(HKEY_CURRENT_USER, 'Environment', 'Path', Path);
end;

{ Where ;FOLDER starts in the path, 0 if it is not there. A ; before the path and another one
  after make every folder look the same, and Windows ignores the difference of case. }
function FindFolder(Path, Folder: String): Integer;
begin
  Result := Pos(';' + Lowercase(Folder) + ';', ';' + Lowercase(Path) + ';');
end;

procedure AddToPath(Folder: String);
var
  Path: String;
begin
  if not RegQueryStringValue(HKEY_CURRENT_USER, 'Environment', 'Path', Path) or (Path = '') then
    WritePath(Folder)
  else if FindFolder(Path, Folder) = 0 then
    WritePath(Path + ';' + Folder);
end;

procedure RemoveFromPath(Folder: String);
var
  Path: String;
  Place: Integer;
begin
  if not RegQueryStringValue(HKEY_CURRENT_USER, 'Environment', 'Path', Path) then
    exit;
  Place := FindFolder(Path, Folder);
  if Place = 0 then
    exit;
  Path := ';' + Path;
  Delete(Path, Place, Length(Folder) + 1);
  Delete(Path, 1, 1);
  if Path = '' then
    RegDeleteValue(HKEY_CURRENT_USER, 'Environment', 'Path')
  else
    WritePath(Path);
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if CurStep = ssPostInstall then
    AddToPath(ExpandConstant('{app}'));
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if CurUninstallStep = usUninstall then
    RemoveFromPath(ExpandConstant('{app}'));
end;
