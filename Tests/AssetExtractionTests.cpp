// Android asset extraction: first install, repair, same-version updates, interrupted
// swaps and unsafe manifests. Runs on desktop: SDL_LoadFile reads the fixture's Data/.
// Adapted from Cro-Mag Rally. This file is part of Bugdom.

#include "asset_extract.h"

#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

static void Check(bool condition, const char* message)
{
	if (!condition)
		throw std::runtime_error(message);
}

static void Write(const fs::path& path, const std::string& bytes)
{
	fs::create_directories(path.parent_path());
	std::ofstream file(path.c_str(), std::ios::binary);
	file << bytes;
	Check(file.good(), "fixture write failed");
}

static std::string Read(const fs::path& path)
{
	std::ifstream file(path.c_str(), std::ios::binary);
	return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

// Models SDL_IOFromFile on Android: a relative path is tried in internal storage (which
// is also SDL_GetPrefPath) before the APK's assets.
static PackagedAssetReader AndroidReader(const fs::path& internalStorage, const fs::path& apk)
{
	return [internalStorage, apk](const char* relativePath) {
		const fs::path shadow = internalStorage / relativePath;
		const fs::path path = fs::is_regular_file(shadow) ? shadow : apk / relativePath;
		if (!fs::is_regular_file(path))
			throw std::runtime_error(std::string("Couldn't read asset: ") + relativePath);
		return Read(path);
	};
}

static void Package(const fs::path& apk, const std::string& assetBytes, char contentId)
{
	Write(apk / "Data/System/gamecontrollerdb.txt", "controllers");
	Write(apk / "Data/asset.bin", assetBytes);
	Write(apk / "Data/files.txt", "Data/System/gamecontrollerdb.txt\nData/asset.bin\n");
	Write(apk / "Data/content.sha256", std::string(64, contentId));
}

// An app update must extract the new APK's bytes, not read back the previous extraction.
static void TestUpdateNotShadowedByExtractedCopy(const fs::path& scratch)
{
	const fs::path internalStorage = scratch / "internal";
	const fs::path apk = scratch / "apk";
	const auto reader = AndroidReader(internalStorage, apk);
	const fs::path root = AndroidAssetExtractionRoot(internalStorage);

	Package(apk, "v1 bytes", 'a');
	ExtractAndroidAssets(root, reader);
	Check(Read(root / "Data/asset.bin") == "v1 bytes", "first install failed");
	Package(apk, "v2 bytes", 'b');
	ExtractAndroidAssets(root, reader);
	Check(Read(root / "Data/asset.bin") == "v2 bytes", "app update extracted stale assets");
	Check(Read(root / "Data/.asset-content") == std::string(64, 'b'), "app update not marked current");
	Check(!fs::exists(internalStorage / "Data"), "assets extracted where they shadow the APK");

	// Control: extracting straight into internal storage (the old layout) reproduces the
	// bug under this reader, which proves that the reader models SDL's lookup order.
	const fs::path oldRoot = scratch / "old-layout";
	const auto oldReader = AndroidReader(oldRoot, apk);
	Package(apk, "v1 bytes", 'a');
	ExtractAndroidAssets(oldRoot, oldReader);
	Package(apk, "v2 bytes", 'b');
	ExtractAndroidAssets(oldRoot, oldReader);
	Check(Read(oldRoot / "Data/asset.bin") == "v1 bytes", "reader does not model SDL's Android lookup order");
}

int main(int argc, char** argv)
{
	try
	{
		Check(argc == 2, "scratch directory required");
		fs::current_path(argv[1]);
		const auto destination = fs::current_path() / "installed";
		Write("Data/System/gamecontrollerdb.txt", "controllers");
		Write("Data/asset.bin", "old bytes");
		Write("Data/files.txt", "Data/System/gamecontrollerdb.txt\nData/asset.bin\n");
		Write("Data/content.sha256", std::string(64, 'a'));
		ExtractAndroidAssets(destination);
		Check(Read(destination / "Data/asset.bin") == "old bytes", "initial extraction failed");
		Write(destination / "Data/retained", "same content ID");
		ExtractAndroidAssets(destination);
		Check(fs::exists(destination / "Data/retained"), "same-content launch unnecessarily extracted");

		// A damaged installed marker must be repaired even without an APK update.
		fs::remove(destination / "Data/.asset-content");
		fs::create_directory(destination / "Data/.asset-content");
		Write(destination / "Data/asset.bin", "damaged bytes");
		ExtractAndroidAssets(destination);
		Check(Read(destination / "Data/asset.bin") == "old bytes", "unreadable marker prevented repair");
		Check(Read(destination / "Data/.asset-content") == std::string(64, 'a'), "marker was not repaired");

		// Marketing version never changes: only the packaged bytes/content ID do.
		Write("Data/asset.bin", "new bytes");
		Write("Data/content.sha256", std::string(64, 'b'));
		fs::remove("Data/System/gamecontrollerdb.txt");
		bool failed = false;
		try { ExtractAndroidAssets(destination); } catch (const std::exception&) { failed = true; }
		Check(failed, "incomplete extraction unexpectedly succeeded");
		Check(Read(destination / "Data/asset.bin") == "old bytes", "failure lost old installation");
		Check(Read(destination / "Data/.asset-content") == std::string(64, 'a'), "failure marked new assets current");
		Write("Data/System/gamecontrollerdb.txt", "controllers");
		ExtractAndroidAssets(destination);
		Check(Read(destination / "Data/asset.bin") == "new bytes", "same-version update left stale bytes");
		Check(!fs::exists(destination / "Data/retained"), "update retained deleted assets");

		fs::rename(destination / "Data", destination / "Data.old");
		ExtractAndroidAssets(destination);
		Check(Read(destination / "Data/asset.bin") == "new bytes", "interrupted swap not recovered");

		Write(destination / "Data.old/asset.bin", "stale backup");
		Write(destination / "Data.new/asset.bin", "abandoned staging");
		ExtractAndroidAssets(destination);
		Check(!fs::exists(destination / "Data.old"), "completed swap retained old backup");
		Check(!fs::exists(destination / "Data.new"), "current assets retained abandoned staging");

		Write("Data/content.sha256", std::string(64, 'c'));
		Write("Data/files.txt", "Data/../../outside\n");
		failed = false;
		try { ExtractAndroidAssets(destination); } catch (const std::exception&) { failed = true; }
		Check(failed, "unsafe manifest accepted");
		Check(Read(destination / "Data/asset.bin") == "new bytes", "unsafe manifest lost installed data");

		TestUpdateNotShadowedByExtractedCopy(fs::current_path() / "android-update");
		std::cout << "Asset extraction tests passed.\n";
		return 0;
	}
	catch (const std::exception& error)
	{
		std::cerr << error.what() << '\n';
		return 1;
	}
}
