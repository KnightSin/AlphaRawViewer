; Build with tools/package.ps1 -Iscc <path to Inno Setup 7 ISCC.exe>.
; Only the validated release staging tree is included. The data directory
; is a sibling of Programs and is never a target for installation or removal.
#ifndef ReleaseVersion
  #error ReleaseVersion must be set by package.ps1
#endif
#define Product "AlphaRawViewer"
#define DisplayName "Alpha RAW Viewer"
#define ReleaseName Product + "-" + ReleaseVersion + "-win-x64"
#define Payload "..\release\" + ReleaseName
#define MainExe Product + ".exe"

[Setup]
AppId={{C87821E8-BF12-4F89-B51E-BB671F15ABC5}
AppName={#DisplayName}
AppVersion={#ReleaseVersion}
AppPublisher={#Product}
AppVerName={#DisplayName} {#ReleaseVersion}
VersionInfoVersion={#ReleaseVersion}.0
VersionInfoProductName={#DisplayName}
VersionInfoProductTextVersion={#ReleaseVersion}
VersionInfoDescription=Alpha RAW Viewer 安装程序
SetupIconFile=..\src\app.ico
UninstallDisplayName={#DisplayName}
UninstallDisplayIcon={app}\{#MainExe}
OutputDir=..\release
OutputBaseFilename={#ReleaseName}-Setup
SetupArchitecture=x64
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
PrivilegesRequired=lowest
DefaultDirName={localappdata}\Programs\{#Product}
DisableProgramGroupPage=yes
DisableDirPage=auto
AllowNoIcons=yes
WizardStyle=modern dynamic
Compression=lzma2/max
SolidCompression=yes
RestartApplications=no

[Languages]
Name: "zhcn"; MessagesFile: "compiler:Languages\ChineseSimplified.isl"

[Messages]
SelectDirLabel3=将 [name] 安装到当前用户的以下文件夹。
ReadyLabel1=即将为当前用户安装 [name/ver]。
ReadyLabel2a=点击“安装”继续。原片内容保持只读。星级、颜色、旗标和裁切自动写入 RAW 旁的同名 XMP。
FinishedLabel=已安装 [name/ver]。可从开始菜单启动，按 Ctrl+O 打开照片文件夹，按 F1 查看快捷键。
FinishedLabelNoIcons=已安装 [name/ver]。启动后按 Ctrl+O 打开照片文件夹，按 F1 查看快捷键。

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; Flags: unchecked

[Files]
Source: "{#Payload}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs

[Icons]
Name: "{userprograms}\{#DisplayName}"; Filename: "{app}\{#MainExe}"; WorkingDir: "{app}"; Comment: "Sony RAW 原片浏览与选片"
Name: "{userdesktop}\{#DisplayName}"; Filename: "{app}\{#MainExe}"; WorkingDir: "{app}"; Tasks: desktopicon

[Run]
Filename: "{app}\{#MainExe}"; WorkingDir: "{app}"; Description: "启动 Alpha RAW Viewer"; Flags: nowait postinstall skipifsilent
