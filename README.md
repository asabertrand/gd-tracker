# GD Tracker

A Geode mod that logs every Geometry Dash attempt (deaths and completions) so you can see where you die, how your bests are trending, and eventually when a run is worth alerting viewers about.

## What it records

For each attempt: player name, level ID and name, percent and x-position at death, whether it was a completion, practice mode, start position, platformer, attempt length, best before the attempt, whether it was a new best, attempt number, and a session ID.

Attempts are queued on the device and uploaded in batches, so nothing is lost when you're offline.

## Install (Android)

1. Install the Geode Launcher from [geode-sdk.org](https://geode-sdk.org).
2. Download `asa.gd-tracker.geode` from the [latest release](../../releases/tag/latest).
3. In Geode, open the mods list, tap the folder icon, and put the file in the mods folder (or use "Install from file"), then restart GD.

## Settings

- **Tracking enabled**: turn uploads on or off.
- **Player name**: what your attempts are saved under (defaults to your GD account name).
- **Track practice mode**: whether practice attempts are logged.

## Building

Every push to `main` is built by GitHub Actions for Android (32 and 64-bit) and Windows, and published as the `latest` release.
