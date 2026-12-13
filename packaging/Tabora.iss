; Inno Setup 7, one explicitly selected payload.
#ifndef AppExe
  #error AppExe must point to the installed build of Tabora.exe
#endif
#define AppVersion GetStringFileInfo(AppExe, "ProductVersion")

[Setup]
AppId={{1F3E81BF-0DAD-467C-B1D5-65100FE7B1FE}
AppName=Tabora
AppVersion={#AppVersion}
AppVerName=Tabora {#AppVersion}
VersionInfoVersion={#AppVersion}.0
VersionInfoProductVersion={#AppVersion}.0
VersionInfoProductTextVersion={#AppVersion}
VersionInfoProductName=Tabora
SetupIconFile=..\src\Tabora.ico
UninstallDisplayIcon={app}\Tabora.exe
PrivilegesRequired=lowest
SetupArchitecture=x64
ArchitecturesAllowed=x64os
ArchitecturesInstallIn64BitMode=x64os
MinVersion=10.0.19045
DefaultDirName={localappdata}\Programs\Tabora
DisableDirPage=no
DisableProgramGroupPage=yes
WizardStyle=modern dynamic
ShowLanguageDialog=yes
OutputBaseFilename=Tabora-Setup-x64
Compression=lzma2
SolidCompression=yes
AppMutex=Local\Tabora.Main
CloseApplications=no
RestartApplications=no

[Languages]
Name: "ru"; MessagesFile: "compiler:Languages\Russian.isl"
Name: "en"; MessagesFile: "compiler:Default.isl"

[Messages]
ru.SetupAppRunningError=Выберите «Выход из Tabora» в трее. Окна группы останутся открытыми отдельно.%n%nЗатем нажмите «ОК», чтобы продолжить установку.
ru.UninstallAppRunningError=Выберите «Выход из Tabora» в трее. Окна группы останутся открытыми отдельно.%n%nЗатем нажмите «ОК», чтобы продолжить удаление.
en.SetupAppRunningError=Choose Exit in the Tabora tray menu to restore the grouped windows. Then click OK to continue installation.
en.UninstallAppRunningError=Choose Exit in the Tabora tray menu to restore the grouped windows. Then click OK to continue uninstalling.

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked
Name: "startup"; Description: "{cm:AutoStartProgram,Tabora}"; GroupDescription: "{cm:AutoStartProgramGroupDescription}"

[Files]
Source: "{#AppExe}"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{userprograms}\Tabora"; Filename: "{app}\Tabora.exe"; WorkingDir: "{app}"
Name: "{userdesktop}\Tabora"; Filename: "{app}\Tabora.exe"; WorkingDir: "{app}"; Tasks: desktopicon
Name: "{userstartup}\Tabora"; Filename: "{app}\Tabora.exe"; WorkingDir: "{app}"; Tasks: startup

[Run]
Filename: "{app}\Tabora.exe"; Description: "{cm:LaunchProgram,Tabora}"; WorkingDir: "{app}"; Flags: postinstall nowait skipifsilent
