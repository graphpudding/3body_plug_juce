; Windows installer for ThreeBody MIDI (Inno Setup 6).
;
; Built by CI:
;   iscc /DAppVersion=0.3.0 /DVst3Dir=<...>\ThreeBody MIDI.vst3 /DOutputDir=<dir> installer\windows\3BodyMIDI.iss
;
; Installs the plugin into the system folder every DAW looks in:
;   VST3  Common Files\VST3\ThreeBody MIDI.vst3   (Ableton, Bitwig, Cubase, FL, Reaper…)
; Older versions were called "3Body MIDI" and had a CLAP: both are removed ([InstallDelete]).
; The uninstaller and its record live in Program Files.

#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif
#ifndef Vst3Dir
  #define Vst3Dir "..\..\build\ThreeBodyMidi_artefacts\Release\VST3\ThreeBody MIDI.vst3"
#endif
#ifndef OutputDir
  #define OutputDir "Output"
#endif

#define AppName "ThreeBody MIDI"
#define Publisher "No-Mirage Music"

[Setup]
; Keep this id: it is how upgrades and the uninstaller find the install.
AppId={{9C4E2B17-6A3D-4F85-B1E0-7D2A5C8F3E61}
AppName={#AppName}
AppVersion={#AppVersion}
AppPublisher={#Publisher}
DefaultDirName={autopf}\{#Publisher}\{#AppName}
DefaultGroupName={#AppName}
DisableProgramGroupPage=yes
DisableDirPage=yes
OutputDir={#OutputDir}
OutputBaseFilename=3BodyMIDI-{#AppVersion}-Windows-Setup
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
; 64-bit only, like the plugins.
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
; Common Files\VST3 and \CLAP need administrator rights.
PrivilegesRequired=admin
UninstallDisplayName={#AppName}
SetupLogging=yes

; An update replaces the plugins as a whole, so files an older version had
; and this one dropped do not linger inside the bundle.
[InstallDelete]
Type: filesandordirs; Name: "{commoncf64}\VST3\ThreeBody MIDI.vst3"
Type: filesandordirs; Name: "{commoncf64}\VST3\3Body MIDI.vst3"
Type: files; Name: "{commoncf64}\CLAP\3Body MIDI CLAP.clap"

[Files]
Source: "{#Vst3Dir}\*"; DestDir: "{commoncf64}\VST3\ThreeBody MIDI.vst3"; \
    Flags: ignoreversion recursesubdirs createallsubdirs
