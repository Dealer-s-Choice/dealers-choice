#define AppName    "Dealer's Choice"
#define AppExe     "dealers-choice.exe"
#define Publisher  "Dealer's Choice Project"
#define AppURL     "https://dealer-s-choice.github.io/"
#define IssuesURL  "https://github.com/Dealer-s-Choice/dealers-choice/issues"
; For strings in [Code], where an apostrophe has to be doubled
#define AppNameInCode StringChange(AppName, "'", "''")

#ifndef VERSION
  #define VERSION "0.0.0"
#endif
#ifndef ARCH
  #define ARCH "x86_64"
#endif

[Setup]
AppName={#AppName}
AppVersion={#VERSION}
AppPublisher={#Publisher}
AppPublisherURL={#AppURL}
AppSupportURL={#IssuesURL}
AppUpdatesURL={#AppURL}
DefaultDirName={autopf}\{#AppName}
DefaultGroupName={#AppName}
; The binaries are 64-bit, so run the installer in 64-bit mode. Without this,
; the 32-bit Inno stub stays in 32-bit mode and {autopf} resolves to
; "Program Files (x86)" instead of the real "Program Files".
; (Requires Inno Setup 6.3+ for the x64compatible/arm64 identifiers.)
#if ARCH == "aarch64"
ArchitecturesAllowed=arm64
ArchitecturesInstallIn64BitMode=arm64
#else
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
#endif
; Output goes to the repo root (script is in packaging/windows/)
OutputDir=..\..\
OutputBaseFilename=dealers-choice-{#VERSION}-windows-{#ARCH}-setup
Compression=lzma
SolidCompression=yes
WizardStyle=modern
SetupIconFile=..\..\icons\dealers-choice.ico

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Files]
; Executables
Source: "..\..\_staging\{#AppExe}";              DestDir: "{app}"; Flags: ignoreversion
; Headless server. No Start Menu shortcut: it is a console program that takes
; flags (--conf, --port), so a bare double-click would only flash a window.
Source: "..\..\_staging\dealers-choice-server.exe"; DestDir: "{app}"; Flags: ignoreversion
; Runtime DLLs collected by collect-dlls.sh
Source: "..\..\_staging\*.dll";     DestDir: "{app}"; Flags: ignoreversion
; Game data (fonts, images, sounds, translations, server.conf)
Source: "..\..\_staging\data\*"; DestDir: "{app}\data"; \
  Flags: ignoreversion recursesubdirs createallsubdirs
; Our license, and those of the libraries, fonts, images and sounds
Source: "..\..\_staging\licenses\*"; DestDir: "{app}\licenses"; \
  Flags: ignoreversion recursesubdirs createallsubdirs
; Icon
Source: "..\..\icons\dealers-choice.ico"; DestDir: "{app}"; Flags: ignoreversion

[InstallDelete]
; Installed up to v0.0.15, and in this folder by snapshots until December 2026.
; The server runs the bots now.
Type: files; Name: "{app}\dealers-choice-bot.exe"

[Icons]
Name: "{group}\{#AppName}";           Filename: "{app}\{#AppExe}"; IconFilename: "{app}\dealers-choice.ico"
Name: "{group}\Uninstall {#AppName}"; Filename: "{uninstallexe}"

[Run]
Filename: "{app}\{#AppExe}"; \
  Description: "Launch {#AppName}"; \
  Flags: nowait postinstall skipifsilent

[Code]
// Up to v0.0.15, this installer ran in 32-bit mode: the game went to "Program
// Files (x86)", with its uninstall entry in the 32-bit part of the registry.
// Setup does not look there now, so it would leave the old version installed
// beside the new one. Remove it first, because both use the same Start Menu
// shortcuts.
function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  Uninstaller: String;
  ResultCode, Waited: Integer;
begin
  Result := '';
  if not RegQueryStringValue(HKLM32,
    'Software\Microsoft\Windows\CurrentVersion\Uninstall\{#AppNameInCode}_is1',
    'UninstallString', Uninstaller) then
    exit;

  Uninstaller := RemoveQuotes(Uninstaller);
  Log('Removing the 32-bit installation: ' + Uninstaller);
  if not Exec(Uninstaller, '/VERYSILENT /SUPPRESSMSGBOXES /NORESTART', '', SW_HIDE,
    ewWaitUntilTerminated, ResultCode) then
  begin
    // The entry can outlive files that someone deleted by hand.
    Log('The old uninstaller did not start: ' + SysErrorMessage(ResultCode));
    exit;
  end;

  // The uninstaller continues as a copy of itself after this process ends. It
  // deletes the original file, then its folder if that is empty. Wait for both,
  // because the new version may go into the same folder.
  Waited := 0;
  while FileExists(Uninstaller) and (Waited < 60000) do
  begin
    Sleep(200);
    Waited := Waited + 200;
  end;
  Sleep(1000);
  if FileExists(Uninstaller) then
    Result := 'The older version of {#AppNameInCode} could not be removed. ' +
      'Please uninstall it in the Windows settings, then run this installer again.';
end;
