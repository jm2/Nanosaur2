#include "assetextract.h"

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

// SDL on Android opens a relative path from internal storage (the pref path)
// first, and only then from the APK. Model that lookup order.
static PackagedAssetReader AndroidReader(const fs::path& internal, const fs::path& apk)
{
    return [internal, apk](const char* relativePath) {
        const fs::path fromInternal = internal / relativePath;
        const fs::path path = fs::exists(fromInternal) ? fromInternal : apk / relativePath;
        if (!fs::is_regular_file(path))
            throw std::runtime_error(std::string("Couldn't read asset: ") + relativePath);
        return Read(path);
    };
}

static void Package(const fs::path& apk, const std::string& bytes, char contentId)
{
    Write(apk / "Data/System/gamecontrollerdb.txt", "controllers");
    Write(apk / "Data/asset.bin", bytes);
    Write(apk / "Data/files.txt", "Data/System/gamecontrollerdb.txt\nData/asset.bin\n");
    Write(apk / "Data/content.sha256", std::string(64, contentId));
}

// An app update must replace the extracted assets with the new APK's.
static void TestAppUpdateUnderAndroidLookupOrder(const fs::path& scratch)
{
    const fs::path apk = scratch / "apk";
    const fs::path internal = scratch / "internal";
    const auto reader = AndroidReader(internal, apk);

    Package(apk, "v1 bytes", 'a');
    const fs::path root = AndroidAssetExtractionRoot(internal);
    ExtractAndroidAssets(root, reader);
    Check(Read(root / "Data/asset.bin") == "v1 bytes", "first launch extraction failed");

    Package(apk, "v2 bytes", 'b');
    ExtractAndroidAssets(root, reader);
    Check(Read(root / "Data/asset.bin") == "v2 bytes", "app update re-extracted the old assets");
    Check(Read(root / "Data/.asset-content") == std::string(64, 'b'), "app update not marked current");
    Check(!fs::exists(internal / "Data"), "extracted assets shadow the APK's Data directory");

    // Control: extracting straight into internal storage really does go stale under
    // this lookup order, so the checks above test something.
    const fs::path controlApk = scratch / "control-apk";
    const fs::path controlInternal = scratch / "control-internal";
    const auto controlReader = AndroidReader(controlInternal, controlApk);
    Package(controlApk, "v1 bytes", 'a');
    ExtractAndroidAssets(controlInternal, controlReader);
    Package(controlApk, "v2 bytes", 'b');
    ExtractAndroidAssets(controlInternal, controlReader);
    Check(Read(controlInternal / "Data/asset.bin") == "v1 bytes", "lookup-order model no longer reproduces stale assets");
}

int main(int argc, char** argv)
{
    try
    {
        Check(argc == 2, "scratch directory required");
        fs::current_path(argv[1]);
        TestAppUpdateUnderAndroidLookupOrder(fs::current_path() / "lookup-order");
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
        std::cout << "Asset extraction tests passed.\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
