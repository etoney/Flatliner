# Flatliner

An auto leveler (VST3 / AU) by **Castle Danger Music Company**. *Level the Field.*

Flatliner listens to the track and levels it for you, pushing quiet passages up and pulling loud ones down so the performance sits on one flat line. Use it on a lead vocal, lead guitar, bass, voice-over or anything that jumps around.

- **Target / Range / Speed:** the level to aim for, how far the level may move, and how fast it moves (cuts are always faster than boosts)
- **Gate:** Flatliner holds below this level so breaths, hiss and room noise don't get pushed up
- **Lookahead:** 0-50 ms; the audio is delayed while Flatliner listens early, so the level is already moving when a phrase arrives (latency reported to the host)
- **Music:** route the backing track to the sidechain and the target rises with the music
- **Extras:** live scrolling scope, gain gauge, input / gain / output meters, factory + user presets
- **ARA:** apply Flatliner to the clip itself and it plans the leveling from the whole take, with no latency

See `controls.txt` for every control and `readme.txt` for installing.

## Building

Pushing to `main` runs GitHub Actions, which builds macOS (VST3 + AU, universal) and Windows (VST3), then:

- uploads the builds as workflow artifacts, and
- pushes the release zips to the `downloads-macos` / `downloads-windows` branches.

A Linux job runs the headless checks (`test/snapshot.cpp`): DSP tests (levelling, RIDE off, range, gate, lookahead latency and effect, music sidechain, output trim), preset checks, and renders the editor to PNGs, uploaded as the `gui-snapshots` artifact.

Local build:

```
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --target Flatliner_VST3
```

Built with JUCE 8.0.15 (same as Cutthroat, DREAD, Possessed and Dead Air).

## Update checker

When the plugin window opens, the plugin checks <https://castledangermusic.com/wp-content/uploads/cdm/plugin-versions.json> on a background thread (at most once a day, shared by every Castle Danger plugin on the computer). If that file lists a newer version for this plugin, a small **UPDATE** lamp appears on the Castle Danger plate; clicking it opens the download page on castledangermusic.com. The plugin never downloads or installs anything, and stays silent when offline. The code is `Source/CDUpdate.h`, identical in every Castle Danger plugin.

**Releasing:** after a new build is downloadable on the site, raise this plugin's `version` in `wp-content/uploads/cdm/plugin-versions.json` on the site (CD Connect `write_file`). Don't raise it before the download is live, or users will be sent to the old build.

To turn the check off on a machine, create an empty file named `no-update-check` in `~/Library/Application Support/Castle Danger/` (macOS) or `%APPDATA%\Castle Danger\` (Windows).
