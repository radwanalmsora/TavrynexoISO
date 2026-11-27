#include "iso_core.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <ctime>
#include <map>
#include <set>
#include <sstream>
#include <cwctype>
#include <cwchar>
#include <cstdio>
#include <unordered_map>

namespace tvx {

// ------------------------------------------------------------------ helpers
static const uint64_t kMaxExtent = 0xFFFFF800ull; // max bytes in one extent (multiple of 2048)

static void le16(uint8_t* p, uint32_t v) { p[0] = v & 255; p[1] = (v >> 8) & 255; }
static void be16(uint8_t* p, uint32_t v) { p[0] = (v >> 8) & 255; p[1] = v & 255; }
static void le32(uint8_t* p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (v >> (8 * i)) & 255; }
static void be32(uint8_t* p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (v >> (24 - 8 * i)) & 255; }
static void both16(uint8_t* p, uint32_t v) { le16(p, v); be16(p + 2, v); }
static void both32(uint8_t* p, uint32_t v) { le32(p, v); be32(p + 4, v); }
static uint32_t rd32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }
static uint16_t rd16be(const uint8_t* p) { return (uint16_t)((p[0] << 8) | p[1]); }

static int64_t daysFromCivil(int64_t y, unsigned m, unsigned d) {
    y -= m <= 2;
    const int64_t era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = (unsigned)(y - era * 400);
    const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (int64_t)doe - 719468;
}

static void civilFromDays(int64_t z, int& y, int& m, int& d) {
    z += 719468;
    const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const unsigned doe = (unsigned)(z - era * 146097);
    const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const int64_t yy = (int64_t)yoe + era * 400;
    const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const unsigned mp = (5 * doy + 2) / 153;
    d = (int)(doy - (153 * mp + 2) / 5 + 1);
    m = (int)(mp < 10 ? mp + 3 : mp - 9);
    y = (int)(yy + (m <= 2));
}

static int64_t nowUnix() {
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

static void dirDate(uint8_t* p, int64_t t) { // 7 byte directory record date
    if (t < 0) t = 0;
    int64_t days = t / 86400;
    int s = (int)(t % 86400);
    int y, m, d;
    civilFromDays(days, y, m, d);
    p[0] = (uint8_t)std::min(255, std::max(0, y - 1900));
    p[1] = (uint8_t)m; p[2] = (uint8_t)d;
    p[3] = (uint8_t)(s / 3600); p[4] = (uint8_t)((s / 60) % 60); p[5] = (uint8_t)(s % 60);
    p[6] = 0; // GMT offset
}

static void volDate(uint8_t* p, int64_t t) { // 17 byte volume descriptor date
    int64_t days = t / 86400;
    int s = (int)(t % 86400);
    int y, m, d;
    civilFromDays(days, y, m, d);
    char buf[20];
    snprintf(buf, sizeof buf, "%04d%02d%02d%02d%02d%02d00", y, m, d, s / 3600, (s / 60) % 60, s % 60);
    memcpy(p, buf, 16);
    p[16] = 0;
}

static void volDateNone(uint8_t* p) { memset(p, '0', 16); p[16] = 0; }

std::string wToUtf8(const std::wstring& w) {
    std::string r;
    for (size_t i = 0; i < w.size(); i++) {
        uint32_t c = (uint32_t)w[i];
        if (sizeof(wchar_t) == 2 && c >= 0xD800 && c < 0xDC00 && i + 1 < w.size()) {
            uint32_t c2 = (uint32_t)w[i + 1];
            if (c2 >= 0xDC00 && c2 < 0xE000) { c = 0x10000 + ((c - 0xD800) << 10) + (c2 - 0xDC00); i++; }
        }
        if (c < 0x80) r += (char)c;
        else if (c < 0x800) { r += (char)(0xC0 | (c >> 6)); r += (char)(0x80 | (c & 63)); }
        else if (c < 0x10000) { r += (char)(0xE0 | (c >> 12)); r += (char)(0x80 | ((c >> 6) & 63)); r += (char)(0x80 | (c & 63)); }
        else { r += (char)(0xF0 | (c >> 18)); r += (char)(0x80 | ((c >> 12) & 63)); r += (char)(0x80 | ((c >> 6) & 63)); r += (char)(0x80 | (c & 63)); }
    }
    return r;
}

std::wstring utf8ToW(const std::string& s) {
    std::wstring r;
    for (size_t i = 0; i < s.size();) {
        uint8_t c = (uint8_t)s[i];
        uint32_t cp = 0xFFFD; int n = 1;
        if (c < 0x80) cp = c;
        else if ((c >> 5) == 6 && i + 1 < s.size()) { cp = ((c & 31) << 6) | (s[i + 1] & 63); n = 2; }
        else if ((c >> 4) == 14 && i + 2 < s.size()) { cp = ((c & 15) << 12) | ((s[i + 1] & 63) << 6) | (s[i + 2] & 63); n = 3; }
        else if ((c >> 3) == 30 && i + 3 < s.size()) { cp = ((c & 7) << 18) | ((s[i + 1] & 63) << 12) | ((s[i + 2] & 63) << 6) | (s[i + 3] & 63); n = 4; }
        i += n;
        if (sizeof(wchar_t) == 2 && cp >= 0x10000) { cp -= 0x10000; r += (wchar_t)(0xD800 + (cp >> 10)); r += (wchar_t)(0xDC00 + (cp & 0x3FF)); }
        else r += (wchar_t)cp;
    }
    return r;
}

static std::u16string toU16(const std::wstring& w) {
    std::u16string r;
    for (size_t i = 0; i < w.size(); i++) {
        uint32_t c = (uint32_t)w[i];
        if (sizeof(wchar_t) == 2) { r += (char16_t)c; continue; }
        r += (c < 0x10000) ? (char16_t)c : u'_'; // Joliet is UCS-2: astral characters cannot be represented
    }
    return r;
}

static std::wstring fromU16BE(const uint8_t* p, size_t units) {
    std::wstring r;
    for (size_t i = 0; i < units; i++) {
        uint32_t c = rd16be(p + 2 * i);
        if (sizeof(wchar_t) == 4 && c >= 0xD800 && c < 0xDC00 && i + 1 < units) {
            uint32_t c2 = rd16be(p + 2 * (i + 1));
            if (c2 >= 0xDC00 && c2 < 0xE000) { c = 0x10000 + ((c - 0xD800) << 10) + (c2 - 0xDC00); i++; }
        }
        r += (wchar_t)c;
    }
    return r;
}

static std::wstring lower(std::wstring s) {
    for (auto& c : s) if (c < 128 && c >= 'A' && c <= 'Z') c += 32; else if (c > 127) c = (wchar_t)towlower((wint_t)c);
    return s;
}

Node* Node::find(const std::wstring& n, bool ci) const {
    std::wstring key = ci ? lower(n) : n;
    for (auto& k : kids)
        if ((ci ? lower(k->name) : k->name) == key) return k.get();
    return nullptr;
}

// ------------------------------------------------------------------ Image: basics
Image::Image() { clear(); }
Image::~Image() {}

void Image::clear() {
    src_.close(); src_.clear();
    srcRead_.close(); srcRead_.clear();
    root_ = std::make_unique<Node>();
    root_->isDir = true;
    root_->mtime = nowUnix();
    vol = VolumeInfo();
    joliet = true;
    bios.reset(); efi.reset();
    bios.loadSectors = 8; efi.loadSectors = 1;
    bios.infoTable = efi.infoTable = false;
    path.clear();
    dirty = false;
    bootWarning = false;
}

void Image::closeSource() {
    src_.close(); src_.clear();
    srcRead_.close(); srcRead_.clear();
}

bool Image::validName(const std::wstring& n) {
    if (n.empty() || n == L"." || n == L"..") return false;
    for (wchar_t c : n)
        if (c < 32 || c == L'/' || c == L'\\' || c == L':' || c == L'*' || c == L'?' || c == L'"' || c == L'<' || c == L'>' || c == L'|')
            return false;
    return true;
}

std::wstring Image::pathOf(const Node* n) {
    std::wstring r;
    for (; n && n->parent; n = n->parent) r = L"/" + n->name + r;
    return r.empty() ? L"/" : r;
}

Node* Image::addDir(Node* parent, const std::wstring& name) {
    if (!parent || !validName(name)) return nullptr;
    if (Node* e = parent->find(name)) return e->isDir ? e : nullptr;
    auto n = std::make_unique<Node>();
    n->name = name; n->isDir = true; n->parent = parent; n->mtime = nowUnix();
    parent->kids.push_back(std::move(n));
    dirty = true;
    return parent->kids.back().get();
}

Node* Image::addPath(Node* parent, const fs::path& p, std::wstring& err) {
    std::error_code ec;
    if (!parent || !parent->isDir) { err = L"Invalid target"; return nullptr; }
    std::wstring nm = p.filename().wstring();
    if (nm.empty()) nm = p.parent_path().filename().wstring();
    if (fs::is_directory(p, ec)) {
        Node* d = addDir(parent, nm);
        if (!d) { err = L"A file with this name already exists: " + nm; return nullptr; }
        for (fs::directory_iterator it(p, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code e2;
            if (it->is_symlink(e2)) continue;
            if (!addPath(d, it->path(), err)) { if (!err.empty()) return nullptr; }
        }
        return d;
    }
    if (!fs::is_regular_file(p, ec)) { err = L"Not a regular file: " + p.wstring(); return nullptr; }
    if (!validName(nm)) { err = L"Invalid name: " + nm; return nullptr; }
    uint64_t sz = fs::file_size(p, ec);
    if (ec) { err = L"Cannot read: " + p.wstring(); return nullptr; }
    if (Node* e = parent->find(nm)) {
        if (e->isDir) { err = L"A folder with this name already exists: " + nm; return nullptr; }
        clearBootRefs(e);
        auto& v = parent->kids;
        v.erase(std::remove_if(v.begin(), v.end(), [&](const std::unique_ptr<Node>& k) { return k.get() == e; }), v.end());
    }
    auto n = std::make_unique<Node>();
    n->name = nm; n->size = sz; n->disk = p; n->parent = parent;
    n->mtime = nowUnix();
#if defined(__cpp_lib_chrono) && __cpp_lib_chrono >= 201907L
    try {
        auto ft = fs::last_write_time(p, ec);
        if (!ec) n->mtime = std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::clock_cast<std::chrono::system_clock>(ft).time_since_epoch()).count();
    } catch (...) {}
#endif
    parent->kids.push_back(std::move(n));
    dirty = true;
    return parent->kids.back().get();
}

void Image::clearBootRefs(const Node* n) {
    if (!n) return;
    if (bios.node == n) bios.reset();
    if (efi.node == n) efi.reset();
    for (auto& k : n->kids) clearBootRefs(k.get());
}

bool Image::remove(Node* n) {
    if (!n || !n->parent) return false;
    clearBootRefs(n);
    auto& v = n->parent->kids;
    for (size_t i = 0; i < v.size(); i++)
        if (v[i].get() == n) { v.erase(v.begin() + i); dirty = true; return true; }
    return false;
}

bool Image::rename(Node* n, const std::wstring& nn, std::wstring& err) {
    if (!n || !n->parent) return false;
    if (!validName(nn)) { err = L"Invalid name"; return false; }
    if (nn == n->name) return true;
    Node* ex = n->parent->find(nn);
    if (ex && ex != n) { err = L"Name already exists"; return false; }
    n->name = nn; dirty = true;
    return true;
}

uint64_t Image::subtreeBytes(const Node* n) {
    if (!n->isDir) return n->size;
    uint64_t s = 0;
    for (auto& k : n->kids) s += subtreeBytes(k.get());
    return s;
}

Stats Image::stats(const Node* n) const {
    Stats s;
    for (auto& k : n->kids) {
        if (k->isDir) { s.dirs++; Stats c = stats(k.get()); s.dirs += c.dirs; s.files += c.files; s.bytes += c.bytes; }
        else { s.files++; s.bytes += k->size; }
    }
    return s;
}
Stats Image::stats() const {
    Stats s = stats(root_.get());
    if (bios.owned) s.bytes += bios.owned->size;
    if (efi.owned) s.bytes += efi.owned->size;
    return s;
}

bool Image::setBoot(BootEntry& be, Node* f) {
    if (!f || f->isDir) return false;
    be.reset();
    be.node = f;
    dirty = true;
    return true;
}

bool Image::setBootFromDisk(BootEntry& be, const fs::path& p, std::wstring& err) {
    std::error_code ec;
    if (!fs::is_regular_file(p, ec)) { err = L"Not a file"; return false; }
    auto n = std::make_unique<Node>();
    n->name = p.filename().wstring();
    n->size = fs::file_size(p, ec);
    n->disk = p; n->mtime = nowUnix();
    be.reset();
    be.node = n.get();
    be.owned = std::move(n);
    dirty = true;
    return true;
}

// ------------------------------------------------------------------ Image: reading
bool Image::readAt(uint64_t lba, void* buf, size_t n) {
    src_.clear();
    src_.seekg((std::streamoff)(lba * kSector));
    src_.read((char*)buf, (std::streamsize)n);
    return (size_t)src_.gcount() == n;
}

static std::wstring decodeIsoName(const uint8_t* id, int len, bool jol, const uint8_t* su, int suLen) {
    std::wstring name;
    // Rock Ridge "NM" entries (ISO tree only)
    if (!jol && su && suLen > 4) {
        std::string nm;
        bool found = false;
        int p = 0;
        while (p + 4 <= suLen) {
            int l = su[p + 2];
            if (l < 4 || p + l > suLen) break;
            if (su[p] == 'N' && su[p + 1] == 'M' && l > 5) {
                int flags = su[p + 4];
                if (!(flags & 0x2) && !(flags & 0x4)) { nm.append((const char*)su + p + 5, l - 5); found = true; }
            }
            p += l;
        }
        if (found && !nm.empty()) return utf8ToW(nm);
    }
    if (jol) name = fromU16BE(id, len / 2);
    else for (int i = 0; i < len; i++) name += (wchar_t)id[i];
    size_t sc = name.rfind(L';');
    if (sc != std::wstring::npos && sc + 1 < name.size() &&
        std::all_of(name.begin() + sc + 1, name.end(), [](wchar_t c) { return c >= L'0' && c <= L'9'; }))
        name.erase(sc);
    if (!jol && !name.empty() && name.back() == L'.') name.pop_back();
    return name;
}

void Image::parseDir(Node* parent, uint32_t lba, uint32_t size, bool jol, int depth, std::vector<uint32_t>& seen) {
    if (depth > 64 || size == 0 || size > (256u << 20)) return;
    if (std::find(seen.begin(), seen.end(), lba) != seen.end()) return;
    seen.push_back(lba);
    std::vector<uint8_t> buf(size);
    if (!readAt(lba, buf.data(), size)) return;
    uint32_t pos = 0;
    Node* last = nullptr;
    bool lastMulti = false;
    while (pos < size) {
        uint32_t len = buf[pos];
        if (len == 0) { pos = (pos / kSector + 1) * kSector; continue; }
        if (len < 34 || pos + len > size) break;
        const uint8_t* r = &buf[pos];
        uint32_t flags = r[25], idLen = r[32];
        if (33 + idLen > len) break;
        const uint8_t* id = r + 33;
        uint32_t exLba = rd32(r + 2), exLen = rd32(r + 10);
        int64_t mt = daysFromCivil(1900 + r[18], r[19] ? r[19] : 1, r[20] ? r[20] : 1) * 86400 + r[21] * 3600 + r[22] * 60 + r[23];
        mt -= (int8_t)r[24] * 900;
        pos += len;
        if (idLen == 1 && (id[0] == 0 || id[0] == 1)) continue;
        if (lastMulti && last && !(flags & 2)) {
            last->ext.push_back({exLba, exLen});
            last->size += exLen;
            lastMulti = (flags & 0x80) != 0;
            continue;
        }
        uint32_t suOff = 33 + idLen + ((idLen % 2) == 0 ? 1 : 0);
        std::wstring nm = decodeIsoName(id, (int)idLen, jol, suOff < len ? r + suOff : nullptr, suOff < len ? (int)(len - suOff) : 0);
        if (nm.empty() || nm == L"." || nm == L"..") continue;
        for (auto& c : nm) if (c == L'/' || c == L'\\') c = L'_';
        auto n = std::make_unique<Node>();
        n->name = nm; n->parent = parent; n->mtime = mt; n->fromImage = true;
        // keep names unique inside the folder
        if (parent->find(nm)) {
            std::wstring base = nm;
            for (int k = 2; parent->find(nm); k++) nm = base + L" (" + std::to_wstring(k) + L")";
            n->name = nm;
        }
        Node* raw = n.get();
        parent->kids.push_back(std::move(n));
        if (flags & 2) {
            raw->isDir = true;
            last = nullptr; lastMulti = false;
            parseDir(raw, exLba, exLen, jol, depth + 1, seen);
        } else {
            raw->size = exLen;
            raw->ext.push_back({exLba, exLen});
            last = raw; lastMulti = (flags & 0x80) != 0;
        }
    }
}

static Node* findByLba(Node* n, uint64_t lba) {
    for (auto& k : n->kids) {
        if (k->isDir) { if (Node* r = findByLba(k.get(), lba)) return r; }
        else if (k->size > 0 && !k->ext.empty() && k->ext[0].lba == lba) return k.get();
    }
    return nullptr;
}

static void collectStarts(const Node* n, std::vector<uint64_t>& v) {
    for (auto& k : n->kids) {
        if (k->isDir) collectStarts(k.get(), v);
        else if (k->size > 0 && !k->ext.empty()) v.push_back(k->ext[0].lba);
    }
}

bool Image::open(const fs::path& p, std::wstring& err) {
    clear();
    src_.open(p, std::ios::binary);
    if (!src_) { err = L"Cannot open the file"; return false; }
    std::error_code ec;
    uint64_t fsz = fs::file_size(p, ec);
    if (fsz < 17 * kSector) { err = L"The file is too small to be an ISO image"; return false; }
    std::vector<uint8_t> sec(kSector), pvd, svd, boot;
    for (uint32_t lba = 16; lba < 16 + 64; lba++) {
        if (!readAt(lba, sec.data(), kSector)) break;
        if (memcmp(&sec[1], "CD001", 5) != 0) break;
        if (sec[0] == 255) break;
        if (sec[0] == 1 && pvd.empty()) pvd = sec;
        if (sec[0] == 2 && svd.empty() && sec[88] == '%' && sec[89] == '/' && (sec[90] == '@' || sec[90] == 'C' || sec[90] == 'E')) svd = sec;
        if (sec[0] == 0 && memcmp(&sec[7], "EL TORITO SPECIFICATION", 23) == 0) boot = sec;
    }
    if (pvd.empty()) { err = L"No ISO 9660 volume descriptor found (unsupported or damaged image)"; return false; }
    const std::vector<uint8_t>& d = svd.empty() ? pvd : svd;
    bool jol = !svd.empty();
    auto trimA = [](const uint8_t* p, int n) { std::string s((const char*)p, n); while (!s.empty() && (s.back() == ' ' || s.back() == 0)) s.pop_back(); return s; };
    auto trimW = [&](const uint8_t* p, int n) { std::wstring s = fromU16BE(p, n / 2); while (!s.empty() && (s.back() == L' ' || s.back() == 0)) s.pop_back(); return s; };
    if (jol) { vol.label = trimW(&d[40], 32); vol.publisher = trimW(&d[318], 128); vol.preparer = trimW(&d[446], 128); vol.application = trimW(&d[574], 128); }
    else { vol.label = utf8ToW(trimA(&d[40], 32)); vol.publisher = utf8ToW(trimA(&d[318], 128)); vol.preparer = utf8ToW(trimA(&d[446], 128)); vol.application = utf8ToW(trimA(&d[574], 128)); }
    joliet = jol;
    root_->mtime = nowUnix();
    std::vector<uint32_t> seen;
    parseDir(root_.get(), rd32(&d[156 + 2]), rd32(&d[156 + 10]), jol, 0, seen);

    // El Torito
    if (!boot.empty()) {
        uint32_t cat = rd32(&boot[71]);
        std::vector<uint8_t> c(kSector);
        if (readAt(cat, c.data(), kSector) && c[0] == 1) {
            int platform = c[1];
            for (int off = 32; off + 32 <= (int)kSector; off += 32) {
                const uint8_t* e = &c[off];
                if (e[0] == 0x91 || e[0] == 0x90) { platform = e[1]; continue; }
                if (e[0] != 0x88) { if (e[0] == 0 && off > 64) break; continue; }
                uint32_t rba = rd32(e + 8);
                uint16_t cnt = (uint16_t)(e[6] | (e[7] << 8));
                BootEntry& be = (platform == 0xEF) ? efi : bios;
                if (be.active()) continue;
                Node* f = findByLba(root_.get(), rba);
                if (!f) {
                    // boot image that is not listed in the directory tree: keep it as a hidden image,
                    // its size runs up to the next known file (or the end of the image)
                    std::vector<uint64_t> starts;
                    collectStarts(root_.get(), starts);
                    uint64_t next = fsz / kSector;
                    for (uint64_t st : starts) if (st > rba && st < next) next = st;
                    if (next <= rba) { bootWarning = true; continue; }
                    auto hn = std::make_unique<Node>();
                    hn->name = platform == 0xEF ? L"efi_boot.img" : L"boot.img";
                    hn->fromImage = true; hn->size = (next - rba) * kSector; hn->ext.push_back({rba, hn->size});
                    hn->mtime = nowUnix();
                    f = hn.get();
                    be.owned = std::move(hn);
                }
                be.node = f;
                be.loadSectors = cnt ? cnt : (platform == 0xEF ? 1 : 4);
                // detect an already patched isolinux boot-info-table
                std::vector<uint8_t> h(64);
                if (f->size >= 64 && readAt(rba, h.data(), 64) && rd32(&h[8]) == 16 && rd32(&h[12]) == rba && rd32(&h[16]) == f->size)
                    be.infoTable = true;
            }
        }
    }
    path = p;
    srcRead_.open(p, std::ios::binary);
    dirty = false;
    return true;
}

// ------------------------------------------------------------------ data copy / extraction
bool Image::copyData(const Node* n, std::ostream& out, uint64_t& done, uint64_t total, const ProgressFn& cb, std::wstring& err) const {
    static thread_local std::vector<char> buf(1 << 20);
    auto pump = [&](std::istream& in, uint64_t len) -> bool {
        while (len) {
            size_t chunk = (size_t)std::min<uint64_t>(len, buf.size());
            in.read(buf.data(), (std::streamsize)chunk);
            if ((size_t)in.gcount() != chunk) { err = L"Read error (the source changed or is damaged)"; return false; }
            out.write(buf.data(), (std::streamsize)chunk);
            if (!out) { err = L"Write error (disk full?)"; return false; }
            len -= chunk; done += chunk;
            if (cb && !cb(done, total)) { err = L"Cancelled"; return false; }
        }
        return true;
    };
    if (n->fromImage) {
        for (auto& e : n->ext) {
            srcRead_.clear();
            srcRead_.seekg((std::streamoff)(e.lba * kSector));
            if (!pump(srcRead_, e.len)) return false;
        }
        return true;
    }
    std::ifstream in(n->disk, std::ios::binary);
    if (!in) { err = L"Cannot open: " + n->disk.wstring(); return false; }
    return pump(in, n->size);
}

static std::wstring safeFileName(std::wstring n) {
    for (auto& c : n) if (c < 32 || wcschr(L"<>:\"/\\|?*", c)) c = L'_';
    while (!n.empty() && (n.back() == L' ' || n.back() == L'.')) n.pop_back();
    return n.empty() ? L"_" : n;
}

bool Image::extract(const Node* n, const fs::path& destDir, std::wstring& err, const ProgressFn& cb) const {
    uint64_t total = subtreeBytes(n), done = 0;
    std::error_code ec;
    std::function<bool(const Node*, const fs::path&)> rec = [&](const Node* x, const fs::path& dir) -> bool {
        fs::path me = dir / safeFileName(x->name);
        if (x->isDir) {
            fs::create_directories(me, ec);
            if (ec) { err = L"Cannot create folder: " + me.wstring(); return false; }
            for (auto& k : x->kids) if (!rec(k.get(), me)) return false;
            return true;
        }
        {
            std::ofstream out(me, std::ios::binary | std::ios::trunc);
            if (!out) { err = L"Cannot create file: " + me.wstring(); return false; }
            if (!copyData(x, out, done, total, cb, err)) return false;
        }
#if defined(__cpp_lib_chrono) && __cpp_lib_chrono >= 201907L
        try {
            fs::last_write_time(me, std::chrono::clock_cast<std::chrono::file_clock>(
                std::chrono::sys_seconds(std::chrono::seconds(x->mtime))), ec);
        } catch (...) {}
#endif
        return true;
    };
    if (n == root_.get()) {
        for (auto& k : n->kids) if (!rec(k.get(), destDir)) return false;
        return true;
    }
    return rec(n, destDir);
}

// ------------------------------------------------------------------ Image: writing
struct Writer {
    Image& im;
    std::wstring& err;
    const ProgressFn& cb;

    struct DirInfo { uint32_t lba = 0, size = 0; uint32_t num = 0; };
    std::unordered_map<const Node*, std::string> isoN;
    std::unordered_map<const Node*, std::u16string> jolN;
    std::unordered_map<const Node*, DirInfo> isoD, jolD;
    std::vector<const Node*> isoOrder, jolOrder;       // directories in path-table order
    std::vector<const Node*> files;                    // data layout order
    std::unordered_map<const Node*, uint64_t> fileLba;
    std::unordered_map<const Node*, std::vector<Extent>> fileExt;
    uint64_t lbaNow = 0;

    Writer(Image& i, std::wstring& e, const ProgressFn& c) : im(i), err(e), cb(c) {}

    // ---- names
    static std::string cleanIso(const std::wstring& s) {
        std::string r;
        for (wchar_t c : s) {
            if (c >= 'a' && c <= 'z') c -= 32;
            r += ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_') ? (char)c : '_';
        }
        return r;
    }

    void assignNames(const Node* d) {
        std::set<std::string> usedI;
        std::set<std::u16string> usedJ;
        for (auto& k : d->kids) {
            const Node* n = k.get();
            // ISO 9660 level 2 name
            std::string base, ext;
            size_t dot = n->isDir ? std::wstring::npos : n->name.rfind(L'.');
            if (dot == std::wstring::npos) base = cleanIso(n->name);
            else { base = cleanIso(n->name.substr(0, dot)); ext = cleanIso(n->name.substr(dot + 1)); }
            if (base.empty()) base = "_";
            if (ext.size() > 10) ext.resize(10);
            size_t maxBase = n->isDir ? 31 : (size_t)(30 - ext.size());
            if (base.size() > maxBase) base.resize(maxBase);
            std::string full = n->isDir ? base : (base + "." + ext);
            for (int c = 1; usedI.count(full); c++) {
                std::string suf = "_" + std::to_string(c);
                std::string b2 = base;
                if (b2.size() + suf.size() > maxBase) b2.resize(maxBase - suf.size());
                base = b2 + suf;
                full = n->isDir ? base : (base + "." + ext);
            }
            usedI.insert(full);
            isoN[n] = n->isDir ? full : (full + ";1");
            // Joliet name
            std::wstring jn = n->name;
            for (auto& c : jn) if (c < 32 || c == L'*' || c == L'/' || c == L':' || c == L';' || c == L'?' || c == L'\\') c = L'_';
            std::u16string j = toU16(jn);
            if (j.size() > 64) {
                size_t d2 = n->isDir ? std::u16string::npos : j.rfind(u'.');
                if (d2 != std::u16string::npos && j.size() - d2 <= 12) j = j.substr(0, 64 - (j.size() - d2)) + j.substr(d2);
                else j.resize(64);
            }
            std::u16string orig = j;
            for (int c = 1; usedJ.count(j); c++) {
                std::u16string suf; for (char ch : "~" + std::to_string(c)) suf += (char16_t)ch;
                size_t d2 = n->isDir ? std::u16string::npos : orig.rfind(u'.');
                std::u16string stem = d2 == std::u16string::npos ? orig : orig.substr(0, d2);
                std::u16string ex = d2 == std::u16string::npos ? u"" : orig.substr(d2);
                if (stem.size() + suf.size() + ex.size() > 64) stem.resize(64 - suf.size() - ex.size());
                j = stem + suf + ex;
            }
            usedJ.insert(j);
            jolN[n] = j;
            if (n->isDir) assignNames(n);
        }
    }

    std::vector<const Node*> sortedKids(const Node* d, bool jol) const {
        std::vector<const Node*> v;
        for (auto& k : d->kids) v.push_back(k.get());
        if (jol) std::sort(v.begin(), v.end(), [&](const Node* a, const Node* b) { return jolN.at(a) < jolN.at(b); });
        else std::sort(v.begin(), v.end(), [&](const Node* a, const Node* b) { return isoN.at(a) < isoN.at(b); });
        return v;
    }

    static uint32_t recLen(size_t idLen) { return (uint32_t)(33 + idLen + (idLen % 2 == 0 ? 1 : 0)); }
    static uint64_t extentsOf(const Node* n) { return n->isDir || n->size == 0 ? 1 : (n->size + kMaxExtent - 1) / kMaxExtent; }

    size_t idBytes(const Node* n, bool jol) const { return jol ? jolN.at(n).size() * 2 : isoN.at(n).size(); }

    uint32_t dirSize(const Node* d, bool jol) const {
        uint64_t pos = 68; // "." and ".."
        for (const Node* k : sortedKids(d, jol)) {
            uint32_t L = recLen(idBytes(k, jol));
            for (uint64_t e = 0; e < extentsOf(k); e++) {
                if ((pos % kSector) + L > kSector) pos = (pos / kSector + 1) * kSector;
                pos += L;
            }
        }
        return (uint32_t)((pos + kSector - 1) / kSector * kSector);
    }

    void orderDirs(bool jol) {
        auto& order = jol ? jolOrder : isoOrder;
        auto& info = jol ? jolD : isoD;
        order.push_back(im.root_.get());
        for (size_t i = 0; i < order.size(); i++) {
            info[order[i]].num = (uint32_t)i + 1;
            for (const Node* k : sortedKids(order[i], jol)) if (k->isDir) order.push_back(k);
        }
        for (auto* d : order) info[d].size = dirSize(d, jol);
    }

    uint32_t pathTableSize(bool jol) const {
        uint32_t s = 0;
        auto& order = jol ? jolOrder : isoOrder;
        for (size_t i = 0; i < order.size(); i++) {
            size_t idl = i == 0 ? 1 : idBytes(order[i], jol);
            s += (uint32_t)(8 + idl + (idl % 2));
        }
        return s;
    }

    static uint32_t secs(uint64_t bytes) { return (uint32_t)((bytes + kSector - 1) / kSector); }

    void collectFiles(const Node* d) {
        for (const Node* k : sortedKids(d, false)) {
            if (k->isDir) collectFiles(k);
            else files.push_back(k);
        }
    }

    // ---- builders
    void putRecord(std::vector<uint8_t>& buf, uint64_t& pos, const uint8_t* id, size_t idLen, uint32_t lba, uint32_t len, bool dir, bool multi, int64_t mt) {
        uint32_t L = recLen(idLen);
        if ((pos % kSector) + L > kSector) pos = (pos / kSector + 1) * kSector;
        uint8_t* r = &buf[pos];
        r[0] = (uint8_t)L; r[1] = 0;
        both32(r + 2, lba);
        both32(r + 10, len);
        dirDate(r + 18, mt);
        r[25] = (uint8_t)((dir ? 2 : 0) | (multi ? 0x80 : 0));
        r[26] = 0; r[27] = 0;
        both16(r + 28, 1);
        r[32] = (uint8_t)idLen;
        memcpy(r + 33, id, idLen);
        pos += L;
    }

    std::vector<uint8_t> buildDir(const Node* d, bool jol) {
        auto& info = jol ? jolD : isoD;
        const Node* par = d->parent ? d->parent : d;
        std::vector<uint8_t> buf(info.at(d).size, 0);
        uint64_t pos = 0;
        uint8_t dot = 0, dotdot = 1;
        putRecord(buf, pos, &dot, 1, info.at(d).lba, info.at(d).size, true, false, d->mtime);
        putRecord(buf, pos, &dotdot, 1, info.at(par).lba, info.at(par).size, true, false, par->mtime);
        for (const Node* k : sortedKids(d, jol)) {
            std::vector<uint8_t> id;
            if (jol) for (char16_t c : jolN.at(k)) { id.push_back((uint8_t)(c >> 8)); id.push_back((uint8_t)(c & 255)); }
            else for (char c : isoN.at(k)) id.push_back((uint8_t)c);
            if (k->isDir) { putRecord(buf, pos, id.data(), id.size(), info.at(k).lba, info.at(k).size, true, false, k->mtime); continue; }
            auto& ex = fileExt.at(k);
            for (size_t e = 0; e < ex.size(); e++)
                putRecord(buf, pos, id.data(), id.size(), (uint32_t)ex[e].lba, (uint32_t)ex[e].len, false, e + 1 < ex.size(), k->mtime);
        }
        return buf;
    }

    std::vector<uint8_t> buildPathTable(bool jol, bool big) {
        auto& order = jol ? jolOrder : isoOrder;
        auto& info = jol ? jolD : isoD;
        std::vector<uint8_t> t;
        for (size_t i = 0; i < order.size(); i++) {
            const Node* d = order[i];
            std::vector<uint8_t> id;
            if (i == 0) id.push_back(0);
            else if (jol) for (char16_t c : jolN.at(d)) { id.push_back((uint8_t)(c >> 8)); id.push_back((uint8_t)(c & 255)); }
            else for (char c : isoN.at(d)) id.push_back((uint8_t)c);
            uint8_t h[8] = {(uint8_t)id.size(), 0, 0, 0, 0, 0, 0, 0};
            uint32_t pn = i == 0 ? 1 : info.at(d->parent).num;
            if (big) { be32(h + 2, info.at(d).lba); be16(h + 6, pn); } else { le32(h + 2, info.at(d).lba); le16(h + 6, pn); }
            t.insert(t.end(), h, h + 8);
            t.insert(t.end(), id.begin(), id.end());
            if (id.size() % 2) t.push_back(0);
        }
        return t;
    }

    static void putStrA(uint8_t* p, size_t n, const std::string& s) { memset(p, ' ', n); memcpy(p, s.data(), std::min(n, s.size())); }
    static void putStrW(uint8_t* p, size_t n, const std::u16string& s) {
        for (size_t i = 0; i < n / 2; i++) { char16_t c = i < s.size() ? s[i] : u' '; p[2 * i] = (uint8_t)(c >> 8); p[2 * i + 1] = (uint8_t)(c & 255); }
    }

    std::vector<uint8_t> buildVolDesc(bool jol, uint32_t totalSecs, uint32_t rootLba, uint32_t rootSize, uint32_t ptSize, uint32_t pL, uint32_t pM, int64_t now) {
        std::vector<uint8_t> v(kSector, 0);
        v[0] = jol ? 2 : 1; memcpy(&v[1], "CD001", 5); v[6] = 1;
        if (jol) { v[88] = '%'; v[89] = '/'; v[90] = 'E'; }
        const VolumeInfo& vi = im.vol;
        if (jol) {
            putStrW(&v[8], 32, u"");
            putStrW(&v[40], 32, toU16(vi.label.substr(0, 16)));
            putStrW(&v[318], 128, toU16(vi.publisher));
            putStrW(&v[446], 128, toU16(vi.preparer));
            putStrW(&v[574], 128, toU16(vi.application));
            putStrW(&v[190], 128, u"");
        } else {
            putStrA(&v[8], 32, "");
            std::string lab = cleanIso(vi.label); lab.resize(std::min<size_t>(lab.size(), 32));
            putStrA(&v[40], 32, lab);
            auto asc = [](const std::wstring& w) { std::string r; for (wchar_t c : w) r += (c >= 32 && c < 127) ? (char)c : '_'; return r; };
            putStrA(&v[318], 128, asc(vi.publisher));
            putStrA(&v[446], 128, asc(vi.preparer));
            putStrA(&v[574], 128, asc(vi.application));
            putStrA(&v[190], 128, "");
        }
        both32(&v[80], totalSecs);
        both16(&v[120], 1); both16(&v[124], 1); both16(&v[128], kSector);
        both32(&v[132], ptSize);
        le32(&v[140], pL); be32(&v[148], pM);
        // root directory record
        uint8_t* r = &v[156];
        r[0] = 34; both32(r + 2, rootLba); both32(r + 10, rootSize); dirDate(r + 18, now);
        r[25] = 2; both16(r + 28, 1); r[32] = 1; r[33] = 0;
        putStrA(&v[702], 37, ""); putStrA(&v[739], 37, ""); putStrA(&v[776], 37, "");
        volDate(&v[813], now); volDate(&v[830], now); volDateNone(&v[847]); volDate(&v[864], now);
        v[881] = 1;
        return v;
    }

    // boot catalog
    std::vector<uint8_t> buildCatalog() {
        std::vector<uint8_t> c(kSector, 0);
        auto entry = [&](int off, const BootEntry& be) {
            uint8_t* e = &c[off];
            e[0] = 0x88; e[1] = 0; // bootable, no emulation
            le16(e + 6, be.loadSectors);
            le32(e + 8, (uint32_t)fileLba.at(be.node));
        };
        auto validation = [&](int off, int platform) {
            uint8_t* e = &c[off];
            e[0] = 1; e[1] = (uint8_t)platform;
            const char* id = "TAVRYNEXO ISO";
            memcpy(e + 4, id, strlen(id));
            e[30] = 0x55; e[31] = 0xAA;
            uint32_t sum = 0;
            for (int i = 0; i < 32; i += 2) sum += e[i] | (e[i + 1] << 8);
            uint16_t ck = (uint16_t)(0x10000 - (sum & 0xFFFF));
            le16(e + 28, ck);
        };
        if (im.bios.active()) {
            validation(0, 0); entry(32, im.bios);
            if (im.efi.active()) {
                uint8_t* h = &c[64];
                h[0] = 0x91; h[1] = 0xEF; le16(h + 2, 1);
                entry(96, im.efi);
            }
        } else if (im.efi.active()) {
            validation(0, 0xEF); entry(32, im.efi);
        }
        return c;
    }

    // ---- main
    bool run(const fs::path& dest) {
        const Node* root = im.root_.get();
        int64_t now = nowUnix();
        assignNames(root);
        // refresh disk file sizes and collect layout list
        std::function<bool(Node*)> refresh = [&](Node* d) -> bool {
            for (auto& k : d->kids) {
                if (k->isDir) { if (!refresh(k.get())) return false; continue; }
                if (!k->fromImage) {
                    std::error_code ec;
                    uint64_t s = fs::file_size(k->disk, ec);
                    if (ec) { err = L"Cannot read: " + k->disk.wstring(); return false; }
                    k->size = s;
                }
            }
            return true;
        };
        if (!refresh(im.root_.get())) return false;
        for (BootEntry* b : {&im.bios, &im.efi}) if (b->owned && !b->owned->fromImage) {
            std::error_code ec; b->owned->size = fs::file_size(b->owned->disk, ec);
            if (ec) { err = L"Cannot read: " + b->owned->disk.wstring(); return false; }
        }
        if (im.joliet) orderDirs(true);
        orderDirs(false);
        collectFiles(root);
        for (BootEntry* b : {&im.bios, &im.efi}) if (b->owned) files.push_back(b->owned.get());
        if (im.bios.node && im.efi.node && im.bios.node == im.efi.node) { err = L"The BIOS and UEFI boot images must be different files"; return false; }

        // ---- layout
        bool boot = im.bios.active() || im.efi.active();
        uint64_t l = 16;
        uint64_t pvdLba = l++;
        uint64_t brLba = boot ? l++ : 0;
        uint64_t svdLba = im.joliet ? l++ : 0;
        uint64_t termLba = l++;
        uint32_t ptI = pathTableSize(false), ptJ = im.joliet ? pathTableSize(true) : 0;
        uint64_t iL = l; l += secs(ptI); uint64_t iM = l; l += secs(ptI);
        uint64_t jL = 0, jM = 0;
        if (im.joliet) { jL = l; l += secs(ptJ); jM = l; l += secs(ptJ); }
        for (auto* d : isoOrder) { isoD[d].lba = (uint32_t)l; l += isoD[d].size / kSector; }
        if (im.joliet) for (auto* d : jolOrder) { jolD[d].lba = (uint32_t)l; l += jolD[d].size / kSector; }
        uint64_t catLba = 0;
        if (boot) catLba = l++;
        uint64_t dataStart = l;
        for (const Node* f : files) {
            fileLba[f] = l;
            std::vector<Extent> ex;
            uint64_t rem = f->size, cur = l;
            if (rem == 0) ex.push_back({l, 0});
            while (rem) { uint64_t len = std::min(rem, kMaxExtent); ex.push_back({cur, len}); cur += len / kSector; rem -= len; }
            fileExt[f] = ex;
            l += secs(f->size);
        }
        uint64_t totalSecs = l;
        if (totalSecs >= 0xFFFFFFFFull) { err = L"The image is too large for ISO 9660"; return false; }
        (void)dataStart;

        // ---- write
        std::ofstream out(dest, std::ios::binary | std::ios::trunc);
        if (!out) { err = L"Cannot create: " + dest.wstring(); return false; }
        uint64_t written = 0; // sectors
        auto put = [&](const std::vector<uint8_t>& b) {
            out.write((const char*)b.data(), (std::streamsize)b.size());
            written += secs(b.size());
            size_t pad = (size_t)(secs(b.size()) * kSector - b.size());
            if (pad) { std::vector<char> z(pad, 0); out.write(z.data(), (std::streamsize)pad); }
        };
        auto zeros = [&](uint64_t secsN) { std::vector<uint8_t> z(kSector * 16, 0); while (secsN) { uint64_t n = std::min<uint64_t>(secsN, 16); out.write((const char*)z.data(), (std::streamsize)(n * kSector)); written += n; secsN -= n; } };
        zeros(16);
        put(buildVolDesc(false, (uint32_t)totalSecs, isoD[root].lba, isoD[root].size, ptI, (uint32_t)iL, (uint32_t)iM, now));
        if (boot) {
            std::vector<uint8_t> b(kSector, 0);
            b[0] = 0; memcpy(&b[1], "CD001", 5); b[6] = 1; memcpy(&b[7], "EL TORITO SPECIFICATION", 23);
            le32(&b[71], (uint32_t)catLba);
            put(b);
        }
        if (im.joliet) put(buildVolDesc(true, (uint32_t)totalSecs, jolD[root].lba, jolD[root].size, ptJ, (uint32_t)jL, (uint32_t)jM, now));
        { std::vector<uint8_t> t(kSector, 0); t[0] = 255; memcpy(&t[1], "CD001", 5); t[6] = 1; put(t); }
        (void)pvdLba; (void)brLba; (void)svdLba; (void)termLba;
        put(buildPathTable(false, false)); put(buildPathTable(false, true));
        if (im.joliet) { put(buildPathTable(true, false)); put(buildPathTable(true, true)); }
        for (auto* d : isoOrder) put(buildDir(d, false));
        if (im.joliet) for (auto* d : jolOrder) put(buildDir(d, true));
        if (boot) put(buildCatalog());

        uint64_t total = 0, done = 0;
        for (const Node* f : files) total += f->size;
        for (const Node* f : files) {
            if (written != fileLba[f]) { err = L"Internal layout error"; return false; }
            bool patch = (f == im.bios.node && im.bios.infoTable) || (f == im.efi.node && im.efi.infoTable);
            if (patch && f->size >= 64 && f->size < (64u << 20)) {
                std::ostringstream tmp(std::ios::binary);
                uint64_t d2 = 0;
                if (!im.copyData(f, tmp, d2, f->size, nullptr, err)) return false;
                std::string s = tmp.str();
                std::vector<uint8_t> b(s.begin(), s.end());
                uint32_t csum = 0;
                for (size_t i = 64; i + 4 <= b.size() + 3; i += 4) {
                    uint32_t w = 0;
                    for (int k = 0; k < 4; k++) if (i + k < b.size()) w |= (uint32_t)b[i + k] << (8 * k);
                    csum += w;
                }
                le32(&b[8], 16); le32(&b[12], (uint32_t)fileLba[f]); le32(&b[16], (uint32_t)f->size); le32(&b[20], csum);
                memset(&b[24], 0, 40);
                out.write((const char*)b.data(), (std::streamsize)b.size());
                done += f->size;
                if (cb && !cb(done, total)) { err = L"Cancelled"; return false; }
            } else if (f->size) {
                if (!im.copyData(f, out, done, total, cb, err)) return false;
            }
            written += secs(f->size);
            size_t pad = (size_t)(secs(f->size) * kSector - f->size);
            if (pad) { std::vector<char> z(pad, 0); out.write(z.data(), (std::streamsize)pad); }
        }
        out.flush();
        if (!out) { err = L"Write error (disk full?)"; return false; }
        return true;
    }
};

bool Image::save(const fs::path& dest, std::wstring& err, const ProgressFn& cb) {
    if (!srcRead_.is_open() && !path.empty() && src_.is_open()) srcRead_.open(path, std::ios::binary);
    fs::path tmp = dest;
    tmp += ".tvx-tmp";
    std::error_code ec;
    bool ok;
    {
        Writer w(*this, err, cb);
        ok = w.run(tmp);
    }
    if (!ok) { fs::remove(tmp, ec); return false; }
    closeSource();
    fs::rename(tmp, dest, ec);
    if (ec) { // e.g. destination on another volume or still locked
        fs::remove(dest, ec);
        std::error_code e2;
        fs::rename(tmp, dest, e2);
        if (e2) { err = L"Cannot write to: " + dest.wstring(); fs::remove(tmp, e2); return false; }
    }
    return true;
}

} // namespace tvx
