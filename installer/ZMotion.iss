; ZMotion 统一安装包：PlatformFoundation + MotionFlow Studio → 同一目录
; 由 scripts\build-unified-installer.ps1 传入版本与 PublishDir

#ifndef AppVersion
  #define AppVersion "0.3.0"
#endif
#ifndef AppTag
  #define AppTag "v0.3.0"
#endif
#ifndef VersionFourPart
  #define VersionFourPart "0.3.0.0"
#endif
#ifndef PublishDir
  #define PublishDir "..\dist\app"
#endif
#ifndef OutputDir
  #define OutputDir "..\dist\setup"
#endif

#define AppName "ZMotion"
#define AppPublisher "ZMotion"
#define AppExeName "MotionFlow.Studio.exe"
#define ConfigEditorExe "PlatformConfig.Editor.exe"
#define AppId "{{A1B2C3D4-E5F6-7890-ABCD-EF1234567890}}"
#define UninstallRegSuffix "{A1B2C3D4-E5F6-7890-ABCD-EF1234567890}_is1"

[Setup]
AppId={#AppId}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppTag}
AppPublisher={#AppPublisher}
DefaultDirName={autopf}\{#AppName}
DefaultGroupName={#AppName}
DisableProgramGroupPage=yes
OutputDir={#OutputDir}
; 文件名带 git 发布标签，例如 ZMotion-Setup-v0.3.0.exe
OutputBaseFilename=ZMotion-Setup-{#AppTag}
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
PrivilegesRequired=admin
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
VersionInfoVersion={#VersionFourPart}
VersionInfoCompany={#AppPublisher}
VersionInfoDescription=ZMotion（Studio / 配置 / Monitor）统一安装程序
VersionInfoProductName={#AppName}
VersionInfoProductVersion={#AppVersion}
UninstallDisplayIcon={app}\{#AppExeName}
CloseApplications=force

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked
Name: "monitorautostart"; Description: "开机自动启动 PlatformMonitor（推荐）"; GroupDescription: "Monitor:"; Flags: checkedonce

[Files]
Source: "{#PublishDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs; Excludes: "config\appsettings.json,config\monitor-sample-state.json,config\appsettings.json.example"
Source: "{#PublishDir}\config\appsettings.json.example"; DestDir: "{app}\config"; Flags: ignoreversion skipifsourcedoesntexist
Source: "{#PublishDir}\config\appsettings.json"; DestDir: "{app}\config"; Flags: onlyifdoesntexist skipifsourcedoesntexist
Source: "{#PublishDir}\config\monitor-sample-state.json"; DestDir: "{app}\config"; Flags: onlyifdoesntexist skipifsourcedoesntexist

[Icons]
Name: "{group}\MotionFlow Studio"; Filename: "{app}\{#AppExeName}"
Name: "{group}\配置编辑器"; Filename: "{app}\{#ConfigEditorExe}"
Name: "{group}\Monitor 监视器"; Filename: "{app}\PlatformMonitor.Viewer.exe"
Name: "{group}\操作台"; Filename: "{app}\PlatformMotion.Operator.exe"; Flags: createonlyiffileexists
Name: "{group}\日志浏览器"; Filename: "{app}\PlatformFoundation.LogViewer.exe"; Flags: createonlyiffileexists
Name: "{group}\卸载 {#AppName}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\MotionFlow Studio"; Filename: "{app}\{#AppExeName}"; Tasks: desktopicon
Name: "{autodesktop}\配置编辑器"; Filename: "{app}\{#ConfigEditorExe}"; Tasks: desktopicon
Name: "{autodesktop}\Monitor 监视器"; Filename: "{app}\PlatformMonitor.Viewer.exe"

[Registry]
Root: HKLM64; Subkey: "Software\{#AppPublisher}\{#AppName}"; ValueType: string; ValueName: "InstallPath"; ValueData: "{app}"; Flags: uninsdeletekey
Root: HKLM64; Subkey: "SYSTEM\CurrentControlSet\Control\Session Manager\Environment"; ValueType: expandsz; ValueName: "PLATFORM_FOUNDATION_HOME"; ValueData: "{app}"; Flags: uninsdeletevalue
Root: HKLM64; Subkey: "SYSTEM\CurrentControlSet\Control\Session Manager\Environment"; ValueType: expandsz; ValueName: "PLATFORM_CONFIG_EDITOR_HOME"; ValueData: "{app}"; Flags: uninsdeletevalue
Root: HKLM64; Subkey: "SYSTEM\CurrentControlSet\Control\Session Manager\Environment"; ValueType: expandsz; ValueName: "MOTIONFLOW_STUDIO_HOME"; ValueData: "{app}"; Flags: uninsdeletevalue
Root: HKLM64; Subkey: "SYSTEM\CurrentControlSet\Control\Session Manager\Environment"; ValueType: expandsz; ValueName: "ZMOTION_CONFIG_ROOT"; ValueData: "{app}\config"; Flags: uninsdeletevalue
Root: HKLM64; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "PlatformFoundation.PlatformMonitor"; ValueData: """{app}\PlatformMonitor.exe"" --background --config ""{app}\config\appsettings.json"""; Flags: uninsdeletevalue; Tasks: monitorautostart

[Run]
Filename: "{app}\{#AppExeName}"; Description: "启动 MotionFlow Studio"; Flags: nowait postinstall skipifsilent
Filename: "{app}\PlatformMonitor.exe"; Parameters: "--background --config ""{app}\config\appsettings.json"""; WorkingDir: "{app}"; Description: "立即启动 PlatformMonitor"; Flags: nowait postinstall runhidden; Tasks: monitorautostart

[Code]
function TryUninstallKey(const RegPath: String): Boolean;
var
  UninstallString: String;
  ResultCode: Integer;
begin
  Result := False;
  if RegQueryStringValue(HKLM64, RegPath, 'UninstallString', UninstallString) then
  begin
    Exec(RemoveQuotes(UninstallString), '/VERYSILENT /SUPPRESSMSGBOXES /NORESTART', '', SW_HIDE, ewWaitUntilTerminated, ResultCode);
    Result := True;
  end;
end;

function InitializeSetup(): Boolean;
begin
  Result := True;
  { 尽量卸掉旧的分体安装，避免两套目录各用旧 DLL }
  if not WizardSilent() then
  begin
    if MsgBox('将安装到同一目录「{#AppName}」。若本机已有旧版 Platform Foundation / MotionFlow Studio，建议先卸载。是否继续？',
      mbConfirmation, MB_YESNO) = IDNO then
    begin
      Result := False;
      Exit;
    end;
  end;
  TryUninstallKey('Software\Microsoft\Windows\CurrentVersion\Uninstall\{#UninstallRegSuffix}');
  TryUninstallKey('Software\Microsoft\Windows\CurrentVersion\Uninstall\{C3D4E5F6-3333-4444-5555-666677778888}_is1');
  TryUninstallKey('Software\Microsoft\Windows\CurrentVersion\Uninstall\{B5E8F1A2-3C4D-5E6F-7890-ABCDEF123456}_is1');
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  ResultCode: Integer;
begin
  if CurUninstallStep = usPostUninstall then
    Exec('taskkill.exe', '/IM PlatformMonitor.exe /F', '', SW_HIDE, ewWaitUntilTerminated, ResultCode);
end;
