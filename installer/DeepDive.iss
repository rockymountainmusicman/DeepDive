; DeepDive by Umberfield Audio: the Windows installer (Inno Setup 6), made by .github/workflows/build.yml. All Umberfield Audio installers work alike:
;   VST3 plugin   C:\Program Files\Common Files\VST3\Umberfield Audio
;   app           C:\Program Files\Umberfield Audio\DeepDive, with a Desktop shortcut you can untick
; Versions from before the Umberfield Audio folder are removed first, so no plugin is there twice. Presets and settings are kept.
#ifndef MyVersion
  #define MyVersion "0.1.1"
#endif
#define MyApp "DeepDive"
#define MyVst3 "DeepDive.vst3"
#define MyExe "DeepDive.exe"

[Setup]
AppId={{9B3E6C21-4D7A-4F58-A1C2-7E5D0B8F3A64}
AppName={#MyApp}
AppVersion={#MyVersion}
AppPublisher=Umberfield Audio
DefaultDirName={autopf}\Umberfield Audio\DeepDive
DisableDirPage=yes
UsePreviousAppDir=no
DisableProgramGroupPage=yes
SourceDir=..
OutputDir=installer\Output
OutputBaseFilename=DeepDive-Setup
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
SetupIconFile=installer\Umberfield.ico
WizardSmallImageFile=installer\Umberfield-wizard.bmp,installer\Umberfield-wizard-2x.bmp
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
PrivilegesRequired=admin
UninstallDisplayName={#MyApp} (Umberfield Audio)
UninstallDisplayIcon={app}\{#MyExe}

[Types]
Name: "full"; Description: "VST3 plugin and standalone app"
Name: "custom"; Description: "Choose what to install"; Flags: iscustom

[Components]
Name: "vst3"; Description: "VST3 plugin"; Types: full custom; Flags: fixed
Name: "standalone"; Description: "Standalone app"; Types: full
Name: "cli"; Description: "Command-line runner (DeepDiveCli, for batch checks)"; Types: full

[Tasks]
Name: "desktopicon"; Description: "Put a {#MyApp} shortcut on the Desktop"; GroupDescription: "Shortcuts:"; Components: standalone

[InstallDelete]
; copies from when the maker was called uFx Audio
Type: filesandordirs; Name: "{commoncf64}\VST3\uFx Audio\{#MyVst3}"
Type: files; Name: "{commonprograms}\uFx Audio\{#MyApp}.lnk"
Type: dirifempty; Name: "{commoncf64}\VST3\uFx Audio"
Type: dirifempty; Name: "{commonprograms}\uFx Audio"
Type: filesandordirs; Name: "{commoncf64}\VST3\{#MyVst3}"
Type: files; Name: "{autoprograms}\{#MyApp}.lnk"

[Files]
Source: "dist\VST3\{#MyVst3}\*"; DestDir: "{commoncf64}\VST3\Umberfield Audio\{#MyVst3}"; Flags: recursesubdirs createallsubdirs ignoreversion; Components: vst3
Source: "dist\Standalone\{#MyExe}"; DestDir: "{app}"; Flags: ignoreversion; Components: standalone
Source: "dist\Cli\DeepDiveCli.exe"; DestDir: "{app}"; Flags: ignoreversion; Components: cli
; one uninstaller for all Umberfield Audio products: the newest version stays, and it goes with the last product
Source: "installer\uninstaller\windows\Output\Umberfield Uninstaller.exe"; DestDir: "{commonpf64}\Umberfield Audio"; Flags: sharedfile uninsnosharedfileprompt

[Icons]
Name: "{commonprograms}\Umberfield Audio\Umberfield Uninstaller"; Filename: "{commonpf64}\Umberfield Audio\Umberfield Uninstaller.exe"; Comment: "Remove Umberfield Audio products"; Flags: uninsneveruninstall
Name: "{autoprograms}\Umberfield Audio\{#MyApp}"; Filename: "{app}\{#MyExe}"; Components: standalone
Name: "{autodesktop}\{#MyApp}"; Filename: "{app}\{#MyExe}"; Components: standalone; Tasks: desktopicon

[Code]
// An installed version that lives in another folder (from before the Umberfield Audio folder) is uninstalled first.
function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  Key, OldDir, Uninstaller: String;
  Code, I: Integer;
begin
  Result := '';
  Key := 'Software\Microsoft\Windows\CurrentVersion\Uninstall\' + ExpandConstant('{{9B3E6C21-4D7A-4F58-A1C2-7E5D0B8F3A64}') + '_is1';
  if RegQueryStringValue(HKA, Key, 'Inno Setup: App Path', OldDir)
     and (CompareText(RemoveBackslashUnlessRoot(OldDir), ExpandConstant('{app}')) <> 0)
     and RegQueryStringValue(HKA, Key, 'UninstallString', Uninstaller) then
    if not Exec(RemoveQuotes(Uninstaller), '/VERYSILENT /SUPPRESSMSGBOXES /NORESTART', '', SW_HIDE, ewWaitUntilTerminated, Code) then
      Log('The earlier version could not be uninstalled: ' + SysErrorMessage(Code))
    else
      for I := 1 to 120 do begin          { it finishes in a second process, which must not undo what this installer does }
        if not RegKeyExists(HKA, Key) and not FileExists(RemoveQuotes(Uninstaller)) then Break;
        Sleep(250);
      end;
end;

// Umberfield Uninstaller is shared by all Umberfield Audio products. Windows counts them, and takes the program away with the last one; its Start
// menu entry goes here.
procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if (CurUninstallStep = usPostUninstall) and not FileExists(ExpandConstant('{commonpf64}\Umberfield Audio\Umberfield Uninstaller.exe')) then
  begin
    DeleteFile(ExpandConstant('{commonprograms}\Umberfield Audio\Umberfield Uninstaller.lnk'));
    RemoveDir(ExpandConstant('{commonprograms}\Umberfield Audio'));
    RemoveDir(ExpandConstant('{commonpf64}\Umberfield Audio'));
  end;
end;
