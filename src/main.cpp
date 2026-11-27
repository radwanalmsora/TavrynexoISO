// Tavrynexo ISO - Win32 user interface (C++20, no third-party dependencies)
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <shobjidl.h>
#include <uxtheme.h>
#include <bcrypt.h>

#include <algorithm>
#include <atomic>
#include <functional>
#include <map>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "iso_core.h"
#include "resource.h"

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "uuid.lib")
#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "uxtheme.lib")

using tvx::Node;

// ======================================================================== localisation
namespace Str {
enum Id {
#define S(id, ...) id,
#include "strings.inc"
#undef S
    COUNT
};
}
static const wchar_t* kStr[][5] = {
#define S(id, en, ar, fr, es, zh) {en, ar, fr, es, zh},
#include "strings.inc"
#undef S
};
enum Lang { LANG_EN, LANG_AR, LANG_FR, LANG_ES, LANG_ZH };
static const wchar_t* kLangName[5] = {L"English", L"العربية", L"Français", L"Español", L"简体中文"};
static int g_lang = LANG_EN;
static bool Rtl() { return g_lang == LANG_AR; }
static const wchar_t* Tr(int id) { return kStr[id][g_lang]; }
static std::wstring Fmt(int id, const std::wstring& a = L"", const std::wstring& b = L"") {
    std::wstring s = Tr(id);
    auto rep = [&](const wchar_t* key, const std::wstring& v) {
        size_t p = s.find(key);
        if (p != std::wstring::npos) s.replace(p, wcslen(key), v);
    };
    rep(L"{0}", a);
    rep(L"{1}", b);
    return s;
}

// ======================================================================== state
static const wchar_t* kAppName = L"Tavrynexo ISO";
static HINSTANCE g_inst;
static HWND g_main, g_tool, g_status, g_lblVol, g_edVol, g_lblMedia, g_cbMedia, g_cap;
static HWND g_lblTree, g_tree, g_lblPath, g_lvImg, g_btnUp, g_edLoc, g_lvLoc;
static HFONT g_font, g_fontBold;
static HIMAGELIST g_tbIL, g_sysIL;
static HMENU g_menu;
static HACCEL g_accel;
static UINT g_dpi = 96;
static double g_r1 = 0.20, g_r2 = 0.60;
static int g_drag = 0;
static bool g_busyUI = false;

static tvx::Image g_img;
static Node* g_cur = nullptr;
static std::map<const Node*, HTREEITEM> g_treeItems;
static std::wstring g_localPath; // "" = This PC
static uint64_t g_capUsed = 0, g_capMax = 0;
static int g_sortCol[2] = {0, 0};
static bool g_sortAsc[2] = {true, true};

#define IDC_VOL   3001
#define IDC_MEDIA 3002
#define IDC_UP    3003
#define IDC_LOC   3004

struct Row {
    std::wstring name, disp;
    uint64_t size = 0, ft = 0;
    bool dir = false, drive = false;
    Node* node = nullptr;
    int icon = 0;
};
static std::vector<Row> g_rowsImg, g_rowsLoc;

static int Px(int v) { return MulDiv(v, (int)g_dpi, 96); }

// ======================================================================== small helpers
static std::wstring FmtBytes(uint64_t b) {
    wchar_t buf[64];
    StrFormatByteSizeW((LONGLONG)b, buf, 64);
    return buf;
}

static uint64_t UnixToFt(int64_t t) { return (uint64_t)(t + 11644473600LL) * 10000000ULL; }

static std::wstring FmtDate(uint64_t ft) {
    if (!ft) return L"";
    FILETIME f, lf;
    f.dwLowDateTime = (DWORD)ft; f.dwHighDateTime = (DWORD)(ft >> 32);
    SYSTEMTIME st;
    if (!FileTimeToLocalFileTime(&f, &lf) || !FileTimeToSystemTime(&lf, &st)) return L"";
    wchar_t d[64] = L"", t[64] = L"";
    GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_SHORTDATE, &st, nullptr, d, 64, nullptr);
    GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, &st, nullptr, t, 64, nullptr);
    return std::wstring(d) + L" " + t;
}

static std::wstring ExtOf(const std::wstring& n) {
    size_t p = n.rfind(L'.');
    return (p == std::wstring::npos || p == 0) ? L"" : n.substr(p);
}

static std::wstring JoinPath(const std::wstring& a, const std::wstring& b) {
    if (a.empty()) return b;
    return a.back() == L'\\' ? a + b : a + L"\\" + b;
}

static UINT MsgFlags() { return Rtl() ? (MB_RTLREADING | MB_RIGHT) : 0; }
static void Msg(const std::wstring& text, UINT icon = MB_ICONINFORMATION) {
    MessageBoxW(g_main, text.c_str(), kAppName, MB_OK | icon | MsgFlags());
}
static void MsgErr(int id, const std::wstring& a) { MessageBoxW(g_main, Fmt(id, a).c_str(), Tr(Str::G_ERROR), MB_OK | MB_ICONERROR | MsgFlags()); }
static bool Ask(const std::wstring& text) {
    return MessageBoxW(g_main, text.c_str(), kAppName, MB_YESNO | MB_ICONQUESTION | MsgFlags()) == IDYES;
}

static BOOL CALLBACK RtlEnum(HWND h, LPARAM l) {
    LONG_PTR ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
    if (l) ex |= WS_EX_LAYOUTRTL; else ex &= ~(LONG_PTR)WS_EX_LAYOUTRTL;
    SetWindowLongPtrW(h, GWL_EXSTYLE, ex);
    return TRUE;
}
static void SetRtl(HWND top, bool rtl) {
    RtlEnum(top, rtl);
    EnumChildWindows(top, RtlEnum, rtl);
    SetWindowPos(top, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
    InvalidateRect(top, nullptr, TRUE);
}

static int TextW(HWND h, const std::wstring& s) {
    HDC dc = GetDC(h);
    HGDIOBJ old = SelectObject(dc, g_font);
    SIZE sz{};
    GetTextExtentPoint32W(dc, s.c_str(), (int)s.size(), &sz);
    SelectObject(dc, old);
    ReleaseDC(h, dc);
    return sz.cx;
}

// registry (language)
static void SaveLang() {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Tavrynexo\\ISO", 0, nullptr, 0, KEY_WRITE, nullptr, &k, nullptr) == ERROR_SUCCESS) {
        DWORD v = (DWORD)g_lang;
        RegSetValueExW(k, L"Language", 0, REG_DWORD, (const BYTE*)&v, sizeof v);
        RegCloseKey(k);
    }
}
static void LoadLang() {
    DWORD v = 0xFFFF, sz = sizeof v;
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Tavrynexo\\ISO", 0, KEY_READ, &k) == ERROR_SUCCESS) {
        RegQueryValueExW(k, L"Language", nullptr, nullptr, (BYTE*)&v, &sz);
        RegCloseKey(k);
    }
    if (v < 5) { g_lang = (int)v; return; }
    switch (PRIMARYLANGID(GetUserDefaultUILanguage())) {
        case LANG_ARABIC: g_lang = LANG_AR; break;
        case LANG_FRENCH: g_lang = LANG_FR; break;
        case LANG_SPANISH: g_lang = LANG_ES; break;
        case LANG_CHINESE: g_lang = LANG_ZH; break;
        default: g_lang = LANG_EN;
    }
}

// ======================================================================== system icons
static int g_iconFolder = 0, g_iconFolderOpen = 0;
static std::unordered_map<std::wstring, int> g_extIcon;

static void InitSysIcons() {
    SHFILEINFOW sfi{};
    g_sysIL = (HIMAGELIST)SHGetFileInfoW(L"C:\\", FILE_ATTRIBUTE_DIRECTORY, &sfi, sizeof sfi,
                                         SHGFI_USEFILEATTRIBUTES | SHGFI_SYSICONINDEX | SHGFI_SMALLICON);
    g_iconFolder = sfi.iIcon;
    SHGetFileInfoW(L"C:\\", FILE_ATTRIBUTE_DIRECTORY, &sfi, sizeof sfi,
                   SHGFI_USEFILEATTRIBUTES | SHGFI_SYSICONINDEX | SHGFI_SMALLICON | SHGFI_OPENICON);
    g_iconFolderOpen = sfi.iIcon;
}

static int IconForName(const std::wstring& name) {
    std::wstring ext = ExtOf(name);
    for (auto& c : ext) c = (wchar_t)towlower(c);
    auto it = g_extIcon.find(ext);
    if (it != g_extIcon.end()) return it->second;
    SHFILEINFOW sfi{};
    SHGetFileInfoW((L"file" + ext).c_str(), FILE_ATTRIBUTE_NORMAL, &sfi, sizeof sfi,
                   SHGFI_USEFILEATTRIBUTES | SHGFI_SYSICONINDEX | SHGFI_SMALLICON);
    g_extIcon[ext] = sfi.iIcon;
    return sfi.iIcon;
}

// ======================================================================== capacity bar (custom control)
static const uint64_t kMedia[] = {0, 737280000ull, 4700372992ull, 8543666176ull, 25025314816ull, 50050629632ull};
static const wchar_t* kMediaName[] = {nullptr, L"CD 700 MB", L"DVD 4.7 GB", L"DVD DL 8.5 GB", L"Blu-ray 25 GB", L"Blu-ray DL 50 GB"};

static LRESULT CALLBACK CapProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(h, &ps);
            RECT rc;
            GetClientRect(h, &rc);
            HBRUSH bg = CreateSolidBrush(RGB(224, 229, 240));
            FillRect(dc, &rc, bg);
            DeleteObject(bg);
            double ratio = g_capMax ? (double)g_capUsed / (double)g_capMax : 0.0;
            RECT fr = rc;
            fr.right = rc.left + (LONG)((rc.right - rc.left) * std::min(ratio, 1.0));
            COLORREF c = ratio > 1.0 ? RGB(214, 48, 49) : ratio > 0.9 ? RGB(240, 150, 20) : RGB(38, 170, 96);
            COLORREF cl = RGB(std::min(255, GetRValue(c) + 45), std::min(255, GetGValue(c) + 45), std::min(255, GetBValue(c) + 45));
            if (fr.right > fr.left) {
                HBRUSH b1 = CreateSolidBrush(c), b2 = CreateSolidBrush(cl);
                RECT top = fr, bot = fr;
                top.bottom = (fr.top + fr.bottom) / 2; bot.top = top.bottom;
                FillRect(dc, &top, b2);
                FillRect(dc, &bot, b1);
                DeleteObject(b1); DeleteObject(b2);
            }
            HBRUSH fb = CreateSolidBrush(RGB(150, 160, 185));
            FrameRect(dc, &rc, fb);
            DeleteObject(fb);
            std::wstring t = FmtBytes(g_capUsed);
            if (g_capMax) {
                wchar_t pct[32];
                swprintf_s(pct, L"  (%d%%)", (int)(ratio * 100.0 + 0.5));
                t += L" / " + FmtBytes(g_capMax) + pct;
            }
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, RGB(20, 28, 50));
            HGDIOBJ old = SelectObject(dc, g_font);
            DrawTextW(dc, t.c_str(), -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
            SelectObject(dc, old);
            EndPaint(h, &ps);
            return 0;
        }
    }
    return DefWindowProcW(h, m, w, l);
}

static uint64_t MediaBytes() {
    int i = g_cbMedia ? (int)SendMessageW(g_cbMedia, CB_GETCURSEL, 0, 0) : 0;
    return (i >= 0 && i < 6) ? kMedia[i] : 0;
}

// ======================================================================== task runner (progress dialog + worker thread)
struct Task {
    std::function<bool(const tvx::ProgressFn&, std::wstring&)> fn;
    const wchar_t* text = L"";
    std::atomic<bool> cancel{false};
    std::wstring err;
    bool ok = false;
    std::thread th;
};

static INT_PTR CALLBACK ProgressProc(HWND dlg, UINT m, WPARAM w, LPARAM l) {
    static Task* t = nullptr;
    switch (m) {
        case WM_INITDIALOG: {
            t = (Task*)l;
            if (Rtl()) SetRtl(dlg, true);
            SetDlgItemTextW(dlg, IDC_PR_TEXT, t->text);
            SetDlgItemTextW(dlg, IDCANCEL, Tr(Str::D_CANCEL));
            SendDlgItemMessageW(dlg, IDC_PR_BAR, PBM_SETRANGE32, 0, 1000);
            t->th = std::thread([dlg]() {
                int last = -1;
                tvx::ProgressFn cb = [dlg, &last](uint64_t d, uint64_t tot) {
                    int pm = tot ? (int)(d * 1000 / tot) : 0;
                    if (pm != last) { last = pm; PostMessageW(dlg, WM_APP + 1, (WPARAM)pm, 0); }
                    return !t->cancel.load();
                };
                t->ok = t->fn(cb, t->err);
                PostMessageW(dlg, WM_APP + 2, 0, 0);
            });
            return TRUE;
        }
        case WM_APP + 1: SendDlgItemMessageW(dlg, IDC_PR_BAR, PBM_SETPOS, w, 0); return TRUE;
        case WM_APP + 2:
            if (t->th.joinable()) t->th.join();
            EndDialog(dlg, 0);
            return TRUE;
        case WM_COMMAND:
            if (LOWORD(w) == IDCANCEL) { t->cancel = true; EnableWindow(GetDlgItem(dlg, IDCANCEL), FALSE); return TRUE; }
            break;
        case WM_CLOSE: return TRUE; // cannot be closed while working
    }
    return FALSE;
}

static bool RunTask(int textId, std::function<bool(const tvx::ProgressFn&, std::wstring&)> fn, std::wstring& err) {
    Task t;
    t.fn = std::move(fn);
    t.text = Tr(textId);
    DialogBoxParamW(g_inst, MAKEINTRESOURCEW(IDD_PROGRESS), g_main, ProgressProc, (LPARAM)&t);
    err = t.err;
    return t.ok;
}

// ======================================================================== common dialogs
static std::vector<std::wstring> PickPaths(bool folders, bool multi, bool isoFilter) {
    std::vector<std::wstring> out;
    IFileOpenDialog* d = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d)))) return out;
    DWORD o = 0;
    d->GetOptions(&o);
    o |= FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST;
    o |= folders ? FOS_PICKFOLDERS : FOS_FILEMUSTEXIST;
    if (multi) o |= FOS_ALLOWMULTISELECT;
    d->SetOptions(o);
    if (isoFilter) {
        COMDLG_FILTERSPEC fs[2] = {{Tr(Str::G_FILTERISO), L"*.iso;*.img"}, {Tr(Str::G_FILTERALL), L"*.*"}};
        d->SetFileTypes(2, fs);
    }
    if (SUCCEEDED(d->Show(g_main))) {
        IShellItemArray* arr = nullptr;
        if (SUCCEEDED(d->GetResults(&arr))) {
            DWORD n = 0;
            arr->GetCount(&n);
            for (DWORD i = 0; i < n; i++) {
                IShellItem* it = nullptr;
                if (SUCCEEDED(arr->GetItemAt(i, &it))) {
                    PWSTR p = nullptr;
                    if (SUCCEEDED(it->GetDisplayName(SIGDN_FILESYSPATH, &p))) { out.push_back(p); CoTaskMemFree(p); }
                    it->Release();
                }
            }
            arr->Release();
        }
    }
    d->Release();
    return out;
}

static std::wstring PickSaveIso(const std::wstring& defName) {
    std::wstring res;
    IFileSaveDialog* d = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d)))) return res;
    DWORD o = 0;
    d->GetOptions(&o);
    d->SetOptions(o | FOS_FORCEFILESYSTEM | FOS_OVERWRITEPROMPT | FOS_PATHMUSTEXIST);
    COMDLG_FILTERSPEC fs[1] = {{Tr(Str::G_FILTERISO), L"*.iso"}};
    d->SetFileTypes(1, fs);
    d->SetDefaultExtension(L"iso");
    d->SetFileName(defName.c_str());
    if (SUCCEEDED(d->Show(g_main))) {
        IShellItem* it = nullptr;
        if (SUCCEEDED(d->GetResult(&it))) {
            PWSTR p = nullptr;
            if (SUCCEEDED(it->GetDisplayName(SIGDN_FILESYSPATH, &p))) { res = p; CoTaskMemFree(p); }
            it->Release();
        }
    }
    d->Release();
    return res;
}

static void ShowText(const std::wstring& text);

// ======================================================================== image view (tree + list)
static std::wstring PathOfNode(const Node* n) { return tvx::Image::pathOf(n); }

static Node* ResolvePath(const std::wstring& p) {
    Node* n = g_img.root();
    size_t i = 0;
    while (i < p.size()) {
        if (p[i] == L'/') { i++; continue; }
        size_t j = p.find(L'/', i);
        std::wstring part = p.substr(i, j == std::wstring::npos ? std::wstring::npos : j - i);
        Node* c = n->find(part, false);
        if (!c || !c->isDir) break;
        n = c;
        if (j == std::wstring::npos) break;
        i = j + 1;
    }
    return n;
}

static void SortRows(std::vector<Row>& rows, int col, bool asc) {
    std::stable_sort(rows.begin(), rows.end(), [&](const Row& a, const Row& b) {
        if (a.dir != b.dir) return a.dir;
        int c = 0;
        switch (col) {
            case 0: c = StrCmpLogicalW(a.name.c_str(), b.name.c_str()); break;
            case 1: c = a.size < b.size ? -1 : (a.size > b.size ? 1 : 0); break;
            case 2: c = StrCmpIW(ExtOf(a.name).c_str(), ExtOf(b.name).c_str()); break;
            case 3: c = a.ft < b.ft ? -1 : (a.ft > b.ft ? 1 : 0); break;
        }
        if (c == 0 && col != 0) c = StrCmpLogicalW(a.name.c_str(), b.name.c_str());
        return asc ? c < 0 : c > 0;
    });
}

static void SetListRows(HWND lv, int idx) {
    SortRows(idx == 0 ? g_rowsImg : g_rowsLoc, g_sortCol[idx], g_sortAsc[idx]);
    ListView_SetItemState(lv, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
    ListView_SetItemCountEx(lv, (idx == 0 ? g_rowsImg : g_rowsLoc).size(), LVSICF_NOSCROLL);
    InvalidateRect(lv, nullptr, TRUE);
}

static void UpdateStatus() {
    tvx::Stats s = g_img.stats();
    std::wstring boot;
    if (g_img.bios.active() && g_img.efi.active()) boot = L"BIOS + UEFI";
    else if (g_img.bios.active()) boot = L"BIOS";
    else if (g_img.efi.active()) boot = L"UEFI";
    else boot = Tr(Str::ST_NOBOOT);
    std::wstring p0 = Fmt(Str::ST_BOOT, boot);
    if (g_img.dirty) p0 += L"  *" + std::wstring(Tr(Str::ST_MODIFIED));
    SendMessageW(g_status, SB_SETTEXTW, 0, (LPARAM)p0.c_str());
    SendMessageW(g_status, SB_SETTEXTW, 1, (LPARAM)Fmt(Str::ST_IMAGE, std::to_wstring(s.files), FmtBytes(s.bytes)).c_str());
    SendMessageW(g_status, SB_SETTEXTW, 2, (LPARAM)Fmt(Str::ST_LOCAL, std::to_wstring(g_rowsLoc.size())).c_str());
    g_capUsed = s.bytes;
    g_capMax = MediaBytes();
    InvalidateRect(g_cap, nullptr, FALSE);
}

static void UpdateTitle() {
    std::wstring n = g_img.path.empty() ? std::wstring(Tr(Str::ST_UNTITLED)) : g_img.path.filename().wstring();
    std::wstring t = n + (g_img.dirty ? L" *" : L"") + L" - " + kAppName;
    SetWindowTextW(g_main, t.c_str());
}

static void UpdatePathHeader() {
    std::wstring p = std::wstring(Tr(Str::L_PATH)) + L" " + (g_cur ? PathOfNode(g_cur) : L"/");
    SetWindowTextW(g_lblPath, p.c_str());
}

static void FillImageRows() {
    g_rowsImg.clear();
    if (g_cur) {
        for (auto& k : g_cur->kids) {
            Row r;
            r.name = k->name; r.dir = k->isDir; r.size = k->isDir ? 0 : k->size;
            r.ft = UnixToFt(k->mtime); r.node = k.get();
            r.icon = k->isDir ? g_iconFolder : IconForName(k->name);
            g_rowsImg.push_back(std::move(r));
        }
    }
    SetListRows(g_lvImg, 0);
    UpdatePathHeader();
}

static void AddTreeNode(HTREEITEM parent, Node* n) {
    std::vector<Node*> dirs;
    for (auto& k : n->kids) if (k->isDir) dirs.push_back(k.get());
    std::sort(dirs.begin(), dirs.end(), [](Node* a, Node* b) { return StrCmpLogicalW(a->name.c_str(), b->name.c_str()) < 0; });
    for (Node* d : dirs) {
        TVINSERTSTRUCTW ins{};
        ins.hParent = parent; ins.hInsertAfter = TVI_LAST;
        ins.item.mask = TVIF_TEXT | TVIF_PARAM | TVIF_IMAGE | TVIF_SELECTEDIMAGE;
        ins.item.pszText = (LPWSTR)d->name.c_str();
        ins.item.lParam = (LPARAM)d;
        ins.item.iImage = g_iconFolder; ins.item.iSelectedImage = g_iconFolderOpen;
        HTREEITEM it = TreeView_InsertItem(g_tree, &ins);
        g_treeItems[d] = it;
        AddTreeNode(it, d);
    }
}

static void RebuildTree() {
    g_busyUI = true;
    SendMessageW(g_tree, WM_SETREDRAW, FALSE, 0);
    TreeView_DeleteAllItems(g_tree);
    g_treeItems.clear();
    TVINSERTSTRUCTW ins{};
    ins.hParent = TVI_ROOT; ins.hInsertAfter = TVI_LAST;
    ins.item.mask = TVIF_TEXT | TVIF_PARAM | TVIF_IMAGE | TVIF_SELECTEDIMAGE;
    std::wstring lab = g_img.vol.label.empty() ? L"ISO" : g_img.vol.label;
    ins.item.pszText = (LPWSTR)lab.c_str();
    ins.item.lParam = (LPARAM)g_img.root();
    SHFILEINFOW sfi{};
    SHGetFileInfoW(L"D:\\", FILE_ATTRIBUTE_NORMAL, &sfi, sizeof sfi, SHGFI_USEFILEATTRIBUTES | SHGFI_SYSICONINDEX | SHGFI_SMALLICON);
    ins.item.iImage = ins.item.iSelectedImage = sfi.iIcon;
    HTREEITEM root = TreeView_InsertItem(g_tree, &ins);
    g_treeItems[g_img.root()] = root;
    AddTreeNode(root, g_img.root());
    TreeView_Expand(g_tree, root, TVE_EXPAND);
    if (!g_cur || !g_treeItems.count(g_cur)) g_cur = g_img.root();
    TreeView_SelectItem(g_tree, g_treeItems[g_cur]);
    TreeView_EnsureVisible(g_tree, g_treeItems[g_cur]);
    SendMessageW(g_tree, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(g_tree, nullptr, TRUE);
    g_busyUI = false;
}

static void RefreshAll() {
    RebuildTree();
    FillImageRows();
    g_busyUI = true;
    SetWindowTextW(g_edVol, g_img.vol.label.c_str());
    g_busyUI = false;
    UpdateStatus();
    UpdateTitle();
}

static void MarkChanged() { UpdateStatus(); UpdateTitle(); }

static std::vector<int> SelRows(HWND lv) {
    std::vector<int> v;
    int i = -1;
    while ((i = ListView_GetNextItem(lv, i, LVNI_SELECTED)) != -1) v.push_back(i);
    return v;
}

static std::vector<Node*> SelNodes() {
    std::vector<Node*> v;
    for (int i : SelRows(g_lvImg)) if (i < (int)g_rowsImg.size() && g_rowsImg[i].node) v.push_back(g_rowsImg[i].node);
    return v;
}

// ======================================================================== local pane
static void ListLocal() {
    g_rowsLoc.clear();
    if (g_localPath.empty()) {
        DWORD mask = GetLogicalDrives();
        for (int i = 0; i < 26; i++) {
            if (!(mask & (1u << i))) continue;
            wchar_t root[4] = {(wchar_t)(L'A' + i), L':', L'\\', 0};
            SHFILEINFOW sfi{};
            SHGetFileInfoW(root, 0, &sfi, sizeof sfi, SHGFI_DISPLAYNAME | SHGFI_SYSICONINDEX | SHGFI_SMALLICON);
            Row r;
            r.name = root; r.disp = sfi.szDisplayName; r.dir = true; r.drive = true; r.icon = sfi.iIcon;
            g_rowsLoc.push_back(std::move(r));
        }
    } else {
        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileExW(JoinPath(g_localPath, L"*").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
        if (h != INVALID_HANDLE_VALUE) {
            do {
                if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
                if (fd.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN) continue;
                Row r;
                r.name = fd.cFileName;
                r.dir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
                r.size = ((uint64_t)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
                r.ft = ((uint64_t)fd.ftLastWriteTime.dwHighDateTime << 32) | fd.ftLastWriteTime.dwLowDateTime;
                r.icon = r.dir ? g_iconFolder : IconForName(r.name);
                g_rowsLoc.push_back(std::move(r));
            } while (FindNextFileW(h, &fd));
            FindClose(h);
        }
    }
    SetListRows(g_lvLoc, 1);
    SetWindowTextW(g_edLoc, g_localPath.empty() ? Tr(Str::L_THISPC) : g_localPath.c_str());
    SendMessageW(g_status, SB_SETTEXTW, 2, (LPARAM)Fmt(Str::ST_LOCAL, std::to_wstring(g_rowsLoc.size())).c_str());
}

static void NavLocal(const std::wstring& p) { g_localPath = p; ListLocal(); }

static void LocalUp() {
    if (g_localPath.empty()) return;
    std::wstring p = g_localPath;
    while (p.size() > 3 && p.back() == L'\\') p.pop_back();
    size_t i = p.rfind(L'\\');
    if (p.size() <= 3 || i == std::wstring::npos) { NavLocal(L""); return; }
    std::wstring parent = p.substr(0, i);
    if (parent.size() == 2) parent += L'\\';
    NavLocal(parent);
}

static std::vector<std::wstring> LocalSelPaths() {
    std::vector<std::wstring> v;
    for (int i : SelRows(g_lvLoc)) if (i < (int)g_rowsLoc.size() && !g_rowsLoc[i].drive) v.push_back(JoinPath(g_localPath, g_rowsLoc[i].name));
    return v;
}

static LRESULT CALLBACK LocEditProc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
    if (m == WM_CHAR && w == VK_RETURN) {
        wchar_t buf[1024];
        GetWindowTextW(h, buf, 1024);
        std::wstring p = buf;
        if (p.empty() || p == Tr(Str::L_THISPC)) NavLocal(L"");
        else {
            DWORD a = GetFileAttributesW(p.c_str());
            if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY)) NavLocal(p);
            else MessageBeep(MB_ICONWARNING);
        }
        return 0;
    }
    if (m == WM_KEYDOWN && w == VK_RETURN) return 0;
    return DefSubclassProc(h, m, w, l);
}

// ======================================================================== commands
static bool ConfirmDiscard();
static bool DoSave(bool saveAs);

static void GuessBoot(tvx::BootEntry& be, const std::wstring& name, bool efi) {
    std::wstring n = name;
    for (auto& c : n) c = (wchar_t)towlower(c);
    be.loadSectors = efi ? 1 : (n.find(L"etfsboot") != std::wstring::npos ? 8 : 4);
    be.infoTable = !efi && (n == L"isolinux.bin" || n == L"eltorito.img");
}

static void ReloadImage(const std::wstring& path, const std::wstring& keepCur, const std::wstring* keepLabel) {
    std::wstring err;
    if (!g_img.open(path, err)) {
        MsgErr(Str::G_OPENFAIL, err);
        g_img.clear();
        g_cur = nullptr;
    } else {
        if (keepLabel) g_img.vol.label = *keepLabel;
        g_cur = ResolvePath(keepCur);
        if (g_img.bootWarning) Msg(Tr(Str::G_BOOTWARN), MB_ICONWARNING);
    }
    RefreshAll();
}

static void DoNew() {
    if (!ConfirmDiscard()) return;
    g_img.clear();
    g_cur = nullptr;
    RefreshAll();
}

static void OpenImageFile(const std::wstring& p) {
    if (!ConfirmDiscard()) return;
    HCURSOR old = SetCursor(LoadCursor(nullptr, IDC_WAIT));
    ReloadImage(p, L"/", nullptr);
    SetCursor(old);
}

static void DoOpen() {
    auto v = PickPaths(false, false, true);
    if (!v.empty()) OpenImageFile(v[0]);
}

static bool DoSave(bool saveAs) {
    std::wstring dest;
    if (saveAs || g_img.path.empty()) {
        std::wstring def = (g_img.vol.label.empty() ? std::wstring(L"image") : g_img.vol.label) + L".iso";
        dest = PickSaveIso(def);
        if (dest.empty()) return false;
    } else dest = g_img.path.wstring();
    uint64_t cap = MediaBytes();
    if (cap && g_img.stats().bytes > cap) {
        int i = (int)SendMessageW(g_cbMedia, CB_GETCURSEL, 0, 0);
        if (!Ask(Fmt(Str::G_OVERCAP, kMediaName[i]))) return false;
    }
    std::wstring keepCur = g_cur ? PathOfNode(g_cur) : L"/";
    std::wstring keepLabel = g_img.vol.label;
    std::wstring err;
    bool ok = RunTask(Str::P_SAVING, [&](const tvx::ProgressFn& cb, std::wstring& e) { return g_img.save(dest, e, cb); }, err);
    if (!ok) {
        if (err != L"Cancelled") MsgErr(Str::G_FAIL, err);
        return false;
    }
    ReloadImage(dest, keepCur, &keepLabel);
    Msg(Tr(Str::G_SAVED));
    return true;
}

static bool ConfirmDiscard() {
    if (!g_img.dirty) return true;
    int r = MessageBoxW(g_main, Tr(Str::G_SAVEQ), kAppName, MB_YESNOCANCEL | MB_ICONQUESTION | MsgFlags());
    if (r == IDCANCEL) return false;
    if (r == IDYES) return DoSave(false);
    return true;
}

static void AddPaths(const std::vector<std::wstring>& ps) {
    if (ps.empty()) return;
    Node* target = g_cur ? g_cur : g_img.root();
    HCURSOR old = SetCursor(LoadCursor(nullptr, IDC_WAIT));
    std::wstring firstErr;
    for (auto& p : ps) {
        std::wstring e;
        if (!g_img.addPath(target, p, e) && firstErr.empty()) firstErr = e;
    }
    SetCursor(old);
    RefreshAll();
    if (!firstErr.empty()) MsgErr(Str::G_FAIL, firstErr);
}

static void DoDelete() {
    auto nodes = SelNodes();
    if (nodes.empty() || !Ask(Tr(Str::G_CONFIRMDEL))) return;
    for (Node* n : nodes) g_img.remove(n);
    RefreshAll();
}

static void DoNewFolder() {
    Node* parent = g_cur ? g_cur : g_img.root();
    std::wstring base = Tr(Str::G_NEWFOLDERNAME), nm = base;
    for (int i = 2; parent->find(nm); i++) nm = base + L" (" + std::to_wstring(i) + L")";
    Node* d = g_img.addDir(parent, nm);
    if (!d) return;
    RefreshAll();
    for (size_t i = 0; i < g_rowsImg.size(); i++)
        if (g_rowsImg[i].node == d) {
            SetFocus(g_lvImg);
            ListView_SetItemState(g_lvImg, (int)i, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
            ListView_EnsureVisible(g_lvImg, (int)i, FALSE);
            ListView_EditLabel(g_lvImg, (int)i);
            break;
        }
}

static void DoRename() {
    auto s = SelRows(g_lvImg);
    if (s.empty()) return;
    SetFocus(g_lvImg);
    ListView_EditLabel(g_lvImg, s[0]);
}

static void DoExtract(bool all) {
    std::vector<Node*> nodes;
    if (all) nodes.push_back(g_img.root());
    else {
        nodes = SelNodes();
        if (nodes.empty() && g_cur) nodes.push_back(g_cur);
    }
    if (nodes.empty()) return;
    auto dest = PickPaths(true, false, false);
    if (dest.empty()) return;
    uint64_t grand = 0;
    for (Node* n : nodes) grand += tvx::Image::subtreeBytes(n);
    std::wstring err;
    bool ok = RunTask(Str::P_EXTRACT, [&](const tvx::ProgressFn& cb, std::wstring& e) {
        uint64_t base = 0;
        for (Node* n : nodes) {
            uint64_t sz = tvx::Image::subtreeBytes(n);
            if (!g_img.extract(n, dest[0], e, [&](uint64_t d, uint64_t) { return cb(base + d, grand); })) return false;
            base += sz;
        }
        return true;
    }, err);
    if (ok) Msg(Tr(Str::G_EXTRACTED));
    else if (err != L"Cancelled") MsgErr(Str::G_FAIL, err);
}

static void OpenFromImage(Node* n) {
    wchar_t tmp[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    std::wstring dir = std::wstring(tmp) + L"TavrynexoISO\\" + std::to_wstring(GetTickCount64());
    std::wstring err;
    bool ok = RunTask(Str::P_EXTRACT, [&](const tvx::ProgressFn& cb, std::wstring& e) {
        return g_img.extract(n, dir, e, cb);
    }, err);
    if (!ok) { if (err != L"Cancelled") MsgErr(Str::G_FAIL, err); return; }
    ShellExecuteW(g_main, L"open", JoinPath(dir, n->name).c_str(), nullptr, dir.c_str(), SW_SHOWNORMAL);
}

static void DoSetBoot(bool efi) {
    auto sel = SelNodes();
    if (sel.size() != 1 || sel[0]->isDir) { Msg(Tr(Str::G_NOSELFILE), MB_ICONWARNING); return; }
    tvx::BootEntry& be = efi ? g_img.efi : g_img.bios;
    g_img.setBoot(be, sel[0]);
    GuessBoot(be, sel[0]->name, efi);
    MarkChanged();
    Msg(Tr(Str::G_BOOTSET));
}

static void DoLoadBoot(bool efi) {
    auto v = PickPaths(false, false, false);
    if (v.empty()) return;
    tvx::BootEntry& be = efi ? g_img.efi : g_img.bios;
    std::wstring err;
    if (!g_img.setBootFromDisk(be, v[0], err)) { MsgErr(Str::G_FAIL, err); return; }
    GuessBoot(be, be.node->name, efi);
    MarkChanged();
    Msg(Tr(Str::G_BOOTSET));
}

static void DoClearBoot() {
    g_img.bios.reset(); g_img.efi.reset();
    g_img.dirty = true;
    MarkChanged();
}

// ---- properties dialog
static INT_PTR CALLBACK PropsProc(HWND d, UINT m, WPARAM w, LPARAM) {
    switch (m) {
        case WM_INITDIALOG: {
            if (Rtl()) SetRtl(d, true);
            SetWindowTextW(d, Tr(Str::D_PROPS));
            SetDlgItemTextW(d, IDC_P_L1, Tr(Str::D_LABEL));
            SetDlgItemTextW(d, IDC_P_L2, Tr(Str::D_PUBLISHER));
            SetDlgItemTextW(d, IDC_P_L3, Tr(Str::D_PREPARER));
            SetDlgItemTextW(d, IDC_P_L4, Tr(Str::D_APPID));
            SetDlgItemTextW(d, IDC_P_JOLIET, Tr(Str::D_JOLIET));
            SetDlgItemTextW(d, IDC_P_GROUP, Tr(Str::D_BOOTGRP));
            SetDlgItemTextW(d, IDC_P_BIOSL, Tr(Str::D_BIOSIMG));
            SetDlgItemTextW(d, IDC_P_EFIL, Tr(Str::D_EFIIMG));
            SetDlgItemTextW(d, IDC_P_SECTL, Tr(Str::D_SECTORS));
            SetDlgItemTextW(d, IDC_P_PATCH, Tr(Str::D_PATCH));
            SetDlgItemTextW(d, IDOK, Tr(Str::D_OK));
            SetDlgItemTextW(d, IDCANCEL, Tr(Str::D_CANCEL));
            SetDlgItemTextW(d, IDC_P_LABEL, g_img.vol.label.c_str());
            SetDlgItemTextW(d, IDC_P_PUB, g_img.vol.publisher.c_str());
            SetDlgItemTextW(d, IDC_P_PREP, g_img.vol.preparer.c_str());
            SetDlgItemTextW(d, IDC_P_APP, g_img.vol.application.c_str());
            SendDlgItemMessageW(d, IDC_P_LABEL, EM_LIMITTEXT, 16, 0);
            SendDlgItemMessageW(d, IDC_P_PUB, EM_LIMITTEXT, 128, 0);
            SendDlgItemMessageW(d, IDC_P_PREP, EM_LIMITTEXT, 128, 0);
            SendDlgItemMessageW(d, IDC_P_APP, EM_LIMITTEXT, 128, 0);
            CheckDlgButton(d, IDC_P_JOLIET, g_img.joliet ? BST_CHECKED : BST_UNCHECKED);
            SetDlgItemTextW(d, IDC_P_BIOSNAME, g_img.bios.active() ? tvx::Image::pathOf(g_img.bios.node).c_str() : Tr(Str::D_NONE));
            SetDlgItemTextW(d, IDC_P_EFINAME, g_img.efi.active() ? tvx::Image::pathOf(g_img.efi.node).c_str() : Tr(Str::D_NONE));
            if (g_img.bios.owned) SetDlgItemTextW(d, IDC_P_BIOSNAME, g_img.bios.node->name.c_str());
            if (g_img.efi.owned) SetDlgItemTextW(d, IDC_P_EFINAME, g_img.efi.node->name.c_str());
            SetDlgItemInt(d, IDC_P_SECT, g_img.bios.loadSectors, FALSE);
            CheckDlgButton(d, IDC_P_PATCH, g_img.bios.infoTable ? BST_CHECKED : BST_UNCHECKED);
            EnableWindow(GetDlgItem(d, IDC_P_SECT), g_img.bios.active());
            EnableWindow(GetDlgItem(d, IDC_P_PATCH), g_img.bios.active());
            return TRUE;
        }
        case WM_COMMAND:
            if (LOWORD(w) == IDOK) {
                wchar_t b[256];
                GetDlgItemTextW(d, IDC_P_LABEL, b, 256); g_img.vol.label = b;
                GetDlgItemTextW(d, IDC_P_PUB, b, 256); g_img.vol.publisher = b;
                GetDlgItemTextW(d, IDC_P_PREP, b, 256); g_img.vol.preparer = b;
                GetDlgItemTextW(d, IDC_P_APP, b, 256); g_img.vol.application = b;
                g_img.joliet = IsDlgButtonChecked(d, IDC_P_JOLIET) == BST_CHECKED;
                if (g_img.bios.active()) {
                    BOOL ok = FALSE;
                    UINT n = GetDlgItemInt(d, IDC_P_SECT, &ok, FALSE);
                    g_img.bios.loadSectors = (uint16_t)((ok && n >= 1 && n <= 65535) ? n : 4);
                    g_img.bios.infoTable = IsDlgButtonChecked(d, IDC_P_PATCH) == BST_CHECKED;
                }
                g_img.dirty = true;
                EndDialog(d, IDOK);
                return TRUE;
            }
            if (LOWORD(w) == IDCANCEL) { EndDialog(d, IDCANCEL); return TRUE; }
            break;
    }
    return FALSE;
}

static void DoProps() {
    if (DialogBoxParamW(g_inst, MAKEINTRESOURCEW(IDD_PROPS), g_main, PropsProc, 0) == IDOK) RefreshAll();
}

// ---- text dialog (checksums)
static INT_PTR CALLBACK TextProc(HWND d, UINT m, WPARAM w, LPARAM l) {
    static std::wstring* txt = nullptr;
    switch (m) {
        case WM_INITDIALOG: {
            txt = (std::wstring*)l;
            if (Rtl()) SetRtl(d, true);
            SetWindowTextW(d, Tr(Str::G_CHECKSUMS));
            SetDlgItemTextW(d, IDC_TX_COPY, Tr(Str::D_COPY));
            SetDlgItemTextW(d, IDOK, Tr(Str::D_OK));
            std::wstring t;
            for (wchar_t c : *txt) { if (c == L'\n') t += L'\r'; t += c; }
            SetDlgItemTextW(d, IDC_TX_EDIT, t.c_str());
            return TRUE;
        }
        case WM_COMMAND:
            if (LOWORD(w) == IDC_TX_COPY) {
                if (OpenClipboard(d)) {
                    EmptyClipboard();
                    size_t bytes = (txt->size() + 1) * sizeof(wchar_t);
                    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, bytes);
                    if (g) {
                        memcpy(GlobalLock(g), txt->c_str(), bytes);
                        GlobalUnlock(g);
                        SetClipboardData(CF_UNICODETEXT, g);
                    }
                    CloseClipboard();
                }
                return TRUE;
            }
            if (LOWORD(w) == IDOK || LOWORD(w) == IDCANCEL) { EndDialog(d, 0); return TRUE; }
            break;
    }
    return FALSE;
}

static void ShowText(const std::wstring& text) {
    std::wstring t = text;
    DialogBoxParamW(g_inst, MAKEINTRESOURCEW(IDD_TEXT), g_main, TextProc, (LPARAM)&t);
}

// ---- checksums (MD5 / SHA-1 / SHA-256 via Windows CNG)
struct Hasher {
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE h = nullptr;
    bool init(LPCWSTR id) {
        if (BCryptOpenAlgorithmProvider(&alg, id, nullptr, 0) < 0) return false;
        return BCryptCreateHash(alg, &h, nullptr, 0, nullptr, 0, 0) >= 0;
    }
    void update(const char* p, ULONG n) { BCryptHashData(h, (PUCHAR)p, n, 0); }
    std::wstring finish() {
        DWORD len = 0, cb = 0;
        BCryptGetProperty(alg, BCRYPT_HASH_LENGTH, (PUCHAR)&len, sizeof len, &cb, 0);
        std::vector<UCHAR> d(len);
        BCryptFinishHash(h, d.data(), len, 0);
        static const wchar_t* hx = L"0123456789abcdef";
        std::wstring s;
        for (UCHAR b : d) { s += hx[b >> 4]; s += hx[b & 15]; }
        return s;
    }
    ~Hasher() {
        if (h) BCryptDestroyHash(h);
        if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    }
};

static void DoChecksum() {
    std::wstring file;
    auto sel = LocalSelPaths();
    if (sel.size() == 1 && !(GetFileAttributesW(sel[0].c_str()) & FILE_ATTRIBUTE_DIRECTORY)) file = sel[0];
    else if (!g_img.path.empty()) file = g_img.path.wstring();
    else {
        auto v = PickPaths(false, false, false);
        if (v.empty()) return;
        file = v[0];
    }
    std::wstring result, err;
    bool ok = RunTask(Str::P_HASH, [&](const tvx::ProgressFn& cb, std::wstring& e) {
        std::error_code ec;
        uint64_t total = std::filesystem::file_size(file, ec);
        std::ifstream in(std::filesystem::path(file), std::ios::binary);
        if (!in) { e = L"Cannot open the file"; return false; }
        Hasher md5, sha1, sha256;
        if (!md5.init(BCRYPT_MD5_ALGORITHM) || !sha1.init(BCRYPT_SHA1_ALGORITHM) || !sha256.init(BCRYPT_SHA256_ALGORITHM)) { e = L"Crypto provider unavailable"; return false; }
        std::vector<char> buf(1 << 20);
        uint64_t done = 0;
        while (in) {
            in.read(buf.data(), (std::streamsize)buf.size());
            std::streamsize n = in.gcount();
            if (n <= 0) break;
            md5.update(buf.data(), (ULONG)n); sha1.update(buf.data(), (ULONG)n); sha256.update(buf.data(), (ULONG)n);
            done += (uint64_t)n;
            if (!cb(done, total)) { e = L"Cancelled"; return false; }
        }
        result = Fmt(Str::G_HASHFILE, file) + L"\n\nMD5:\n" + md5.finish() + L"\n\nSHA-1:\n" + sha1.finish() + L"\n\nSHA-256:\n" + sha256.finish();
        return true;
    }, err);
    if (ok) ShowText(result);
    else if (err != L"Cancelled") MsgErr(Str::G_FAIL, err);
}

// ---- mount / unmount / burn
static bool RunPowerShell(const std::wstring& script) {
    std::wstring cmd = L"powershell.exe -NoProfile -ExecutionPolicy Bypass -Command \"" + script + L"\"";
    STARTUPINFOW si{};
    si.cb = sizeof si; si.dwFlags = STARTF_USESHOWWINDOW; si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> buf(cmd.begin(), cmd.end());
    buf.push_back(0);
    if (!CreateProcessW(nullptr, buf.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) return false;
    WaitForSingleObject(pi.hProcess, 90000);
    DWORD ec = 1;
    GetExitCodeProcess(pi.hProcess, &ec);
    CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
    return ec == 0;
}

static std::wstring QuotePs(const std::wstring& p) {
    std::wstring r = L"'";
    for (wchar_t c : p) { if (c == L'\'') r += L"''"; else r += c; }
    return r + L"'";
}

static void DoMount(bool mount) {
    if (g_img.path.empty() || g_img.dirty) { Msg(Tr(Str::G_SAVEFIRST), MB_ICONWARNING); return; }
    HCURSOR old = SetCursor(LoadCursor(nullptr, IDC_WAIT));
    bool ok = RunPowerShell(std::wstring(mount ? L"Mount-DiskImage" : L"Dismount-DiskImage") + L" -ImagePath " + QuotePs(g_img.path.wstring()) + L" -ErrorAction Stop");
    SetCursor(old);
    if (ok) Msg(Tr(mount ? Str::G_MOUNTED : Str::G_UNMOUNTED));
    else Msg(Tr(Str::G_MOUNTFAIL), MB_ICONERROR);
}

static void DoBurn() {
    if (g_img.path.empty() || g_img.dirty) { Msg(Tr(Str::G_SAVEFIRST), MB_ICONWARNING); return; }
    ShellExecuteW(g_main, L"open", L"isoburn.exe", (L"\"" + g_img.path.wstring() + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
}

// ======================================================================== menus / toolbar
static HMENU MakeBootMenu() {
    HMENU b = CreatePopupMenu();
    AppendMenuW(b, MF_STRING, ID_SETBIOS, Tr(Str::I_SETBIOS));
    AppendMenuW(b, MF_STRING, ID_SETEFI, Tr(Str::I_SETEFI));
    AppendMenuW(b, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(b, MF_STRING, ID_LOADBIOS, Tr(Str::I_LOADBIOS));
    AppendMenuW(b, MF_STRING, ID_LOADEFI, Tr(Str::I_LOADEFI));
    AppendMenuW(b, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(b, MF_STRING, ID_CLEARBOOT, Tr(Str::I_CLEARBOOT));
    AppendMenuW(b, MF_STRING, ID_PROPS, Tr(Str::I_PROPS));
    return b;
}

static void BuildMenu() {
    if (g_menu) { SetMenu(g_main, nullptr); DestroyMenu(g_menu); }
    g_menu = CreateMenu();
    HMENU f = CreatePopupMenu();
    AppendMenuW(f, MF_STRING, ID_NEW, Tr(Str::I_NEW));
    AppendMenuW(f, MF_STRING, ID_OPEN, Tr(Str::I_OPEN));
    AppendMenuW(f, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(f, MF_STRING, ID_SAVE, Tr(Str::I_SAVE));
    AppendMenuW(f, MF_STRING, ID_SAVEAS, Tr(Str::I_SAVEAS));
    AppendMenuW(f, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(f, MF_STRING, ID_PROPS, Tr(Str::I_PROPS));
    AppendMenuW(f, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(f, MF_STRING, ID_EXIT, Tr(Str::I_EXIT));
    AppendMenuW(g_menu, MF_POPUP, (UINT_PTR)f, Tr(Str::M_FILE));
    HMENU a = CreatePopupMenu();
    AppendMenuW(a, MF_STRING, ID_ADDFILES, Tr(Str::I_ADDFILES));
    AppendMenuW(a, MF_STRING, ID_ADDFOLDER, Tr(Str::I_ADDFOLDER));
    AppendMenuW(a, MF_STRING, ID_NEWFOLDER, Tr(Str::I_NEWFOLDER));
    AppendMenuW(a, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(a, MF_STRING, ID_RENAME, Tr(Str::I_RENAME));
    AppendMenuW(a, MF_STRING, ID_DELETE, Tr(Str::I_DELETE));
    AppendMenuW(a, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(a, MF_STRING, ID_EXTRACT, Tr(Str::I_EXTRACT));
    AppendMenuW(a, MF_STRING, ID_EXTRACTALL, Tr(Str::I_EXTRACTALL));
    AppendMenuW(g_menu, MF_POPUP, (UINT_PTR)a, Tr(Str::M_ACTIONS));
    AppendMenuW(g_menu, MF_POPUP, (UINT_PTR)MakeBootMenu(), Tr(Str::M_BOOT));
    HMENU t = CreatePopupMenu();
    AppendMenuW(t, MF_STRING, ID_CHECKSUM, Tr(Str::I_CHECKSUM));
    AppendMenuW(t, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(t, MF_STRING, ID_MOUNT, Tr(Str::I_MOUNT));
    AppendMenuW(t, MF_STRING, ID_UNMOUNT, Tr(Str::I_UNMOUNT));
    AppendMenuW(t, MF_STRING, ID_BURN, Tr(Str::I_BURN));
    AppendMenuW(g_menu, MF_POPUP, (UINT_PTR)t, Tr(Str::M_TOOLS));
    HMENU o = CreatePopupMenu();
    HMENU lg = CreatePopupMenu();
    for (int i = 0; i < 5; i++) AppendMenuW(lg, MF_STRING | (i == g_lang ? MF_CHECKED : 0), ID_LANG_BASE + i, kLangName[i]);
    AppendMenuW(o, MF_POPUP, (UINT_PTR)lg, Tr(Str::M_LANG));
    AppendMenuW(g_menu, MF_POPUP, (UINT_PTR)o, Tr(Str::M_OPTIONS));
    HMENU h = CreatePopupMenu();
    AppendMenuW(h, MF_STRING, ID_ABOUT, Tr(Str::I_ABOUT));
    AppendMenuW(g_menu, MF_POPUP, (UINT_PTR)h, Tr(Str::M_HELP));
    SetMenu(g_main, g_menu);
    DrawMenuBar(g_main);
}

struct TbDef { int icon, cmd, str; };
static const TbDef kTb[] = {
    {IDI_NEW, ID_NEW, Str::T_NEW}, {IDI_OPEN, ID_OPEN, Str::T_OPEN}, {IDI_SAVE, ID_SAVE, Str::T_SAVE}, {0, 0, 0},
    {IDI_ADD, ID_ADD, Str::T_ADD}, {IDI_NEWDIR, ID_NEWFOLDER, Str::T_NEWDIR}, {IDI_DELETE, ID_DELETE, Str::T_DELETE},
    {IDI_EXTRACT, ID_EXTRACT, Str::T_EXTRACT}, {0, 0, 0},
    {IDI_BOOT, ID_BOOTMENU, Str::T_BOOT}, {IDI_MOUNT, ID_MOUNT, Str::T_MOUNT}, {IDI_BURN, ID_BURN, Str::T_BURN}, {0, 0, 0},
    {IDI_HASH, ID_CHECKSUM, Str::T_HASH}, {IDI_PROPS, ID_PROPS, Str::T_PROPS},
};

static void BuildToolbarImages() {
    int px = g_dpi <= 110 ? 32 : (g_dpi <= 160 ? 48 : 64);
    HIMAGELIST il = ImageList_Create(px, px, ILC_COLOR32 | ILC_MASK, 16, 4);
    for (const TbDef& d : kTb) {
        if (!d.icon) continue;
        HICON ic = (HICON)LoadImageW(g_inst, MAKEINTRESOURCEW(d.icon), IMAGE_ICON, px, px, LR_DEFAULTCOLOR);
        ImageList_AddIcon(il, ic);
        DestroyIcon(ic);
    }
    SendMessageW(g_tool, TB_SETIMAGELIST, 0, (LPARAM)il);
    if (g_tbIL) ImageList_Destroy(g_tbIL);
    g_tbIL = il;
}

static void CreateToolbar() {
    g_tool = CreateWindowExW(0, TOOLBARCLASSNAMEW, nullptr,
                             WS_CHILD | WS_VISIBLE | TBSTYLE_FLAT | TBSTYLE_TOOLTIPS | CCS_NODIVIDER | CCS_NORESIZE | CCS_NOPARENTALIGN,
                             0, 0, 0, 0, g_main, nullptr, g_inst, nullptr);
    SendMessageW(g_tool, TB_BUTTONSTRUCTSIZE, sizeof(TBBUTTON), 0);
    SendMessageW(g_tool, TB_SETEXTENDEDSTYLE, 0, TBSTYLE_EX_MIXEDBUTTONS | TBSTYLE_EX_DOUBLEBUFFER | TBSTYLE_EX_HIDECLIPPEDBUTTONS);
    BuildToolbarImages();
    int img = 0;
    for (const TbDef& d : kTb) {
        TBBUTTON b{};
        if (!d.icon) { b.fsStyle = BTNS_SEP; b.iBitmap = 8; }
        else {
            b.iBitmap = img++; b.idCommand = d.cmd; b.fsState = TBSTATE_ENABLED;
            b.fsStyle = BTNS_BUTTON | BTNS_AUTOSIZE | BTNS_SHOWTEXT;
            b.iString = (INT_PTR)Tr(d.str);
        }
        SendMessageW(g_tool, TB_ADDBUTTONSW, 1, (LPARAM)&b);
    }
}

static void UpdateToolbarTexts() {
    for (const TbDef& d : kTb) {
        if (!d.icon) continue;
        TBBUTTONINFOW bi{};
        bi.cbSize = sizeof bi; bi.dwMask = TBIF_TEXT;
        bi.pszText = (LPWSTR)Tr(d.str);
        SendMessageW(g_tool, TB_SETBUTTONINFOW, d.cmd, (LPARAM)&bi);
    }
    SendMessageW(g_tool, TB_AUTOSIZE, 0, 0);
}

// ======================================================================== layout / language / dpi
static void Layout() {
    if (!g_tool || !g_status) return;
    RECT rc;
    GetClientRect(g_main, &rc);
    int W = rc.right, H = rc.bottom;
    if (W <= 0 || H <= 0) return;
    SendMessageW(g_tool, TB_AUTOSIZE, 0, 0);
    SIZE bs{};
    SendMessageW(g_tool, TB_GETMAXSIZE, 0, (LPARAM)&bs);
    int th = std::max<int>(bs.cy, Px(56)) + Px(4);
    MoveWindow(g_tool, 0, 0, W, th, TRUE);
    int parts[3] = {W * 40 / 100, W * 70 / 100, -1};
    SendMessageW(g_status, SB_SETPARTS, 3, (LPARAM)parts);
    SendMessageW(g_status, WM_SIZE, 0, 0);
    RECT sr;
    GetWindowRect(g_status, &sr);
    int sh = sr.bottom - sr.top;

    int infoH = Px(34), pad = Px(8), ctrlH = Px(24);
    int y = th + (infoH - ctrlH) / 2;
    std::wstring l1 = Tr(Str::L_VOLUME), l2 = Tr(Str::L_MEDIA);
    int x = pad;
    int w1 = TextW(g_lblVol, l1) + Px(8);
    MoveWindow(g_lblVol, x, y, w1, ctrlH, TRUE); x += w1 + Px(4);
    MoveWindow(g_edVol, x, y, Px(160), ctrlH, TRUE); x += Px(160) + Px(16);
    int w2 = TextW(g_lblMedia, l2) + Px(8);
    MoveWindow(g_lblMedia, x, y, w2, ctrlH, TRUE); x += w2 + Px(4);
    MoveWindow(g_cbMedia, x, y, Px(170), Px(260), TRUE); x += Px(170) + Px(16);
    MoveWindow(g_cap, x, y, std::max(Px(120), W - x - pad), ctrlH, TRUE);

    int top = th + infoH, bottom = H - sh, hdr = Px(28), gap = Px(5);
    int x1 = std::max(Px(140), (int)(W * g_r1));
    int x2 = std::max(x1 + Px(260), (int)(W * g_r2));
    x2 = std::min(x2, W - Px(220));
    int bodyY = top + hdr, bodyH = std::max(0, bottom - bodyY);
    MoveWindow(g_lblTree, pad / 2, top, x1 - pad / 2, hdr, TRUE);
    MoveWindow(g_tree, 0, bodyY, x1, bodyH, TRUE);
    int mx = x1 + gap;
    MoveWindow(g_lblPath, mx + pad / 2, top, x2 - mx - pad / 2, hdr, TRUE);
    MoveWindow(g_lvImg, mx, bodyY, x2 - mx, bodyH, TRUE);
    int rx = x2 + gap;
    int upW = Px(30);
    MoveWindow(g_btnUp, rx, top + Px(2), upW, hdr - Px(4), TRUE);
    MoveWindow(g_edLoc, rx + upW + Px(4), top + Px(2), W - rx - upW - Px(4), hdr - Px(4), TRUE);
    MoveWindow(g_lvLoc, rx, bodyY, W - rx, bodyH, TRUE);
}

static BOOL CALLBACK FontEnum(HWND h, LPARAM l) { SendMessageW(h, WM_SETFONT, (WPARAM)l, TRUE); return TRUE; }

static void MakeFonts() {
    NONCLIENTMETRICSW ncm{};
    ncm.cbSize = sizeof ncm;
    SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof ncm, &ncm, 0, g_dpi);
    HFONT old1 = g_font, old2 = g_fontBold;
    g_font = CreateFontIndirectW(&ncm.lfMessageFont);
    LOGFONTW lf = ncm.lfMessageFont;
    lf.lfWeight = FW_SEMIBOLD;
    g_fontBold = CreateFontIndirectW(&lf);
    EnumChildWindows(g_main, FontEnum, (LPARAM)g_font);
    SendMessageW(g_lblTree, WM_SETFONT, (WPARAM)g_fontBold, TRUE);
    SendMessageW(g_lblPath, WM_SETFONT, (WPARAM)g_fontBold, TRUE);
    if (old1) DeleteObject(old1);
    if (old2) DeleteObject(old2);
}

static void SetColumns(HWND lv, bool localRoot) {
    (void)localRoot;
    const int ids[4] = {Str::COL_NAME, Str::COL_SIZE, Str::COL_TYPE, Str::COL_DATE};
    for (int i = 0; i < 4; i++) {
        LVCOLUMNW c{};
        c.mask = LVCF_TEXT;
        c.pszText = (LPWSTR)Tr(ids[i]);
        ListView_SetColumn(lv, i, &c);
    }
}

static void ApplyLanguage() {
    SetRtl(g_main, Rtl());
    BuildMenu();
    UpdateToolbarTexts();
    SetWindowTextW(g_lblVol, Tr(Str::L_VOLUME));
    SetWindowTextW(g_lblMedia, Tr(Str::L_MEDIA));
    SetWindowTextW(g_lblTree, Tr(Str::L_IMAGE));
    int sel = (int)SendMessageW(g_cbMedia, CB_GETCURSEL, 0, 0);
    if (sel < 0) sel = 2;
    SendMessageW(g_cbMedia, CB_RESETCONTENT, 0, 0);
    SendMessageW(g_cbMedia, CB_ADDSTRING, 0, (LPARAM)Tr(Str::L_MEDIA_NONE));
    for (int i = 1; i < 6; i++) SendMessageW(g_cbMedia, CB_ADDSTRING, 0, (LPARAM)kMediaName[i]);
    SendMessageW(g_cbMedia, CB_SETCURSEL, sel, 0);
    SetColumns(g_lvImg, false);
    SetColumns(g_lvLoc, true);
    SetWindowTextW(g_btnUp, Rtl() ? L"\u2191" : L"\u2191");
    ListLocal();
    UpdatePathHeader();
    UpdateStatus();
    UpdateTitle();
    Layout();
    InvalidateRect(g_lvImg, nullptr, TRUE);
    InvalidateRect(g_lvLoc, nullptr, TRUE);
}

static void ApplyDpi(UINT dpi) {
    g_dpi = dpi;
    MakeFonts();
    BuildToolbarImages();
    const int w[4] = {260, 90, 110, 140};
    for (int i = 0; i < 4; i++) {
        ListView_SetColumnWidth(g_lvImg, i, Px(w[i]));
        ListView_SetColumnWidth(g_lvLoc, i, Px(i == 0 ? 220 : w[i]));
    }
    Layout();
}

// ======================================================================== window creation
static HWND MakeCtl(const wchar_t* cls, const wchar_t* txt, DWORD style, DWORD ex, int id) {
    return CreateWindowExW(ex, cls, txt, WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, g_main, (HMENU)(INT_PTR)id, g_inst, nullptr);
}

static HWND MakeList(bool editable) {
    DWORD st = LVS_REPORT | LVS_OWNERDATA | LVS_SHAREIMAGELISTS | LVS_SHOWSELALWAYS | WS_TABSTOP | (editable ? LVS_EDITLABELS : 0);
    HWND lv = MakeCtl(WC_LISTVIEWW, L"", st, WS_EX_CLIENTEDGE, 0);
    ListView_SetExtendedListViewStyle(lv, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_HEADERDRAGDROP | LVS_EX_LABELTIP);
    SetWindowTheme(lv, L"Explorer", nullptr);
    ListView_SetImageList(lv, g_sysIL, LVSIL_SMALL);
    const int ids[4] = {Str::COL_NAME, Str::COL_SIZE, Str::COL_TYPE, Str::COL_DATE};
    const int w[4] = {260, 90, 110, 140};
    for (int i = 0; i < 4; i++) {
        LVCOLUMNW c{};
        c.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT;
        c.fmt = i == 1 ? LVCFMT_RIGHT : LVCFMT_LEFT;
        c.cx = Px(w[i]);
        c.pszText = (LPWSTR)Tr(ids[i]);
        ListView_InsertColumn(lv, i, &c);
    }
    return lv;
}

static void CreateControls() {
    INITCOMMONCONTROLSEX ic{sizeof ic, ICC_WIN95_CLASSES | ICC_BAR_CLASSES | ICC_LISTVIEW_CLASSES | ICC_TREEVIEW_CLASSES | ICC_PROGRESS_CLASS | ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&ic);
    InitSysIcons();
    CreateToolbar();
    g_status = CreateWindowExW(0, STATUSCLASSNAMEW, nullptr, WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP, 0, 0, 0, 0, g_main, nullptr, g_inst, nullptr);
    g_lblVol = MakeCtl(L"STATIC", L"", SS_LEFTNOWORDWRAP | SS_CENTERIMAGE, 0, 0);
    g_edVol = MakeCtl(L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE, IDC_VOL);
    SendMessageW(g_edVol, EM_LIMITTEXT, 16, 0);
    g_lblMedia = MakeCtl(L"STATIC", L"", SS_LEFTNOWORDWRAP | SS_CENTERIMAGE, 0, 0);
    g_cbMedia = MakeCtl(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, 0, IDC_MEDIA);
    g_cap = MakeCtl(L"TvxCapacity", L"", 0, 0, 0);
    g_lblTree = MakeCtl(L"STATIC", L"", SS_LEFTNOWORDWRAP | SS_CENTERIMAGE | SS_ENDELLIPSIS, 0, 0);
    g_tree = MakeCtl(WC_TREEVIEWW, L"", TVS_HASBUTTONS | TVS_HASLINES | TVS_LINESATROOT | TVS_SHOWSELALWAYS | WS_TABSTOP, WS_EX_CLIENTEDGE, 0);
    SetWindowTheme(g_tree, L"Explorer", nullptr);
    TreeView_SetImageList(g_tree, g_sysIL, TVSIL_NORMAL);
    g_lblPath = MakeCtl(L"STATIC", L"", SS_LEFTNOWORDWRAP | SS_CENTERIMAGE | SS_PATHELLIPSIS, 0, 0);
    g_lvImg = MakeList(true);
    g_btnUp = MakeCtl(L"BUTTON", L"\u2191", BS_PUSHBUTTON | WS_TABSTOP, 0, IDC_UP);
    g_edLoc = MakeCtl(L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE, IDC_LOC);
    SetWindowSubclass(g_edLoc, LocEditProc, 1, 0);
    g_lvLoc = MakeList(false);
    MakeFonts();
}

// ======================================================================== message handling
static void ContextMenuImage() {
    HMENU m = CreatePopupMenu();
    auto sel = SelNodes();
    if (!sel.empty()) {
        AppendMenuW(m, MF_STRING, ID_EXTRACT, Tr(Str::I_EXTRACT));
        AppendMenuW(m, MF_STRING, ID_RENAME, Tr(Str::I_RENAME));
        AppendMenuW(m, MF_STRING, ID_DELETE, Tr(Str::I_DELETE));
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    }
    AppendMenuW(m, MF_STRING, ID_NEWFOLDER, Tr(Str::I_NEWFOLDER));
    AppendMenuW(m, MF_STRING, ID_ADDFILES, Tr(Str::I_ADDFILES));
    AppendMenuW(m, MF_STRING, ID_ADDFOLDER, Tr(Str::I_ADDFOLDER));
    if (sel.size() == 1 && !sel[0]->isDir) {
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(m, MF_STRING, ID_SETBIOS, Tr(Str::I_SETBIOS));
        AppendMenuW(m, MF_STRING, ID_SETEFI, Tr(Str::I_SETEFI));
    }
    POINT pt;
    GetCursorPos(&pt);
    TrackPopupMenu(m, TPM_RIGHTBUTTON | (Rtl() ? TPM_LAYOUTRTL : 0), pt.x, pt.y, 0, g_main, nullptr);
    DestroyMenu(m);
}

static void ContextMenuLocal() {
    if (LocalSelPaths().empty()) return;
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, ID_ADDSEL, Tr(Str::I_ADDSEL));
    AppendMenuW(m, MF_STRING, ID_OPENITEM, Tr(Str::I_OPENITEM));
    POINT pt;
    GetCursorPos(&pt);
    TrackPopupMenu(m, TPM_RIGHTBUTTON | (Rtl() ? TPM_LAYOUTRTL : 0), pt.x, pt.y, 0, g_main, nullptr);
    DestroyMenu(m);
}

static void ActivateLocal(int i) {
    if (i < 0 || i >= (int)g_rowsLoc.size()) return;
    Row r = g_rowsLoc[i];
    std::wstring full = r.drive ? r.name : JoinPath(g_localPath, r.name);
    if (r.dir) { NavLocal(full); return; }
    std::wstring ext = ExtOf(r.name);
    for (auto& c : ext) c = (wchar_t)towlower(c);
    if (ext == L".iso" || ext == L".img") OpenImageFile(full);
    else AddPaths({full});
}

static void ActivateImage(int i) {
    if (i < 0 || i >= (int)g_rowsImg.size()) return;
    Node* n = g_rowsImg[i].node;
    if (!n) return;
    if (n->isDir) {
        g_cur = n;
        auto it = g_treeItems.find(n);
        if (it != g_treeItems.end()) TreeView_SelectItem(g_tree, it->second);
    } else OpenFromImage(n);
}

static LRESULT OnNotify(NMHDR* nh) {
    if (nh->hwndFrom == g_tree) {
        if (nh->code == TVN_SELCHANGEDW && !g_busyUI) {
            auto* t = (NMTREEVIEWW*)nh;
            g_cur = (Node*)t->itemNew.lParam;
            FillImageRows();
        }
        return 0;
    }
    if (nh->hwndFrom != g_lvImg && nh->hwndFrom != g_lvLoc) return 0;
    bool img = nh->hwndFrom == g_lvImg;
    auto& rows = img ? g_rowsImg : g_rowsLoc;
    switch (nh->code) {
        case LVN_GETDISPINFOW: {
            auto* d = (NMLVDISPINFOW*)nh;
            if (d->item.iItem < 0 || d->item.iItem >= (int)rows.size()) return 0;
            const Row& r = rows[d->item.iItem];
            if (d->item.mask & LVIF_TEXT) {
                std::wstring s;
                switch (d->item.iSubItem) {
                    case 0: s = r.disp.empty() ? r.name : r.disp; break;
                    case 1: s = (r.dir || r.drive) ? L"" : FmtBytes(r.size); break;
                    case 2: {
                        if (r.drive) break;
                        if (r.dir) { s = Tr(Str::TYPE_FOLDER); break; }
                        std::wstring e = ExtOf(r.name);
                        if (!e.empty()) { e.erase(0, 1); for (auto& c : e) c = (wchar_t)towupper(c); s = e + L" "; }
                        s += Tr(Str::TYPE_FILE);
                        break;
                    }
                    case 3: s = FmtDate(r.ft); break;
                }
                lstrcpynW(d->item.pszText, s.c_str(), d->item.cchTextMax);
            }
            if (d->item.mask & LVIF_IMAGE) d->item.iImage = r.icon;
            return 0;
        }
        case LVN_COLUMNCLICK: {
            auto* c = (NMLISTVIEW*)nh;
            int idx = img ? 0 : 1;
            if (g_sortCol[idx] == c->iSubItem) g_sortAsc[idx] = !g_sortAsc[idx];
            else { g_sortCol[idx] = c->iSubItem; g_sortAsc[idx] = true; }
            SetListRows(nh->hwndFrom, idx);
            return 0;
        }
        case NM_DBLCLK: {
            auto* a = (NMITEMACTIVATE*)nh;
            if (img) ActivateImage(a->iItem); else ActivateLocal(a->iItem);
            return 0;
        }
        case NM_RCLICK:
            if (img) ContextMenuImage(); else ContextMenuLocal();
            return 0;
        case LVN_KEYDOWN: {
            auto* k = (NMLVKEYDOWN*)nh;
            if (img) {
                if (k->wVKey == VK_DELETE) DoDelete();
                else if (k->wVKey == VK_F2) DoRename();
                else if (k->wVKey == VK_RETURN) { auto s = SelRows(g_lvImg); if (!s.empty()) ActivateImage(s[0]); }
                else if (k->wVKey == VK_BACK && g_cur && g_cur->parent) {
                    g_cur = g_cur->parent;
                    TreeView_SelectItem(g_tree, g_treeItems[g_cur]);
                }
            } else {
                if (k->wVKey == VK_RETURN) { auto s = SelRows(g_lvLoc); if (!s.empty()) ActivateLocal(s[0]); }
                else if (k->wVKey == VK_BACK) LocalUp();
            }
            return 0;
        }
        case LVN_BEGINLABELEDIT: return FALSE;
        case LVN_ENDLABELEDIT: {
            auto* d = (NMLVDISPINFOW*)nh;
            if (img && d->item.pszText && d->item.iItem >= 0 && d->item.iItem < (int)g_rowsImg.size()) {
                Node* n = g_rowsImg[d->item.iItem].node;
                std::wstring err;
                std::wstring nn = d->item.pszText;
                if (n && g_img.rename(n, nn, err)) RefreshAll();
                else Msg(Tr(Str::G_BADNAME), MB_ICONWARNING);
            }
            return FALSE;
        }
    }
    return 0;
}

static void OnCommand(int id, int code) {
    if (id == IDC_VOL && code == EN_CHANGE && !g_busyUI) {
        wchar_t b[64];
        GetWindowTextW(g_edVol, b, 64);
        g_img.vol.label = b;
        g_img.dirty = true;
        TVITEMW ti{};
        ti.mask = TVIF_TEXT; ti.hItem = g_treeItems[g_img.root()];
        std::wstring lab = g_img.vol.label.empty() ? L"ISO" : g_img.vol.label;
        ti.pszText = (LPWSTR)lab.c_str();
        TreeView_SetItem(g_tree, &ti);
        MarkChanged();
        return;
    }
    if (id == IDC_MEDIA && code == CBN_SELCHANGE) { UpdateStatus(); return; }
    if (id == IDC_UP && code == BN_CLICKED) { LocalUp(); return; }
    if (id >= ID_LANG_BASE && id < ID_LANG_BASE + 5) { g_lang = id - ID_LANG_BASE; SaveLang(); ApplyLanguage(); return; }
    switch (id) {
        case ID_NEW: DoNew(); break;
        case ID_OPEN: DoOpen(); break;
        case ID_SAVE: DoSave(false); break;
        case ID_SAVEAS: DoSave(true); break;
        case ID_PROPS: DoProps(); break;
        case ID_EXIT: SendMessageW(g_main, WM_CLOSE, 0, 0); break;
        case ID_ADD: { auto p = LocalSelPaths(); if (!p.empty()) AddPaths(p); else AddPaths(PickPaths(false, true, false)); break; }
        case ID_ADDSEL: AddPaths(LocalSelPaths()); break;
        case ID_ADDFILES: AddPaths(PickPaths(false, true, false)); break;
        case ID_ADDFOLDER: AddPaths(PickPaths(true, true, false)); break;
        case ID_OPENITEM: { auto p = LocalSelPaths(); if (!p.empty()) ShellExecuteW(g_main, L"open", p[0].c_str(), nullptr, nullptr, SW_SHOWNORMAL); break; }
        case ID_NEWFOLDER: DoNewFolder(); break;
        case ID_DELETE: DoDelete(); break;
        case ID_RENAME: DoRename(); break;
        case ID_EXTRACT: DoExtract(false); break;
        case ID_EXTRACTALL: DoExtract(true); break;
        case ID_SETBIOS: DoSetBoot(false); break;
        case ID_SETEFI: DoSetBoot(true); break;
        case ID_LOADBIOS: DoLoadBoot(false); break;
        case ID_LOADEFI: DoLoadBoot(true); break;
        case ID_CLEARBOOT: DoClearBoot(); break;
        case ID_BOOTMENU: {
            RECT r{};
            SendMessageW(g_tool, TB_GETRECT, ID_BOOTMENU, (LPARAM)&r);
            POINT pt{r.left, r.bottom};
            ClientToScreen(g_tool, &pt);
            HMENU m = MakeBootMenu();
            TrackPopupMenu(m, TPM_RIGHTBUTTON | (Rtl() ? (TPM_LAYOUTRTL | TPM_RIGHTALIGN) : 0), pt.x, pt.y, 0, g_main, nullptr);
            DestroyMenu(m);
            break;
        }
        case ID_CHECKSUM: DoChecksum(); break;
        case ID_MOUNT: DoMount(true); break;
        case ID_UNMOUNT: DoMount(false); break;
        case ID_BURN: DoBurn(); break;
        case ID_ABOUT: Msg(Tr(Str::G_ABOUT)); break;
    }
}

static int SplitHit(int x) {
    RECT rc;
    GetClientRect(g_main, &rc);
    int W = rc.right, gap = Px(5);
    int x1 = std::max(Px(140), (int)(W * g_r1));
    int x2 = std::min(std::max(x1 + Px(260), (int)(W * g_r2)), W - Px(220));
    if (x >= x1 - 1 && x <= x1 + gap + 1) return 1;
    if (x >= x2 - 1 && x <= x2 + gap + 1) return 2;
    return 0;
}

static int CursorClientX() {
    POINT p;
    GetCursorPos(&p);
    ScreenToClient(g_main, &p);
    return p.x;
}

static LRESULT CALLBACK MainProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
        case WM_CREATE:
            g_main = h;
            g_dpi = GetDpiForWindow(h);
            CreateControls();
            DragAcceptFiles(h, TRUE);
            return 0;
        case WM_SIZE: Layout(); return 0;
        case WM_GETMINMAXINFO: {
            auto* mm = (MINMAXINFO*)l;
            mm->ptMinTrackSize.x = Px(860);
            mm->ptMinTrackSize.y = Px(520);
            return 0;
        }
        case WM_DPICHANGED: {
            RECT* r = (RECT*)l;
            SetWindowPos(h, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
            ApplyDpi(HIWORD(w));
            return 0;
        }
        case WM_COMMAND: OnCommand(LOWORD(w), HIWORD(w)); return 0;
        case WM_NOTIFY: return OnNotify((NMHDR*)l);
        case WM_DROPFILES: {
            HDROP d = (HDROP)w;
            UINT n = DragQueryFileW(d, 0xFFFFFFFF, nullptr, 0);
            std::vector<std::wstring> v;
            for (UINT i = 0; i < n; i++) {
                UINT len = DragQueryFileW(d, i, nullptr, 0);
                std::wstring s(len + 1, L'\0');
                DragQueryFileW(d, i, s.data(), len + 1);
                s.resize(len);
                v.push_back(s);
            }
            DragFinish(d);
            AddPaths(v);
            return 0;
        }
        case WM_SETCURSOR:
            if (LOWORD(l) == HTCLIENT && (HWND)w == h && SplitHit(CursorClientX())) { SetCursor(LoadCursor(nullptr, IDC_SIZEWE)); return TRUE; }
            break;
        case WM_LBUTTONDOWN: {
            int hit = SplitHit(CursorClientX());
            if (hit) { g_drag = hit; SetCapture(h); }
            return 0;
        }
        case WM_MOUSEMOVE:
            if (g_drag) {
                RECT rc;
                GetClientRect(h, &rc);
                double r = (double)CursorClientX() / std::max<LONG>(1, rc.right);
                if (g_drag == 1) g_r1 = std::min(0.5, std::max(0.08, r));
                else g_r2 = std::min(0.9, std::max(0.3, r - 0.0));
                Layout();
            }
            return 0;
        case WM_LBUTTONUP:
            if (g_drag) { g_drag = 0; ReleaseCapture(); }
            return 0;
        case WM_CLOSE:
            if (ConfirmDiscard()) DestroyWindow(h);
            return 0;
        case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int show) {
    g_inst = inst;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    LoadLang();

    WNDCLASSEXW cap{};
    cap.cbSize = sizeof cap; cap.lpfnWndProc = CapProc; cap.hInstance = inst; cap.lpszClassName = L"TvxCapacity";
    cap.hCursor = LoadCursor(nullptr, IDC_ARROW);
    RegisterClassExW(&cap);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = MainProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = L"TavrynexoISOMain";
    wc.hIcon = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR);
    wc.hIconSm = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR);
    RegisterClassExW(&wc);

    HWND h = CreateWindowExW(WS_EX_ACCEPTFILES, wc.lpszClassName, kAppName, WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                             CW_USEDEFAULT, CW_USEDEFAULT, 1240, 760, nullptr, nullptr, inst, nullptr);
    if (!h) return 1;
    {
        RECT r;
        GetWindowRect(h, &r);
        SetWindowPos(h, nullptr, r.left, r.top, Px(1240), Px(760), SWP_NOZORDER | SWP_NOMOVE);
    }

    wchar_t docs[MAX_PATH] = L"";
    PWSTR dp = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &dp))) { lstrcpynW(docs, dp, MAX_PATH); CoTaskMemFree(dp); }
    g_localPath = docs;

    ACCEL acc[] = {{FCONTROL | FVIRTKEY, 'N', ID_NEW}, {FCONTROL | FVIRTKEY, 'O', ID_OPEN}, {FCONTROL | FVIRTKEY, 'S', ID_SAVE}};
    g_accel = CreateAcceleratorTableW(acc, 3);

    SendMessageW(g_cbMedia, CB_ADDSTRING, 0, (LPARAM)L"");
    SendMessageW(g_cbMedia, CB_SETCURSEL, 2, 0);
    RefreshAll();
    ApplyLanguage();
    ShowWindow(h, show);
    UpdateWindow(h);

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv && argc > 1) OpenImageFile(argv[1]);
    if (argv) LocalFree(argv);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (!TranslateAcceleratorW(g_main, g_accel, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    CoUninitialize();
    return (int)msg.wParam;
}
