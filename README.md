# NoteCatcher (v0.1, not yet compiled or tested)

## Build (Windows)
Install Visual Studio 2022 (Desktop C++), CMake and Git, then in this folder:

    cmake -B build
    cmake --build build --config Release

No tools? Upload this folder to a GitHub repository (including .github); the Actions tab builds it
and offers the plugin as a download.

Copy NoteCatcher.vst3 from build/NoteCatcher_artefacts/Release/VST3 to
C:\Program Files\Common Files\VST3, then rescan plugins in FL Studio.

## Use in FL Studio
1. Put your instrument/mic input, or an audio clip's channel, on a mixer track and load NoteCatcher there.
2. Press Record, play, press Record again.
3. Drag the orange box onto a Piano roll (or drop the file on the Channel rack).
4. Live MIDI (optional): in the plugin wrapper settings set a MIDI output port, and give the
   target synth the same input port.
5. Notation: open the .mid in MuseScore.

## Limits
- Melody mode tracks one note at a time.
- Chord mode recognises only major and minor triads, in one fixed octave.
- Timing is approximate; quantize in the Piano roll. Set the project tempo before exporting.
