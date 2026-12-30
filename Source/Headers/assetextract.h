#pragma once

#include "CompilerSupport/filesystem.h"

#include <functional>
#include <string>

// Reads a packaged asset ("Data/...") and returns its bytes, or throws.
using PackagedAssetReader = std::function<std::string(const char* relativePath)>;

// Where the APK's assets are extracted, given SDL_GetPrefPath's directory.
// On Android, SDL opens a relative path from internal storage (which is also the
// pref path) before looking in the APK. Extracting into <pref>/Data would make
// every later "Data/..." read return the extracted copy instead of the APK's,
// so an app update would re-extract the old bytes. A subdirectory avoids that.
fs::path AndroidAssetExtractionRoot(const fs::path& prefPath);

// Read APK assets through SDL and atomically replace the extracted Data directory
// when the generated content identity differs from the last successful extraction.
void ExtractAndroidAssets(const fs::path& destinationRoot);

// Same, reading the packaged files (content.sha256, files.txt and every listed
// asset) through readPackaged. The installed copy is always read from disk.
void ExtractAndroidAssets(const fs::path& destinationRoot, const PackagedAssetReader& readPackaged);
