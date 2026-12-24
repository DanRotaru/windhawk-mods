// Windhawk Mod Manager - a small Win32 front end for Windhawk mods.
//
// It works on the same data the Windhawk UI uses:
//   * installed mods: HKLM\SOFTWARE\Windhawk\Engine\Mods\<id> (+ the saved
//     source in <AppData>\ModsSource\<id>.wh.cpp for name/description);
//   * enable/disable: the mod key's "Disabled" value - the engine watches the
//     key and loads/unloads the mod by itself;
//   * updates/search: https://mods.windhawk.net/catalog.json;
//   * install/update: the precompiled DLLs that Windhawk itself downloads
//     (mods.windhawk.net/mods/<id>/<version>_<32|64|arm64>.dll), the source,
//     default values for settings the mod doesn't have yet, and finally
//     LibraryFileName, which is what makes the engine reload the mod.
//
// Needs administrator rights (HKLM + ProgramData); the manifest asks for them.

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <uxtheme.h>
#include <tlhelp32.h>
#include <winhttp.h>
#include <objbase.h>
#include <richedit.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <ctime>
#include <cwctype>
#include <functional>
#include <map>
#include <random>
#include <regex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "uxtheme.lib")

using std::string;
using std::wstring;

// ===========================================================================
// String helpers
// ===========================================================================

static wstring Widen(const string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}

static string Narrow(const wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}

static wstring Lower(wstring s) {
    for (auto& c : s) c = (wchar_t)towlower(c);
    return s;
}

static bool IsWs(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

static string Trim(const string& s) {
    size_t a = 0, b = s.size();
    while (a < b && IsWs(s[a])) a++;
    while (b > a && IsWs(s[b - 1])) b--;
    return s.substr(a, b - a);
}

static bool StartsWith(const string& s, const string& p) {
    return s.size() >= p.size() && s.compare(0, p.size(), p) == 0;
}

static string JoinA(const std::vector<string>& v, const char* sep) {
    string r;
    for (size_t i = 0; i < v.size(); i++) {
        if (i) r += sep;
        r += v[i];
    }
    return r;
}

static wstring ErrorText(DWORD err) {
    wchar_t* buf = nullptr;
    DWORD flags = FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS;
    HMODULE winhttp = GetModuleHandleW(L"winhttp.dll");
    if (err >= 12000 && err < 13000 && winhttp) flags |= FORMAT_MESSAGE_FROM_HMODULE;
    FormatMessageW(flags, winhttp, err, 0, (LPWSTR)&buf, 0, nullptr);
    wstring r = buf ? buf : L"error " + std::to_wstring(err);
    if (buf) LocalFree(buf);
    while (!r.empty() && (r.back() == L'\n' || r.back() == L'\r' || r.back() == L' ' || r.back() == L'.')) r.pop_back();
    return r;
}

// Dotted versions, numerically where both parts are numbers ("1.10" > "1.9").
static int CompareVersions(const string& a, const string& b) {
    size_t i = 0, j = 0;
    while (i < a.size() || j < b.size()) {
        string pa, pb;
        while (i < a.size() && a[i] != '.') pa += a[i++];
        while (j < b.size() && b[j] != '.') pb += b[j++];
        if (pa.empty()) pa = "0";  // "1.0" == "1.0.0"
        if (pb.empty()) pb = "0";
        if (i < a.size()) i++;
        if (j < b.size()) j++;
        bool na = !pa.empty() && pa.size() < 18 && pa.find_first_not_of("0123456789") == string::npos;
        bool nb = !pb.empty() && pb.size() < 18 && pb.find_first_not_of("0123456789") == string::npos;
        if (na && nb) {
            unsigned long long x = std::stoull(pa), y = std::stoull(pb);
            if (x != y) return x < y ? -1 : 1;
        } else if (pa != pb) {
            return pa < pb ? -1 : 1;
        }
    }
    return 0;
}

// ===========================================================================
// Minimal JSON parser (catalog.json, versions.json)
// ===========================================================================

struct JVal {
    enum Type { Null, Bool, Num, Str, Arr, Obj } type = Null;
    bool b = false;
    double num = 0;
    string str;
    std::vector<JVal> arr;
    std::vector<std::pair<string, JVal>> obj;

    const JVal* Get(const char* key) const {
        if (type != Obj) return nullptr;
        for (auto& kv : obj)
            if (kv.first == key) return &kv.second;
        return nullptr;
    }
    string GetStr(const char* key) const {
        auto v = Get(key);
        return v && v->type == Str ? v->str : string();
    }
    double GetNum(const char* key) const {
        auto v = Get(key);
        return v && v->type == Num ? v->num : 0;
    }
};

class JsonParser {
   public:
    explicit JsonParser(const string& s) : s_(s) {}
    bool Parse(JVal& out) {
        try {
            Ws();
            out = Value(0);
            return true;
        } catch (int) {
            return false;
        }
    }

    static void AppendUtf8(string& out, uint32_t cp) {
        if (cp < 0x80) {
            out += (char)cp;
        } else if (cp < 0x800) {
            out += (char)(0xC0 | (cp >> 6));
            out += (char)(0x80 | (cp & 0x3F));
        } else if (cp < 0x10000) {
            out += (char)(0xE0 | (cp >> 12));
            out += (char)(0x80 | ((cp >> 6) & 0x3F));
            out += (char)(0x80 | (cp & 0x3F));
        } else {
            out += (char)(0xF0 | (cp >> 18));
            out += (char)(0x80 | ((cp >> 12) & 0x3F));
            out += (char)(0x80 | ((cp >> 6) & 0x3F));
            out += (char)(0x80 | (cp & 0x3F));
        }
    }

   private:
    const string& s_;
    size_t p_ = 0;

    [[noreturn]] void Fail() { throw 1; }
    void Ws() {
        while (p_ < s_.size() && IsWs(s_[p_])) p_++;
    }
    char Peek() const { return p_ < s_.size() ? s_[p_] : '\0'; }
    void Expect(char c) {
        if (Peek() != c) Fail();
        p_++;
    }
    JVal Value(int depth) {
        if (depth > 200) Fail();
        JVal v;
        char c = Peek();
        if (c == '{') {
            v.type = JVal::Obj;
            p_++;
            Ws();
            if (Peek() == '}') { p_++; return v; }
            for (;;) {
                Ws();
                string k = String();
                Ws();
                Expect(':');
                Ws();
                JVal child = Value(depth + 1);
                v.obj.emplace_back(std::move(k), std::move(child));
                Ws();
                if (Peek() == ',') { p_++; continue; }
                Expect('}');
                break;
            }
        } else if (c == '[') {
            v.type = JVal::Arr;
            p_++;
            Ws();
            if (Peek() == ']') { p_++; return v; }
            for (;;) {
                Ws();
                v.arr.push_back(Value(depth + 1));
                Ws();
                if (Peek() == ',') { p_++; continue; }
                Expect(']');
                break;
            }
        } else if (c == '"') {
            v.type = JVal::Str;
            v.str = String();
        } else if (s_.compare(p_, 4, "true") == 0) {
            v.type = JVal::Bool;
            v.b = true;
            p_ += 4;
        } else if (s_.compare(p_, 5, "false") == 0) {
            v.type = JVal::Bool;
            p_ += 5;
        } else if (s_.compare(p_, 4, "null") == 0) {
            p_ += 4;
        } else {
            size_t start = p_;
            while (p_ < s_.size() && strchr("+-0123456789.eE", s_[p_])) p_++;
            if (start == p_) Fail();
            v.type = JVal::Num;
            v.num = strtod(s_.substr(start, p_ - start).c_str(), nullptr);
        }
        return v;
    }
    uint32_t Hex4() {
        if (p_ + 4 > s_.size()) Fail();
        uint32_t v = (uint32_t)strtoul(s_.substr(p_, 4).c_str(), nullptr, 16);
        p_ += 4;
        return v;
    }
    string String() {
        Expect('"');
        string out;
        while (p_ < s_.size() && s_[p_] != '"') {
            char c = s_[p_++];
            if (c != '\\') {
                out += c;
                continue;
            }
            if (p_ >= s_.size()) Fail();
            char e = s_[p_++];
            switch (e) {
                case 'n': out += '\n'; break;
                case 't': out += '\t'; break;
                case 'r': out += '\r'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'u': {
                    uint32_t cp = Hex4();
                    if (cp >= 0xD800 && cp < 0xDC00 && s_.compare(p_, 2, "\\u") == 0) {
                        p_ += 2;
                        uint32_t lo = Hex4();
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    }
                    AppendUtf8(out, cp);
                    break;
                }
                default: out += e;
            }
        }
        Expect('"');
        return out;
    }
};

// ===========================================================================
// HTTP (WinHTTP)
// ===========================================================================

static bool HttpGet(const wstring& url, string& body, wstring& error) {
    body.clear();
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t host[256], path[2048];
    uc.lpszHostName = host;
    uc.dwHostNameLength = _countof(host);
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = _countof(path);
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &uc)) {
        error = L"Bad URL: " + url;
        return false;
    }
    HINTERNET ses = WinHttpOpen(L"WindhawkModManager/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!ses) {
        error = ErrorText(GetLastError());
        return false;
    }
    DWORD decompress = WINHTTP_DECOMPRESSION_FLAG_ALL;
    WinHttpSetOption(ses, WINHTTP_OPTION_DECOMPRESSION, &decompress, sizeof(decompress));
    WinHttpSetTimeouts(ses, 15000, 15000, 30000, 60000);

    bool ok = false;
    DWORD status = 0;
    HINTERNET con = WinHttpConnect(ses, host, uc.nPort, 0);
    HINTERNET req = con ? WinHttpOpenRequest(con, L"GET", path, nullptr, WINHTTP_NO_REFERER,
                                             WINHTTP_DEFAULT_ACCEPT_TYPES,
                                             uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0)
                        : nullptr;
    if (req && WinHttpSendRequest(req, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(req, nullptr)) {
        DWORD len = sizeof(status);
        WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &status, &len, WINHTTP_NO_HEADER_INDEX);
        for (;;) {
            DWORD avail = 0;
            if (!WinHttpQueryDataAvailable(req, &avail)) break;
            if (avail == 0) {
                ok = true;
                break;
            }
            size_t old = body.size();
            body.resize(old + avail);
            DWORD read = 0;
            if (!WinHttpReadData(req, body.data() + old, avail, &read)) break;
            body.resize(old + read);
        }
    }
    if (!ok)
        error = ErrorText(GetLastError()) + L" (" + url + L")";
    else if (status != 200) {
        ok = false;
        error = L"HTTP " + std::to_wstring(status) + L" (" + url + L")";
    }
    if (req) WinHttpCloseHandle(req);
    if (con) WinHttpCloseHandle(con);
    WinHttpCloseHandle(ses);
    return ok;
}

// ===========================================================================
// Files / registry helpers
// ===========================================================================

static bool FileExists(const wstring& p) {
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

static bool DirExists(const wstring& p) {
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

static wstring ParentDir(const wstring& p) {
    size_t i = p.find_last_of(L"\\/");
    return i == wstring::npos ? wstring() : p.substr(0, i);
}

static bool ReadFileBytes(const wstring& path, string& out) {
    out.clear();
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size{};
    bool ok = GetFileSizeEx(h, &size) && size.QuadPart < (1 << 30);
    if (ok) {
        out.resize((size_t)size.QuadPart);
        DWORD read = 0;
        ok = out.empty() || (ReadFile(h, out.data(), (DWORD)out.size(), &read, nullptr) && read == out.size());
    }
    CloseHandle(h);
    return ok;
}

static bool WriteFileBytes(const wstring& path, const string& data) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    bool ok = data.empty() || (WriteFile(h, data.data(), (DWORD)data.size(), &written, nullptr) && written == data.size());
    CloseHandle(h);
    if (!ok) DeleteFileW(path.c_str());
    return ok;
}

static wstring RegReadStr(HKEY key, const wchar_t* name) {
    DWORD type = 0, size = 0;
    if (RegQueryValueExW(key, name, nullptr, &type, nullptr, &size) != ERROR_SUCCESS ||
        (type != REG_SZ && type != REG_EXPAND_SZ))
        return {};
    wstring s(size / sizeof(wchar_t) + 1, L'\0');
    if (RegQueryValueExW(key, name, nullptr, nullptr, (BYTE*)s.data(), &size) != ERROR_SUCCESS) return {};
    s.resize(wcsnlen(s.c_str(), s.size()));
    return s;
}

static DWORD RegReadDword(HKEY key, const wchar_t* name, DWORD def) {
    DWORD v = 0, size = sizeof(v), type = 0;
    if (RegQueryValueExW(key, name, nullptr, &type, (BYTE*)&v, &size) != ERROR_SUCCESS || type != REG_DWORD)
        return def;
    return v;
}

static LSTATUS RegWriteStr(HKEY key, const wchar_t* name, const wstring& v) {
    return RegSetValueExW(key, name, 0, REG_SZ, (const BYTE*)v.c_str(), (DWORD)((v.size() + 1) * sizeof(wchar_t)));
}

static LSTATUS RegWriteDword(HKEY key, const wchar_t* name, DWORD v) {
    return RegSetValueExW(key, name, 0, REG_DWORD, (const BYTE*)&v, sizeof(v));
}

// ===========================================================================
// Windhawk installation
// ===========================================================================

struct WindhawkConfig {
    wstring root;           // install folder (empty if not found; defaults are used then)
    wstring appData;        // e.g. C:\ProgramData\Windhawk
    HKEY regRoot = HKEY_LOCAL_MACHINE;
    wstring modsKey;        // e.g. SOFTWARE\Windhawk\Engine\Mods
    string version;         // installed Windhawk version, e.g. "1.7.3" (may be empty)
    bool portable = false;
    bool arm64 = false;     // ARM64 machine: arm64 DLLs are installed too
};

static WindhawkConfig g_cfg;

static wstring FindRunningWindhawk() {
    wstring result;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return result;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    for (BOOL ok = Process32FirstW(snap, &pe); ok && result.empty(); ok = Process32NextW(snap, &pe)) {
        if (_wcsicmp(pe.szExeFile, L"windhawk.exe") != 0) continue;
        HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
        if (!proc) continue;
        wchar_t buf[MAX_PATH * 2];
        DWORD n = _countof(buf);
        if (QueryFullProcessImageNameW(proc, 0, buf, &n)) result = ParentDir(buf);
        CloseHandle(proc);
    }
    CloseHandle(snap);
    return result;
}

static wstring FindUninstallEntry() {
    const HKEY roots[] = {HKEY_LOCAL_MACHINE, HKEY_CURRENT_USER};
    const REGSAM views[] = {KEY_WOW64_64KEY, KEY_WOW64_32KEY};
    for (HKEY root : roots) {
        for (REGSAM view : views) {
            HKEY key;
            if (RegOpenKeyExW(root, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall", 0,
                              KEY_READ | view, &key) != ERROR_SUCCESS)
                continue;
            wchar_t name[256];
            for (DWORD i = 0;; i++) {
                DWORD len = _countof(name);
                if (RegEnumKeyExW(key, i, name, &len, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
                HKEY sub;
                if (RegOpenKeyExW(key, name, 0, KEY_READ | view, &sub) != ERROR_SUCCESS) continue;
                wstring display = RegReadStr(sub, L"DisplayName");
                wstring loc = RegReadStr(sub, L"InstallLocation");
                RegCloseKey(sub);
                if (display.rfind(L"Windhawk", 0) == 0 && !loc.empty() && FileExists(loc + L"\\windhawk.exe")) {
                    RegCloseKey(key);
                    return loc;
                }
            }
            RegCloseKey(key);
        }
    }
    return {};
}

static wstring IniRead(const wstring& ini, const wchar_t* key) {
    wchar_t buf[1024] = {};
    GetPrivateProfileStringW(L"Storage", key, L"", buf, _countof(buf), ini.c_str());
    return buf;
}

static wstring ExpandEnv(const wstring& s) {
    wchar_t buf[4096];
    DWORD n = ExpandEnvironmentStringsW(s.c_str(), buf, _countof(buf));
    return n && n <= _countof(buf) ? wstring(buf) : s;
}

static wstring ResolveRel(const wstring& root, const wstring& p) {
    wstring e = ExpandEnv(p);
    if (e.size() > 1 && (e[1] == L':' || (e[0] == L'\\' && e[1] == L'\\'))) return e;
    return root + L"\\" + e;
}

static bool LoadWindhawkConfig(wstring& error) {
    WindhawkConfig c;
    c.appData = ExpandEnv(L"%ProgramData%\\Windhawk");
    wstring regPath = L"SOFTWARE\\Windhawk";

    c.root = FindRunningWindhawk();
    if (c.root.empty()) {
        wstring pf = ExpandEnv(L"%ProgramFiles%\\Windhawk");
        c.root = FileExists(pf + L"\\windhawk.exe") ? pf : FindUninstallEntry();
    }

    wstring engineDir;
    if (!c.root.empty()) {
        wstring ini = c.root + L"\\windhawk.ini";
        if (FileExists(ini)) {
            c.portable = IniRead(ini, L"Portable") == L"1";
            wstring v = IniRead(ini, L"AppDataPath");
            if (!v.empty()) c.appData = ResolveRel(c.root, v);
            v = IniRead(ini, L"EnginePath");
            if (!v.empty()) engineDir = ResolveRel(c.root, v);
            v = IniRead(ini, L"RegistryKey");
            if (!v.empty()) {
                size_t slash = v.find(L'\\');
                wstring hive = Lower(v.substr(0, slash));
                if (hive == L"hkcu" || hive == L"hkey_current_user") c.regRoot = HKEY_CURRENT_USER;
                if (slash != wstring::npos) regPath = v.substr(slash + 1);
            }
        }
        if (engineDir.empty() || !DirExists(engineDir)) {
            // Engine\<version>: take the newest.
            WIN32_FIND_DATAW fd;
            HANDLE h = FindFirstFileW((c.root + L"\\Engine\\*").c_str(), &fd);
            string best;
            if (h != INVALID_HANDLE_VALUE) {
                do {
                    if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || fd.cFileName[0] == L'.') continue;
                    string name = Narrow(fd.cFileName);
                    if (best.empty() || CompareVersions(name, best) > 0) best = name;
                } while (FindNextFileW(h, &fd));
                FindClose(h);
            }
            if (!best.empty()) engineDir = c.root + L"\\Engine\\" + Widen(best);
        }
        if (!engineDir.empty()) {
            wstring leaf = engineDir.substr(engineDir.find_last_of(L"\\/") + 1);
            if (!leaf.empty() && iswdigit(leaf[0])) c.version = Narrow(leaf);
        }
    }
    c.modsKey = regPath + L"\\Engine\\Mods";

    USHORT procMachine = 0, nativeMachine = 0;
    using IsWow64Process2_t = BOOL(WINAPI*)(HANDLE, USHORT*, USHORT*);
    auto isWow64Process2 =
        (IsWow64Process2_t)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "IsWow64Process2");
    if (isWow64Process2 && isWow64Process2(GetCurrentProcess(), &procMachine, &nativeMachine))
        c.arm64 = nativeMachine == IMAGE_FILE_MACHINE_ARM64;

    if (c.portable) {
        error = L"This Windhawk installation is portable (mod configuration is kept in .ini files). "
                L"Only the installed version of Windhawk is supported.";
        return false;
    }
    HKEY key;
    if (RegOpenKeyExW(c.regRoot, c.modsKey.c_str(), 0, KEY_READ, &key) != ERROR_SUCCESS) {
        error = L"Windhawk doesn't seem to be installed (registry key " + c.modsKey + L" not found).";
        return false;
    }
    RegCloseKey(key);
    g_cfg = c;
    return true;
}

// ===========================================================================
// Mod source metadata (// ==WindhawkMod== block)
// ===========================================================================

struct ModMetadata {
    string id, name, description, author, version, compilerOptions;
    std::vector<string> include, exclude, architecture;
};

static ModMetadata ParseMetadata(const string& src) {
    ModMetadata m;
    size_t start = src.find("==WindhawkMod==");
    size_t end = src.find("==/WindhawkMod==");
    if (start == string::npos || end == string::npos || end < start) return m;
    size_t pos = start;
    while (pos < end) {
        size_t eol = src.find('\n', pos);
        if (eol == string::npos || eol > end) eol = end;
        string line = Trim(src.substr(pos, eol - pos));
        pos = eol + 1;
        if (!StartsWith(line, "//")) continue;
        line = Trim(line.substr(2));
        if (!StartsWith(line, "@")) continue;
        size_t sp = line.find_first_of(" \t");
        string key = line.substr(1, sp == string::npos ? string::npos : sp - 1);
        string value = sp == string::npos ? string() : Trim(line.substr(sp));
        if (key == "id") m.id = value;
        else if (key == "name") m.name = value;  // "@name:xx" (localized) is skipped
        else if (key == "description") m.description = value;
        else if (key == "author") m.author = value;
        else if (key == "version") m.version = value;
        else if (key == "compilerOptions") m.compilerOptions = value;
        else if (key == "include") m.include.push_back(value);
        else if (key == "exclude") m.exclude.push_back(value);
        else if (key == "architecture") m.architecture.push_back(value);
    }
    return m;
}

// ===========================================================================
// Default settings (// ==WindhawkModSettings== YAML block)
//
// Windhawk writes the defaults of settings a mod doesn't have yet on install
// and update; without them a new setting reads as 0 / "". This parses the
// YAML subset used in mods and flattens it like Windhawk stores it:
// section.key, array[i].key, list[i]. "$" keys ($name, $options...) are
// skipped.
// ===========================================================================

struct YNode {
    enum Kind { Scalar, List, Map } kind = Scalar;
    bool isInt = false;
    int ival = 0;
    string sval;
    std::vector<YNode> list;
    std::vector<std::pair<string, YNode>> map;
};

struct YLine {
    int indent;
    string text;
};

class SettingsYaml {
   public:
    // Returns false if there's no settings block or it can't be parsed.
    static bool Defaults(const string& src, std::vector<std::pair<string, YNode>>& out) {
        size_t a = src.find("==WindhawkModSettings==");
        size_t b = src.find("==/WindhawkModSettings==");
        if (a == string::npos || b == string::npos || b < a) return false;
        size_t open = src.find("/*", a);
        size_t close = src.rfind("*/", b);
        if (open == string::npos || close == string::npos || close < open) return false;
        string body = src.substr(open + 2, close - open - 2);

        SettingsYaml y;
        size_t pos = 0;
        while (pos <= body.size()) {
            size_t eol = body.find('\n', pos);
            if (eol == string::npos) eol = body.size();
            string raw = body.substr(pos, eol - pos);
            pos = eol + 1;
            string t = Trim(raw);
            if (t.empty() || t[0] == '#') continue;
            size_t ind = raw.find_first_not_of(" \t");
            string text = raw.substr(ind);
            while (!text.empty() && IsWs(text.back())) text.pop_back();
            y.lines_.push_back({(int)ind, text});
        }
        if (y.lines_.empty()) return false;
        try {
            YNode root = y.Block(y.lines_[0].indent, 0);
            Flatten(root, "", out);
            return true;
        } catch (int) {
            return false;
        }
    }

   private:
    std::vector<YLine> lines_;
    size_t pos_ = 0;

    static bool IsDash(const string& t) { return t == "-" || StartsWith(t, "- "); }

    static YNode ScalarOf(string s) {
        s = Trim(s);
        YNode n;
        if (s.size() >= 2 && s.front() == '"' && s.back() == '"') {
            string inner = s.substr(1, s.size() - 2), r;
            for (size_t i = 0; i < inner.size(); i++) {
                if (inner[i] != '\\' || i + 1 >= inner.size()) {
                    r += inner[i];
                    continue;
                }
                char e = inner[++i];
                size_t hex = e == 'x' ? 2 : e == 'u' ? 4 : e == 'U' ? 8 : 0;
                if (hex) {
                    string h = inner.substr(i + 1, hex);
                    if (h.size() != hex || h.find_first_not_of("0123456789abcdefABCDEF") != string::npos) throw 1;
                    JsonParser::AppendUtf8(r, (uint32_t)strtoul(h.c_str(), nullptr, 16));
                    i += hex;
                } else {
                    r += e == 'n' ? '\n' : e == 't' ? '\t' : e == 'r' ? '\r' : e == '0' ? '\0' : e;
                }
            }
            n.sval = r;
            return n;
        }
        if (s.size() >= 2 && s.front() == '\'' && s.back() == '\'') {
            string inner = s.substr(1, s.size() - 2), r;
            for (size_t i = 0; i < inner.size(); i++) {
                r += inner[i];
                if (inner[i] == '\'' && i + 1 < inner.size() && inner[i + 1] == '\'') i++;
            }
            n.sval = r;
            return n;
        }
        if (s == "true" || s == "false") {
            n.isInt = true;
            n.ival = s == "true";
            return n;
        }
        if (s.size() > 2 && s.size() <= 10 && s[0] == '0' && s[1] == 'x' &&
            s.find_first_not_of("0123456789abcdefABCDEF", 2) == string::npos) {
            n.isInt = true;
            n.ival = (int)strtoul(s.c_str() + 2, nullptr, 16);
            return n;
        }
        size_t digits = s.size() && s[0] == '-' ? 1 : 0;
        if (s.size() > digits && s.size() < 11 && s.find_first_not_of("0123456789", digits) == string::npos) {
            long long v = std::stoll(s);
            if (v >= INT_MIN && v <= INT_MAX) {
                n.isInt = true;
                n.ival = (int)v;
                return n;
            }
        }
        n.sval = s;
        return n;
    }

    static YNode FlowList(const string& s) {
        YNode n;
        n.kind = YNode::List;
        string inner = Trim(s);
        if (!inner.empty() && inner.front() == '[') inner.erase(0, 1);
        if (!inner.empty() && inner.back() == ']') inner.pop_back();
        size_t i = 0;
        while (i < inner.size()) {
            while (i < inner.size() && (IsWs(inner[i]) || inner[i] == ',')) i++;
            if (i >= inner.size()) break;
            size_t start = i;
            if (inner[i] == '"' || inner[i] == '\'') {
                size_t q = inner.find(inner[i], i + 1);
                i = q == string::npos ? inner.size() : q + 1;
            } else {
                while (i < inner.size() && inner[i] != ',') i++;
            }
            string part = Trim(inner.substr(start, i - start));
            if (!part.empty()) n.list.push_back(ScalarOf(part));
        }
        return n;
    }

    // Where "key: value" splits: the first ':' followed by a space or the
    // end of the line. Keys can contain ':' themselves ("$name:de-DE: ...").
    static size_t KeySep(const string& t) {
        for (size_t c = t.find(':'); c != string::npos; c = t.find(':', c + 1))
            if (c + 1 == t.size() || IsWs(t[c + 1])) return c;
        return string::npos;
    }

    // "key: ..." as the rest of a "- " line.
    static bool LooksLikeKey(const string& r) {
        if (r.empty() || r[0] == '"' || r[0] == '\'' || r[0] == '[') return false;
        size_t c = KeySep(r);
        return c != string::npos && c > 0;
    }

    YNode Block(int indent, int depth) {
        if (depth > 64 || pos_ >= lines_.size()) throw 1;
        YNode node;
        if (IsDash(lines_[pos_].text)) {
            node.kind = YNode::List;
            while (pos_ < lines_.size()) {
                YLine l = lines_[pos_];
                if (l.indent != indent || !IsDash(l.text)) break;
                string rest = l.text == "-" ? string() : l.text.substr(2);
                rest.erase(0, rest.find_first_not_of(" \t") == string::npos ? rest.size() : rest.find_first_not_of(" \t"));
                if (!rest.empty() && !IsDash(rest) && !LooksLikeKey(rest)) {
                    node.list.push_back(ScalarOf(rest));
                    pos_++;
                    continue;
                }
                if (rest.empty()) throw 1;
                int itemIndent = indent + (int)(l.text.size() - rest.size());
                lines_[pos_] = {itemIndent, rest};
                node.list.push_back(Block(itemIndent, depth + 1));
            }
            return node;
        }

        node.kind = YNode::Map;
        while (pos_ < lines_.size()) {
            const YLine l = lines_[pos_];
            if (l.indent != indent || StartsWith(l.text, "- ")) break;
            size_t c = KeySep(l.text);
            if (c == string::npos || c == 0) throw 1;
            string key = l.text.substr(0, c);
            while (!key.empty() && (key.front() == '"' || key.front() == '\'')) key.erase(0, 1);
            while (!key.empty() && (key.back() == '"' || key.back() == '\'')) key.pop_back();
            string value = Trim(l.text.substr(c + 1));
            pos_++;
            YNode child;
            if (!value.empty() && (value[0] == '>' || value[0] == '|')) {
                string joined;
                while (pos_ < lines_.size() && lines_[pos_].indent > indent) {
                    if (!joined.empty()) joined += ' ';
                    joined += lines_[pos_].text;
                    pos_++;
                }
                child.sval = joined;
            } else if (!value.empty() && value[0] == '[') {
                child = FlowList(value);
            } else if (!value.empty()) {
                child = ScalarOf(value);
            } else if (pos_ < lines_.size() &&
                       (lines_[pos_].indent > indent ||
                        (lines_[pos_].indent == indent && StartsWith(lines_[pos_].text, "- ")))) {
                child = Block(lines_[pos_].indent, depth + 1);
            }
            node.map.emplace_back(key, std::move(child));
        }
        return node;
    }

    static void Put(std::vector<std::pair<string, YNode>>& out, const string& name, const YNode& v) {
        for (auto& kv : out)
            if (kv.first == name) {
                kv.second = v;
                return;
            }
        out.emplace_back(name, v);
    }

    // A settings list is a sequence of one-key mappings (plus $-keys).
    static void Flatten(const YNode& list, const string& prefix, std::vector<std::pair<string, YNode>>& out) {
        if (list.kind != YNode::List) return;
        for (auto& entry : list.list) {
            if (entry.kind != YNode::Map) continue;
            for (auto& [key, v] : entry.map) {
                if (key.empty() || key[0] == '$') continue;
                string name = prefix + key;
                if (v.kind == YNode::List) {
                    if (v.list.empty()) continue;
                    if (v.list[0].kind == YNode::List) {
                        for (size_t i = 0; i < v.list.size(); i++)
                            Flatten(v.list[i], name + "[" + std::to_string(i) + "].", out);
                    } else if (v.list[0].kind == YNode::Map) {
                        Flatten(v, name + ".", out);
                    } else {
                        for (size_t i = 0; i < v.list.size(); i++)
                            Put(out, name + "[" + std::to_string(i) + "]", v.list[i]);
                    }
                } else if (v.kind == YNode::Scalar) {
                    Put(out, name, v);
                }
            }
        }
    }
};

// Windhawk's merge rule: an array counts as present if any of its items is
// (name[3].x -> name[0]), so a user's shortened array isn't refilled.
static string ArrayBase(const string& name) {
    size_t b = name.find('[');
    if (b == string::npos) return name;
    size_t e = name.find(']', b);
    if (e == string::npos) return name;
    bool digits = e > b + 1;
    for (size_t i = b + 1; i < e; i++) digits = digits && isdigit((unsigned char)name[i]);
    return digits ? name.substr(0, b) + "[0]" : name;
}

// Adds defaults for settings the mod doesn't have yet. Returns how many.
// Like Windhawk, settings the previous version already had defaults for
// count as present: an array the user emptied isn't refilled on update.
static int WriteDefaultSettings(HKEY modKey, const string& src, const string& previousSrc) {
    std::vector<std::pair<string, YNode>> defaults;
    if (!SettingsYaml::Defaults(src, defaults) || defaults.empty()) return 0;
    HKEY settings;
    if (RegCreateKeyExW(modKey, L"Settings", 0, nullptr, 0, KEY_READ | KEY_WRITE, nullptr, &settings, nullptr) !=
        ERROR_SUCCESS)
        return 0;
    std::set<string> existing;
    wchar_t name[1024];
    for (DWORD i = 0;; i++) {
        DWORD len = _countof(name);
        if (RegEnumValueW(settings, i, name, &len, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
        existing.insert(ArrayBase(Narrow(name)));
    }
    std::vector<std::pair<string, YNode>> previous;
    if (!previousSrc.empty() && SettingsYaml::Defaults(previousSrc, previous))
        for (auto& kv : previous) existing.insert(ArrayBase(kv.first));
    int added = 0;
    for (auto& [key, v] : defaults) {
        if (existing.count(ArrayBase(key))) continue;
        wstring wkey = Widen(key);
        if (v.isInt)
            RegWriteDword(settings, wkey.c_str(), (DWORD)v.ival);
        else
            RegWriteStr(settings, wkey.c_str(), Widen(v.sval));
        added++;
    }
    RegCloseKey(settings);
    return added;
}

// ===========================================================================
// Mod operations
// ===========================================================================

static const wchar_t kModsUrl[] = L"https://mods.windhawk.net/mods/";
static const wchar_t kCatalogUrl[] = L"https://mods.windhawk.net/catalog.json";

static std::vector<wstring> ArchSubfolders(const std::vector<string>& archs) {
    std::vector<string> a = archs.empty() ? std::vector<string>{"x86", "x86-64"} : archs;
    std::vector<wstring> out;
    auto add = [&](const wchar_t* s) {
        if (std::find(out.begin(), out.end(), s) == out.end()) out.push_back(s);
    };
    for (auto& x : a) {
        if (x == "x86") add(L"32");
        else if (x == "x86-64") {
            add(L"64");
            if (g_cfg.arm64) add(L"arm64");
        } else if (x == "amd64") add(L"64");
        else if (x == "arm64") {
            if (g_cfg.arm64) add(L"arm64");
        }
    }
    return out;
}

// Deletes <id>_<...>_<digits>.dll in every mods folder except keepName.
static void DeleteOldModFiles(const wstring& id, const wstring& keepName) {
    for (const wchar_t* sub : {L"32", L"64", L"arm64"}) {
        wstring dir = g_cfg.appData + L"\\Engine\\Mods\\" + sub;
        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileW((dir + L"\\" + id + L"_*.dll").c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) continue;
        do {
            wstring name = fd.cFileName;
            if (name == keepName || (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
            // The part between "<id>_" and ".dll" must end with digits
            // (version_random), so "<id>_foo" of another mod isn't touched.
            wstring mid = name.substr(id.size() + 1, name.size() - id.size() - 5);
            size_t us = mid.find_last_of(L'_');
            wstring tail = us == wstring::npos ? mid : mid.substr(us + 1);
            if (tail.empty() || tail.find_first_not_of(L"0123456789") != wstring::npos) continue;
            DeleteFileW((dir + L"\\" + name).c_str());
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
}

using StatusFn = std::function<void(const wstring&)>;

// Installs or updates a mod from the online repository.
static bool InstallMod(const wstring& id, const StatusFn& status, wstring& error) {
    status(L"Downloading " + id + L"...");
    string src;
    if (!HttpGet(kModsUrl + id + L".wh.cpp", src, error)) return false;
    ModMetadata meta = ParseMetadata(src);
    if (meta.version.empty()) {
        error = L"The downloaded source has no @version.";
        return false;
    }
    if (!meta.id.empty() && Widen(meta.id) != id) {
        error = L"The downloaded source is for a different mod (" + Widen(meta.id) + L").";
        return false;
    }
    wstring ver = Widen(meta.version);

    // Minimum Windhawk version for this mod version.
    string versionsJson;
    wstring ignored;
    if (!g_cfg.version.empty() && HttpGet(kModsUrl + id + L"/versions.json", versionsJson, ignored)) {
        JVal v;
        if (JsonParser(versionsJson).Parse(v) && v.type == JVal::Arr) {
            for (auto& e : v.arr) {
                if (e.GetStr("version") != meta.version) continue;
                string minVer = e.GetStr("minWindhawkVersion");
                if (!minVer.empty() && CompareVersions(g_cfg.version, minVer) < 0) {
                    error = L"Version " + ver + L" needs Windhawk " + Widen(minVer) + L" or newer (installed: " +
                            Widen(g_cfg.version) + L").";
                    return false;
                }
            }
        }
    }

    std::vector<wstring> subs = ArchSubfolders(meta.architecture);
    if (subs.empty()) {
        error = L"The mod doesn't support this machine's architecture.";
        return false;
    }
    std::vector<string> dlls(subs.size());
    for (size_t i = 0; i < subs.size(); i++) {
        status(L"Downloading " + id + L" " + ver + L" (" + subs[i] + L")...");
        if (!HttpGet(kModsUrl + id + L"/" + ver + L"_" + subs[i] + L".dll", dlls[i], error)) return false;
        if (dlls[i].size() < 2 || dlls[i][0] != 'M' || dlls[i][1] != 'Z') {
            error = L"The downloaded DLL is not valid (" + subs[i] + L").";
            return false;
        }
    }

    std::random_device rd;
    wstring fileName = id + L"_" + ver + L"_" + std::to_wstring(100000 + rd() % 900000) + L".dll";
    std::vector<wstring> written;
    for (size_t i = 0; i < subs.size(); i++) {
        wstring dir = g_cfg.appData + L"\\Engine\\Mods\\" + subs[i];
        CreateDirectoryW((g_cfg.appData + L"\\Engine").c_str(), nullptr);
        CreateDirectoryW((g_cfg.appData + L"\\Engine\\Mods").c_str(), nullptr);
        CreateDirectoryW(dir.c_str(), nullptr);
        wstring path = dir + L"\\" + fileName;
        if (!WriteFileBytes(path, dlls[i])) {
            error = L"Can't write " + path + L": " + ErrorText(GetLastError());
            for (auto& p : written) DeleteFileW(p.c_str());
            return false;
        }
        written.push_back(path);
    }

    HKEY key;
    DWORD disp = 0;
    LSTATUS st = RegCreateKeyExW(g_cfg.regRoot, (g_cfg.modsKey + L"\\" + id).c_str(), 0, nullptr, 0,
                                 KEY_READ | KEY_WRITE, nullptr, &key, &disp);
    if (st != ERROR_SUCCESS) {
        error = L"Can't write the registry: " + ErrorText(st);
        for (auto& p : written) DeleteFileW(p.c_str());
        return false;
    }
    if (disp == REG_CREATED_NEW_KEY) {
        RegWriteDword(key, L"Disabled", 0);
        RegWriteDword(key, L"LoggingEnabled", 0);
        RegWriteDword(key, L"DebugLoggingEnabled", 0);
    }
    RegWriteStr(key, L"Version", ver);
    RegWriteStr(key, L"Include", Widen(JoinA(meta.include, "|")));
    RegWriteStr(key, L"Exclude", Widen(JoinA(meta.exclude, "|")));
    RegWriteStr(key, L"Architecture", Widen(JoinA(meta.architecture, "|")));
    string previousSrc;
    if (disp != REG_CREATED_NEW_KEY) ReadFileBytes(g_cfg.appData + L"\\ModsSource\\" + id + L".wh.cpp", previousSrc);
    WriteDefaultSettings(key, src, previousSrc);
    // Written last: this is the value the engine reacts to.
    st = RegWriteStr(key, L"LibraryFileName", fileName);
    RegCloseKey(key);
    if (st != ERROR_SUCCESS) {
        error = L"Can't write the registry: " + ErrorText(st);
        return false;
    }

    wstring srcDir = g_cfg.appData + L"\\ModsSource";
    CreateDirectoryW(srcDir.c_str(), nullptr);
    WriteFileBytes(srcDir + L"\\" + id + L".wh.cpp", src);

    // Give the engine a moment to switch to the new DLL; DLLs still loaded
    // somewhere stay and are cleaned up on a later update.
    Sleep(1500);
    DeleteOldModFiles(id, fileName);
    return true;
}

static bool UninstallMod(const wstring& id, wstring& error) {
    LSTATUS st = RegDeleteTreeW(g_cfg.regRoot, (g_cfg.modsKey + L"\\" + id).c_str());
    if (st != ERROR_SUCCESS && st != ERROR_FILE_NOT_FOUND) {
        error = ErrorText(st);
        return false;
    }
    RegDeleteKeyW(g_cfg.regRoot, (g_cfg.modsKey + L"\\" + id).c_str());
    Sleep(1500);  // let the engine unload it
    DeleteOldModFiles(id, L"");
    DeleteFileW((g_cfg.appData + L"\\ModsSource\\" + id + L".wh.cpp").c_str());
    return true;
}

static bool SetModDisabled(const wstring& id, bool disabled) {
    HKEY key;
    if (RegOpenKeyExW(g_cfg.regRoot, (g_cfg.modsKey + L"\\" + id).c_str(), 0, KEY_SET_VALUE, &key) != ERROR_SUCCESS)
        return false;
    bool ok = RegWriteDword(key, L"Disabled", disabled ? 1 : 0) == ERROR_SUCCESS;
    RegCloseKey(key);
    return ok;
}

// ===========================================================================
// Mod settings: export, import, reset to defaults
//
// The file is the same flat JSON object that Windhawk's UI shows in a mod's
// Advanced tab ({"name": 1, "list[0].key": "text"}), so it works there too.
// ===========================================================================

using SettingsList = std::vector<std::pair<string, YNode>>;

static bool LoadModSource(const wstring& id, string& src) {
    return ReadFileBytes(g_cfg.appData + L"\\ModsSource\\" + id + L".wh.cpp", src);
}

static bool LoadModDefaults(const wstring& id, SettingsList& out) {
    string src;
    out.clear();
    return LoadModSource(id, src) && SettingsYaml::Defaults(src, out) && !out.empty();
}

// The mod's stored settings (empty if it has none).
static SettingsList ReadModSettings(const wstring& id) {
    SettingsList out;
    HKEY key;
    if (RegOpenKeyExW(g_cfg.regRoot, (g_cfg.modsKey + L"\\" + id + L"\\Settings").c_str(), 0, KEY_READ, &key) !=
        ERROR_SUCCESS)
        return out;
    std::vector<wchar_t> name(16384);
    for (DWORD i = 0;; i++) {
        DWORD len = (DWORD)name.size(), type = 0;
        if (RegEnumValueW(key, i, name.data(), &len, nullptr, &type, nullptr, nullptr) != ERROR_SUCCESS) break;
        if (len == 0) continue;
        YNode v;
        if (type == REG_DWORD) {
            v.isInt = true;
            v.ival = (int)RegReadDword(key, name.data(), 0);
        } else if (type == REG_SZ) {
            v.sval = Narrow(RegReadStr(key, name.data()));
        } else {
            continue;
        }
        out.emplace_back(Narrow(name.data()), std::move(v));
    }
    RegCloseKey(key);
    return out;
}

static LSTATUS WriteSettingsKey(HKEY modKey, const SettingsList& values) {
    LSTATUS st = RegDeleteTreeW(modKey, L"Settings");
    if (st != ERROR_SUCCESS && st != ERROR_FILE_NOT_FOUND) return st;
    HKEY key;
    st = RegCreateKeyExW(modKey, L"Settings", 0, nullptr, 0, KEY_READ | KEY_WRITE, nullptr, &key, nullptr);
    if (st != ERROR_SUCCESS) return st;
    for (auto& [name, v] : values) {
        wstring wname = Widen(name);
        st = v.isInt ? RegWriteDword(key, wname.c_str(), (DWORD)v.ival)
                     : RegWriteStr(key, wname.c_str(), Widen(v.sval));
        if (st != ERROR_SUCCESS) break;
    }
    RegCloseKey(key);
    return st;
}

// Replaces all settings of an installed mod, like Windhawk's UI does. The
// old ones are put back if that fails.
static bool ReplaceModSettings(const wstring& id, const SettingsList& values, wstring& error) {
    HKEY key;
    LSTATUS st = RegOpenKeyExW(g_cfg.regRoot, (g_cfg.modsKey + L"\\" + id).c_str(), 0,
                               KEY_READ | KEY_WRITE | DELETE, &key);
    if (st == ERROR_SUCCESS) {
        SettingsList old = ReadModSettings(id);
        st = WriteSettingsKey(key, values);
        if (st != ERROR_SUCCESS) WriteSettingsKey(key, old);
        // Written last: this is the value the engine reacts to.
        DWORD now = (DWORD)(time(nullptr) & 0x7FFFFFFF);
        if (now == RegReadDword(key, L"SettingsChangeTime", 0)) now++;
        LSTATUS stTime = RegWriteDword(key, L"SettingsChangeTime", now);
        if (st == ERROR_SUCCESS) st = stTime;
        RegCloseKey(key);
    }
    if (st != ERROR_SUCCESS) error = L"Can't write the registry: " + ErrorText(st);
    return st == ERROR_SUCCESS;
}

static string JsonQuote(const string& s) {
    string out = "\"";
    for (char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if ((unsigned char)c < 0x20) {
                    char buf[8];
                    sprintf_s(buf, "\\u%04x", c);
                    out += buf;
                } else {
                    out += c;
                }
        }
    }
    return out + "\"";
}

static string SettingsToJson(const SettingsList& values) {
    string out = "{";
    for (size_t i = 0; i < values.size(); i++) {
        auto& [name, v] = values[i];
        out += (i ? ",\n  " : "\n  ") + JsonQuote(name) + ": " + (v.isInt ? std::to_string(v.ival) : JsonQuote(v.sval));
    }
    return out + "\n}\n";
}

static bool SettingsFromJson(string json, SettingsList& out, wstring& error) {
    out.clear();
    if (StartsWith(json, "\xEF\xBB\xBF")) json.erase(0, 3);
    JVal root;
    if (!JsonParser(json).Parse(root) || root.type != JVal::Obj) {
        error = L"This isn't a mod settings file (a JSON object with the settings is expected).";
        return false;
    }
    for (auto& [name, v] : root.obj) {
        YNode n;
        if (v.type == JVal::Str) {
            n.sval = v.str;
        } else if (v.type == JVal::Bool) {
            n.isInt = true;
            n.ival = v.b;
        } else if (v.type == JVal::Num && v.num >= INT_MIN && v.num <= INT_MAX && v.num == (double)(int)v.num) {
            n.isInt = true;
            n.ival = (int)v.num;
        } else {
            error = L"This isn't a mod settings file: \"" + Widen(name) + L"\" isn't a whole number or a text.";
            return false;
        }
        if (name.empty()) continue;
        out.emplace_back(name, std::move(n));
    }
    if (out.empty()) error = L"There are no settings in this file.";
    return !out.empty();
}

// Adds the defaults of plain settings the file doesn't have (it may come from
// an older version of the mod). Lists are left alone: no items in the file
// means the list was emptied.
static void AddMissingDefaults(SettingsList& values, const SettingsList& defaults) {
    std::set<string> have;
    for (auto& kv : values) have.insert(kv.first);
    for (auto& kv : defaults)
        if (kv.first.find('[') == string::npos && !have.count(kv.first)) values.push_back(kv);
}

// ===========================================================================
// Data model
// ===========================================================================

struct CatalogEntry {
    string name, description, author, version;
    double users = 0;
    double updated = 0;  // last update, ms since 1970
};

struct InstalledMod {
    wstring id;  // registry key name, "local@x" for local mods
    string version, name, description, author;
    bool disabled = false;
};

struct Mod {
    wstring id;
    string name, description, author;
    string installedVersion, latestVersion;
    bool installed = false, disabled = false, local = false, inCatalog = false;
    double users = 0;
    double updated = 0;  // 0 if unknown (not in the catalog)

    bool HasUpdate() const {
        return installed && !local && inCatalog && !latestVersion.empty() &&
               CompareVersions(latestVersion, installedVersion) > 0;
    }
};

static std::vector<InstalledMod> LoadInstalled() {
    std::vector<InstalledMod> out;
    HKEY mods;
    if (RegOpenKeyExW(g_cfg.regRoot, g_cfg.modsKey.c_str(), 0, KEY_READ, &mods) != ERROR_SUCCESS) return out;
    wchar_t name[512];
    for (DWORD i = 0;; i++) {
        DWORD len = _countof(name);
        if (RegEnumKeyExW(mods, i, name, &len, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
        HKEY key;
        if (RegOpenKeyExW(mods, name, 0, KEY_READ, &key) != ERROR_SUCCESS) continue;
        InstalledMod m;
        m.id = name;
        m.version = Narrow(RegReadStr(key, L"Version"));
        m.disabled = RegReadDword(key, L"Disabled", 0) != 0;
        RegCloseKey(key);
        string src;
        if (ReadFileBytes(g_cfg.appData + L"\\ModsSource\\" + m.id + L".wh.cpp", src)) {
            ModMetadata meta = ParseMetadata(src);
            m.name = meta.name;
            m.description = meta.description;
            m.author = meta.author;
        }
        out.push_back(std::move(m));
    }
    RegCloseKey(mods);
    return out;
}

static bool ParseCatalog(const string& json, std::map<wstring, CatalogEntry>& out) {
    JVal root;
    if (!JsonParser(json).Parse(root)) return false;
    const JVal* mods = root.Get("mods");
    if (!mods || mods->type != JVal::Obj) return false;
    for (auto& [id, v] : mods->obj) {
        const JVal* meta = v.Get("metadata");
        if (!meta) continue;
        CatalogEntry e;
        e.name = meta->GetStr("name");
        e.description = meta->GetStr("description");
        e.author = meta->GetStr("author");
        e.version = meta->GetStr("version");
        if (const JVal* d = v.Get("details")) {
            e.users = d->GetNum("users");
            e.updated = d->GetNum("updated");
        }
        out[Widen(id)] = std::move(e);
    }
    return true;
}

// ===========================================================================
// UI
// ===========================================================================

enum {
    IDC_SEARCH = 100,
    IDC_REGEX,
    IDC_VIEW,
    IDC_REFRESH,
    IDC_AUTHOR_LABEL,
    IDC_AUTHOR,
    IDC_SOURCE_LABEL,
    IDC_SOURCE,
    IDC_REGEX_LABEL,
    IDC_THEME_LABEL,
    IDC_THEME,
    IDC_LIST,
    IDC_TOGGLE,
    IDC_UPDATE,
    IDC_UPDATEALL,
    IDC_INSTALL,
    IDC_UNINSTALL,
    IDC_BUILD,
    IDC_PAGE,
    IDC_WINDHAWK,
    IDC_STATUS,
    IDC_CREDIT,
    IDC_LAYOUT_LABEL,
    IDC_LAYOUT,
    IDC_GRID,
    IDC_SORT_LABEL,
    IDC_SORT,
    IDM_FOCUS_SEARCH = 200,
    IDM_REFRESH,
    IDM_SORT_BASE = 300,  // + Col or SortUpdated
    IDM_LAYOUT_TABLE = 320,
    IDM_LAYOUT_GRID,
    IDM_SETTINGS_EXPORT = 330,
    IDM_SETTINGS_IMPORT,
    IDM_SETTINGS_RESET,
};

enum { WM_APP_STATUS = WM_APP + 1, WM_APP_CATALOG, WM_APP_JOBDONE, WM_APP_REGCHANGED, WM_APP_AUTHORSYNC };
enum { TIMER_RELOAD = 1 };

enum View { ViewInstalled, ViewEnabled, ViewDisabled, ViewUpdates, ViewCatalog, ViewCount };
enum Source { SourceAll, SourceLocal, SourceOnline };
enum LayoutMode { LayoutTable, LayoutGrid };
enum Col { ColName, ColId, ColVersion, ColLatest, ColStatus, ColUsers, ColAuthor, ColDescription, ColCount };
// Sort keys are the columns plus the update date, which has no column.
enum { SortUpdated = ColCount, SortKeyCount };
enum Btn { BtnToggle, BtnUpdate, BtnUpdateAll, BtnInstall, BtnUninstall, BtnBuild, BtnPage, BtnWindhawk, BtnCount };

static const wchar_t* const kColNames[ColCount] = {L"Name",   L"ID",    L"Version", L"Latest",
                                                   L"Status", L"Users", L"Author",  L"Description"};
static const wchar_t* SortKeyName(int key) { return key == SortUpdated ? L"Updated" : kColNames[key]; }

// The entries of the "Sort by" box.
static const struct {
    int key;
    bool asc;
    const wchar_t* text;
} kSortItems[] = {{ColName, true, L"Name (A to Z)"},          {ColName, false, L"Name (Z to A)"},
                  {SortUpdated, false, L"Updated (newest)"}, {SortUpdated, true, L"Updated (oldest)"},
                  {ColUsers, false, L"Users (most)"},        {ColUsers, true, L"Users (fewest)"}};
static const wchar_t kAllAuthors[] = L"All authors";

struct CatalogResult {
    std::map<wstring, CatalogEntry> catalog;
    wstring error;
};

static HINSTANCE g_inst;
static HWND g_hwnd, g_search, g_regex, g_regexLabel, g_view, g_refresh, g_authorLabel, g_author, g_sourceLabel,
    g_source, g_themeLabel, g_theme, g_layoutLabel, g_layoutCombo, g_sortLabel, g_sort, g_list, g_grid,
    g_status;
static HWND g_buttons[BtnCount];
static HFONT g_font, g_boldFont;
static HICON g_windhawkIcon;
static HWND g_tooltip;
static int g_lineH = 16;  // text line height of g_font, in pixels
static UINT g_dpi = 96;
static int g_layout = LayoutTable;
static bool g_restoringPlacement = false;
static bool g_buildMode = false;  // the exe is in the mods repo: shows the Build button

// The author box is editable: the typed text filters both its drop-down
// list and the mods (exact match if it's a known author, else "contains").
static std::vector<wstring> g_authorNames;  // authors in the current view, sorted
static wstring g_authorFilter;
static bool g_authorUpdating = false;  // set while the box is changed from code

static std::vector<InstalledMod> g_installed;
static std::map<wstring, CatalogEntry> g_catalog;
static bool g_catalogLoaded = false;
static wstring g_catalogError;
static std::vector<Mod> g_mods;
static std::vector<int> g_rows;  // indices into g_mods, in display order
static int g_sortCol = ColName;
static bool g_sortAsc = true;
static std::atomic<bool> g_busy{false};
static wstring g_filterError;  // invalid regex

static int Scale(int v) { return MulDiv(v, (int)g_dpi, 96); }

static void GridRefresh();

static void SetStatus(const wstring& s) { SetWindowTextW(g_status, (L" " + s).c_str()); }

static void PostStatus(const wstring& s) { PostMessageW(g_hwnd, WM_APP_STATUS, 0, (LPARAM) new wstring(s)); }

static wstring SummaryText() {
    int installed = 0, enabled = 0, updates = 0;
    for (auto& m : g_mods) {
        installed += m.installed;
        enabled += m.installed && !m.disabled;
        updates += m.HasUpdate();
    }
    wstring s = std::to_wstring(g_rows.size()) + L" shown | " + std::to_wstring(installed) + L" installed, " +
                std::to_wstring(enabled) + L" enabled";
    if (g_catalogLoaded)
        s += L", " + std::to_wstring(updates) + L" update(s) available, " + std::to_wstring(g_catalog.size()) +
             L" in the online catalog";
    else if (!g_catalogError.empty())
        s += L" | couldn't load the online catalog: " + g_catalogError;
    else
        s += L" | loading the online catalog...";
    if (!g_filterError.empty()) s = L"Invalid regex: " + g_filterError + L" | " + s;
    return s;
}

// The result of the last settings action, kept in front of the summary for a
// few seconds: the registry watcher refreshes the status right after it.
static wstring g_notice;
static ULONGLONG g_noticeUntil = 0;

static void ShowSummary() {
    if (g_busy) return;
    bool notice = !g_notice.empty() && GetTickCount64() < g_noticeUntil;
    SetStatus((notice ? g_notice + L" | " : L"") + SummaryText());
}

static void ShowNotice(const wstring& s) {
    g_notice = s;
    g_noticeUntil = GetTickCount64() + 8000;
    ShowSummary();
}

static void BuildModList() {
    g_mods.clear();
    std::set<wstring> seen;
    for (auto& im : g_installed) {
        Mod m;
        m.id = im.id;
        m.installed = true;
        m.disabled = im.disabled;
        m.installedVersion = im.version;
        m.local = im.id.rfind(L"local@", 0) == 0;
        m.name = im.name;
        m.description = im.description;
        m.author = im.author;
        auto it = m.local ? g_catalog.end() : g_catalog.find(im.id);
        if (it != g_catalog.end()) {
            m.inCatalog = true;
            m.latestVersion = it->second.version;
            m.users = it->second.users;
            m.updated = it->second.updated;
            if (m.name.empty()) m.name = it->second.name;
            if (m.description.empty()) m.description = it->second.description;
            if (m.author.empty()) m.author = it->second.author;
        }
        if (m.name.empty()) m.name = Narrow(m.id);
        seen.insert(m.id);
        g_mods.push_back(std::move(m));
    }
    for (auto& [id, e] : g_catalog) {
        if (seen.count(id)) continue;
        Mod m;
        m.id = id;
        m.inCatalog = true;
        m.name = e.name.empty() ? Narrow(id) : e.name;
        m.description = e.description;
        m.author = e.author;
        m.latestVersion = e.version;
        m.users = e.users;
        m.updated = e.updated;
        g_mods.push_back(std::move(m));
    }
}

static wstring CellText(const Mod& m, int col) {
    switch (col) {
        case ColName: return Widen(m.name);
        case ColId: return m.id;
        case ColVersion: return Widen(m.installedVersion);
        case ColLatest:
            if (m.local) return L"(local)";
            return Widen(m.latestVersion) + (m.HasUpdate() ? L"  - update" : L"");
        case ColStatus:
            if (!m.installed) return L"Not installed";
            return m.disabled ? L"Disabled" : L"Enabled";
        case ColUsers: return m.inCatalog && m.users > 0 ? std::to_wstring((long long)m.users) : L"";
        case ColAuthor: return Widen(m.author);
        case ColDescription: return Widen(m.description);
    }
    return {};
}

static std::vector<wstring> SelectedIds() {
    std::vector<wstring> ids;
    for (int i = -1; (i = (int)SendMessageW(g_list, LVM_GETNEXTITEM, i, LVNI_SELECTED)) != -1;)
        if (i < (int)g_rows.size()) ids.push_back(g_mods[g_rows[i]].id);
    return ids;
}

static const Mod* FindMod(const wstring& id) {
    for (auto& m : g_mods)
        if (m.id == id) return &m;
    return nullptr;
}

static void UpdateButtons() {
    bool busy = g_busy;
    bool anyInstalled = false, anyEnabled = false, anyDisabled = false, anyUpdate = false, anyNotInstalled = false;
    std::vector<wstring> sel = SelectedIds();
    for (auto& id : sel) {
        const Mod* m = FindMod(id);
        if (!m) continue;
        if (m->installed) {
            anyInstalled = true;
            (m->disabled ? anyDisabled : anyEnabled) = true;
        } else {
            anyNotInstalled = true;
        }
        anyUpdate |= m->HasUpdate();
    }
    // The toggle button says what it will do.
    const wchar_t* toggle = anyEnabled && !anyDisabled   ? L"&Disable"
                            : anyDisabled && !anyEnabled ? L"&Enable"
                                                         : L"&Toggle";
    SetWindowTextW(g_buttons[BtnToggle], toggle);
    bool anyUpdatesAtAll = std::any_of(g_mods.begin(), g_mods.end(), [](const Mod& m) { return m.HasUpdate(); });
    const Mod* one = sel.size() == 1 ? FindMod(sel[0]) : nullptr;
    EnableWindow(g_buttons[BtnToggle], anyInstalled);
    EnableWindow(g_buttons[BtnUpdate], !busy && anyUpdate);
    EnableWindow(g_buttons[BtnUpdateAll], !busy && anyUpdatesAtAll);
    EnableWindow(g_buttons[BtnInstall], !busy && anyNotInstalled);
    EnableWindow(g_buttons[BtnUninstall], !busy && anyInstalled);
    EnableWindow(g_buttons[BtnPage], one && one->inCatalog);
    EnableWindow(g_buttons[BtnWindhawk], !g_cfg.root.empty());
    EnableWindow(g_refresh, !busy);
}

static int CurSel(HWND combo) { return (int)SendMessageW(combo, CB_GETCURSEL, 0, 0); }

static wstring ComboText(HWND combo) {
    int i = CurSel(combo);
    if (i < 0) return {};
    wstring s((size_t)SendMessageW(combo, CB_GETLBTEXTLEN, i, 0) + 1, L'\0');
    SendMessageW(combo, CB_GETLBTEXT, i, (LPARAM)s.data());
    s.resize(wcslen(s.c_str()));
    return s;
}

// View + source filters (not search/author): the set the author list is built from.
static bool InViewAndSource(const Mod& m) {
    int view = CurSel(g_view), source = CurSel(g_source);
    if (view == ViewInstalled && !m.installed) return false;
    if (view == ViewEnabled && !(m.installed && !m.disabled)) return false;
    if (view == ViewDisabled && !(m.installed && m.disabled)) return false;
    if (view == ViewUpdates && !m.HasUpdate()) return false;
    if (source == SourceLocal && !m.local) return false;
    if (source == SourceOnline && m.local) return false;
    return true;
}

static wstring WindowTextOf(HWND h) {
    int len = GetWindowTextLengthW(h);
    wstring s(len + 1, L'\0');
    GetWindowTextW(h, s.data(), len + 1);
    s.resize(wcslen(s.c_str()));
    return s;
}

static wstring TrimW(const wstring& s) {
    size_t a = s.find_first_not_of(L" \t"), b = s.find_last_not_of(L" \t");
    return a == wstring::npos ? wstring() : s.substr(a, b - a + 1);
}

static bool IsAllAuthors(const wstring& t) { return t.empty() || _wcsicmp(t.c_str(), kAllAuthors) == 0; }

static bool IsKnownAuthor(const wstring& t) {
    for (auto& a : g_authorNames)
        if (_wcsicmp(a.c_str(), t.c_str()) == 0) return true;
    return false;
}

static void SetAuthorFilter(const wstring& text) {
    wstring t = TrimW(text);
    g_authorFilter = IsAllAuthors(t) ? wstring() : t;
}

// Refills the author drop-down with the authors that contain the typed text
// (all of them when the text is empty or a complete author name). The text
// and the caret in the box stay as they are.
static void FillAuthorItems() {
    bool wasUpdating = g_authorUpdating;
    g_authorUpdating = true;
    wstring text = WindowTextOf(g_author);
    DWORD selStart = 0, selEnd = 0;
    SendMessageW(g_author, CB_GETEDITSEL, (WPARAM)&selStart, (LPARAM)&selEnd);
    wstring f = Lower(g_authorFilter);
    bool all = f.empty() || IsKnownAuthor(g_authorFilter);
    SendMessageW(g_author, WM_SETREDRAW, FALSE, 0);
    SendMessageW(g_author, CB_RESETCONTENT, 0, 0);  // also clears the text
    SendMessageW(g_author, CB_ADDSTRING, 0, (LPARAM)kAllAuthors);
    for (auto& a : g_authorNames)
        if (all || Lower(a).find(f) != wstring::npos) SendMessageW(g_author, CB_ADDSTRING, 0, (LPARAM)a.c_str());
    SetWindowTextW(g_author, text.c_str());
    SendMessageW(g_author, CB_SETEDITSEL, 0, MAKELPARAM(selStart, selEnd));
    SendMessageW(g_author, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(g_author, nullptr, TRUE);
    g_authorUpdating = wasUpdating;
}

// Rebuilds the author list from the mods in the current view; the typed
// filter is kept.
static void FillAuthors() {
    std::set<wstring, std::function<bool(const wstring&, const wstring&)>> authors(
        [](const wstring& a, const wstring& b) { return _wcsicmp(a.c_str(), b.c_str()) < 0; });
    for (auto& m : g_mods)
        if (!m.author.empty() && InViewAndSource(m)) authors.insert(Widen(m.author));
    g_authorNames.assign(authors.begin(), authors.end());
    FillAuthorItems();
}

// The user typed in the author box: filter the drop-down, open it, and
// filter the mods.
static void OnAuthorTyped() {
    SetAuthorFilter(WindowTextOf(g_author));
    wstring text = WindowTextOf(g_author);
    DWORD selStart = 0, selEnd = 0;
    SendMessageW(g_author, CB_GETEDITSEL, (WPARAM)&selStart, (LPARAM)&selEnd);
    FillAuthorItems();

    g_authorUpdating = true;
    COMBOBOXINFO cbi{sizeof(cbi)};
    GetComboBoxInfo(g_author, &cbi);
    int count = (int)SendMessageW(g_author, CB_GETCOUNT, 0, 0);
    if (!SendMessageW(g_author, CB_GETDROPPEDSTATE, 0, 0)) {
        SendMessageW(g_author, CB_SHOWDROPDOWN, TRUE, 0);
        // Dropping down selects the closest item and puts it in the box.
        SetWindowTextW(g_author, text.c_str());
        SendMessageW(g_author, CB_SETEDITSEL, 0, MAKELPARAM(selStart, selEnd));
    } else if (cbi.hwndList) {
        // Already open: fit its height to the new number of items (only
        // when it opens downwards, so its top edge stays put).
        RECT lr, cr;
        GetWindowRect(cbi.hwndList, &lr);
        GetWindowRect(g_author, &cr);
        if (lr.top >= cr.bottom - 2) {
            int itemH = (int)SendMessageW(g_author, CB_GETITEMHEIGHT, 0, 0);
            int h = itemH * std::clamp(count, 1, 30) + 2 * GetSystemMetricsForDpi(SM_CYBORDER, g_dpi) + 2;
            SetWindowPos(cbi.hwndList, nullptr, 0, 0, lr.right - lr.left, h,
                         SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        }
    }
    g_authorUpdating = false;
    SetCursor(LoadCursorW(nullptr, IDC_ARROW));  // the drop-down hides it otherwise
}

// Shows the current order in the "Sort by" box. Orders it doesn't offer (a
// click on another column's header) get a temporary entry at the end.
static void UpdateSortBox() {
    const int n = (int)_countof(kSortItems);
    int sel = 0;
    while (sel < n && !(kSortItems[sel].key == g_sortCol && kSortItems[sel].asc == g_sortAsc)) sel++;
    SendMessageW(g_sort, CB_DELETESTRING, n, 0);  // the previous temporary entry, if any
    if (sel == n) {
        wstring text = wstring(SortKeyName(g_sortCol)) + (g_sortAsc ? L" (asc)" : L" (desc)");
        SendMessageW(g_sort, CB_ADDSTRING, 0, (LPARAM)text.c_str());
    }
    SendMessageW(g_sort, CB_SETCURSEL, sel, 0);
}

static void RebuildRows() {
    std::vector<wstring> keep = SelectedIds();
    int focusedRow = (int)SendMessageW(g_list, LVM_GETNEXTITEM, (WPARAM)-1, LVNI_FOCUSED);
    wstring focusedId = focusedRow >= 0 && focusedRow < (int)g_rows.size() ? g_mods[g_rows[focusedRow]].id : L"";

    // Search: plain text (every word must appear) or a regex.
    int len = GetWindowTextLengthW(g_search);
    wstring query(len + 1, L'\0');
    GetWindowTextW(g_search, query.data(), len + 1);
    query.resize(len);
    bool useRegex = SendMessageW(g_regex, BM_GETCHECK, 0, 0) == BST_CHECKED;
    std::vector<wstring> terms;
    std::wregex re;
    bool haveRegex = false;
    g_filterError.clear();
    if (useRegex && !query.empty()) {
        try {
            re = std::wregex(query, std::regex::ECMAScript | std::regex::icase);
            haveRegex = true;
        } catch (const std::regex_error& e) {
            g_filterError = Widen(e.what());
        }
    } else {
        wstring cur;
        for (wchar_t c : Lower(query) + L" ") {
            if (iswspace(c)) {
                if (!cur.empty()) terms.push_back(cur);
                cur.clear();
            } else {
                cur += c;
            }
        }
    }
    wstring author = Lower(g_authorFilter);
    bool authorExact = IsKnownAuthor(g_authorFilter);

    g_rows.clear();
    for (int i = 0; i < (int)g_mods.size(); i++) {
        const Mod& m = g_mods[i];
        if (!InViewAndSource(m)) continue;
        if (!author.empty()) {
            wstring a = Lower(Widen(m.author));
            if (authorExact ? a != author : a.find(author) == wstring::npos) continue;
        }
        if (!g_filterError.empty()) continue;  // bad regex: show nothing rather than everything
        wstring hay = Widen(m.name) + L"\n" + m.id + L"\n" + Widen(m.description) + L"\n" + Widen(m.author);
        if (haveRegex) {
            if (!std::regex_search(hay, re)) continue;
        } else if (!terms.empty()) {
            hay = Lower(hay);
            bool all = true;
            for (auto& t : terms) all = all && hay.find(t) != wstring::npos;
            if (!all) continue;
        }
        g_rows.push_back(i);
    }

    int col = g_sortCol;
    bool asc = g_sortAsc;
    auto cmpText = [](const wstring& a, const wstring& b) {
        return CompareStringEx(LOCALE_NAME_USER_DEFAULT, LINGUISTIC_IGNORECASE, a.c_str(), -1, b.c_str(), -1, nullptr,
                               nullptr, 0) - 2;
    };
    UpdateSortBox();
    std::stable_sort(g_rows.begin(), g_rows.end(), [&](int a, int b) {
        const Mod &x = g_mods[a], &y = g_mods[b];
        int c;
        // Mods without an update date (local ones) go last in both orders.
        if (col == SortUpdated && (x.updated > 0) != (y.updated > 0)) return x.updated > 0;
        if (col == SortUpdated)
            c = x.updated < y.updated ? -1 : x.updated > y.updated ? 1 : 0;
        else if (col == ColUsers)
            c = x.users < y.users ? -1 : x.users > y.users ? 1 : 0;
        else if (col == ColVersion)
            c = CompareVersions(x.installedVersion, y.installedVersion);
        else if (col == ColLatest)
            c = (int)x.HasUpdate() - (int)y.HasUpdate();
        else
            c = cmpText(CellText(x, col), CellText(y, col));
        if (c == 0) {
            c = cmpText(Widen(x.name), Widen(y.name));
            return c < 0;  // ties: always by name, ascending
        }
        return asc ? c < 0 : c > 0;
    });

    LVITEMW clear{};
    clear.stateMask = LVIS_SELECTED | LVIS_FOCUSED;
    SendMessageW(g_list, LVM_SETITEMSTATE, (WPARAM)-1, (LPARAM)&clear);
    SendMessageW(g_list, LVM_SETITEMCOUNT, g_rows.size(), LVSICF_NOSCROLL | LVSICF_NOINVALIDATEALL);
    for (int r = 0; r < (int)g_rows.size(); r++) {
        const wstring& id = g_mods[g_rows[r]].id;
        UINT state = 0;
        if (std::find(keep.begin(), keep.end(), id) != keep.end()) state |= LVIS_SELECTED;
        if (id == focusedId) state |= LVIS_FOCUSED;
        if (state) {
            LVITEMW it{};
            it.stateMask = LVIS_SELECTED | LVIS_FOCUSED;
            it.state = state;
            SendMessageW(g_list, LVM_SETITEMSTATE, r, (LPARAM)&it);
        }
    }
    InvalidateRect(g_list, nullptr, FALSE);

    HWND header = (HWND)SendMessageW(g_list, LVM_GETHEADER, 0, 0);
    for (int c = 0; c < ColCount; c++) {
        HDITEMW hi{};
        hi.mask = HDI_FORMAT;
        SendMessageW(header, HDM_GETITEMW, c, (LPARAM)&hi);
        hi.fmt &= ~(HDF_SORTUP | HDF_SORTDOWN);
        if (c == g_sortCol) hi.fmt |= g_sortAsc ? HDF_SORTUP : HDF_SORTDOWN;
        SendMessageW(header, HDM_SETITEMW, c, (LPARAM)&hi);
    }
    GridRefresh();
    UpdateButtons();
    ShowSummary();
}

// Header click / "Sort by" menu: the same column again flips the order.
static void SortBy(int col) {
    if (col < 0 || col >= SortKeyCount) return;
    if (col == g_sortCol) {
        g_sortAsc = !g_sortAsc;
    } else {
        g_sortCol = col;
        g_sortAsc = !(col == ColUsers || col == ColLatest || col == SortUpdated);
    }
    RebuildRows();
}

static void ReloadAll() {
    g_installed = LoadInstalled();
    BuildModList();
    FillAuthors();
    RebuildRows();
}

// ---------------------------------------------------------------------------
// Auto refresh: the engine's Mods key is watched, so mods enabled, disabled,
// installed, updated or removed elsewhere (Windhawk's UI, build scripts, ...)
// show up here by themselves.
// ---------------------------------------------------------------------------

static HANDLE g_watchStop;

static void StartRegistryWatcher(HWND hwnd) {
    g_watchStop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    std::thread([hwnd] {
        HKEY key;
        if (RegOpenKeyExW(g_cfg.regRoot, g_cfg.modsKey.c_str(), 0, KEY_NOTIFY, &key) != ERROR_SUCCESS) return;
        HANDLE changed = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        for (;;) {
            if (RegNotifyChangeKeyValue(key, TRUE, REG_NOTIFY_CHANGE_NAME | REG_NOTIFY_CHANGE_LAST_SET, changed,
                                        TRUE) != ERROR_SUCCESS)
                break;
            HANDLE handles[] = {changed, g_watchStop};
            if (WaitForMultipleObjects(2, handles, FALSE, INFINITE) != WAIT_OBJECT_0) break;
            PostMessageW(hwnd, WM_APP_REGCHANGED, 0, 0);
        }
        CloseHandle(changed);
        RegCloseKey(key);
    }).detach();
}

// ---------------------------------------------------------------------------
// Actions
// ---------------------------------------------------------------------------

static void StartCatalogLoad() {
    if (g_busy.exchange(true)) return;
    UpdateButtons();
    SetStatus(L"Loading the online catalog...");
    HWND hwnd = g_hwnd;
    std::thread([hwnd] {
        auto* r = new CatalogResult;
        string body;
        if (HttpGet(kCatalogUrl, body, r->error) && !ParseCatalog(body, r->catalog))
            r->error = L"the catalog couldn't be parsed";
        PostMessageW(hwnd, WM_APP_CATALOG, 0, (LPARAM)r);
    }).detach();
}

enum class Job { Install, Uninstall };

static void StartJob(Job job, std::vector<wstring> ids) {
    if (ids.empty() || g_busy.exchange(true)) return;
    UpdateButtons();
    HWND hwnd = g_hwnd;
    std::thread([hwnd, job, ids] {
        wstring errors;
        int done = 0;
        for (size_t i = 0; i < ids.size(); i++) {
            wstring prefix =
                ids.size() > 1 ? L"[" + std::to_wstring(i + 1) + L"/" + std::to_wstring(ids.size()) + L"] " : L"";
            wstring err;
            bool ok;
            if (job == Job::Install) {
                ok = InstallMod(ids[i], [&](const wstring& s) { PostStatus(prefix + s); }, err);
            } else {
                PostStatus(prefix + L"Removing " + ids[i] + L"...");
                ok = UninstallMod(ids[i], err);
            }
            if (ok)
                done++;
            else
                errors += ids[i] + L": " + err + L"\n";
        }
        wstring verb = job == Job::Install ? L"Installed/updated " : L"Removed ";
        auto* summary =
            new wstring(verb + std::to_wstring(done) + L" of " + std::to_wstring(ids.size()) + L" mod(s).");
        if (!errors.empty()) *summary += L"\n\n" + errors;
        PostMessageW(hwnd, WM_APP_JOBDONE, errors.empty() ? 0 : 1, (LPARAM)summary);
    }).detach();
}

// Toggles every selected installed mod. If the selection is mixed, all of
// them end up enabled.
static void ToggleSelected() {
    bool anyEnabled = false, anyDisabled = false;
    std::vector<const Mod*> mods;
    for (auto& id : SelectedIds())
        if (const Mod* m = FindMod(id); m && m->installed) {
            mods.push_back(m);
            (m->disabled ? anyDisabled : anyEnabled) = true;
        }
    if (mods.empty()) return;
    bool disable = anyEnabled && !anyDisabled;
    int changed = 0;
    for (const Mod* m : mods)
        if (m->disabled != disable && SetModDisabled(m->id, disable)) changed++;
    ReloadAll();
    if (!g_busy)
        SetStatus((disable ? L"Disabled " : L"Enabled ") + std::to_wstring(changed) + L" mod(s) | " + SummaryText());
}

// The grid's checkbox: enable/disable one mod.
static void ToggleMod(const wstring& id) {
    const Mod* m = FindMod(id);
    if (!m || !m->installed) return;
    bool disable = !m->disabled;
    bool ok = SetModDisabled(id, disable);
    wstring name = Widen(m->name);
    ReloadAll();
    if (!g_busy)
        SetStatus((ok ? (disable ? L"Disabled " : L"Enabled ") + name : L"Couldn't change " + name) + L" | " +
                  SummaryText());
}

static void DoUpdateSelected() {
    std::vector<wstring> ids;
    for (auto& id : SelectedIds())
        if (const Mod* m = FindMod(id); m && m->HasUpdate()) ids.push_back(id);
    StartJob(Job::Install, ids);
}

static void DoUpdateAll() {
    std::vector<wstring> ids;
    wstring list;
    for (auto& m : g_mods)
        if (m.HasUpdate()) {
            ids.push_back(m.id);
            list += L"\n  " + Widen(m.name) + L"  " + Widen(m.installedVersion) + L" -> " + Widen(m.latestVersion);
        }
    if (ids.empty()) return;
    if (MessageBoxW(g_hwnd, (L"Update these mods?\n" + list).c_str(), L"Update all", MB_OKCANCEL | MB_ICONQUESTION) ==
        IDOK)
        StartJob(Job::Install, ids);
}

static void DoInstallSelected() {
    std::vector<wstring> ids;
    wstring list;
    for (auto& id : SelectedIds())
        if (const Mod* m = FindMod(id); m && !m->installed && m->inCatalog) {
            ids.push_back(id);
            list += L"\n  " + Widen(m->name) + L" " + Widen(m->latestVersion) + L" (" + m->id + L")";
        }
    if (ids.empty()) return;
    wstring msg =
        L"Install these mods?\n" + list + L"\n\nMods run code inside other programs. Only install mods you trust.";
    if (MessageBoxW(g_hwnd, msg.c_str(), L"Install", MB_OKCANCEL | MB_ICONQUESTION) == IDOK)
        StartJob(Job::Install, ids);
}

static void DoUninstallSelected() {
    std::vector<wstring> ids;
    wstring list;
    for (auto& id : SelectedIds())
        if (const Mod* m = FindMod(id); m && m->installed) {
            ids.push_back(id);
            list += L"\n  " + Widen(m->name) + L" (" + m->id + L")";
        }
    if (ids.empty()) return;
    wstring msg = L"Remove these mods? Their settings are deleted too.\n" + list;
    if (MessageBoxW(g_hwnd, msg.c_str(), L"Uninstall", MB_OKCANCEL | MB_ICONWARNING | MB_DEFBUTTON2) == IDOK)
        StartJob(Job::Uninstall, ids);
}

// The selected mod, if it's the only one and installed.
static const Mod* SelectedInstalledMod() {
    auto sel = SelectedIds();
    const Mod* m = sel.size() == 1 ? FindMod(sel[0]) : nullptr;
    return m && m->installed ? m : nullptr;
}

// Open / save dialog for a settings file. Empty if cancelled.
static wstring PickSettingsFile(bool save, const wstring& title, const wstring& name) {
    std::vector<wchar_t> path(32768);
    wcsncpy_s(path.data(), path.size(), name.c_str(), _TRUNCATE);
    OPENFILENAMEW ofn{sizeof(ofn)};
    ofn.hwndOwner = g_hwnd;
    ofn.lpstrFilter = L"Mod settings (*.json)\0*.json\0All files\0*.*\0";
    ofn.lpstrFile = path.data();
    ofn.nMaxFile = (DWORD)path.size();
    ofn.lpstrTitle = title.c_str();
    ofn.lpstrDefExt = L"json";
    ofn.Flags = OFN_EXPLORER | OFN_HIDEREADONLY | OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST |
                (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
    if (!(save ? GetSaveFileNameW(&ofn) : GetOpenFileNameW(&ofn))) return {};
    return path.data();
}

static void DoExportSettings() {
    const Mod* m = SelectedInstalledMod();
    if (!m) return;
    // Copies: the list can be reloaded while a dialog is open.
    const wstring id = m->id, name = Widen(m->name);
    wstring path = PickSettingsFile(true, L"Export settings of " + name, id + L".settings.json");
    if (path.empty()) return;
    SettingsList values = ReadModSettings(id);
    if (!WriteFileBytes(path, SettingsToJson(values))) {
        MessageBoxW(g_hwnd, (L"Can't write " + path).c_str(), L"Export settings", MB_OK | MB_ICONERROR);
        return;
    }
    ShowNotice(L"Exported " + std::to_wstring(values.size()) + L" setting(s) of " + name);
}

static void DoImportSettings() {
    const Mod* m = SelectedInstalledMod();
    if (!m || g_busy) return;
    const wstring id = m->id, name = Widen(m->name);
    const wchar_t* title = L"Import settings";
    wstring path = PickSettingsFile(false, L"Import settings for " + name, L"");
    if (path.empty()) return;

    string json;
    SettingsList values, defaults;
    wstring error;
    if (!ReadFileBytes(path, json)) error = L"Can't read " + path;
    if (!error.empty() || !SettingsFromJson(json, values, error)) {
        MessageBoxW(g_hwnd, error.c_str(), title, MB_OK | MB_ICONERROR);
        return;
    }

    // Settings the mod doesn't have: a file of another mod or version.
    size_t count = values.size(), unknown = 0;
    if (LoadModDefaults(id, defaults)) {
        std::set<string> known;
        for (auto& kv : defaults) known.insert(ArrayBase(kv.first));
        for (auto& kv : ReadModSettings(id)) known.insert(ArrayBase(kv.first));
        for (auto& kv : values) unknown += !known.count(ArrayBase(kv.first));
        if (unknown == count) {
            MessageBoxW(g_hwnd, (L"None of the settings in this file belong to " + name + L".").c_str(), title,
                        MB_OK | MB_ICONERROR);
            return;
        }
        AddMissingDefaults(values, defaults);
    }
    wstring msg = L"Replace all settings of " + name + L" with the " + std::to_wstring(count) +
                  L" setting(s) from this file?\n\n" + path + L"\n\nThe current settings are lost.";
    if (unknown)
        msg += L"\n\n" + std::to_wstring(unknown) +
               L" of them are unknown to this mod. The file may be from another mod or version.";
    if (MessageBoxW(g_hwnd, msg.c_str(), title, MB_OKCANCEL | (unknown ? MB_ICONWARNING : MB_ICONQUESTION)) != IDOK)
        return;
    if (!ReplaceModSettings(id, values, error)) {
        MessageBoxW(g_hwnd, error.c_str(), title, MB_OK | MB_ICONERROR);
        return;
    }
    ShowNotice(L"Imported " + std::to_wstring(count) + L" setting(s) for " + name);
}

static void DoResetSettings() {
    if (g_busy) return;
    const wchar_t* title = L"Reset settings";
    struct Item {
        wstring id, name;
        SettingsList defaults;
    };
    std::vector<Item> items;
    wstring list;
    for (auto& id : SelectedIds()) {
        const Mod* m = FindMod(id);
        SettingsList defaults;
        if (!m || !m->installed || !LoadModDefaults(id, defaults)) continue;
        items.push_back({id, Widen(m->name), std::move(defaults)});
        list += L"\n  " + items.back().name + L" (" + id + L")";
    }
    if (items.empty()) {
        MessageBoxW(g_hwnd, L"No default settings were found.", title, MB_OK | MB_ICONINFORMATION);
        return;
    }
    wstring msg = L"Reset all settings of these mods to their defaults? The current settings are lost.\n" + list;
    if (MessageBoxW(g_hwnd, msg.c_str(), title, MB_OKCANCEL | MB_ICONWARNING | MB_DEFBUTTON2) != IDOK) return;
    wstring errors;
    size_t done = 0;
    for (auto& it : items) {
        wstring error;
        if (ReplaceModSettings(it.id, it.defaults, error))
            done++;
        else
            errors += it.name + L": " + error + L"\n";
    }
    if (!errors.empty()) MessageBoxW(g_hwnd, errors.c_str(), title, MB_OK | MB_ICONERROR);
    if (done)
        ShowNotice(L"Reset the settings of " + (items.size() == 1 ? items[0].name : std::to_wstring(done) + L" mod(s)"));
}

// "Mod page": the selected mod's page on windhawk.net.
static void OpenModPage() {
    auto sel = SelectedIds();
    if (sel.size() != 1) return;
    wstring url = L"https://windhawk.net/mods/" + sel[0];
    ShellExecuteW(g_hwnd, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

// The Windhawk button: starts the Windhawk app (an instance that's already
// running shows its window).
static void OpenWindhawk() {
    if (g_cfg.root.empty()) return;
    ShellExecuteW(g_hwnd, L"open", (g_cfg.root + L"\\windhawk.exe").c_str(), nullptr, g_cfg.root.c_str(),
                  SW_SHOWNORMAL);
}

// ---------------------------------------------------------------------------
// Light / dark theme
//
// "System" follows Settings > Personalization > Colors > app mode, live.
// Dark mode for the common controls uses the dark visual-style classes
// Windows ships for Explorer (DarkMode_Explorer, DarkMode_CFD,
// DarkMode_ItemsView) plus uxtheme's dark-mode switches (exported by
// ordinal only, as File Explorer and Notepad++ use them).
// ---------------------------------------------------------------------------

enum ThemeMode { ThemeSystem, ThemeLight, ThemeDark };

struct Palette {
    COLORREF bg, field, text, dimText, accent;
};

static int g_themeMode = ThemeSystem;
static bool g_dark = false;
static Palette g_pal;
static HBRUSH g_bgBrush, g_fieldBrush;

static const wchar_t kAppKey[] = L"Software\\WindhawkModManager";

static DWORD LoadSetting(const wchar_t* name, DWORD def) {
    HKEY key;
    DWORD v = def;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kAppKey, 0, KEY_READ, &key) == ERROR_SUCCESS) {
        v = RegReadDword(key, name, def);
        RegCloseKey(key);
    }
    return v;
}

static void SaveSetting(const wchar_t* name, DWORD v) {
    HKEY key;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kAppKey, 0, nullptr, 0, KEY_WRITE, nullptr, &key, nullptr) == ERROR_SUCCESS) {
        RegWriteDword(key, name, v);
        RegCloseKey(key);
    }
}

static int LoadThemeMode() {
    DWORD v = LoadSetting(L"Theme", ThemeSystem);
    return v <= ThemeDark ? (int)v : ThemeSystem;
}

static void SaveThemeMode(int mode) { SaveSetting(L"Theme", (DWORD)mode); }

static wstring LoadSettingStr(const wchar_t* name) {
    HKEY key;
    wstring v;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kAppKey, 0, KEY_READ, &key) == ERROR_SUCCESS) {
        v = RegReadStr(key, name);
        RegCloseKey(key);
    }
    return v;
}

static void SaveSettingStr(const wchar_t* name, const wstring& v) {
    HKEY key;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kAppKey, 0, nullptr, 0, KEY_WRITE, nullptr, &key, nullptr) == ERROR_SUCCESS) {
        RegWriteStr(key, name, v);
        RegCloseKey(key);
    }
}

// Window size and position, restored on the next start.
static void SavePlacement(HWND hwnd) {
    WINDOWPLACEMENT wp{sizeof(wp)};
    if (!GetWindowPlacement(hwnd, &wp)) return;
    HKEY key;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kAppKey, 0, nullptr, 0, KEY_WRITE, nullptr, &key, nullptr) == ERROR_SUCCESS) {
        RegSetValueExW(key, L"Placement", 0, REG_BINARY, (const BYTE*)&wp, sizeof(wp));
        RegCloseKey(key);
    }
}

static bool LoadPlacement(WINDOWPLACEMENT& wp) {
    HKEY key;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kAppKey, 0, KEY_READ, &key) != ERROR_SUCCESS) return false;
    DWORD type = 0, size = sizeof(wp);
    bool ok = RegQueryValueExW(key, L"Placement", nullptr, &type, (BYTE*)&wp, &size) == ERROR_SUCCESS &&
              type == REG_BINARY && size == sizeof(wp) && wp.length == sizeof(wp);
    RegCloseKey(key);
    return ok && wp.rcNormalPosition.right > wp.rcNormalPosition.left &&
           wp.rcNormalPosition.bottom > wp.rcNormalPosition.top;
}

static bool SystemUsesDarkApps() {
    HKEY key;
    DWORD light = 1;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", 0,
                      KEY_READ, &key) == ERROR_SUCCESS) {
        light = RegReadDword(key, L"AppsUseLightTheme", 1);
        RegCloseKey(key);
    }
    return light == 0;
}

// uxtheme's unnamed exports (Windows 10 1903+).
using SetPreferredAppMode_t = int(WINAPI*)(int);  // 0 default, 1 allow dark, 2 force dark, 3 force light
using AllowDarkModeForWindow_t = BOOL(WINAPI*)(HWND, BOOL);
using VoidFn_t = void(WINAPI*)();
static SetPreferredAppMode_t pSetPreferredAppMode;
static AllowDarkModeForWindow_t pAllowDarkModeForWindow;
static VoidFn_t pRefreshImmersiveColorPolicyState, pFlushMenuThemes;

static void InitDarkModeApi() {
    HMODULE ux = LoadLibraryExW(L"uxtheme.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!ux) return;
    pRefreshImmersiveColorPolicyState = (VoidFn_t)GetProcAddress(ux, MAKEINTRESOURCEA(104));
    pAllowDarkModeForWindow = (AllowDarkModeForWindow_t)GetProcAddress(ux, MAKEINTRESOURCEA(133));
    pSetPreferredAppMode = (SetPreferredAppMode_t)GetProcAddress(ux, MAKEINTRESOURCEA(135));
    pFlushMenuThemes = (VoidFn_t)GetProcAddress(ux, MAKEINTRESOURCEA(136));
}

static void ThemeControl(HWND h, const wchar_t* darkClass, const wchar_t* lightClass) {
    if (!h) return;
    if (pAllowDarkModeForWindow) pAllowDarkModeForWindow(h, g_dark);
    SetWindowTheme(h, g_dark ? darkClass : lightClass, nullptr);
}

static void BuildApplyTheme();

static void ApplyTheme() {
    g_dark = g_themeMode == ThemeDark || (g_themeMode == ThemeSystem && SystemUsesDarkApps());
    if (g_dark)
        g_pal = {RGB(32, 32, 32), RGB(43, 43, 43), RGB(235, 235, 235), RGB(140, 140, 140), RGB(110, 175, 255)};
    else
        g_pal = {GetSysColor(COLOR_BTNFACE), GetSysColor(COLOR_WINDOW), GetSysColor(COLOR_WINDOWTEXT),
                 GetSysColor(COLOR_GRAYTEXT), RGB(0, 90, 190)};
    if (g_bgBrush) DeleteObject(g_bgBrush);
    if (g_fieldBrush) DeleteObject(g_fieldBrush);
    g_bgBrush = CreateSolidBrush(g_pal.bg);
    g_fieldBrush = CreateSolidBrush(g_pal.field);

    if (pSetPreferredAppMode) pSetPreferredAppMode(g_dark ? 2 : 3);
    if (pRefreshImmersiveColorPolicyState) pRefreshImmersiveColorPolicyState();
    if (pFlushMenuThemes) pFlushMenuThemes();

    // Title bar.
    BOOL darkFrame = g_dark;
    DwmSetWindowAttribute(g_hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &darkFrame, sizeof(darkFrame));
    if (pAllowDarkModeForWindow) pAllowDarkModeForWindow(g_hwnd, g_dark);

    ThemeControl(g_search, L"DarkMode_CFD", nullptr);
    for (HWND c : {g_view, g_author, g_source, g_theme, g_layoutCombo, g_sort})
        ThemeControl(c, L"DarkMode_CFD", nullptr);
    ThemeControl(g_grid, L"DarkMode_Explorer", L"Explorer");  // its scroll bar
    ThemeControl(g_tooltip, L"DarkMode_Explorer", nullptr);
    for (HWND b : g_buttons) ThemeControl(b, L"DarkMode_Explorer", nullptr);
    ThemeControl(g_refresh, L"DarkMode_Explorer", nullptr);
    ThemeControl(g_regex, L"DarkMode_Explorer", nullptr);
    ThemeControl(g_list, L"DarkMode_Explorer", L"Explorer");
    ThemeControl((HWND)SendMessageW(g_list, LVM_GETHEADER, 0, 0), L"DarkMode_ItemsView", nullptr);
    ThemeControl((HWND)SendMessageW(g_list, LVM_GETTOOLTIPS, 0, 0), L"DarkMode_Explorer", nullptr);

    SendMessageW(g_list, LVM_SETBKCOLOR, 0, g_pal.field);
    SendMessageW(g_list, LVM_SETTEXTBKCOLOR, 0, g_pal.field);
    SendMessageW(g_list, LVM_SETTEXTCOLOR, 0, g_pal.text);

    SetWindowPos(g_hwnd, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    RedrawWindow(g_hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_FRAME);
    BuildApplyTheme();
}

// The list view's header sends its notifications to the list view, so the
// header text colour is set from a subclass.
static LRESULT CALLBACK ListSubclassProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) {
    if (msg == WM_NOTIFY) {
        auto* nm = (NMHDR*)lp;
        if (nm->code == NM_CUSTOMDRAW && nm->hwndFrom == (HWND)SendMessageW(hwnd, LVM_GETHEADER, 0, 0)) {
            auto* cd = (NMCUSTOMDRAW*)lp;
            if (cd->dwDrawStage == CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
            if (cd->dwDrawStage == CDDS_ITEMPREPAINT) {
                SetTextColor(cd->hdc, g_pal.text);
                return CDRF_DODEFAULT;
            }
        }
    }
    return DefSubclassProc(hwnd, msg, wp, lp);
}

// ---------------------------------------------------------------------------
// Grid view
//
// Cards instead of table rows. The (hidden) list view stays the owner of
// the selection and focus: the grid reads and sets item states on it, so
// every action, the buttons and switching layouts work the same way.
// ---------------------------------------------------------------------------

static int g_gridScroll = 0;  // pixels
static int g_gridHover = -1;
static int g_gridAnchor = -1;  // shift-selection start
static bool g_gridTrackingMouse = false;

struct GridGeometry {
    int cols, cardW, cardH, gap, pad;
};

static GridGeometry GridGeom() {
    RECT rc;
    GetClientRect(g_grid, &rc);
    GridGeometry g;
    g.gap = Scale(8);
    g.pad = Scale(8);
    g.cardH = 2 * Scale(10) + g_lineH + Scale(3) + g_lineH + Scale(6) + 2 * g_lineH;
    int avail = std::max(0, (int)rc.right - 2 * g.pad);
    g.cols = std::max(1, (avail + g.gap) / (Scale(250) + g.gap));
    g.cardW = std::max(Scale(100), (avail - (g.cols - 1) * g.gap) / g.cols);
    return g;
}

static int GridContentHeight(const GridGeometry& g) {
    int rows = ((int)g_rows.size() + g.cols - 1) / g.cols;
    return rows ? 2 * g.pad + rows * g.cardH + (rows - 1) * g.gap : 0;
}

static RECT GridCardRect(const GridGeometry& g, int i) {
    int x = g.pad + (i % g.cols) * (g.cardW + g.gap);
    int y = g.pad + (i / g.cols) * (g.cardH + g.gap) - g_gridScroll;
    return {x, y, x + g.cardW, y + g.cardH};
}

static int GridHitTest(int x, int y) {
    GridGeometry g = GridGeom();
    int xx = x - g.pad, yy = y + g_gridScroll - g.pad;
    if (xx < 0 || yy < 0) return -1;
    if (xx % (g.cardW + g.gap) >= g.cardW || yy % (g.cardH + g.gap) >= g.cardH) return -1;
    int col = xx / (g.cardW + g.gap);
    if (col >= g.cols) return -1;
    int i = yy / (g.cardH + g.gap) * g.cols + col;
    return i < (int)g_rows.size() ? i : -1;
}

static void GridSetScroll(int pos) {
    GridGeometry g = GridGeom();
    RECT rc;
    GetClientRect(g_grid, &rc);
    int maxPos = std::max(0, GridContentHeight(g) - (int)rc.bottom);
    pos = std::clamp(pos, 0, maxPos);
    SCROLLINFO si{sizeof(si)};
    si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
    si.nMin = 0;
    si.nMax = std::max(0, GridContentHeight(g) - 1);
    si.nPage = (UINT)std::max(0L, rc.bottom);
    si.nPos = pos;
    SetScrollInfo(g_grid, SB_VERT, &si, TRUE);
    if (pos != g_gridScroll) {
        g_gridScroll = pos;
        InvalidateRect(g_grid, nullptr, FALSE);
    }
}

// The rows changed (filter, sort, data) or the grid was resized.
static void GridRefresh() {
    if (!g_grid) return;
    g_gridAnchor = -1;
    g_gridHover = -1;
    GridSetScroll(g_gridScroll);
    InvalidateRect(g_grid, nullptr, FALSE);
}

static void GridEnsureVisible(int i) {
    if (i < 0) return;
    GridGeometry g = GridGeom();
    RECT rc, r = GridCardRect(g, i);
    GetClientRect(g_grid, &rc);
    if (r.top < 0)
        GridSetScroll(g_gridScroll + r.top - g.pad);
    else if (r.bottom > rc.bottom)
        GridSetScroll(g_gridScroll + r.bottom - rc.bottom + g.pad);
}

static bool RowSelected(int i) { return (SendMessageW(g_list, LVM_GETITEMSTATE, i, LVIS_SELECTED) & LVIS_SELECTED) != 0; }

static void SetRowState(int i, UINT state, UINT mask) {
    LVITEMW it{};
    it.stateMask = mask;
    it.state = state;
    SendMessageW(g_list, LVM_SETITEMSTATE, i, (LPARAM)&it);
}

static int FocusedRow() { return (int)SendMessageW(g_list, LVM_GETNEXTITEM, (WPARAM)-1, LVNI_FOCUSED); }

// Click / keyboard selection, like a list view: plain = only this one,
// Ctrl = toggle it (keyboard: just move the focus), Shift = range from
// the anchor.
static void GridSelect(int i, bool ctrl, bool shift, bool fromKeyboard) {
    if (i < 0 || i >= (int)g_rows.size()) return;
    if (shift) {
        int anchor = g_gridAnchor >= 0 ? g_gridAnchor : std::max(0, FocusedRow());
        if (!ctrl) SetRowState(-1, 0, LVIS_SELECTED);
        for (int k = std::min(anchor, i); k <= std::max(anchor, i); k++) SetRowState(k, LVIS_SELECTED, LVIS_SELECTED);
        g_gridAnchor = anchor;
    } else if (ctrl) {
        if (!fromKeyboard) SetRowState(i, RowSelected(i) ? 0 : LVIS_SELECTED, LVIS_SELECTED);
        g_gridAnchor = i;
    } else {
        SetRowState(-1, 0, LVIS_SELECTED);
        SetRowState(i, LVIS_SELECTED, LVIS_SELECTED);
        g_gridAnchor = i;
    }
    SetRowState(i, LVIS_FOCUSED, LVIS_FOCUSED);
    GridEnsureVisible(i);
    InvalidateRect(g_grid, nullptr, FALSE);
}

static COLORREF Mix(COLORREF a, COLORREF b, int t) {  // t/255 of b
    return RGB((GetRValue(a) * (255 - t) + GetRValue(b) * t) / 255, (GetGValue(a) * (255 - t) + GetGValue(b) * t) / 255,
               (GetBValue(a) * (255 - t) + GetBValue(b) * t) / 255);
}

static wstring GroupDigits(long long v) {
    wstring s = std::to_wstring(v), r;
    for (size_t i = 0; i < s.size(); i++) {
        if (i && (s.size() - i) % 3 == 0) r += L',';
        r += s[i];
    }
    return r;
}

// The enable/disable checkbox of an installed mod's card, left of the name.
static RECT GridCheckRect(const RECT& card) {
    int size = Scale(16);
    int x = card.left + Scale(12), y = card.top + Scale(10) + (g_lineH + Scale(2) - size) / 2;
    return {x, y, x + size, y + size};
}

static bool GridHitCheck(int i, int x, int y) {
    if (i < 0 || !g_mods[g_rows[i]].installed) return false;
    RECT c = GridCheckRect(GridCardRect(GridGeom(), i));
    InflateRect(&c, Scale(4), Scale(4));  // a little easier to hit
    POINT pt{x, y};
    return PtInRect(&c, pt) != FALSE;
}

static bool g_gridHoverCheck = false;

static void GridDrawCheck(HDC dc, const RECT& c, bool checked, bool hot, COLORREF fill) {
    int radius = Scale(4);
    COLORREF border = checked ? g_pal.accent : Mix(fill, g_pal.text, hot ? 200 : 140);
    COLORREF inner = checked ? (hot ? Mix(g_pal.accent, g_pal.text, 40) : g_pal.accent)
                             : (hot ? Mix(fill, g_pal.text, 20) : fill);
    HPEN pen = CreatePen(PS_SOLID, 1, border);
    HGDIOBJ oldPen = SelectObject(dc, pen);
    HGDIOBJ oldBrush = SelectObject(dc, GetStockObject(DC_BRUSH));
    SetDCBrushColor(dc, inner);
    RoundRect(dc, c.left, c.top, c.right, c.bottom, radius, radius);
    SelectObject(dc, oldPen);
    DeleteObject(pen);
    if (checked) {
        // Check mark, in the colour that contrasts with the accent.
        COLORREF mark = g_dark ? RGB(0, 0, 0) : RGB(255, 255, 255);
        HPEN markPen = CreatePen(PS_SOLID, std::max(2, Scale(2)), mark);
        oldPen = SelectObject(dc, markPen);
        int w = c.right - c.left, h = c.bottom - c.top;
        POINT pts[3] = {{c.left + w * 22 / 100, c.top + h * 52 / 100},
                        {c.left + w * 42 / 100, c.top + h * 72 / 100},
                        {c.left + w * 78 / 100, c.top + h * 30 / 100}};
        Polyline(dc, pts, 3);
        SelectObject(dc, oldPen);
        DeleteObject(markPen);
    }
    SelectObject(dc, oldBrush);
}

static void GridDrawCard(HDC dc, const RECT& r, int i) {
    const Mod& m = g_mods[g_rows[i]];
    UINT state = (UINT)SendMessageW(g_list, LVM_GETITEMSTATE, i, LVIS_SELECTED | LVIS_FOCUSED);
    bool sel = state & LVIS_SELECTED;
    bool focus = (state & LVIS_FOCUSED) && GetFocus() == g_grid;
    bool hover = i == g_gridHover;

    COLORREF fill = g_pal.field;
    if (sel)
        fill = Mix(g_pal.field, g_pal.accent, g_dark ? 60 : 40);
    else if (hover)
        fill = Mix(g_pal.field, g_pal.text, g_dark ? 14 : 10);
    COLORREF border = sel || focus ? g_pal.accent : Mix(g_pal.field, g_pal.text, g_dark ? 40 : 50);

    HPEN pen = CreatePen(PS_SOLID, focus ? Scale(2) : 1, border);
    HGDIOBJ oldPen = SelectObject(dc, pen);
    HGDIOBJ oldBrush = SelectObject(dc, GetStockObject(DC_BRUSH));
    SetDCBrushColor(dc, fill);
    RoundRect(dc, r.left, r.top, r.right, r.bottom, Scale(10), Scale(10));
    SelectObject(dc, oldBrush);
    SelectObject(dc, oldPen);
    DeleteObject(pen);

    SetBkMode(dc, TRANSPARENT);
    int padX = Scale(12), padY = Scale(10);
    RECT in = {r.left + padX, r.top + padY, r.right - padX, r.bottom - padY};

    // Status badge, top right.
    COLORREF green = g_dark ? RGB(108, 203, 95) : RGB(16, 124, 16);
    wstring status = CellText(m, ColStatus);
    COLORREF statusColor = !m.installed ? g_pal.dimText : m.disabled ? g_pal.dimText : green;
    if (m.HasUpdate()) {
        status = L"Update";
        statusColor = g_pal.accent;
    }
    HGDIOBJ oldFont = SelectObject(dc, g_font);
    SIZE ts{};
    GetTextExtentPoint32W(dc, status.c_str(), (int)status.size(), &ts);
    RECT badge = {in.right - ts.cx - Scale(16), in.top, in.right, in.top + g_lineH + Scale(2)};
    SelectObject(dc, GetStockObject(NULL_PEN));
    SelectObject(dc, GetStockObject(DC_BRUSH));
    SetDCBrushColor(dc, Mix(fill, statusColor, g_dark ? 50 : 35));
    RoundRect(dc, badge.left, badge.top, badge.right, badge.bottom, g_lineH, g_lineH);
    SelectObject(dc, oldPen);
    SelectObject(dc, oldBrush);
    SetTextColor(dc, statusColor);
    DrawTextW(dc, status.c_str(), -1, &badge, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

    // Name.
    bool dim = m.installed && m.disabled;
    SelectObject(dc, g_boldFont);
    SetTextColor(dc, m.HasUpdate() ? g_pal.accent : dim ? g_pal.dimText : g_pal.text);
    RECT name = {in.left, in.top, badge.left - Scale(8), in.top + g_lineH + Scale(2)};
    if (m.installed) {
        RECT check = GridCheckRect(r);
        GridDrawCheck(dc, check, !m.disabled, hover && g_gridHoverCheck, fill);
        name.left = check.right + Scale(8);
    }
    wstring nameText = Widen(m.name);
    DrawTextW(dc, nameText.c_str(), -1, &name, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);

    // Version / author / users.
    SelectObject(dc, g_font);
    wstring meta;
    if (m.installed) {
        meta = L"v" + Widen(m.installedVersion);
        if (m.HasUpdate()) meta += L" \u2192 " + Widen(m.latestVersion);
        if (m.local) meta += L" (local)";
    } else if (!m.latestVersion.empty()) {
        meta = L"v" + Widen(m.latestVersion);
    }
    if (!m.author.empty()) meta += (meta.empty() ? L"by " : L"  \u00B7  by ") + Widen(m.author);
    if (m.inCatalog && m.users > 0)
        meta += L"  \u00B7  " + GroupDigits((long long)m.users) + (m.users == 1 ? L" user" : L" users");
    SetTextColor(dc, g_pal.dimText);
    RECT metaRc = {in.left, name.bottom + Scale(3), in.right, name.bottom + Scale(3) + g_lineH};
    DrawTextW(dc, meta.c_str(), -1, &metaRc, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);

    // Description, two lines.
    wstring desc = Widen(m.description);
    if (desc.empty()) desc = m.id;
    SetTextColor(dc, dim ? g_pal.dimText : Mix(g_pal.text, fill, 50));
    RECT descRc = {in.left, metaRc.bottom + Scale(6), in.right, metaRc.bottom + Scale(6) + 2 * g_lineH};
    DrawTextW(dc, desc.c_str(), -1, &descRc, DT_LEFT | DT_WORDBREAK | DT_EDITCONTROL | DT_END_ELLIPSIS | DT_NOPREFIX);
    SelectObject(dc, oldFont);
}

static void GridPaint(HDC dc, const RECT& rc) {
    SetDCBrushColor(dc, g_pal.bg);
    FillRect(dc, &rc, (HBRUSH)GetStockObject(DC_BRUSH));
    if (g_rows.empty()) {
        HGDIOBJ old = SelectObject(dc, g_font);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, g_pal.dimText);
        RECT r = rc;
        DrawTextW(dc, L"No mods to show.", -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        SelectObject(dc, old);
        return;
    }
    GridGeometry g = GridGeom();
    int firstRow = std::max(0, (g_gridScroll - g.pad) / (g.cardH + g.gap));
    for (int i = firstRow * g.cols; i < (int)g_rows.size(); i++) {
        RECT r = GridCardRect(g, i);
        if (r.top >= rc.bottom) break;
        if (r.bottom > 0) GridDrawCard(dc, r, i);
    }
}

static LRESULT CALLBACK GridProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(hwnd, &ps);
            RECT rc;
            GetClientRect(hwnd, &rc);
            HDC mem = CreateCompatibleDC(dc);
            HBITMAP bmp = CreateCompatibleBitmap(dc, std::max(1L, rc.right), std::max(1L, rc.bottom));
            HGDIOBJ old = SelectObject(mem, bmp);
            GridPaint(mem, rc);
            BitBlt(dc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
            SelectObject(mem, old);
            DeleteObject(bmp);
            DeleteDC(mem);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_SIZE:
            GridSetScroll(g_gridScroll);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case WM_VSCROLL: {
            SCROLLINFO si{sizeof(si)};
            si.fMask = SIF_ALL;
            GetScrollInfo(hwnd, SB_VERT, &si);
            GridGeometry g = GridGeom();
            int pos = g_gridScroll, step = g.cardH + g.gap;
            switch (LOWORD(wp)) {
                case SB_LINEUP: pos -= step / 2; break;
                case SB_LINEDOWN: pos += step / 2; break;
                case SB_PAGEUP: pos -= (int)si.nPage; break;
                case SB_PAGEDOWN: pos += (int)si.nPage; break;
                case SB_THUMBTRACK:
                case SB_THUMBPOSITION: pos = si.nTrackPos; break;
                case SB_TOP: pos = 0; break;
                case SB_BOTTOM: pos = INT_MAX / 2; break;
            }
            GridSetScroll(pos);
            return 0;
        }
        case WM_MOUSEWHEEL: {
            GridGeometry g = GridGeom();
            GridSetScroll(g_gridScroll - GET_WHEEL_DELTA_WPARAM(wp) * (g.cardH + g.gap) / WHEEL_DELTA);
            return 0;
        }
        case WM_MOUSEMOVE: {
            if (!g_gridTrackingMouse) {
                TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
                g_gridTrackingMouse = TrackMouseEvent(&tme);
            }
            int hit = GridHitTest(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
            bool onCheck = GridHitCheck(hit, GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
            if (hit != g_gridHover || onCheck != g_gridHoverCheck) {
                g_gridHover = hit;
                g_gridHoverCheck = onCheck;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            g_gridTrackingMouse = false;
            if (g_gridHover != -1) {
                g_gridHover = -1;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        case WM_LBUTTONDOWN:
        case WM_RBUTTONDOWN: {
            SetFocus(hwnd);
            int hit = GridHitTest(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
            bool ctrl = wp & MK_CONTROL, shift = wp & MK_SHIFT;
            if (msg == WM_LBUTTONDOWN && GridHitCheck(hit, GET_X_LPARAM(lp), GET_Y_LPARAM(lp))) {
                // The checkbox toggles just this mod; the selection stays.
                ToggleMod(g_mods[g_rows[hit]].id);
                return 0;
            }
            if (msg == WM_RBUTTONDOWN) {
                // Right-click on an unselected card selects just that one.
                if (hit >= 0 && !RowSelected(hit)) GridSelect(hit, false, false, false);
            } else if (hit >= 0) {
                GridSelect(hit, ctrl, shift, false);
            } else if (!ctrl && !shift) {
                SetRowState(-1, 0, LVIS_SELECTED);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_LBUTTONDBLCLK: {
            int hit = GridHitTest(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
            if (GridHitCheck(hit, GET_X_LPARAM(lp), GET_Y_LPARAM(lp)))
                ToggleMod(g_mods[g_rows[hit]].id);  // a fast second click on the checkbox
            else if (hit >= 0)
                ToggleSelected();
            return 0;
        }
        case WM_SETFOCUS:
        case WM_KILLFOCUS:
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case WM_GETDLGCODE:
            return DLGC_WANTARROWS;
        case WM_KEYDOWN: {
            int n = (int)g_rows.size();
            bool ctrl = GetKeyState(VK_CONTROL) & 0x8000, shift = GetKeyState(VK_SHIFT) & 0x8000;
            if (wp == VK_SPACE) {
                ToggleSelected();
                return 0;
            }
            if (wp == VK_DELETE) {
                if (!g_busy) DoUninstallSelected();
                return 0;
            }
            if (wp == 'A' && ctrl) {
                SetRowState(-1, LVIS_SELECTED, LVIS_SELECTED);
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (n == 0) break;
            GridGeometry g = GridGeom();
            RECT rc;
            GetClientRect(hwnd, &rc);
            int perPage = std::max(1, (int)rc.bottom / (g.cardH + g.gap)) * g.cols;
            int cur = FocusedRow(), next = -1;
            switch (wp) {
                case VK_LEFT: next = cur < 0 ? 0 : std::max(0, cur - 1); break;
                case VK_RIGHT: next = cur < 0 ? 0 : std::min(n - 1, cur + 1); break;
                case VK_UP: next = cur < 0 ? 0 : cur >= g.cols ? cur - g.cols : cur; break;
                case VK_DOWN: next = cur < 0 ? 0 : cur + g.cols < n ? cur + g.cols : cur; break;
                case VK_PRIOR: next = cur < 0 ? 0 : std::max(cur % g.cols, cur - perPage); break;
                case VK_NEXT: next = cur < 0 ? 0 : std::min(n - 1, cur + perPage); break;
                case VK_HOME: next = 0; break;
                case VK_END: next = n - 1; break;
            }
            if (next >= 0) {
                GridSelect(next, ctrl, shift, true);
                return 0;
            }
            break;
        }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static void SetLayoutMode(int mode) {
    mode = mode == LayoutGrid ? LayoutGrid : LayoutTable;
    bool hadFocus = GetFocus() == g_list || GetFocus() == g_grid;
    g_layout = mode;
    SaveSetting(L"Layout", (DWORD)mode);
    SendMessageW(g_layoutCombo, CB_SETCURSEL, mode, 0);
    HWND show = mode == LayoutGrid ? g_grid : g_list, hide = mode == LayoutGrid ? g_list : g_grid;
    ShowWindow(show, SW_SHOW);
    ShowWindow(hide, SW_HIDE);
    int focused = FocusedRow();
    if (mode == LayoutGrid) {
        GridRefresh();
        GridEnsureVisible(focused);
    } else if (focused >= 0) {
        SendMessageW(g_list, LVM_ENSUREVISIBLE, focused, FALSE);
    }
    if (hadFocus) SetFocus(show);
}

// Context menu of the table and the grid: the action buttons, sorting and
// the layout. pt is in screen coordinates, or -1,-1 from the keyboard.
static void ShowModMenu(HWND from, POINT pt) {
    if (pt.x == -1 && pt.y == -1) {
        RECT r{};
        int focused = FocusedRow();
        if (from == g_grid && focused >= 0) {
            r = GridCardRect(GridGeom(), focused);
        } else if (from == g_list && focused >= 0) {
            r.left = LVIR_BOUNDS;
            SendMessageW(g_list, LVM_GETITEMRECT, focused, (LPARAM)&r);
        }
        pt = {r.left + Scale(16), r.top + Scale(16)};
        ClientToScreen(from, &pt);
    }
    HMENU menu = CreatePopupMenu(), sort = CreatePopupMenu();
    for (int i = 0; i < BtnCount; i++) {
        if (!g_buttons[i]) continue;
        if (i == BtnInstall || i == BtnPage) AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        wstring text = i == BtnPage ? L"Mod &page (windhawk.net)"
                       : i == BtnWindhawk ? L"Open &Windhawk"
                                          : WindowTextOf(g_buttons[i]);
        AppendMenuW(menu, MF_STRING | (IsWindowEnabled(g_buttons[i]) ? 0 : MF_GRAYED), IDC_TOGGLE + i, text.c_str());
    }

    // Mod settings. Export and import need a single mod; reset takes several.
    const Mod* one = SelectedInstalledMod();
    bool hasSettings = one && !ReadModSettings(one->id).empty(), hasDefaults = false;
    for (auto& id : SelectedIds()) {
        const Mod* m = FindMod(id);
        SettingsList defaults;
        if (m && m->installed && LoadModDefaults(id, defaults)) {
            hasDefaults = true;
            break;
        }
    }
    auto addItem = [&](int cmdId, const wchar_t* text, bool enabled) {
        AppendMenuW(menu, MF_STRING | (enabled ? 0 : MF_GRAYED), cmdId, text);
    };
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    addItem(IDM_SETTINGS_EXPORT, L"E&xport settings...", hasSettings);
    addItem(IDM_SETTINGS_IMPORT, L"I&mport settings...", !g_busy && one && (hasSettings || hasDefaults));
    addItem(IDM_SETTINGS_RESET, L"&Reset settings to defaults...", !g_busy && hasDefaults);

    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    for (int c = 0; c < SortKeyCount; c++) {
        wstring text = SortKeyName(c);
        if (c == g_sortCol) text += g_sortAsc ? L"  (ascending)" : L"  (descending)";
        AppendMenuW(sort, MF_STRING, IDM_SORT_BASE + c, text.c_str());
    }
    CheckMenuRadioItem(sort, IDM_SORT_BASE, IDM_SORT_BASE + (int)SortKeyCount - 1, IDM_SORT_BASE + g_sortCol, MF_BYCOMMAND);
    AppendMenuW(menu, MF_POPUP, (UINT_PTR)sort, L"&Sort by");
    AppendMenuW(menu, MF_STRING, IDM_LAYOUT_TABLE, L"Ta&ble view");
    AppendMenuW(menu, MF_STRING, IDM_LAYOUT_GRID, L"&Grid view");
    CheckMenuRadioItem(menu, IDM_LAYOUT_TABLE, IDM_LAYOUT_GRID, IDM_LAYOUT_TABLE + g_layout, MF_BYCOMMAND);
    int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_hwnd, nullptr);
    DestroyMenu(menu);  // also destroys the submenu
    if (cmd) SendMessageW(g_hwnd, WM_COMMAND, (WPARAM)cmd, 0);
}

// ---------------------------------------------------------------------------
// Window
// ---------------------------------------------------------------------------

// ---------------------------------------------------------------------------
// Credit, at the right end of the status line, like in the other mods:
// "Created with <red heart> by DanRotaru", the name linking to the homepage.
// ---------------------------------------------------------------------------

static HWND g_credit;
static HFONT g_linkFont;  // g_font, underlined
static bool g_creditHot = false;
static const wchar_t kCreditUrl[] = L"https://dan13.me/?utm_source=windhawk-mod-manager";

struct CreditParts {
    wstring lead, heart, by, name;
    int leadW, heartW, byW, nameW;
    int Width() const { return leadW + heartW + byW + nameW; }
};

static CreditParts MeasureCredit(HDC dc) {
    CreditParts p{L"Created with ", wstring(1, (wchar_t)0x2665), L" by ", L"DanRotaru", 0, 0, 0, 0};
    auto width = [&](const wstring& s, HFONT f) {
        HGDIOBJ old = SelectObject(dc, f);
        SIZE sz{};
        GetTextExtentPoint32W(dc, s.c_str(), (int)s.size(), &sz);
        SelectObject(dc, old);
        return (int)sz.cx;
    };
    p.leadW = width(p.lead, g_font);
    p.heartW = width(p.heart, g_font);
    p.byW = width(p.by, g_font);
    p.nameW = width(p.name, g_linkFont);
    return p;
}

static int CreditWidth() {
    HDC dc = GetDC(g_credit);
    int w = MeasureCredit(dc).Width();
    ReleaseDC(g_credit, dc);
    return w;
}

// The link part (the name), in client coordinates; the text is right-aligned.
static RECT CreditLinkRect(HWND hwnd) {
    RECT rc;
    GetClientRect(hwnd, &rc);
    HDC dc = GetDC(hwnd);
    CreditParts p = MeasureCredit(dc);
    ReleaseDC(hwnd, dc);
    return {rc.right - p.nameW, rc.top, rc.right, rc.bottom};
}

static LRESULT CALLBACK CreditProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(hwnd, &ps);
            RECT rc;
            GetClientRect(hwnd, &rc);
            SetDCBrushColor(dc, g_pal.bg);
            FillRect(dc, &rc, (HBRUSH)GetStockObject(DC_BRUSH));
            SetBkMode(dc, TRANSPARENT);
            CreditParts p = MeasureCredit(dc);
            int x = rc.right - p.Width();
            auto draw = [&](const wstring& s, int w, HFONT f, COLORREF c) {
                RECT r = {x, rc.top, x + w, rc.bottom};
                HGDIOBJ old = SelectObject(dc, f);
                SetTextColor(dc, c);
                DrawTextW(dc, s.c_str(), (int)s.size(), &r, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
                SelectObject(dc, old);
                x += w;
            };
            draw(p.lead, p.leadW, g_font, g_pal.dimText);
            draw(p.heart, p.heartW, g_font, RGB(0xF0, 0x4A, 0x5E));
            draw(p.by, p.byW, g_font, g_pal.dimText);
            draw(p.name, p.nameW, g_linkFont, g_creditHot ? g_pal.accent : g_pal.dimText);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_SETCURSOR: {
            POINT pt;
            GetCursorPos(&pt);
            ScreenToClient(hwnd, &pt);
            RECT link = CreditLinkRect(hwnd);
            SetCursor(LoadCursorW(nullptr, PtInRect(&link, pt) ? IDC_HAND : IDC_ARROW));
            return TRUE;
        }
        case WM_MOUSEMOVE: {
            RECT link = CreditLinkRect(hwnd);
            POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            bool hot = PtInRect(&link, pt) != FALSE;
            if (hot != g_creditHot) {
                g_creditHot = hot;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
            TrackMouseEvent(&tme);
            return 0;
        }
        case WM_MOUSELEAVE:
            if (g_creditHot) {
                g_creditHot = false;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        case WM_LBUTTONUP: {
            RECT link = CreditLinkRect(hwnd);
            POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            if (PtInRect(&link, pt)) ShellExecuteW(g_hwnd, L"open", kCreditUrl, nullptr, nullptr, SW_SHOWNORMAL);
            return 0;
        }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static void ApplyFont() {
    if (g_font) DeleteObject(g_font);
    NONCLIENTMETRICSW ncm{};
    ncm.cbSize = sizeof(ncm);
    SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0, g_dpi);
    g_font = CreateFontIndirectW(&ncm.lfMessageFont);
    if (g_boldFont) DeleteObject(g_boldFont);
    LOGFONTW bold = ncm.lfMessageFont;
    bold.lfWeight = FW_SEMIBOLD;
    g_boldFont = CreateFontIndirectW(&bold);
    if (g_linkFont) DeleteObject(g_linkFont);
    LOGFONTW link = ncm.lfMessageFont;
    link.lfUnderline = TRUE;
    g_linkFont = CreateFontIndirectW(&link);
    HDC dc = GetDC(nullptr);
    HGDIOBJ old = SelectObject(dc, g_font);
    TEXTMETRICW tm{};
    GetTextMetricsW(dc, &tm);
    SelectObject(dc, old);
    ReleaseDC(nullptr, dc);
    g_lineH = tm.tmHeight + tm.tmExternalLeading;
    for (HWND h = GetWindow(g_hwnd, GW_CHILD); h; h = GetWindow(h, GW_HWNDNEXT))
        SendMessageW(h, WM_SETFONT, (WPARAM)g_font, TRUE);

    // The Windhawk button shows the Windhawk icon (the app's own, embedded
    // from app.ico), sized for the DPI.
    if (g_windhawkIcon) DestroyIcon(g_windhawkIcon);
    int iconSize = Scale(20);
    g_windhawkIcon = (HICON)LoadImageW(g_inst, MAKEINTRESOURCEW(1), IMAGE_ICON, iconSize, iconSize, 0);
    SendMessageW(g_buttons[BtnWindhawk], BM_SETIMAGE, IMAGE_ICON, (LPARAM)g_windhawkIcon);
}

// Moves every control in one batch, then repaints the whole window. Moving
// them one by one (with their old pixels copied along) left stale images of
// the moved controls (bottom buttons, Regex label) where they no longer were,
// so they looked cut off and didn't react to clicks.
static HDWP g_layoutDwp;

static void Place(HWND h, int x, int y, int w, int hgt, BOOL) {
    if (!h) return;
    if (g_layoutDwp)
        g_layoutDwp = DeferWindowPos(g_layoutDwp, h, nullptr, x, y, w, hgt,
                                     SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOCOPYBITS);
    if (!g_layoutDwp) SetWindowPos(h, nullptr, x, y, w, hgt, SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOCOPYBITS);
}

static void Layout() {
    g_layoutDwp = BeginDeferWindowPos(32);
    RECT rc;
    GetClientRect(g_hwnd, &rc);
    int statusH = Scale(24);
    // Status text on the left, the credit on the right (the status text
    // gets an ellipsis before it would run into the credit).
    int creditW = CreditWidth(), creditX = rc.right - Scale(10) - creditW;
    Place(g_credit, creditX, rc.bottom - statusH, creditW, statusH, TRUE);
    Place(g_status, 0, rc.bottom - statusH, std::max(0, creditX - Scale(12)), statusH, TRUE);
    int m = Scale(10), gap = Scale(8), rowH = Scale(28);
    int w = rc.right, h = rc.bottom - statusH;

    // Row 1: [search........] [x] Regex  [view]  [Refresh]
    // (The checkbox has no text of its own: a themed checkbox ignores the
    // text colour, which would leave black text in dark mode.)
    int boxW = Scale(18), regexW = Scale(52), viewW = Scale(190), refreshW = Scale(110);
    int x = m, y = m;
    int searchW = std::max(Scale(120), w - 2 * m - boxW - regexW - viewW - refreshW - 3 * gap);
    Place(g_search, x, y + Scale(1), searchW, rowH - Scale(2), TRUE);
    x += searchW + gap;
    Place(g_regex, x, y, boxW, rowH, TRUE);
    x += boxW;
    Place(g_regexLabel, x, y + Scale(6), regexW, rowH - Scale(6), TRUE);
    x += regexW + gap;
    Place(g_view, x, y + Scale(2), viewW, Scale(300), TRUE);
    x += viewW + gap;
    Place(g_refresh, x, y, refreshW, rowH, TRUE);

    // Row 2: Author: [box]  Sort by: [combo]  Source: [combo]  Layout: [combo]    Theme: [combo]
    // The author box takes the width that's left (within limits).
    y += rowH + Scale(6);
    int labelW = Scale(50), sourceW = Scale(120), layoutLabelW = Scale(52), layoutW = Scale(80);
    int themeW = Scale(96), themeLabelW = Scale(52), sp = Scale(14);
    int sortLabelW = Scale(52), sortW = Scale(120);
    int fixed = 2 * labelW + sortLabelW + sortW + sourceW + layoutLabelW + layoutW + themeLabelW + themeW + 4 * sp;
    int authorW = std::clamp(w - 2 * m - fixed, Scale(150), Scale(280));
    x = m;
    Place(g_authorLabel, x, y + Scale(6), labelW, rowH - Scale(6), TRUE);
    x += labelW;
    Place(g_author, x, y + Scale(2), authorW, Scale(400), TRUE);
    x += authorW + sp;
    Place(g_sortLabel, x, y + Scale(6), sortLabelW, rowH - Scale(6), TRUE);
    x += sortLabelW;
    Place(g_sort, x, y + Scale(2), sortW, Scale(300), TRUE);
    x += sortW + sp;
    Place(g_sourceLabel, x, y + Scale(6), labelW, rowH - Scale(6), TRUE);
    x += labelW;
    Place(g_source, x, y + Scale(2), sourceW, Scale(300), TRUE);
    x += sourceW + sp;
    Place(g_layoutLabel, x, y + Scale(6), layoutLabelW, rowH - Scale(6), TRUE);
    x += layoutLabelW;
    Place(g_layoutCombo, x, y + Scale(2), layoutW, Scale(300), TRUE);
    // Theme: [combo], on the right.
    x = std::max(x + layoutW + sp, w - m - themeW - themeLabelW);
    Place(g_themeLabel, x, y + Scale(6), themeLabelW, rowH - Scale(6), TRUE);
    Place(g_theme, x + themeLabelW, y + Scale(2), themeW, Scale(300), TRUE);

    int btnY = h - m - rowH;
    int listY = y + rowH + Scale(6);
    int listW = std::max(0, w - 2 * m), listH = std::max(0, btnY - gap - listY);
    Place(g_list, m, listY, listW, listH, TRUE);
    Place(g_grid, m, listY, listW, listH, TRUE);

    // [Mod page][Windhawk icon] on the right.
    static const int widths[BtnCount] = {100, 90, 100, 90, 100, 90, 100, 34};
    x = m;
    for (int i = 0; i < BtnCount; i++) {
        if (!g_buttons[i]) continue;
        int bw = Scale(widths[i]);
        if (i == BtnPage) x = std::max(x, w - m - bw - Scale(6) - Scale(widths[BtnWindhawk]));
        Place(g_buttons[i], x, btnY, bw, rowH, TRUE);
        x += bw + Scale(6);
        if (i == BtnToggle || i == BtnUpdateAll) x += Scale(12);
    }
    if (g_layoutDwp) EndDeferWindowPos(g_layoutDwp);
    g_layoutDwp = nullptr;
    RedrawWindow(g_hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
}

static HWND MakeCombo(HWND parent, int id, std::initializer_list<const wchar_t*> items,
                      DWORD type = CBS_DROPDOWNLIST) {
    HWND c = CreateWindowExW(0, WC_COMBOBOXW, L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | type,
                             0, 0, 0, 0, parent, (HMENU)(INT_PTR)id, g_inst, nullptr);
    for (auto s : items) SendMessageW(c, CB_ADDSTRING, 0, (LPARAM)s);
    SendMessageW(c, CB_SETCURSEL, 0, 0);
    return c;
}

static void CreateControls(HWND hwnd) {
    g_search = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                               0, 0, 0, 0, hwnd, (HMENU)IDC_SEARCH, g_inst, nullptr);
    SendMessageW(g_search, EM_SETCUEBANNER, TRUE, (LPARAM)L"Search name, id, description, author  (Ctrl+F)");
    g_regex = CreateWindowExW(0, L"BUTTON", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX, 0, 0, 0, 0,
                              hwnd, (HMENU)IDC_REGEX, g_inst, nullptr);
    g_regexLabel = CreateWindowExW(0, L"STATIC", L"Regex", WS_CHILD | WS_VISIBLE | SS_NOTIFY, 0, 0, 0, 0, hwnd,
                                   (HMENU)IDC_REGEX_LABEL, g_inst, nullptr);
    g_view = MakeCombo(hwnd, IDC_VIEW, {L"Installed mods", L"Enabled mods", L"Disabled mods", L"Updates available",
                                          L"All mods (online catalog)"});
    g_refresh = CreateWindowExW(0, L"BUTTON", L"Refresh (F5)", WS_CHILD | WS_VISIBLE | WS_TABSTOP, 0, 0, 0, 0, hwnd,
                                (HMENU)IDC_REFRESH, g_inst, nullptr);

    g_authorLabel = CreateWindowExW(0, L"STATIC", L"Author:", WS_CHILD | WS_VISIBLE, 0, 0, 0, 0, hwnd,
                                    (HMENU)IDC_AUTHOR_LABEL, g_inst, nullptr);
    // Editable: typing filters the list (and the mods).
    g_author = MakeCombo(hwnd, IDC_AUTHOR, {kAllAuthors}, CBS_DROPDOWN | CBS_AUTOHSCROLL);
    SetWindowTextW(g_author, L"");
    SendMessageW(g_author, CB_SETCUEBANNER, 0, (LPARAM)L"All authors (type to filter)");
    g_sortLabel = CreateWindowExW(0, L"STATIC", L"Sort by:", WS_CHILD | WS_VISIBLE, 0, 0, 0, 0, hwnd,
                                  (HMENU)IDC_SORT_LABEL, g_inst, nullptr);
    g_sort = MakeCombo(hwnd, IDC_SORT, {});
    for (auto& s : kSortItems) SendMessageW(g_sort, CB_ADDSTRING, 0, (LPARAM)s.text);
    g_sourceLabel = CreateWindowExW(0, L"STATIC", L"Source:", WS_CHILD | WS_VISIBLE, 0, 0, 0, 0, hwnd,
                                    (HMENU)IDC_SOURCE_LABEL, g_inst, nullptr);
    g_source = MakeCombo(hwnd, IDC_SOURCE, {L"Local and online", L"Local only", L"Online only"});
    g_themeLabel = CreateWindowExW(0, L"STATIC", L"Theme:", WS_CHILD | WS_VISIBLE, 0, 0, 0, 0, hwnd,
                                   (HMENU)IDC_THEME_LABEL, g_inst, nullptr);
    g_theme = MakeCombo(hwnd, IDC_THEME, {L"System", L"Light", L"Dark"});
    SendMessageW(g_theme, CB_SETCURSEL, g_themeMode, 0);
    g_layoutLabel = CreateWindowExW(0, L"STATIC", L"Layout:", WS_CHILD | WS_VISIBLE, 0, 0, 0, 0, hwnd,
                                    (HMENU)IDC_LAYOUT_LABEL, g_inst, nullptr);
    g_layoutCombo = MakeCombo(hwnd, IDC_LAYOUT, {L"Table", L"Grid"});

    g_list = CreateWindowExW(0, WC_LISTVIEWW, L"",
                             WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_OWNERDATA |
                                 LVS_SHOWSELALWAYS,
                             0, 0, 0, 0, hwnd, (HMENU)IDC_LIST, g_inst, nullptr);
    SendMessageW(g_list, LVM_SETEXTENDEDLISTVIEWSTYLE, 0,
                 LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP | LVS_EX_INFOTIP |
                     LVS_EX_HEADERDRAGDROP);  // columns can be reordered by dragging
    SetWindowSubclass(g_list, ListSubclassProc, 1, 0);

    struct {
        int width;
        int fmt;
    } cols[ColCount] = {{220, LVCFMT_LEFT}, {190, LVCFMT_LEFT}, {70, LVCFMT_LEFT},  {110, LVCFMT_LEFT},
                        {90, LVCFMT_LEFT},  {70, LVCFMT_RIGHT}, {130, LVCFMT_LEFT}, {380, LVCFMT_LEFT}};
    for (int i = 0; i < ColCount; i++) {
        LVCOLUMNW c{};
        c.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT;
        c.pszText = (LPWSTR)kColNames[i];
        c.cx = Scale(cols[i].width);
        c.fmt = cols[i].fmt;
        SendMessageW(g_list, LVM_INSERTCOLUMNW, i, (LPARAM)&c);
    }

    g_grid = CreateWindowExW(0, L"WindhawkModManagerGrid", L"", WS_CHILD | WS_TABSTOP | WS_VSCROLL, 0, 0, 0, 0, hwnd,
                             (HMENU)IDC_GRID, g_inst, nullptr);

    const wchar_t* labels[BtnCount] = {L"&Toggle", L"&Update", L"Update &all", L"&Install", L"Uninstall",
                                       L"Build...", L"Mod &page", L""};
    for (int i = 0; i < BtnCount; i++) {
        if (i == BtnBuild && !g_buildMode) continue;
        g_buttons[i] = CreateWindowExW(0, L"BUTTON", labels[i],
                                       WS_CHILD | WS_VISIBLE | WS_TABSTOP | (i == BtnWindhawk ? BS_ICON : 0), 0, 0, 0, 0, hwnd,
                                       (HMENU)(INT_PTR)(IDC_TOGGLE + i), g_inst, nullptr);
    }

    g_tooltip = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX, 0, 0,
                                0, 0, hwnd, nullptr, g_inst, nullptr);
    struct {
        HWND h;
        const wchar_t* text;
    } tips[] = {{g_buttons[BtnBuild], L"Compile and deploy mods from the repo"},
                {g_buttons[BtnPage], L"Open the selected mod on windhawk.net"},
                {g_buttons[BtnWindhawk], L"Open Windhawk"}};
    for (auto& t : tips) {
        if (!t.h) continue;
        TTTOOLINFOW ti{sizeof(ti)};
        ti.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
        ti.hwnd = hwnd;
        ti.uId = (UINT_PTR)t.h;
        ti.lpszText = (LPWSTR)t.text;
        SendMessageW(g_tooltip, TTM_ADDTOOLW, 0, (LPARAM)&ti);
    }

    // A plain static as the status line (the status bar control has no dark style).
    g_status = CreateWindowExW(0, L"STATIC", L"",
                               WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX | SS_ENDELLIPSIS | SS_CENTERIMAGE, 0, 0, 0, 0,
                               hwnd, (HMENU)IDC_STATUS, g_inst, nullptr);
    g_credit = CreateWindowExW(0, L"WindhawkModManagerCredit", L"", WS_CHILD | WS_VISIBLE, 0, 0, 0, 0, hwnd,
                               (HMENU)IDC_CREDIT, g_inst, nullptr);
    TTTOOLINFOW ti{sizeof(ti)};
    ti.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
    ti.hwnd = hwnd;
    ti.uId = (UINT_PTR)g_credit;
    ti.lpszText = (LPWSTR)L"Developer homepage";
    SendMessageW(g_tooltip, TTM_ADDTOOLW, 0, (LPARAM)&ti);
    ApplyFont();
}

// Search, filters and sorting are saved on exit and restored on start
// (theme, layout and the window placement are saved separately).
// Table columns: order (dragged) and widths, saved as "2,0,1,..." and
// widths in 96-DPI units.
static wstring JoinInts(const int* v, int n) {
    wstring r;
    for (int i = 0; i < n; i++) r += (i ? L"," : L"") + std::to_wstring(v[i]);
    return r;
}

static int SplitInts(const wstring& s, int* out, int max) {
    int n = 0;
    size_t pos = 0;
    while (n < max && pos <= s.size()) {
        size_t comma = s.find(L',', pos);
        wstring part = s.substr(pos, comma == wstring::npos ? wstring::npos : comma - pos);
        if (part.empty() || part.find_first_not_of(L"0123456789") != wstring::npos || part.size() > 6) return -1;
        out[n++] = std::stoi(part);
        if (comma == wstring::npos) break;
        pos = comma + 1;
    }
    return n;
}

static void SaveColumns() {
    int order[ColCount], widths[ColCount];
    if (!SendMessageW(g_list, LVM_GETCOLUMNORDERARRAY, ColCount, (LPARAM)order)) return;
    for (int c = 0; c < ColCount; c++)
        widths[c] = MulDiv((int)SendMessageW(g_list, LVM_GETCOLUMNWIDTH, c, 0), 96, (int)g_dpi);
    SaveSettingStr(L"ColumnOrder", JoinInts(order, ColCount));
    SaveSettingStr(L"ColumnWidths", JoinInts(widths, ColCount));
}

static void RestoreColumns() {
    int order[ColCount], widths[ColCount];
    if (SplitInts(LoadSettingStr(L"ColumnOrder"), order, ColCount) == ColCount) {
        // Must be a permutation of 0..ColCount-1.
        bool seen[ColCount] = {};
        bool valid = true;
        for (int v : order) {
            valid = valid && v >= 0 && v < ColCount && !seen[v];
            if (valid) seen[v] = true;
        }
        if (valid) SendMessageW(g_list, LVM_SETCOLUMNORDERARRAY, ColCount, (LPARAM)order);
    }
    if (SplitInts(LoadSettingStr(L"ColumnWidths"), widths, ColCount) == ColCount)
        for (int c = 0; c < ColCount; c++)
            if (widths[c] > 0 && widths[c] < 5000) SendMessageW(g_list, LVM_SETCOLUMNWIDTH, c, Scale(widths[c]));
}

static void SaveFilters() {
    SaveColumns();
    SaveSettingStr(L"Search", WindowTextOf(g_search));
    SaveSetting(L"Regex", SendMessageW(g_regex, BM_GETCHECK, 0, 0) == BST_CHECKED);
    SaveSetting(L"View", (DWORD)std::max(0, CurSel(g_view)));
    SaveSetting(L"Source", (DWORD)std::max(0, CurSel(g_source)));
    SaveSettingStr(L"Author", g_authorFilter);
    SaveSetting(L"SortColumn", (DWORD)g_sortCol);
    SaveSetting(L"SortAscending", g_sortAsc);
}

static void RestoreFilters() {
    g_authorUpdating = true;  // no filtering while the controls are set up
    SetWindowTextW(g_author, LoadSettingStr(L"Author").c_str());
    SetAuthorFilter(WindowTextOf(g_author));
    g_authorUpdating = false;
    SendMessageW(g_regex, BM_SETCHECK, LoadSetting(L"Regex", 0) ? BST_CHECKED : BST_UNCHECKED, 0);
    DWORD view = LoadSetting(L"View", ViewInstalled), source = LoadSetting(L"Source", SourceAll);
    SendMessageW(g_view, CB_SETCURSEL, view < ViewCount ? view : ViewInstalled, 0);
    SendMessageW(g_source, CB_SETCURSEL, source <= SourceOnline ? source : SourceAll, 0);
    DWORD col = LoadSetting(L"SortColumn", ColName);
    g_sortCol = col < SortKeyCount ? (int)col : ColName;
    g_sortAsc = LoadSetting(L"SortAscending", 1) != 0;
    RestoreColumns();
    SetWindowTextW(g_search, LoadSettingStr(L"Search").c_str());
}

// ---------------------------------------------------------------------------
// Build window (only when the exe is inside a repo with build\build.ps1)
//
// The GUI version of the repo's build.bat: lists the mod folders and runs
// build\build.ps1 for the picked ones, one after another. The app is already
// elevated, so build.ps1 deploys directly, without its deploy task or a UAC
// prompt.
//
// The repo is watched while the window exists. Windhawk keeps a copy of each
// installed mod's source in ModsSource, so a mod whose source differs from
// that copy has changes that aren't built yet: those are marked and checked
// by themselves.
//
// build.ps1 deploys as local@<id> by default. If only the published <id> is
// installed, that would add a second copy running next to it, so "Update
// installed copy" (on by default) passes the installed id instead.
// ---------------------------------------------------------------------------

enum { IDC_B_LIST = 400, IDC_B_BUILD, IDC_B_STOP, IDC_B_RELEASE, IDC_B_RELEASE_LABEL, IDC_B_COMPILEONLY,
       IDC_B_COMPILEONLY_LABEL, IDC_B_NOPCH, IDC_B_NOPCH_LABEL, IDC_B_INPLACE,
       IDC_B_INPLACE_LABEL, IDC_B_LOG, IDC_B_STATUS };
// OUTPUT: lp = wstring* (whole lines). BEGIN: wp = index into g_buildMods.
// END: wp = index, lp = exit code. DONE: the whole queue ended.
// FILES: something changed in the repo.
enum { WM_APP_BUILD_OUTPUT = WM_APP + 50, WM_APP_BUILD_BEGIN, WM_APP_BUILD_END, WM_APP_BUILD_DONE,
       WM_APP_BUILD_FILES };
enum { TIMER_BUILD_FILES = 1 };
enum BuildCol { BColMod, BColVersion, BColName, BColSource, BColResult, BColCount };
enum class SourceState { NotInstalled, Changed, UpToDate };
enum class BuildState { None, Queued, Building, Ok, Failed, Stopped };

struct BuildMod {
    wstring folder, name, version;
    wstring path;  // full path of the .wh.cpp, shown when hovering the mod
    SourceState source = SourceState::NotInstalled;
    wstring installedId;  // local@<id> or <id>; empty if neither is installed
    BuildState state = BuildState::None;
    wstring status;
};

static HWND g_buildWnd, g_bList, g_bBuild, g_bStop, g_bRelease, g_bReleaseLabel, g_bCompileOnly,
    g_bCompileOnlyLabel, g_bNoPch, g_bNoPchLabel, g_bInPlace, g_bInPlaceLabel, g_bLog, g_bStatus;
static HFONT g_bFont, g_bLogFont;
static UINT g_bDpi = 96;  // the window can be on another monitor than the main one
static wstring g_buildRepo;
static std::vector<BuildMod> g_buildMods;
static bool g_buildFilling = false;  // set while the list is filled from code
static bool g_buildCompileOnly = false;  // options of the running build
static ULONGLONG g_buildStarted = 0;
static int g_buildTotal = 0, g_buildOk = 0, g_buildFailed = 0;
static HANDLE g_buildJob;  // holds build.ps1 and its compilers, so Stop ends them all
static std::atomic<bool> g_buildCancel{false};

static int BScale(int v) { return MulDiv(v, (int)g_bDpi, 96); }

// The repo is the closest folder above the exe with build\build.ps1; empty if
// there's none. The current folder doesn't count: it depends on how the app
// was started (a shortcut's "Start in"), and the script runs as administrator.
static wstring FindBuildRepo() {
    wchar_t exe[MAX_PATH * 4];
    DWORD n = GetModuleFileNameW(nullptr, exe, _countof(exe));
    if (!n || n >= _countof(exe)) return {};
    for (wstring dir = ParentDir(exe); !dir.empty(); dir = ParentDir(dir))
        if (FileExists(dir + L"\\build\\build.ps1")) return dir;
    return {};
}

static const wchar_t* SourceStateText(SourceState s) {
    return s == SourceState::Changed ? L"Changed" : s == SourceState::UpToDate ? L"Up to date" : L"Not installed";
}

static bool IsModInstalled(const wstring& id) {
    HKEY key;
    if (RegOpenKeyExW(g_cfg.regRoot, (g_cfg.modsKey + L"\\" + id).c_str(), 0, KEY_READ, &key) != ERROR_SUCCESS)
        return false;
    RegCloseKey(key);
    return true;
}

// Same rules as build\menu.ps1: a folder with <folder>.wh.cpp, or any *.wh.cpp.
static std::vector<BuildMod> FindBuildMods(const wstring& repo) {
    std::vector<BuildMod> mods;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((repo + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return mods;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || fd.cFileName[0] == L'.') continue;
        wstring dir = repo + L"\\" + fd.cFileName;
        wstring src = dir + L"\\" + fd.cFileName + L".wh.cpp";
        if (!FileExists(src)) {
            WIN32_FIND_DATAW sf;
            HANDLE s = FindFirstFileW((dir + L"\\*.wh.cpp").c_str(), &sf);
            if (s == INVALID_HANDLE_VALUE) continue;
            src = dir + L"\\" + sf.cFileName;
            FindClose(s);
        }
        string text;
        ReadFileBytes(src, text);
        ModMetadata meta = ParseMetadata(text);
        BuildMod m;
        m.folder = fd.cFileName;
        m.path = src;
        m.name = Widen(meta.name);
        m.version = Widen(meta.version);
        wstring id = Widen(meta.id);
        for (auto& candidate : {L"local@" + id, id}) {
            if (id.empty() || !IsModInstalled(candidate)) continue;
            m.installedId = candidate;
            string installed;
            LoadModSource(candidate, installed);
            // Line endings can differ in a published copy.
            for (string* t : {&installed, &text}) t->erase(std::remove(t->begin(), t->end(), '\r'), t->end());
            m.source = installed == text ? SourceState::UpToDate : SourceState::Changed;
            break;
        }
        mods.push_back(std::move(m));
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    std::sort(mods.begin(), mods.end(),
              [](const BuildMod& a, const BuildMod& b) { return _wcsicmp(a.folder.c_str(), b.folder.c_str()) < 0; });
    return mods;
}

static bool BuildChecked(int i) {
    return (SendMessageW(g_bList, LVM_GETITEMSTATE, i, LVIS_STATEIMAGEMASK) & LVIS_STATEIMAGEMASK) ==
           INDEXTOSTATEIMAGEMASK(2);
}

static void BuildSetChecked(int i, bool on) {
    LVITEMW it{};
    it.stateMask = LVIS_STATEIMAGEMASK;
    it.state = INDEXTOSTATEIMAGEMASK(on ? 2 : 1);
    SendMessageW(g_bList, LVM_SETITEMSTATE, i, (LPARAM)&it);
}

static void BuildSetText(int row, int col, const wstring& text) {
    LVITEMW it{};
    it.iSubItem = col;
    it.pszText = (LPWSTR)text.c_str();
    SendMessageW(g_bList, LVM_SETITEMTEXTW, row, (LPARAM)&it);
}

static void BuildSetState(int i, BuildState state, const wstring& text) {
    g_buildMods[i].state = state;
    g_buildMods[i].status = text;
    BuildSetText(i, BColResult, text);
    SendMessageW(g_bList, LVM_REDRAWITEMS, i, i);
}

static void BuildUpdateButtons() {
    bool running = g_buildJob != nullptr;
    int checked = 0;
    for (int i = 0; i < (int)g_buildMods.size(); i++) checked += BuildChecked(i);
    SetWindowTextW(g_bBuild, checked > 1 ? (L"&Build (" + std::to_wstring(checked) + L")").c_str() : L"&Build");
    EnableWindow(g_bBuild, !running && checked > 0);
    EnableWindow(g_bStop, running && !g_buildCancel);
    for (HWND h : {g_bRelease, g_bReleaseLabel, g_bCompileOnly, g_bCompileOnlyLabel, g_bNoPch, g_bNoPchLabel,
                   g_bInPlace, g_bInPlaceLabel})
        EnableWindow(h, !running);
}

static void BuildShowHint() {
    int changed = 0;
    wstring names;
    for (auto& m : g_buildMods) {
        if (m.source != SourceState::Changed) continue;
        names += (changed++ ? L", " : L"") + m.folder;
    }
    wstring s = changed ? L"Changed since installed: " + names
                        : L"No changes to build. Click mods to pick them, double-click to build one.";
    SetWindowTextW(g_bStatus, s.c_str());
}

// Reads the mods again (a source was edited or deployed, a mod added),
// keeping the checks and results. A mod that became "changed" gets checked,
// one that got deployed unchecked. Leaves the list alone if nothing changed.
static void BuildReloadMods() {
    if (g_buildJob) return;
    std::vector<BuildMod> mods = FindBuildMods(g_buildRepo);
    bool same = std::equal(mods.begin(), mods.end(), g_buildMods.begin(), g_buildMods.end(),
                           [](const BuildMod& a, const BuildMod& b) {
                               return a.folder == b.folder && a.path == b.path && a.name == b.name && a.version == b.version &&
                                      a.source == b.source && a.installedId == b.installedId;
                           });
    if (same) return;
    std::set<wstring> checked;
    for (auto& m : mods)
        if (m.source == SourceState::Changed) checked.insert(m.folder);
    for (int i = 0; i < (int)g_buildMods.size(); i++) {
        const BuildMod& old = g_buildMods[i];
        for (auto& m : mods) {
            if (m.folder != old.folder) continue;
            m.state = old.state;
            m.status = old.status;
            // Same state as before: the user's choice stays.
            if (m.source == old.source) {
                if (BuildChecked(i)) checked.insert(m.folder);
                else checked.erase(m.folder);
            }
        }
    }
    g_buildFilling = true;
    SendMessageW(g_bList, WM_SETREDRAW, FALSE, 0);
    SendMessageW(g_bList, LVM_DELETEALLITEMS, 0, 0);
    g_buildMods = std::move(mods);
    for (int i = 0; i < (int)g_buildMods.size(); i++) {
        const BuildMod& m = g_buildMods[i];
        LVITEMW it{};
        it.mask = LVIF_TEXT;
        it.iItem = i;
        it.pszText = (LPWSTR)m.folder.c_str();
        SendMessageW(g_bList, LVM_INSERTITEMW, 0, (LPARAM)&it);
        BuildSetText(i, BColVersion, m.version);
        BuildSetText(i, BColName, m.name);
        BuildSetText(i, BColSource, SourceStateText(m.source));
        BuildSetText(i, BColResult, m.status);
        BuildSetChecked(i, checked.count(m.folder) != 0);
    }
    SendMessageW(g_bList, WM_SETREDRAW, TRUE, 0);
    g_buildFilling = false;
    BuildUpdateButtons();
    BuildShowHint();
}

// Tells the window when files in the repo change, until the app exits.
static void StartBuildWatcher(HWND hwnd, const wstring& repo) {
    std::thread([hwnd, repo] {
        HANDLE h = FindFirstChangeNotificationW(
            repo.c_str(), TRUE,
            FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME | FILE_NOTIFY_CHANGE_LAST_WRITE);
        if (h == INVALID_HANDLE_VALUE) return;
        while (WaitForSingleObject(h, INFINITE) == WAIT_OBJECT_0) {
            if (!PostMessageW(hwnd, WM_APP_BUILD_FILES, 0, 0) && !IsWindow(hwnd)) break;
            Sleep(200);  // changes come in bursts
            if (!FindNextChangeNotification(h)) break;
        }
        FindCloseChangeNotification(h);
    }).detach();
}

// Appends a line to the output, coloured by what it says.
static void BuildLogLine(const wstring& line, bool heading = false) {
    auto has = [&](const wchar_t* s) { return line.find(s) != wstring::npos; };
    COLORREF green = g_dark ? RGB(108, 203, 95) : RGB(16, 124, 16);
    COLORREF red = g_dark ? RGB(255, 120, 110) : RGB(196, 43, 28);
    COLORREF yellow = g_dark ? RGB(240, 200, 90) : RGB(140, 95, 0);
    COLORREF color = g_pal.text;
    if (heading) color = g_pal.accent;
    else if (has(L"error:") || has(L" failed") || has(L"Exception:")) color = red;
    else if (has(L"warning:")) color = yellow;
    else if (line.rfind(L"  ok (", 0) == 0 || line.rfind(L"Deployed ", 0) == 0) color = green;

    CHARRANGE end{-1, -1};
    SendMessageW(g_bLog, EM_EXSETSEL, 0, (LPARAM)&end);
    CHARFORMAT2W cf{};
    cf.cbSize = sizeof(cf);
    cf.dwMask = CFM_COLOR;
    cf.crTextColor = color;
    SendMessageW(g_bLog, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&cf);
    SendMessageW(g_bLog, EM_REPLACESEL, FALSE, (LPARAM)(line + L"\r\n").c_str());
    SendMessageW(g_bLog, WM_VSCROLL, SB_BOTTOM, 0);
}

// Removes the colour codes clang is told to print (ESC [ ... letter).
static string StripAnsi(const string& s) {
    string r;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '\x1b' && i + 1 < s.size() && s[i + 1] == '[') {
            i += 2;
            while (i < s.size() && !(s[i] >= '@' && s[i] <= '~')) i++;
        } else if (s[i] != '\r') {
            r += s[i];
        }
    }
    return r;
}

static wstring PsQuote(const wstring& s) {  // PowerShell '...' string
    wstring r = L"'";
    for (wchar_t c : s) {
        if (c == L'\'') r += c;
        r += c;
    }
    return r + L"'";
}

// Runs build.ps1 for one mod and posts its output. Returns the exit code.
static DWORD RunBuildScript(HWND hwnd, HANDLE job, const wstring& repo, const wstring& folder, const wstring& options) {
    auto fail = [&](const wchar_t* what) {
        PostMessageW(hwnd, WM_APP_BUILD_OUTPUT, 0,
                     (LPARAM) new wstring(wstring(what) + L" failed: " + ErrorText(GetLastError())));
        return (DWORD)1;
    };

    // pwsh if installed, else Windows PowerShell, like build.bat. Only PATH
    // is searched, not the current folder.
    wchar_t shell[MAX_PATH * 2];
    wstring path = ExpandEnv(L"%SystemRoot%\\System32\\WindowsPowerShell\\v1.0\\powershell.exe");
    std::vector<wchar_t> env(32768);
    DWORD n = GetEnvironmentVariableW(L"PATH", env.data(), (DWORD)env.size());
    if (n && n < env.size()) {
        n = SearchPathW(env.data(), L"pwsh.exe", nullptr, _countof(shell), shell, nullptr);
        if (n && n < _countof(shell)) path = shell;
    }
    // No double quotes inside the command: it's passed in a pair of them.
    wstring cmd = L"\"" + path + L"\" -NoProfile -NonInteractive -ExecutionPolicy Bypass -Command \"" +
                  L"[Console]::OutputEncoding = [Text.UTF8Encoding]::new($false); try { & " +
                  PsQuote(repo + L"\\build\\build.ps1") + L" " + PsQuote(folder) + options +
                  L"; exit $LASTEXITCODE } catch { Write-Host ('Build failed: ' + $_); exit 1 }\"";

    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE readEnd, writeEnd;
    if (!CreatePipe(&readEnd, &writeEnd, &sa, 0)) return fail(L"Creating a pipe");
    SetHandleInformation(readEnd, HANDLE_FLAG_INHERIT, 0);
    HANDLE nul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
    STARTUPINFOW si{sizeof(si)};
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = nul;
    si.hStdOutput = si.hStdError = writeEnd;
    PROCESS_INFORMATION pi{};
    BOOL started = CreateProcessW(path.c_str(), cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED,
                                  nullptr, repo.c_str(), &si, &pi);
    DWORD err = GetLastError();
    CloseHandle(writeEnd);
    if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
    if (!started) {
        CloseHandle(readEnd);
        SetLastError(err);
        return fail(L"Starting PowerShell");
    }
    AssignProcessToJobObject(job, pi.hProcess);
    // Stop pressed before the process was in the job: end it here.
    if (g_buildCancel) TerminateProcess(pi.hProcess, 1);
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);

    string pending;
    char buf[4096];
    DWORD read = 0;
    auto post = [&](const string& s) {
        PostMessageW(hwnd, WM_APP_BUILD_OUTPUT, 0, (LPARAM) new wstring(Widen(StripAnsi(s))));
    };
    while (ReadFile(readEnd, buf, sizeof(buf), &read, nullptr) && read) {
        pending.append(buf, read);
        size_t eol = pending.rfind('\n');
        if (eol == string::npos) continue;
        post(pending.substr(0, eol));
        pending.erase(0, eol + 1);
    }
    if (!pending.empty()) post(pending);
    CloseHandle(readEnd);
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    return code;
}

static void StartBuild(std::vector<int> rows) {
    if (rows.empty() || g_buildJob) return;
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (!job) return;
    // Quitting the app ends a running build too.
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
    g_buildJob = job;
    g_buildCancel = false;
    g_buildTotal = (int)rows.size();
    g_buildOk = g_buildFailed = 0;

    wstring options;
    if (SendMessageW(g_bRelease, BM_GETCHECK, 0, 0) == BST_CHECKED) options += L" -Release";
    if (SendMessageW(g_bNoPch, BM_GETCHECK, 0, 0) == BST_CHECKED) options += L" -NoPch";
    g_buildCompileOnly = SendMessageW(g_bCompileOnly, BM_GETCHECK, 0, 0) == BST_CHECKED;
    if (g_buildCompileOnly) options += L" -CompileOnly";

    bool inPlace = SendMessageW(g_bInPlace, BM_GETCHECK, 0, 0) == BST_CHECKED;

    struct Item {
        int row;
        wstring folder, options;
    };
    std::vector<Item> queue;
    for (int i = 0; i < (int)g_buildMods.size(); i++) BuildSetState(i, BuildState::None, L"");
    for (int i : rows) {
        BuildSetState(i, BuildState::Queued, L"Queued");
        const BuildMod& m = g_buildMods[i];
        queue.push_back({i, m.folder,
                         inPlace && !m.installedId.empty() ? options + L" -ModId " + PsQuote(m.installedId) : options});
    }
    SetWindowTextW(g_bLog, L"");
    BuildUpdateButtons();

    HWND hwnd = g_buildWnd;
    std::thread([hwnd, job, queue, repo = g_buildRepo] {
        for (auto& [row, folder, options] : queue) {
            if (g_buildCancel) break;
            PostMessageW(hwnd, WM_APP_BUILD_BEGIN, row, 0);
            DWORD code = RunBuildScript(hwnd, job, repo, folder, options);
            PostMessageW(hwnd, WM_APP_BUILD_END, row, (LPARAM)code);
        }
        PostMessageW(hwnd, WM_APP_BUILD_DONE, 0, 0);
    }).detach();
}

static void BuildCheckedMods() {
    std::vector<int> rows;
    for (int i = 0; i < (int)g_buildMods.size(); i++)
        if (BuildChecked(i)) rows.push_back(i);
    StartBuild(std::move(rows));
}

static void StopBuild() {
    if (!g_buildJob) return;
    g_buildCancel = true;
    TerminateJobObject(g_buildJob, 1);
    BuildUpdateButtons();
}

static void BuildApplyFont() {
    if (g_bFont) DeleteObject(g_bFont);
    if (g_bLogFont) DeleteObject(g_bLogFont);
    NONCLIENTMETRICSW ncm{};
    ncm.cbSize = sizeof(ncm);
    SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0, g_bDpi);
    g_bFont = CreateFontIndirectW(&ncm.lfMessageFont);
    LOGFONTW mono{};
    mono.lfHeight = -BScale(12);
    mono.lfCharSet = DEFAULT_CHARSET;
    wcscpy_s(mono.lfFaceName, L"Consolas");
    g_bLogFont = CreateFontIndirectW(&mono);
    for (HWND h = GetWindow(g_buildWnd, GW_CHILD); h; h = GetWindow(h, GW_HWNDNEXT))
        SendMessageW(h, WM_SETFONT, (WPARAM)(h == g_bLog ? g_bLogFont : g_bFont), TRUE);
}

static void BuildApplyTheme() {
    if (!g_buildWnd) return;
    BOOL darkFrame = g_dark;
    DwmSetWindowAttribute(g_buildWnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &darkFrame, sizeof(darkFrame));
    if (pAllowDarkModeForWindow) pAllowDarkModeForWindow(g_buildWnd, g_dark);
    for (HWND h : {g_bBuild, g_bStop, g_bRelease, g_bCompileOnly, g_bNoPch, g_bInPlace})
        ThemeControl(h, L"DarkMode_Explorer", nullptr);
    for (HWND h : {g_bList, g_bLog}) ThemeControl(h, L"DarkMode_Explorer", L"Explorer");
    ThemeControl((HWND)SendMessageW(g_bList, LVM_GETHEADER, 0, 0), L"DarkMode_ItemsView", nullptr);
    ThemeControl((HWND)SendMessageW(g_bList, LVM_GETTOOLTIPS, 0, 0), L"DarkMode_Explorer", nullptr);
    SendMessageW(g_bList, LVM_SETBKCOLOR, 0, g_pal.field);
    SendMessageW(g_bList, LVM_SETTEXTBKCOLOR, 0, g_pal.field);
    SendMessageW(g_bList, LVM_SETTEXTCOLOR, 0, g_pal.text);
    SendMessageW(g_bLog, EM_SETBKGNDCOLOR, 0, g_pal.field);
    CHARFORMAT2W cf{};
    cf.cbSize = sizeof(cf);
    cf.dwMask = CFM_COLOR;
    cf.crTextColor = g_pal.text;
    SendMessageW(g_bLog, EM_SETCHARFORMAT, SCF_ALL, (LPARAM)&cf);
    SetWindowPos(g_buildWnd, nullptr, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    RedrawWindow(g_buildWnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_FRAME);
}

static void BuildLayout() {
    RECT rc;
    GetClientRect(g_buildWnd, &rc);
    int m = BScale(10), gap = BScale(8), rowH = BScale(28), statusH = BScale(24);
    int w = std::max(0, (int)rc.right - 2 * m);
    int free = std::max(0, (int)rc.bottom - statusH - m - rowH - 2 * gap);
    int listH = free / 2, logH = free - listH;
    auto place = [](HWND h, int x, int y, int cx, int cy) {
        SetWindowPos(h, nullptr, x, y, cx, cy, SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOCOPYBITS);
    };
    int y = m;
    place(g_bList, m, y, w, listH);
    // The name column takes the width that's left.
    int used = 0;
    for (int c : {BColMod, BColVersion, BColSource, BColResult}) used += (int)SendMessageW(g_bList, LVM_GETCOLUMNWIDTH, c, 0);
    RECT lc;
    GetClientRect(g_bList, &lc);
    SendMessageW(g_bList, LVM_SETCOLUMNWIDTH, BColName, std::max(BScale(120), (int)lc.right - used));

    y += listH + gap;
    int x = m, boxW = BScale(18), btnW = BScale(100);
    const struct {
        HWND box, label;
        int width;
    } options[] = {{g_bRelease, g_bReleaseLabel, 86},
                   {g_bCompileOnly, g_bCompileOnlyLabel, 80},
                   {g_bNoPch, g_bNoPchLabel, 48},
                   {g_bInPlace, g_bInPlaceLabel, 130}};
    for (auto& o : options) {
        place(o.box, x, y, boxW, rowH);
        place(o.label, x + boxW, y + BScale(6), BScale(o.width), rowH - BScale(6));
        x += boxW + BScale(o.width + 10);
    }
    place(g_bStop, m + w - btnW, y, btnW, rowH);
    place(g_bBuild, m + w - 2 * btnW - BScale(6), y, btnW, rowH);
    y += rowH + gap;
    place(g_bLog, m, y, w, logH);
    place(g_bStatus, m, rc.bottom - statusH, w, statusH);
    RedrawWindow(g_buildWnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
}

static void BuildSetColumns() {
    const int widths[BColCount] = {210, 64, 200, 100, 130};
    for (int i = 0; i < BColCount; i++) SendMessageW(g_bList, LVM_SETCOLUMNWIDTH, i, BScale(widths[i]));
}

static void BuildCreateControls(HWND hwnd) {
    auto make = [&](DWORD ex, const wchar_t* cls, const wchar_t* text, DWORD style, int id) {
        return CreateWindowExW(ex, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0, hwnd, (HMENU)(INT_PTR)id,
                               g_inst, nullptr);
    };
    g_bList = make(0, WC_LISTVIEWW, L"", WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS |
                                             LVS_NOSORTHEADER, IDC_B_LIST);
    SendMessageW(g_bList, LVM_SETEXTENDEDLISTVIEWSTYLE, 0,
                 LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_CHECKBOXES | LVS_EX_LABELTIP | LVS_EX_INFOTIP);
    SetWindowSubclass(g_bList, ListSubclassProc, 1, 0);
    const wchar_t* cols[] = {L"Mod", L"Version", L"Name", L"Source", L"Result"};
    for (int i = 0; i < BColCount; i++) {
        LVCOLUMNW c{};
        c.mask = LVCF_TEXT;
        c.pszText = (LPWSTR)cols[i];
        SendMessageW(g_bList, LVM_INSERTCOLUMNW, i, (LPARAM)&c);
    }
    // Checkbox labels are separate, for dark mode (see Layout).
    g_bRelease = make(0, L"BUTTON", L"", WS_TABSTOP | BS_AUTOCHECKBOX, IDC_B_RELEASE);
    g_bReleaseLabel = make(0, L"STATIC", L"Release (-O2)", SS_NOTIFY, IDC_B_RELEASE_LABEL);
    g_bCompileOnly = make(0, L"BUTTON", L"", WS_TABSTOP | BS_AUTOCHECKBOX, IDC_B_COMPILEONLY);
    g_bCompileOnlyLabel = make(0, L"STATIC", L"Compile only", SS_NOTIFY, IDC_B_COMPILEONLY_LABEL);
    g_bNoPch = make(0, L"BUTTON", L"", WS_TABSTOP | BS_AUTOCHECKBOX, IDC_B_NOPCH);
    g_bNoPchLabel = make(0, L"STATIC", L"No PCH", SS_NOTIFY, IDC_B_NOPCH_LABEL);
    g_bInPlace = make(0, L"BUTTON", L"", WS_TABSTOP | BS_AUTOCHECKBOX, IDC_B_INPLACE);
    g_bInPlaceLabel = make(0, L"STATIC", L"Update installed copy", SS_NOTIFY, IDC_B_INPLACE_LABEL);
    SendMessageW(g_bInPlace, BM_SETCHECK, BST_CHECKED, 0);
    const struct {
        HWND box, label;
        const wchar_t* text;
    } tips[] = {{g_bRelease, g_bReleaseLabel, L"Optimized like Windhawk's own compile; slower to build"},
                {g_bCompileOnly, g_bCompileOnlyLabel, L"Only check that it compiles, don't deploy"},
                {g_bNoPch, g_bNoPchLabel, L"Compile without the cached precompiled header (slower)"},
                {g_bInPlace, g_bInPlaceLabel,
                 L"Deploy over the installed mod, also a published one. Off: always deploy as local@<id>, like "
                 L"build.bat, which adds a second copy next to a published one."}};
    SendMessageW(g_tooltip, TTM_SETMAXTIPWIDTH, 0, BScale(360));
    for (auto& t : tips)
        for (HWND h : {t.box, t.label}) {
            TTTOOLINFOW ti{sizeof(ti)};
            ti.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
            ti.hwnd = hwnd;
            ti.uId = (UINT_PTR)h;
            ti.lpszText = (LPWSTR)t.text;
            SendMessageW(g_tooltip, TTM_ADDTOOLW, 0, (LPARAM)&ti);
        }
    g_bBuild = make(0, L"BUTTON", L"&Build", WS_TABSTOP, IDC_B_BUILD);
    g_bStop = make(0, L"BUTTON", L"&Stop", WS_TABSTOP, IDC_B_STOP);
    LoadLibraryExW(L"msftedit.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    g_bLog = make(0, MSFTEDIT_CLASS, L"", WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_READONLY |
                                              ES_AUTOVSCROLL | ES_NOHIDESEL, IDC_B_LOG);
    SendMessageW(g_bLog, EM_SETMARGINS, EC_LEFTMARGIN, BScale(6));
    SendMessageW(g_bLog, EM_EXLIMITTEXT, 0, 16 * 1024 * 1024);
    g_bStatus = make(0, L"STATIC", L"", SS_LEFT | SS_NOPREFIX | SS_ENDELLIPSIS | SS_CENTERIMAGE, IDC_B_STATUS);
}

static LRESULT BuildOnNotify(NMHDR* nm) {
    if (nm->idFrom != IDC_B_LIST) return 0;
    switch (nm->code) {
        case NM_CLICK:
        case NM_DBLCLK: {
            // A click anywhere on a row (un)checks it; on the box itself the
            // list view does that. A double-click undoes the first click's
            // change and builds just that mod.
            LVHITTESTINFO ht{};
            ht.pt = ((NMITEMACTIVATE*)nm)->ptAction;
            int i = (int)SendMessageW(g_bList, LVM_SUBITEMHITTEST, 0, (LPARAM)&ht);
            if (i < 0 || (ht.flags & LVHT_ONITEM) == LVHT_ONITEMSTATEICON) return 0;
            BuildSetChecked(i, !BuildChecked(i));
            if (nm->code == NM_DBLCLK) StartBuild({i});
            return 0;
        }
        case LVN_GETINFOTIPW: {
            auto* tip = (NMLVGETINFOTIPW*)nm;
            if (tip->iItem >= 0 && tip->iItem < (int)g_buildMods.size())
                wcsncpy_s(tip->pszText, tip->cchTextMax, g_buildMods[tip->iItem].path.c_str(), _TRUNCATE);
            return 0;
        }
        case LVN_ITEMCHANGED: {
            auto* ch = (NMLISTVIEW*)nm;
            if (!g_buildFilling && (ch->uChanged & LVIF_STATE) &&
                ((ch->uOldState ^ ch->uNewState) & LVIS_STATEIMAGEMASK))
                BuildUpdateButtons();
            return 0;
        }
        case NM_CUSTOMDRAW: {
            auto* cd = (NMLVCUSTOMDRAW*)nm;
            if (cd->nmcd.dwDrawStage == CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
            if (cd->nmcd.dwDrawStage == CDDS_ITEMPREPAINT) return CDRF_NOTIFYSUBITEMDRAW;
            if (cd->nmcd.dwDrawStage == (CDDS_ITEMPREPAINT | CDDS_SUBITEM)) {
                size_t row = cd->nmcd.dwItemSpec;
                COLORREF color = g_pal.text;
                if (cd->iSubItem == BColSource && row < g_buildMods.size())
                    color = g_buildMods[row].source == SourceState::Changed ? g_pal.accent : g_pal.dimText;
                if (cd->iSubItem == BColResult && row < g_buildMods.size()) {
                    switch (g_buildMods[row].state) {
                        case BuildState::Building: color = g_pal.accent; break;
                        case BuildState::Ok: color = g_dark ? RGB(108, 203, 95) : RGB(16, 124, 16); break;
                        case BuildState::Failed: color = g_dark ? RGB(255, 120, 110) : RGB(196, 43, 28); break;
                        default: color = g_pal.dimText;
                    }
                }
                cd->clrText = color;
                return CDRF_NEWFONT;
            }
            return CDRF_DODEFAULT;
        }
    }
    return 0;
}

static LRESULT CALLBACK BuildProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_CREATE:
            g_buildWnd = hwnd;
            g_bDpi = GetDpiForWindow(hwnd);
            BuildCreateControls(hwnd);
            BuildApplyFont();
            BuildSetColumns();
            BuildApplyTheme();
            BuildLayout();
            BuildReloadMods();
            BuildUpdateButtons();
            StartBuildWatcher(hwnd, g_buildRepo);
            return 0;
        case WM_APP_BUILD_FILES:
            SetTimer(hwnd, TIMER_BUILD_FILES, 400, nullptr);
            return 0;
        case WM_TIMER:
            if (wp == TIMER_BUILD_FILES) {
                KillTimer(hwnd, TIMER_BUILD_FILES);
                BuildReloadMods();
            }
            return 0;
        case WM_SIZE:
            if (wp != SIZE_MINIMIZED) BuildLayout();
            return 0;
        case WM_GETMINMAXINFO:
            ((MINMAXINFO*)lp)->ptMinTrackSize = {BScale(740), BScale(400)};
            return 0;
        case WM_DPICHANGED: {
            g_bDpi = HIWORD(wp);
            BuildApplyFont();
            BuildSetColumns();
            auto* r = (RECT*)lp;
            SetWindowPos(hwnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            BuildLayout();
            return 0;
        }
        case WM_ACTIVATE:
            if (LOWORD(wp) != WA_INACTIVE) {
                BuildReloadMods();
                SetFocus(g_bList);
            }
            return 0;
        case WM_ERASEBKGND: {
            RECT rc;
            GetClientRect(hwnd, &rc);
            FillRect((HDC)wp, &rc, g_bgBrush);
            return 1;
        }
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN:
            SetTextColor((HDC)wp, (HWND)lp == g_bStatus ? g_pal.dimText : g_pal.text);
            SetBkColor((HDC)wp, g_pal.bg);
            return (LRESULT)g_bgBrush;
        case WM_NOTIFY:
            return BuildOnNotify((NMHDR*)lp);
        case WM_COMMAND:
            switch (LOWORD(wp)) {
                case IDOK: {  // Enter
                    HWND focus = GetFocus();
                    if (focus == g_bStop) {
                        StopBuild();
                        break;
                    }
                    int row = (int)SendMessageW(g_bList, LVM_GETNEXTITEM, (WPARAM)-1, LVNI_FOCUSED);
                    if (IsWindowEnabled(g_bBuild))
                        BuildCheckedMods();
                    else if (focus == g_bList && row >= 0)
                        StartBuild({row});
                    break;
                }
                case IDCANCEL: SendMessageW(hwnd, WM_CLOSE, 0, 0); break;  // Esc
                case IDC_B_BUILD: BuildCheckedMods(); break;
                case IDC_B_STOP: StopBuild(); break;
                case IDC_B_RELEASE_LABEL:
                case IDC_B_COMPILEONLY_LABEL:
                case IDC_B_NOPCH_LABEL:
                case IDC_B_INPLACE_LABEL:
                    // Each label's id follows its checkbox's.
                    if (HIWORD(wp) == STN_CLICKED || HIWORD(wp) == STN_DBLCLK)
                        SendMessageW(GetDlgItem(hwnd, LOWORD(wp) - 1), BM_CLICK, 0, 0);
                    break;
            }
            return 0;
        case WM_APP_BUILD_BEGIN: {
            int i = (int)wp;
            g_buildStarted = GetTickCount64();
            BuildSetState(i, BuildState::Building, L"Building...");
            SendMessageW(g_bList, LVM_ENSUREVISIBLE, i, FALSE);
            wstring what = L"Building " + g_buildMods[i].folder + L"...";
            if (g_buildOk + g_buildFailed) BuildLogLine(L"");
            BuildLogLine(what, true);
            if (g_buildTotal > 1)
                what = L"[" + std::to_wstring(g_buildOk + g_buildFailed + 1) + L"/" + std::to_wstring(g_buildTotal) +
                       L"] " + what;
            SetWindowTextW(g_bStatus, what.c_str());
            return 0;
        }
        case WM_APP_BUILD_OUTPUT: {
            auto* s = (wstring*)lp;
            for (size_t pos = 0; pos <= s->size();) {
                size_t eol = std::min(s->find(L'\n', pos), s->size());
                BuildLogLine(s->substr(pos, eol - pos));
                pos = eol + 1;
            }
            delete s;
            return 0;
        }
        case WM_APP_BUILD_END: {
            int i = (int)wp;
            wchar_t secs[32];
            swprintf_s(secs, L" (%.1f s)", (GetTickCount64() - g_buildStarted) / 1000.0);
            if (lp == 0) {
                g_buildOk++;
                BuildSetState(i, BuildState::Ok, (g_buildCompileOnly ? L"Compiled" : L"Deployed") + wstring(secs));
            } else if (g_buildCancel) {
                BuildSetState(i, BuildState::Stopped, L"Stopped");
            } else {
                g_buildFailed++;
                BuildSetState(i, BuildState::Failed, L"Failed" + wstring(secs));
            }
            return 0;
        }
        case WM_APP_BUILD_DONE: {
            CloseHandle(g_buildJob);
            g_buildJob = nullptr;
            for (int i = 0; i < (int)g_buildMods.size(); i++)
                if (g_buildMods[i].state == BuildState::Queued) BuildSetState(i, BuildState::Stopped, L"Stopped");
            wstring s = (g_buildCancel ? L"Stopped: " : L"Done: ") + std::to_wstring(g_buildOk) + L" of " +
                        std::to_wstring(g_buildTotal) + (g_buildCompileOnly ? L" compiled" : L" built and deployed");
            if (g_buildFailed) s += L", " + std::to_wstring(g_buildFailed) + L" failed";
            BuildUpdateButtons();
            BuildReloadMods();  // the deployed ones are up to date now
            SetWindowTextW(g_bStatus, (s + L".").c_str());
            return 0;
        }
        case WM_CLOSE:
            if (g_buildJob) {
                if (MessageBoxW(hwnd, L"A build is still running. Stop it and close?", L"Build mods",
                                MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES)
                    return 0;
                StopBuild();
            }
            // Only hidden: the worker may still post to it, and the last
            // output is there when it's opened again. Activate the main
            // window first, or Windows picks another app's.
            SetForegroundWindow(g_hwnd);
            ShowWindow(hwnd, SW_HIDE);
            return 0;
        case WM_DESTROY:
            g_buildWnd = nullptr;
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static void OpenBuildWindow() {
    if (!g_buildWnd) {
        RECT r;
        GetWindowRect(g_hwnd, &r);
        CreateWindowExW(WS_EX_CONTROLPARENT, L"WindhawkModManagerBuild", L"Build mods",
                        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, r.left + Scale(40), r.top + Scale(40), Scale(860),
                        Scale(620), g_hwnd, nullptr, g_inst, nullptr);
        if (!g_buildWnd) return;
    }
    ShowWindow(g_buildWnd, IsIconic(g_buildWnd) ? SW_RESTORE : SW_SHOW);
    SetForegroundWindow(g_buildWnd);
}

static LRESULT OnNotify(NMHDR* nm) {
    if (nm->idFrom != IDC_LIST) return 0;
    switch (nm->code) {
        case LVN_GETDISPINFOW: {
            auto* di = (NMLVDISPINFOW*)nm;
            if ((di->item.mask & LVIF_TEXT) && di->item.iItem < (int)g_rows.size()) {
                wstring t = CellText(g_mods[g_rows[di->item.iItem]], di->item.iSubItem);
                wcsncpy_s(di->item.pszText, di->item.cchTextMax, t.c_str(), _TRUNCATE);
            }
            return 0;
        }
        case LVN_GETINFOTIPW: {
            auto* tip = (NMLVGETINFOTIPW*)nm;
            if (tip->iItem < (int)g_rows.size()) {
                const Mod& m = g_mods[g_rows[tip->iItem]];
                wstring t = Widen(m.name) + L"\n" + Widen(m.description);
                if (!m.author.empty()) t += L"\nby " + Widen(m.author);
                wcsncpy_s(tip->pszText, tip->cchTextMax, t.c_str(), _TRUNCATE);
            }
            return 0;
        }
        case LVN_COLUMNCLICK:
            SortBy(((NMLISTVIEW*)nm)->iSubItem);
            return 0;
        case LVN_ITEMCHANGED:
        case LVN_ODSTATECHANGED:
            UpdateButtons();
            if (g_layout == LayoutGrid) InvalidateRect(g_grid, nullptr, FALSE);
            return 0;
        case NM_DBLCLK:
            ToggleSelected();
            return 0;
        case LVN_KEYDOWN: {
            WORD vk = ((NMLVKEYDOWN*)nm)->wVKey;
            if (vk == VK_SPACE) {
                ToggleSelected();
            } else if (vk == VK_DELETE && !g_busy) {
                DoUninstallSelected();
            } else if (vk == 'A' && (GetKeyState(VK_CONTROL) & 0x8000)) {
                LVITEMW it{};
                it.stateMask = it.state = LVIS_SELECTED;
                SendMessageW(g_list, LVM_SETITEMSTATE, (WPARAM)-1, (LPARAM)&it);
            }
            return 0;
        }
        case NM_CUSTOMDRAW: {
            auto* cd = (NMLVCUSTOMDRAW*)nm;
            if (cd->nmcd.dwDrawStage == CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
            if (cd->nmcd.dwDrawStage == CDDS_ITEMPREPAINT) {
                size_t row = cd->nmcd.dwItemSpec;
                if (row < g_rows.size()) {
                    const Mod& m = g_mods[g_rows[row]];
                    if (m.HasUpdate())
                        cd->clrText = g_pal.accent;
                    else if (m.installed && m.disabled)
                        cd->clrText = g_pal.dimText;
                    else
                        cd->clrText = g_pal.text;
                }
                return CDRF_NEWFONT;
            }
            return CDRF_DODEFAULT;
        }
    }
    return 0;
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_CREATE:
            g_hwnd = hwnd;
            g_dpi = GetDpiForWindow(hwnd);
            CreateControls(hwnd);
            ApplyTheme();
            Layout();
            RestoreFilters();
            ReloadAll();
            SetLayoutMode((int)LoadSetting(L"Layout", LayoutGrid));
            StartRegistryWatcher(hwnd);
            StartCatalogLoad();
            SetFocus(g_layout == LayoutGrid ? g_grid : g_list);
            return 0;
        case WM_SIZE:
            Layout();
            return 0;
        case WM_GETMINMAXINFO: {
            auto* mmi = (MINMAXINFO*)lp;
            mmi->ptMinTrackSize = {Scale(930), Scale(380)};
            return 0;
        }
        case WM_DPICHANGED: {
            g_dpi = HIWORD(wp);
            ApplyFont();
            // Not while restoring the saved placement: that size is already
            // right for the target monitor.
            if (!g_restoringPlacement) {
                auto* r = (RECT*)lp;
                SetWindowPos(hwnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                             SWP_NOZORDER | SWP_NOACTIVATE);
            }
            Layout();
            GridRefresh();
            return 0;
        }
        case WM_CONTEXTMENU:
            if ((HWND)wp == g_list || (HWND)wp == g_grid) {
                ShowModMenu((HWND)wp, {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)});
                return 0;
            }
            break;
        case WM_ERASEBKGND: {
            RECT rc;
            GetClientRect(hwnd, &rc);
            FillRect((HDC)wp, &rc, g_bgBrush);
            return 1;
        }
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN: {
            // Labels, the status line and the checkbox, on the window background.
            HDC dc = (HDC)wp;
            SetTextColor(dc, (HWND)lp == g_status ? g_pal.dimText : g_pal.text);
            SetBkColor(dc, g_pal.bg);
            return (LRESULT)g_bgBrush;
        }
        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORLISTBOX: {
            // The search box and the combo boxes' drop-down lists.
            HDC dc = (HDC)wp;
            SetTextColor(dc, g_pal.text);
            SetBkColor(dc, g_pal.field);
            return (LRESULT)g_fieldBrush;
        }
        case WM_SETTINGCHANGE:
            // Windows' light/dark app mode changed.
            if (g_themeMode == ThemeSystem && lp && wcscmp((const wchar_t*)lp, L"ImmersiveColorSet") == 0)
                ApplyTheme();
            break;
        case WM_SYSCOLORCHANGE:
            ApplyTheme();
            break;
        case WM_NOTIFY:
            return OnNotify((NMHDR*)lp);
        case WM_COMMAND:
            switch (LOWORD(wp)) {
                case IDC_SEARCH:
                    if (HIWORD(wp) == EN_CHANGE) RebuildRows();
                    break;
                case IDC_REGEX:
                    RebuildRows();
                    break;
                case IDC_REGEX_LABEL:
                    if (HIWORD(wp) == STN_CLICKED) {
                        bool on = SendMessageW(g_regex, BM_GETCHECK, 0, 0) == BST_CHECKED;
                        SendMessageW(g_regex, BM_SETCHECK, on ? BST_UNCHECKED : BST_CHECKED, 0);
                        RebuildRows();
                    }
                    break;
                case IDC_THEME:
                    if (HIWORD(wp) == CBN_SELCHANGE) {
                        g_themeMode = CurSel(g_theme);
                        SaveThemeMode(g_themeMode);
                        ApplyTheme();
                    }
                    break;
                case IDC_VIEW:
                case IDC_SOURCE:
                    if (HIWORD(wp) == CBN_SELCHANGE) {
                        FillAuthors();
                        RebuildRows();
                    }
                    break;
                case IDC_AUTHOR:
                    if (g_authorUpdating) break;
                    if (HIWORD(wp) == CBN_EDITCHANGE) {
                        OnAuthorTyped();
                        RebuildRows();
                    } else if (HIWORD(wp) == CBN_SELCHANGE) {
                        // The box's text isn't updated yet at this point.
                        int i = CurSel(g_author);
                        SetAuthorFilter(i > 0 ? ComboText(g_author) : L"");
                        RebuildRows();
                        PostMessageW(hwnd, WM_APP_AUTHORSYNC, 0, 0);
                    } else if (HIWORD(wp) == CBN_CLOSEUP) {
                        PostMessageW(hwnd, WM_APP_AUTHORSYNC, 0, 0);
                    }
                    break;
                case IDC_SORT:
                    if (HIWORD(wp) == CBN_SELCHANGE) {
                        int i = CurSel(g_sort);
                        if (i >= 0 && i < (int)_countof(kSortItems)) {
                            g_sortCol = kSortItems[i].key;
                            g_sortAsc = kSortItems[i].asc;
                            RebuildRows();
                        }
                    }
                    break;
                case IDC_LAYOUT:
                    if (HIWORD(wp) == CBN_SELCHANGE) SetLayoutMode(CurSel(g_layoutCombo));
                    break;
                case IDM_LAYOUT_TABLE:
                case IDM_LAYOUT_GRID:
                    SetLayoutMode(LOWORD(wp) - IDM_LAYOUT_TABLE);
                    break;
                case IDC_REFRESH:
                case IDM_REFRESH:
                    if (!g_busy) {
                        ReloadAll();
                        StartCatalogLoad();
                    }
                    break;
                case IDM_FOCUS_SEARCH:
                    SetFocus(g_search);
                    SendMessageW(g_search, EM_SETSEL, 0, -1);
                    break;
                case IDC_TOGGLE: ToggleSelected(); break;
                case IDC_UPDATE: DoUpdateSelected(); break;
                case IDC_UPDATEALL: DoUpdateAll(); break;
                case IDC_INSTALL: DoInstallSelected(); break;
                case IDC_UNINSTALL: DoUninstallSelected(); break;
                case IDC_BUILD: OpenBuildWindow(); break;
                case IDC_PAGE: OpenModPage(); break;
                case IDC_WINDHAWK: OpenWindhawk(); break;
                case IDM_SETTINGS_EXPORT: DoExportSettings(); break;
                case IDM_SETTINGS_IMPORT: DoImportSettings(); break;
                case IDM_SETTINGS_RESET: DoResetSettings(); break;
                default:
                    if (LOWORD(wp) >= IDM_SORT_BASE && LOWORD(wp) < IDM_SORT_BASE + (int)SortKeyCount)
                        SortBy(LOWORD(wp) - IDM_SORT_BASE);
            }
            return 0;
        case WM_APP_AUTHORSYNC: {
            // After the drop-down closed or an item was picked: "All authors"
            // in the box becomes an empty box, and the list and the filter
            // follow the final text.
            if (SendMessageW(g_author, CB_GETDROPPEDSTATE, 0, 0)) return 0;
            wstring text = TrimW(WindowTextOf(g_author));
            if (!text.empty() && IsAllAuthors(text)) {
                g_authorUpdating = true;
                SetWindowTextW(g_author, L"");
                g_authorUpdating = false;
            }
            wstring before = g_authorFilter;
            SetAuthorFilter(text);
            FillAuthorItems();
            if (before != g_authorFilter) RebuildRows();
            return 0;
        }
        case WM_APP_REGCHANGED:
            // Changes come in bursts (an install writes several values):
            // reload once things settle.
            SetTimer(hwnd, TIMER_RELOAD, 400, nullptr);
            return 0;
        case WM_TIMER:
            if (wp == TIMER_RELOAD) {
                KillTimer(hwnd, TIMER_RELOAD);
                ReloadAll();
                if (g_buildWnd) BuildReloadMods();  // deployed by build.bat, removed...
            }
            return 0;
        case WM_APP_STATUS: {
            auto* s = (wstring*)lp;
            SetStatus(*s);
            delete s;
            return 0;
        }
        case WM_APP_CATALOG: {
            auto* r = (CatalogResult*)lp;
            g_busy = false;
            if (r->error.empty()) {
                g_catalog = std::move(r->catalog);
                g_catalogLoaded = true;
                g_catalogError.clear();
            } else if (!g_catalogLoaded) {
                g_catalogError = r->error;
            }
            delete r;
            ReloadAll();
            return 0;
        }
        case WM_APP_JOBDONE: {
            auto* s = (wstring*)lp;
            g_busy = false;
            ReloadAll();
            SetStatus(s->substr(0, s->find(L'\n')) + L" | " + SummaryText());
            if (wp) MessageBoxW(hwnd, s->c_str(), L"Windhawk Mod Manager", MB_OK | MB_ICONWARNING);
            delete s;
            return 0;
        }
        case WM_CLOSE:
            if ((g_busy || g_buildJob) &&
                MessageBoxW(hwnd, L"An operation is still running. Quit anyway?", L"Windhawk Mod Manager",
                            MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES)
                return 0;
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            SavePlacement(hwnd);
            SaveFilters();
            if (g_watchStop) SetEvent(g_watchStop);
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, LPWSTR, int show) {
    g_inst = inst;
    g_buildRepo = FindBuildRepo();
    g_buildMode = !g_buildRepo.empty();
    (void)CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);  // for the file dialogs
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_LISTVIEW_CLASSES | ICC_BAR_CLASSES | ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&icc);
    InitDarkModeApi();
    g_themeMode = LoadThemeMode();
    if (pSetPreferredAppMode) {
        bool dark = g_themeMode == ThemeDark || (g_themeMode == ThemeSystem && SystemUsesDarkApps());
        pSetPreferredAppMode(dark ? 2 : 3);
    }

    wstring error;
    if (!LoadWindhawkConfig(error)) {
        MessageBoxW(nullptr, error.c_str(), L"Windhawk Mod Manager", MB_OK | MB_ICONERROR);
        return 1;
    }

    // The embedded icon (app.rc), at the sizes for the title bar / taskbar.
    HICON icon = nullptr, iconSmall = nullptr;
    LoadIconWithScaleDown(inst, MAKEINTRESOURCEW(1), GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), &icon);
    LoadIconWithScaleDown(inst, MAKEINTRESOURCEW(1), GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON),
                          &iconSmall);

    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = L"WindhawkModManager";
    wc.hIcon = icon ? icon : LoadIconW(nullptr, IDI_APPLICATION);
    wc.hIconSm = iconSmall ? iconSmall : wc.hIcon;
    RegisterClassExW(&wc);

    WNDCLASSEXW gc{sizeof(gc)};
    gc.style = CS_DBLCLKS;
    gc.lpfnWndProc = GridProc;
    gc.hInstance = inst;
    gc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    gc.lpszClassName = L"WindhawkModManagerGrid";
    RegisterClassExW(&gc);

    WNDCLASSEXW cc{sizeof(cc)};
    cc.lpfnWndProc = CreditProc;
    cc.hInstance = inst;
    cc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    cc.lpszClassName = L"WindhawkModManagerCredit";
    RegisterClassExW(&cc);

    WNDCLASSEXW bc = wc;
    bc.lpfnWndProc = BuildProc;
    bc.lpszClassName = L"WindhawkModManagerBuild";
    RegisterClassExW(&bc);

    // Default size: compact (the minimum width), remembered afterwards.
    UINT dpi = GetDpiForSystem();
    HWND hwnd = CreateWindowExW(WS_EX_CONTROLPARENT, wc.lpszClassName, L"Windhawk Mod Manager",
                                WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT,
                                MulDiv(820, dpi, 96), MulDiv(455, dpi, 96), nullptr, nullptr, inst, nullptr);
    if (!hwnd) return 1;
    WINDOWPLACEMENT wp{};
    if (LoadPlacement(wp)) {
        wp.flags = 0;
        wp.showCmd = wp.showCmd == SW_SHOWMAXIMIZED ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL;
        g_restoringPlacement = true;
        SetWindowPlacement(hwnd, &wp);
        g_restoringPlacement = false;
    } else {
        ShowWindow(hwnd, show);
    }
    UpdateWindow(hwnd);

    ACCEL accels[] = {{FCONTROL | FVIRTKEY, 'F', IDM_FOCUS_SEARCH}, {FVIRTKEY, VK_F5, IDM_REFRESH}};
    HACCEL haccel = CreateAcceleratorTableW(accels, _countof(accels));

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (g_buildWnd && (msg.hwnd == g_buildWnd || IsChild(g_buildWnd, msg.hwnd))) {
            if (IsDialogMessageW(g_buildWnd, &msg)) continue;
        } else if (TranslateAcceleratorW(hwnd, haccel, &msg)) {
            continue;
        }
        if (IsDialogMessageW(hwnd, &msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    DestroyAcceleratorTable(haccel);
    return 0;
}
