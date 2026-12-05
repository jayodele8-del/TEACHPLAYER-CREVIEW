# TeachPlayer Code Review Snapshot

This is a limited source-code snapshot copied from the private `jayodele8-del/TeachPlayer` repository, branch `feature/gospel-harmony`.

## Included files
- `TeachPlayer/Source/PluginProcessor.cpp`
- `TeachPlayer/Source/PluginProcessor.h`
- `TeachPlayer/Source/PluginEditor.cpp`
- `TeachPlayer/Source/PluginEditor.h`

## Review scope
Please review the VST3 hosting and instrument lifecycle, asynchronous scan/load callbacks, plugin editor ownership and destruction, audio-thread processing and locking, MIDI routing, and audio transport integration. Identify concrete defects and explain the evidence, impact, and minimal safe fixes.

This is a partial review snapshot, not a standalone buildable project. Other project files, dependencies, assets, build configuration, CI workflows, repository history, and release artifacts are intentionally excluded. Do not assume omitted code or report an issue as confirmed unless these files establish it. Ask for a specific additional file or call site if needed.

The working app has been manually tested for VST3 plugin loading, metronome sound, and onboard instrument sound. Those tests are useful context but do not prove every lifecycle or concurrency path is safe.
