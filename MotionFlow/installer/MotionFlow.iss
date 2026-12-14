; MotionFlow Studio — Inno Setup（由 scripts/build-installer.ps1 传入版本与发布目录）
; 需要：Inno Setup 6/7（ISCC.exe）

#ifndef AppVersion
  #define AppVersion "0.1.0"
#endif
#ifndef VersionFourPart
  #define VersionFourPart "0.1.0.0"
#endif
#ifndef PublishDir
  #define PublishDir "..\dist\installer-publish"
#endif
#ifndef OutputDir
  #define OutputDir "..\dist\setup"
#endif

#define AppName "MotionFlow Studio"
#define AppPublisher "MotionFlow"
#define AppExeName "MotionFlow.Studio.exe"
#define AppId "{{B5E8F1A2-3C4D-5E6F-7890-ABCDEF123456}}"
; Registry uninstall key (single braces) must match AppId
#define UninstallRegSuffix "{B5E8F1A2-3C4D-5E6F-7890-ABCDEF123456}_is1"

[Setup]
AppId={#AppId}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
AppPublisher={#AppPublisher}
DefaultDirName={autopf}\{#AppName}
DefaultGroupName={#AppName}
DisableProgramGroupPage=yes
LicenseFile=
OutputDir={#OutputDir}
OutputBaseFilename=MotionFlow-Setup-{#AppVersion}
SetupIconFile=
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
PrivilegesRequired=admin
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
VersionInfoVersion={#VersionFourPart}
VersionInfoCompany={#AppPublisher}
VersionInfoDescription={#AppName} 安装程序
VersionInfoProductName={#AppName}
VersionInfoProductVersion={#AppVersion}
VersionInfoCopyright=Copyright (C) {#AppPublisher}
UninstallDisplayIcon={app}\{#AppExeName}
CloseApplications=force

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Files]
Source: "{#PublishDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs; Excludes: "config\appsettings.json,config\monitor-sample-state.json"
Source: "{#PublishDir}\config\appsettings.json.example"; DestDir: "{app}\config"; Flags: ignoreversion skipifsourcedoesntexist
Source: "{#PublishDir}\config\README.txt"; DestDir: "{app}\config"; Flags: ignoreversion skipifsourcedoesntexist

[Icons]
Name: "{group}\{#AppName}"; Filename: "{app}\{#AppExeName}"
Name: "{group}\卸载 {#AppName}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\{#AppName}"; Filename: "{app}\{#AppExeName}"; Tasks: desktopicon

[Registry]
Root: HKLM64; Subkey: "Software\{#AppPublisher}\{#AppName}"; ValueType: string; ValueName: "InstallPath"; ValueData: "{app}"; Flags: uninsdeletekey
Root: HKLM64; Subkey: "SYSTEM\CurrentControlSet\Control\Session Manager\Environment"; ValueType: expandsz; ValueName: "MOTIONFLOW_STUDIO_HOME"; ValueData: "{app}"; Flags: uninsdeletevalue

[Run]
Filename: "{app}\{#AppExeName}"; Description: "{cm:LaunchProgram,{#StringChange(AppName, '&', '&&')}}"; Flags: nowait postinstall skipifsilent

[Code]
function GetPriorUninstallString(var UninstallString: String): Boolean;
var
  RegPath: String;
begin
  RegPath := 'Software\Microsoft\Windows\CurrentVersion\Uninstall\{#UninstallRegSuffix}';
  if RegQueryStringValue(HKLM64, RegPath, 'UninstallString', UninstallString) then
  begin
    Result := True;
    Exit;
  end;
  if RegQueryStringValue(HKLM32, RegPath, 'UninstallString', UninstallString) then
  begin
    Result := True;
    Exit;
  end;
  if RegQueryStringValue(HKCU, RegPath, 'UninstallString', UninstallString) then
  begin
    Result := True;
    Exit;
  end;
  Result := False;
end;

function UninstallPreviousVersion(): Boolean;
var
  UninstallString: String;
  ResultCode: Integer;
begin
  Result := True;
  if not GetPriorUninstallString(UninstallString) then
    Exit;

  if not WizardSilent() then
  begin
    if MsgBox('检测到已安装的旧版本「{#AppName}」。' + #13#10 +
      '将先卸载旧版本，再继续安装。是否继续？',
      mbConfirmation, MB_YESNO) = IDNO then
    begin
      Result := False;
      Exit;
    end;
  end;

  if not Exec(RemoveQuotes(UninstallString),
    '/VERYSILENT /SUPPRESSMSGBOXES /NORESTART', '', SW_HIDE, ewWaitUntilTerminated, ResultCode) then
  begin
    MsgBox('无法运行旧版本的卸载程序。' + #13#10 +
      '请在「设置 → 应用」中手动卸载后，再运行本安装包。',
      mbError, MB_OK);
    Result := False;
    Exit;
  end;

  { Inno uninstaller: 0 = success; non-zero may still be partial — block install to avoid mixed versions }
  if ResultCode <> 0 then
  begin
    MsgBox('卸载旧版本未完全成功（代码 ' + IntToStr(ResultCode) + '）。' + #13#10 +
      '请先手动卸载旧版本，再重新安装。',
      mbError, MB_OK);
    Result := False;
  end;
end;

function InitializeSetup(): Boolean;
begin
  Result := UninstallPreviousVersion();
end;