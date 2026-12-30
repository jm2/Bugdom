// TVOS_STORAGE.H
// Apple TV gives apps no persistent file storage: the Caches folder that holds
// the game's prefs, saved games and high scores can be purged at any time.
// These mirror each of those files into NSUserDefaults and restore them at launch.
// This file is part of Bugdom. https://github.com/jorio/bugdom

#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// Writes back every mirrored file that is missing from folderPath (creating the folder).
void TVOSStorage_RestoreFiles(const char* folderPath);

// Mirrors folderPath/fileName into NSUserDefaults, or forgets it if the file no longer exists.
void TVOSStorage_BackupFile(const char* folderPath, const char* fileName);

#ifdef __cplusplus
}
#endif
