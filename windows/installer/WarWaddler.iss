#ifndef AppVersion
  #error AppVersion is required
#endif
#ifndef Payload
  #error Payload is required
#endif

[Setup]
AppId={{F3FEF78C-9179-4FA0-B81A-38D294CB07C4}
AppName=WarWaddler
AppVersion={#AppVersion}
AppPublisher=WarWaddler
AppVerName=WarWaddler {#AppVersion}
DefaultDirName={localappdata}\Programs\WarWaddler
DefaultGroupName=WarWaddler
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
ArchitecturesAllowed=x64os
ArchitecturesInstallIn64BitMode=x64os
MinVersion=10.0.19045
SetupIconFile=..\WarWaddler.ico
UninstallDisplayIcon={app}\WarWaddler.exe
UninstallDisplayName=WarWaddler
VersionInfoVersion={#AppVersion}.0
VersionInfoProductName=WarWaddler Setup
VersionInfoDescription=WarWaddler Windows installer
VersionInfoCompany=WarWaddler
OutputBaseFilename=WarWaddler-Setup
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
CloseApplications=yes
CloseApplicationsFilter=WarWaddler.exe
RestartApplications=no
UsePreviousAppDir=yes

[Tasks]
Name: "desktopicon"; Description: "Create a desktop shortcut"; Flags: unchecked

[Files]
Source: "{#Payload}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{group}\WarWaddler"; Filename: "{app}\WarWaddler.exe"; WorkingDir: "{app}"
Name: "{userdesktop}\WarWaddler"; Filename: "{app}\WarWaddler.exe"; WorkingDir: "{app}"; Tasks: desktopicon

[Run]
Filename: "{app}\WarWaddler.exe"; Description: "Launch WarWaddler"; WorkingDir: "{app}"; Flags: nowait postinstall skipifsilent

[Code]
function SameOrChild(Path, Parent: String): Boolean;
begin
  Path := AddBackslash(RemoveBackslashUnlessRoot(ExpandFileName(Path)));
  Parent := AddBackslash(RemoveBackslashUnlessRoot(ExpandFileName(Parent)));
  Result := CompareText(Copy(Path, 1, Length(Parent)), Parent) = 0;
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  Target, DataDir, LegacyDir, CustomData: String;
begin
  Target := WizardDirValue;
  DataDir := ExpandConstant('{localappdata}\WarWaddler');
  LegacyDir := ExpandConstant('{localappdata}\SignalRoute');
  CustomData := GetEnv('WARWADDLER_DATA_DIR');
  Result := '';
  if SameOrChild(Target, DataDir) or SameOrChild(DataDir, Target) or
     SameOrChild(Target, LegacyDir) or SameOrChild(LegacyDir, Target) or
     ((CustomData <> '') and (SameOrChild(Target, CustomData) or SameOrChild(CustomData, Target))) then
    Result := 'Choose a program folder separate from your WarWaddler data folders.';
end;
