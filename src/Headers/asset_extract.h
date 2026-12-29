// ASSET_EXTRACT.H
// Android ships the Data folder inside the APK, but the game reads its assets
// through real file paths. On first launch (and after an update that changes
// the assets) they are copied to internal storage.
// Adapted from Cro-Mag Rally. This file is part of Bugdom. https://github.com/jorio/bugdom

#pragma once

#include "CompilerSupport/filesystem.h"

#include <functional>
#include <string>

// Returns the whole of one packaged asset, given its path relative to the APK's assets
// (e.g. "Data/files.txt"). Throws if it can't be read.
using PackagedAssetReader = std::function<std::string(const char* relativePath)>;

// Where to extract the Data folder, given SDL_GetPrefPath. Not the pref path itself: on
// Android that is internal storage, and SDL resolves a relative path such as "Data/x"
// there before it looks in the APK, so assets extracted to <pref>/Data would shadow the
// packaged ones and an app update would re-extract its own stale copies.
fs::path AndroidAssetExtractionRoot(const fs::path& prefPath);

// Reads APK assets through SDL and atomically replaces destinationRoot/Data when the
// packaged content identity (Data/content.sha256) differs from the last extraction.
void ExtractAndroidAssets(const fs::path& destinationRoot);

// Same, reading packaged assets through readPackaged (tests model the APK with it).
void ExtractAndroidAssets(const fs::path& destinationRoot, const PackagedAssetReader& readPackaged);
