; Windows installer for Vocal (VST3 with ARA 2), built with Inno Setup 6.
;
; One plug-in file serves every DAW: Vocal.vst3 contains the ARA 2
; extension. ARA hosts (Studio One, Cubase/Nuendo, REAPER, Cakewalk) use it
; as a clip extension; all other VST3 hosts load it as a real-time insert.
; Installing it once in the standard VST3 folder makes it visible to all of
; them.
;
; Build (CI does this):
;   ISCC.exe /DAppVersion=0.1.0 /DPluginDir=<...>\Release\VST3\Vocal.vst3 /DOutputDir=<...> installer\Vocal.iss

#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif
#ifndef PluginDir
  #define PluginDir "..\build\plugin\VocalPlugin_artefacts\Release\VST3\Vocal.vst3"
#endif
#ifndef OutputDir
  #define OutputDir "..\build\installer"
#endif
#ifndef CompanyName
  #define CompanyName "PluginCompany"
#endif

[Setup]
; Never change AppId: it is how Windows recognises upgrades and uninstalls.
AppId={{F7AA23C8-43AD-4759-BE35-9D0A4DE56C3D}
AppName=Vocal
AppVersion={#AppVersion}
AppVerName=Vocal {#AppVersion}
AppPublisher={#CompanyName}
VersionInfoVersion={#AppVersion}
VersionInfoProductName=Vocal
DefaultDirName={commonpf64}\{#CompanyName}\Vocal
DisableDirPage=yes
DisableProgramGroupPage=yes
OutputDir={#OutputDir}
OutputBaseFilename=Vocal-{#AppVersion}-Windows-x64-Setup
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
; 64-bit Windows 10/11 only (the plug-in is x64).
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
; The VST3 folder is under Program Files: needs admin.
PrivilegesRequired=admin
; A DAW that has the plug-in loaded locks the file: ask to close it.
CloseApplications=yes
RestartApplications=no
UninstallDisplayName=Vocal {#AppVersion} (VST3 / ARA 2)
InfoBeforeFile=InfoBefore.txt

[Types]
Name: "full"; Description: "Full installation"
Name: "custom"; Description: "Custom installation"; Flags: iscustom

[Components]
Name: "plugin"; Description: "Vocal VST3 plug-in (includes ARA 2 for Studio One, Cubase, REAPER, Cakewalk; real-time insert in all other VST3 hosts)"; Types: full custom; Flags: fixed
Name: "guide"; Description: "User manual (PDF) and DAW setup guide"; Types: full

[InstallDelete]
; Remove any older copy first, so no stale files stay inside the bundle.
Type: filesandordirs; Name: "{commoncf64}\VST3\Vocal.vst3"

[Files]
; The whole .vst3 bundle (binary, moduleinfo.json, resources), into the
; standard folder every VST3 host scans: C:\Program Files\Common Files\VST3
Source: "{#PluginDir}\*"; DestDir: "{commoncf64}\VST3\Vocal.vst3"; Components: plugin; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "DAW_SETUP.txt"; DestDir: "{app}"; Components: guide; Flags: ignoreversion isreadme
Source: "..\docs\Vocal-Manual.pdf"; DestDir: "{app}"; Components: guide; Flags: ignoreversion

[UninstallDelete]
Type: filesandordirs; Name: "{commoncf64}\VST3\Vocal.vst3"
Type: dirifempty; Name: "{app}"
Type: dirifempty; Name: "{commonpf64}\{#CompanyName}"

[Icons]
Name: "{commonprograms}\Vocal\Vocal User Manual"; Filename: "{app}\Vocal-Manual.pdf"; Components: guide
Name: "{commonprograms}\Vocal\Uninstall Vocal"; Filename: "{uninstallexe}"

[Run]
Filename: "{app}\Vocal-Manual.pdf"; Description: "Open the user manual"; Components: guide; Flags: postinstall shellexec skipifsilent
Filename: "{app}\DAW_SETUP.txt"; Description: "Open the DAW setup guide"; Components: guide; Flags: postinstall shellexec skipifsilent unchecked
