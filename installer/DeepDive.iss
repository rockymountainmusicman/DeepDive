; Inno Setup script, built by the CI workflow (see .github/workflows/build.yml)
[Setup]
AppId={{9B3E6C21-4D7A-4F58-A1C2-7E5D0B8F3A64}
AppName=DeepDive
AppVersion=0.1.0
AppPublisher=uFx
DefaultDirName={autopf}\DeepDive
DisableProgramGroupPage=yes
SourceDir=..
OutputDir=installer\Output
OutputBaseFilename=DeepDive-Setup
Compression=lzma2
SolidCompression=yes
ArchitecturesAllowed=x64
ArchitecturesInstallIn64BitMode=x64
PrivilegesRequired=admin

[Types]
Name: "full"; Description: "Full installation"
Name: "custom"; Description: "Custom installation"; Flags: iscustom

[Components]
Name: "vst3"; Description: "VST3 plugin"; Types: full custom; Flags: fixed
Name: "standalone"; Description: "Standalone application"; Types: full
Name: "cli"; Description: "Command-line runner (DeepDiveCli, for batch checks)"; Types: full

[Tasks]
Name: "desktopicon"; Description: "Create a desktop shortcut for the standalone app"; Components: standalone

[Files]
Source: "dist\VST3\DeepDive.vst3\*"; DestDir: "{commoncf64}\VST3\DeepDive.vst3"; Flags: recursesubdirs createallsubdirs ignoreversion; Components: vst3
Source: "dist\Standalone\DeepDive.exe"; DestDir: "{app}"; Flags: ignoreversion skipifsourcedoesntexist; Components: standalone
Source: "dist\Cli\DeepDiveCli.exe"; DestDir: "{app}"; Flags: ignoreversion skipifsourcedoesntexist; Components: cli

[Icons]
Name: "{autoprograms}\DeepDive"; Filename: "{app}\DeepDive.exe"; Components: standalone
Name: "{autodesktop}\DeepDive"; Filename: "{app}\DeepDive.exe"; Components: standalone; Tasks: desktopicon
