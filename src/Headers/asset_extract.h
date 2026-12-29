// ASSET_EXTRACT.H
// Android ships the Data folder inside the APK, but the game reads its assets
// through real file paths. On first launch (and after an update that changes
// the assets) they are copied to internal storage.
// Adapted from Cro-Mag Rally. This file is part of Bugdom. https://github.com/jorio/bugdom

#pragma once

#include "CompilerSupport/filesystem.h"

// Reads APK assets through SDL and atomically replaces destinationRoot/Data when the
// packaged content identity (Data/content.sha256) differs from the last extraction.
void ExtractAndroidAssets(const fs::path& destinationRoot);
