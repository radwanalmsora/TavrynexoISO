// Tavrynexo ISO - core image engine (portable C++17, no OS dependencies)
// Reads / edits / writes ISO 9660 + Joliet images with El Torito (BIOS + UEFI) boot support.
#pragma once
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace tvx {

namespace fs = std::filesystem;

constexpr uint32_t kSector = 2048;

// Progress callback: (bytesDone, bytesTotal) -> return false to cancel.
using ProgressFn = std::function<bool(uint64_t, uint64_t)>;

struct Extent {
    uint64_t lba = 0;
    uint64_t len = 0;
};

struct Node {
    std::wstring name;
    bool isDir = false;
    uint64_t size = 0;      // bytes (files)
    int64_t mtime = 0;      // unix time (UTC)
    fs::path disk;          // source on disk (files added by the user)
    bool fromImage = false; // data lives in the opened image
    std::vector<Extent> ext;
    Node* parent = nullptr;
    std::vector<std::unique_ptr<Node>> kids;

    Node* find(const std::wstring& n, bool ci = true) const;
};

struct VolumeInfo {
    std::wstring label = L"NEW_IMAGE";
    std::wstring publisher;
    std::wstring preparer;
    std::wstring application = L"TAVRYNEXO ISO";
};

struct BootEntry {
    Node* node = nullptr;            // image file used as boot image
    std::unique_ptr<Node> owned;     // when the boot image is not shown in the tree
    uint16_t loadSectors = 8;        // 512-byte virtual sectors loaded by the BIOS
    bool infoTable = false;          // patch isolinux style boot-info-table
    bool active() const { return node != nullptr; }
    void reset() { node = nullptr; owned.reset(); }
};

struct Stats {
    uint64_t files = 0, dirs = 0, bytes = 0;
};

class Image {
public:
    Image();
    ~Image();
    Image(const Image&) = delete;
    Image& operator=(const Image&) = delete;

    void clear();
    bool open(const fs::path& p, std::wstring& err);
    // Writes a brand new image (always to a temp file, then renamed over `dest`).
    bool save(const fs::path& dest, std::wstring& err, const ProgressFn& cb);
    void closeSource();

    Node* root() { return root_.get(); }
    const Node* root() const { return root_.get(); }

    // editing
    Node* addDir(Node* parent, const std::wstring& name);
    // adds a file or (recursively) a folder from disk; replaces same-named entries
    Node* addPath(Node* parent, const fs::path& p, std::wstring& err);
    bool remove(Node* n);
    bool rename(Node* n, const std::wstring& newName, std::wstring& err);
    static bool validName(const std::wstring& n);

    // extraction
    bool extract(const Node* n, const fs::path& destDir, std::wstring& err, const ProgressFn& cb) const;
    static uint64_t subtreeBytes(const Node* n);
    Stats stats() const;
    Stats stats(const Node* n) const;

    // boot
    bool setBoot(BootEntry& be, Node* fileNode);
    bool setBootFromDisk(BootEntry& be, const fs::path& p, std::wstring& err);
    static std::wstring pathOf(const Node* n);

    VolumeInfo vol;
    bool joliet = true;
    BootEntry bios, efi;
    fs::path path;       // current file name of the image ("" = new image)
    bool dirty = false;
    bool bootWarning = false; // a boot image referenced by the source could not be preserved

private:
    friend struct Writer;
    std::unique_ptr<Node> root_;
    std::ifstream src_;
    bool copyData(const Node* n, std::ostream& out, uint64_t& done, uint64_t total, const ProgressFn& cb,
                  std::wstring& err) const;
    bool readAt(uint64_t lba, void* buf, size_t n);
    void parseDir(Node* parent, uint32_t lba, uint32_t size, bool jol, int depth, std::vector<uint32_t>& seen);
    void clearBootRefs(const Node* n);
    mutable std::ifstream srcRead_; // separate handle used for extraction / writing
};

std::wstring utf8ToW(const std::string&);
std::string wToUtf8(const std::wstring&);

} // namespace tvx
