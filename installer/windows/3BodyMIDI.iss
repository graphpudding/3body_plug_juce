; Windows installer for 3Body MIDI (Inno Setup 6).
;
; Built by CI:
;   iscc /DAppVersion=0.2.0 /DVst3Dir=<...>\3Body MIDI.vst3 /DClapFile=<...>\3Body MIDI CLAP.clap
;        /DOutputDir=<dir> installer\windows\3BodyMIDI.iss
;
; Installs both plugins into the system folders every DAW looks in:
;   VST3  Common Files\VST3\3Body MIDI.vst3   (Ableton, Bitwig, Cubase, FL, Reaper…)
;   CLAP  Common Files\CLAP\3Body MIDI CLAP.clap (Bitwig, Reaper, FL…)
; The uninstaller and its record live in Program Files.

#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif
#ifndef Vst3Dir
  #define Vst3Dir "..\..\build\ThreeBodyMidi_artefacts\Release\VST3\3Body MIDI.vst3"
#endif
#ifndef ClapFile
  #define ClapFile "..\..\build\ThreeBodyMidiClap_artefacts\Release\CLAP\3Body MIDI CLAP.clap"
#endif
#ifndef OutputDir
  #define OutputDir "Output"
#endif

#define AppName "3Body MIDI"
#define Publisher "Nexora Music"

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
Type: filesandordirs; Name: "{commoncf64}\VST3\3Body MIDI.vst3"
Type: files; Name: "{commoncf64}\CLAP\3Body MIDI CLAP.clap"

[Files]
Source: "{#Vst3Dir}\*"; DestDir: "{commoncf64}\VST3\3Body MIDI.vst3"; \
    Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#ClapFile}"; DestDir: "{commoncf64}\CLAP"; Flags: ignoreversion
