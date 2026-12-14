; Platform Foundation — Inno Setup（scripts/build-installer.ps1 传入版本与发布目录）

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

#define AppName "Platform Foundation"
#define AppPublisher "PlatformFoundation"
#define AppExeName "PlatformConfig.Editor.exe"
#define ConfigEditorShortcut "配置编辑器"
#define AppId "{{C3D4E5F6-3333-4444-5555-666677778888}}"
#define UninstallRegSuffix "{C3D4E5F6-3333-4444-5555-666677778888}_is1"

[Setup]
AppId={#AppId}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
AppPublisher={#AppPublisher}
DefaultDirName={autopf}\{#AppName}
DefaultGroupName={#AppName}
DisableProgramGroupPage=yes
OutputDir={#OutputDir}
OutputBaseFilename=PlatformFoundation-Setup-{#AppVersion}
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
PrivilegesRequired=admin
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
VersionInfoVersion={#VersionFourPart}
VersionInfoCompany={#AppPublisher}
VersionInfoDescription=Platform Foundation（配置 / Monitor / 操作台）安装程序
VersionInfoProductName={#AppName}
VersionInfoProductVersion={#AppVersion}
UninstallDisplayIcon={app}\{#AppExeName}
CloseApplications=force

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked
Name: "monitorautostart"; Description: "开机自动启动 PlatformMonitor（推荐，业务程序将自动连接）"; GroupDescription: "Monitor 服务:"; Flags: checkedonce

[Files]
Source: "{#PublishDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs; Excludes: "config\appsettings.json,config\monitor-sample-state.json,config\appsettings.json.example"
Source: "{#PublishDir}\config\appsettings.json.example"; DestDir: "{app}\config"; Flags: ignoreversion
Source: "{#PublishDir}\config\appsettings.json"; DestDir: "{app}\config"; Flags: onlyifdoesntexist
Source: "{#PublishDir}\config\monitor-sample-state.json"; DestDir: "{app}\config"; Flags: onlyifdoesntexist skipifsourcedoesntexist

[Icons]
Name: "{group}\{#ConfigEditorShortcut}"; Filename: "{app}\{#AppExeName}"
Name: "{group}\Monitor 监视器"; Filename: "{app}\PlatformMonitor.Viewer.exe"
Name: "{group}\操作台"; Filename: "{app}\PlatformMotion.Operator.exe"
Name: "{group}\日志浏览器"; Filename: "{app}\PlatformFoundation.LogViewer.exe"
Name: "{group}\卸载 {#AppName}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\Monitor 监视器"; Filename: "{app}\PlatformMonitor.Viewer.exe"
Name: "{autodesktop}\{#ConfigEditorShortcut}"; Filename: "{app}\{#AppExeName}"; Tasks: desktopicon
Name: "{autodesktop}\操作台"; Filename: "{app}\PlatformMotion.Operator.exe"; Tasks: desktopicon

[Registry]
Root: HKLM64; Subkey: "Software\{#AppPublisher}\{#AppName}"; ValueType: string; ValueName: "InstallPath"; ValueData: "{app}"; Flags: uninsdeletekey
Root: HKLM64; Subkey: "SYSTEM\CurrentControlSet\Control\Session Manager\Environment"; ValueType: expandsz; ValueName: "PLATFORM_FOUNDATION_HOME"; ValueData: "{app}"; Flags: uninsdeletevalue
Root: HKLM64; Subkey: "SYSTEM\CurrentControlSet\Control\Session Manager\Environment"; ValueType: expandsz; ValueName: "PLATFORM_CONFIG_EDITOR_HOME"; ValueData: "{app}"; Flags: uninsdeletevalue
Root: HKLM64; Subkey: "SYSTEM\CurrentControlSet\Control\Session Manager\Environment"; ValueType: expandsz; ValueName: "ZMOTION_CONFIG_ROOT"; ValueData: "{app}\config"; Flags: uninsdeletevalue
Root: HKLM64; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "PlatformFoundation.PlatformMonitor"; ValueData: """{app}\PlatformMonitor.exe"" --background --config ""{app}\config\appsettings.json"""; Flags: uninsdeletevalue; Tasks: monitorautostart

[Run]
Filename: "{app}\{#AppExeName}"; Description: "启动 {#ConfigEditorShortcut}"; Flags: nowait postinstall skipifsilent
Filename: "{app}\PlatformMonitor.exe"; Parameters: "--background --config ""{app}\config\appsettings.json"""; WorkingDir: "{app}"; Description: "立即启动 PlatformMonitor"; StatusMsg: "正在启动 PlatformMonitor..."; Flags: nowait postinstall runhidden; Tasks: monitorautostart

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
  Result := False;
end;

function InitializeSetup(): Boolean;
var
  UninstallString: String;
  ResultCode: Integer;
begin
  Result := True;
  if GetPriorUninstallString(UninstallString) then
  begin
    if MsgBox('检测到已安装版本，是否先卸载再继续？', mbConfirmation, MB_YESNO) = IDYES then
    begin
      Exec(RemoveQuotes(UninstallString), '/SILENT', '', SW_SHOW, ewWaitUntilTerminated, ResultCode);
    end;
  end;
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  ResultCode: Integer;
begin
  if CurUninstallStep = usPostUninstall then
    Exec('taskkill.exe', '/IM PlatformMonitor.exe /F', '', SW_HIDE, ewWaitUntilTerminated, ResultCode);
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if CurStep = ssPostInstall then
    Log('Environment: PLATFORM_FOUNDATION_HOME=' + ExpandConstant('{app}'));
end;