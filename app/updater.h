// Self-update from GitHub releases (SOP §6): the player is asked once per start when a newer release exists.
// Off with the setting `check_updates = off`, the flag `--no-update-check`, or when RecompLauncher manages updates
// (RECOMPLAUNCHER=1). K2_UPDATE_URL points the check at a local test server (a GitHub "releases/latest" JSON).
#pragma once

namespace kessen2
{
    const char *versionString(); // "1.0.0", from CMake project(VERSION)

    // Removes the .old files a previous update left (call early in every player start).
    void updaterCleanup();

    // Checks for a newer release. Newer and the player accepts: downloads, verifies the SHA-256 GitHub reports,
    // swaps the files (old ones kept as .old, rolled back on failure), starts the new exe and returns true: the
    // caller must exit at once. Anything else (no network, up to date, Later, a failure) returns false.
    bool updaterCheckAndApply(bool enabled);
}
