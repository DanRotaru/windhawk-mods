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
#include <commctrl.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <uxtheme.h>
#include <tlhelp32.h>
#include <winhttp.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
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
                if (inner[i] == '\\' && i + 1 < inner.size() && inner[i + 1] == '"') continue;
                r += inner[i];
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
// Data model
// ===========================================================================

struct CatalogEntry {
    string name, description, author, version;
    double users = 0;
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
        if (const JVal* d = v.Get("details")) e.users = d->GetNum("users");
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
    IDC_PAGE,
    IDC_STATUS,
    IDM_FOCUS_SEARCH = 200,
    IDM_REFRESH,
};

enum { WM_APP_STATUS = WM_APP + 1, WM_APP_CATALOG, WM_APP_JOBDONE, WM_APP_REGCHANGED };
enum { TIMER_RELOAD = 1 };

enum View { ViewInstalled, ViewUpdates, ViewCatalog };
enum Source { SourceAll, SourceLocal, SourceOnline };
enum Col { ColName, ColId, ColVersion, ColLatest, ColStatus, ColUsers, ColAuthor, ColDescription, ColCount };
enum Btn { BtnToggle, BtnUpdate, BtnUpdateAll, BtnInstall, BtnUninstall, BtnPage, BtnCount };

struct CatalogResult {
    std::map<wstring, CatalogEntry> catalog;
    wstring error;
};

static HINSTANCE g_inst;
static HWND g_hwnd, g_search, g_regex, g_regexLabel, g_view, g_refresh, g_authorLabel, g_author, g_sourceLabel,
    g_source, g_themeLabel, g_theme, g_list, g_status;
static HWND g_buttons[BtnCount];
static HFONT g_font;
static UINT g_dpi = 96;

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

static void ShowSummary() {
    if (!g_busy) SetStatus(SummaryText());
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
    if (view == ViewUpdates && !m.HasUpdate()) return false;
    if (source == SourceLocal && !m.local) return false;
    if (source == SourceOnline && m.local) return false;
    return true;
}

// Fills the author list from the mods in the current view, keeping the
// selected author if it's still there.
static void FillAuthors() {
    wstring current = CurSel(g_author) > 0 ? ComboText(g_author) : L"";
    std::map<wstring, int, std::function<bool(const wstring&, const wstring&)>> authors(
        [](const wstring& a, const wstring& b) { return _wcsicmp(a.c_str(), b.c_str()) < 0; });
    for (auto& m : g_mods)
        if (!m.author.empty() && InViewAndSource(m)) authors[Widen(m.author)]++;
    SendMessageW(g_author, WM_SETREDRAW, FALSE, 0);
    SendMessageW(g_author, CB_RESETCONTENT, 0, 0);
    SendMessageW(g_author, CB_ADDSTRING, 0, (LPARAM)L"All authors");
    int sel = 0;
    for (auto& [a, n] : authors) {
        int i = (int)SendMessageW(g_author, CB_ADDSTRING, 0, (LPARAM)a.c_str());
        if (a == current) sel = i;
    }
    SendMessageW(g_author, CB_SETCURSEL, sel, 0);
    SendMessageW(g_author, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(g_author, nullptr, TRUE);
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
    wstring author = CurSel(g_author) > 0 ? ComboText(g_author) : L"";

    g_rows.clear();
    for (int i = 0; i < (int)g_mods.size(); i++) {
        const Mod& m = g_mods[i];
        if (!InViewAndSource(m)) continue;
        if (!author.empty() && _wcsicmp(Widen(m.author).c_str(), author.c_str()) != 0) continue;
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
    std::stable_sort(g_rows.begin(), g_rows.end(), [&](int a, int b) {
        const Mod &x = g_mods[a], &y = g_mods[b];
        int c;
        if (col == ColUsers)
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
    UpdateButtons();
    ShowSummary();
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

static void OpenModPage() {
    auto sel = SelectedIds();
    if (sel.size() != 1) return;
    wstring url = L"https://windhawk.net/mods/" + sel[0];
    ShellExecuteW(g_hwnd, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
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

static int LoadThemeMode() {
    HKEY key;
    DWORD v = ThemeSystem;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kAppKey, 0, KEY_READ, &key) == ERROR_SUCCESS) {
        v = RegReadDword(key, L"Theme", ThemeSystem);
        RegCloseKey(key);
    }
    return v <= ThemeDark ? (int)v : ThemeSystem;
}

static void SaveThemeMode(int mode) {
    HKEY key;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kAppKey, 0, nullptr, 0, KEY_WRITE, nullptr, &key, nullptr) == ERROR_SUCCESS) {
        RegWriteDword(key, L"Theme", (DWORD)mode);
        RegCloseKey(key);
    }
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
    for (HWND c : {g_view, g_author, g_source, g_theme}) ThemeControl(c, L"DarkMode_CFD", nullptr);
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
// Window
// ---------------------------------------------------------------------------

static void ApplyFont() {
    if (g_font) DeleteObject(g_font);
    NONCLIENTMETRICSW ncm{};
    ncm.cbSize = sizeof(ncm);
    SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0, g_dpi);
    g_font = CreateFontIndirectW(&ncm.lfMessageFont);
    for (HWND h = GetWindow(g_hwnd, GW_CHILD); h; h = GetWindow(h, GW_HWNDNEXT))
        SendMessageW(h, WM_SETFONT, (WPARAM)g_font, TRUE);
}

static void Layout() {
    RECT rc;
    GetClientRect(g_hwnd, &rc);
    int statusH = Scale(24);
    MoveWindow(g_status, 0, rc.bottom - statusH, rc.right, statusH, TRUE);
    int m = Scale(10), gap = Scale(8), rowH = Scale(28);
    int w = rc.right, h = rc.bottom - statusH;

    // Row 1: [search........] [x] Regex  [view]  [Refresh]
    // (The checkbox has no text of its own: a themed checkbox ignores the
    // text colour, which would leave black text in dark mode.)
    int boxW = Scale(18), regexW = Scale(52), viewW = Scale(190), refreshW = Scale(110);
    int x = m, y = m;
    int searchW = std::max(Scale(120), w - 2 * m - boxW - regexW - viewW - refreshW - 3 * gap);
    MoveWindow(g_search, x, y + Scale(1), searchW, rowH - Scale(2), TRUE);
    x += searchW + gap;
    MoveWindow(g_regex, x, y, boxW, rowH, TRUE);
    x += boxW;
    MoveWindow(g_regexLabel, x, y + Scale(6), regexW, rowH - Scale(6), TRUE);
    x += regexW + gap;
    MoveWindow(g_view, x, y + Scale(2), viewW, Scale(300), TRUE);
    x += viewW + gap;
    MoveWindow(g_refresh, x, y, refreshW, rowH, TRUE);

    // Row 2: Author: [combo]   Source: [combo]
    y += rowH + Scale(6);
    int labelW = Scale(50), authorW = Scale(260), sourceW = Scale(190);
    x = m;
    MoveWindow(g_authorLabel, x, y + Scale(6), labelW, rowH - Scale(6), TRUE);
    x += labelW;
    MoveWindow(g_author, x, y + Scale(2), authorW, Scale(400), TRUE);
    x += authorW + Scale(20);
    MoveWindow(g_sourceLabel, x, y + Scale(6), labelW, rowH - Scale(6), TRUE);
    x += labelW;
    MoveWindow(g_source, x, y + Scale(2), sourceW, Scale(300), TRUE);
    // Theme: [combo], on the right.
    int themeW = Scale(130), themeLabelW = Scale(52);
    x = std::max(x + sourceW + Scale(20), w - m - themeW - themeLabelW);
    MoveWindow(g_themeLabel, x, y + Scale(6), themeLabelW, rowH - Scale(6), TRUE);
    MoveWindow(g_theme, x + themeLabelW, y + Scale(2), themeW, Scale(300), TRUE);

    int btnY = h - m - rowH;
    int listY = y + rowH + Scale(6);
    MoveWindow(g_list, m, listY, std::max(0, w - 2 * m), std::max(0, btnY - gap - listY), TRUE);

    static const int widths[BtnCount] = {100, 90, 100, 90, 100, 100};
    x = m;
    for (int i = 0; i < BtnCount; i++) {
        int bw = Scale(widths[i]);
        if (i == BtnPage) x = std::max(x, w - m - bw);  // on the right
        MoveWindow(g_buttons[i], x, btnY, bw, rowH, TRUE);
        x += bw + Scale(6);
        if (i == BtnToggle || i == BtnUpdateAll) x += Scale(12);
    }
}

static HWND MakeCombo(HWND parent, int id, std::initializer_list<const wchar_t*> items) {
    HWND c = CreateWindowExW(0, WC_COMBOBOXW, L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST,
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
    g_view = MakeCombo(hwnd, IDC_VIEW, {L"Installed mods", L"Updates available", L"All mods (online catalog)"});
    g_refresh = CreateWindowExW(0, L"BUTTON", L"Refresh (F5)", WS_CHILD | WS_VISIBLE | WS_TABSTOP, 0, 0, 0, 0, hwnd,
                                (HMENU)IDC_REFRESH, g_inst, nullptr);

    g_authorLabel = CreateWindowExW(0, L"STATIC", L"Author:", WS_CHILD | WS_VISIBLE, 0, 0, 0, 0, hwnd,
                                    (HMENU)IDC_AUTHOR_LABEL, g_inst, nullptr);
    g_author = MakeCombo(hwnd, IDC_AUTHOR, {L"All authors"});
    g_sourceLabel = CreateWindowExW(0, L"STATIC", L"Source:", WS_CHILD | WS_VISIBLE, 0, 0, 0, 0, hwnd,
                                    (HMENU)IDC_SOURCE_LABEL, g_inst, nullptr);
    g_source = MakeCombo(hwnd, IDC_SOURCE, {L"Local and online", L"Local only", L"Online only"});
    g_themeLabel = CreateWindowExW(0, L"STATIC", L"Theme:", WS_CHILD | WS_VISIBLE, 0, 0, 0, 0, hwnd,
                                   (HMENU)IDC_THEME_LABEL, g_inst, nullptr);
    g_theme = MakeCombo(hwnd, IDC_THEME, {L"System", L"Light", L"Dark"});
    SendMessageW(g_theme, CB_SETCURSEL, g_themeMode, 0);

    g_list = CreateWindowExW(0, WC_LISTVIEWW, L"",
                             WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_OWNERDATA |
                                 LVS_SHOWSELALWAYS,
                             0, 0, 0, 0, hwnd, (HMENU)IDC_LIST, g_inst, nullptr);
    SendMessageW(g_list, LVM_SETEXTENDEDLISTVIEWSTYLE, 0,
                 LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP | LVS_EX_INFOTIP);
    SetWindowSubclass(g_list, ListSubclassProc, 1, 0);

    struct {
        const wchar_t* title;
        int width;
        int fmt;
    } cols[ColCount] = {{L"Name", 220, LVCFMT_LEFT},   {L"ID", 190, LVCFMT_LEFT},    {L"Version", 70, LVCFMT_LEFT},
                        {L"Latest", 110, LVCFMT_LEFT}, {L"Status", 90, LVCFMT_LEFT}, {L"Users", 70, LVCFMT_RIGHT},
                        {L"Author", 130, LVCFMT_LEFT}, {L"Description", 380, LVCFMT_LEFT}};
    for (int i = 0; i < ColCount; i++) {
        LVCOLUMNW c{};
        c.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT;
        c.pszText = (LPWSTR)cols[i].title;
        c.cx = Scale(cols[i].width);
        c.fmt = cols[i].fmt;
        SendMessageW(g_list, LVM_INSERTCOLUMNW, i, (LPARAM)&c);
    }

    const wchar_t* labels[BtnCount] = {L"&Toggle", L"&Update", L"Update &all", L"&Install", L"Uninstall",
                                       L"Mod &page"};
    for (int i = 0; i < BtnCount; i++)
        g_buttons[i] = CreateWindowExW(0, L"BUTTON", labels[i], WS_CHILD | WS_VISIBLE | WS_TABSTOP, 0, 0, 0, 0, hwnd,
                                       (HMENU)(INT_PTR)(IDC_TOGGLE + i), g_inst, nullptr);

    // A plain static as the status line (the status bar control has no dark style).
    g_status = CreateWindowExW(0, L"STATIC", L"",
                               WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX | SS_ENDELLIPSIS | SS_CENTERIMAGE, 0, 0, 0, 0,
                               hwnd, (HMENU)IDC_STATUS, g_inst, nullptr);
    ApplyFont();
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
        case LVN_COLUMNCLICK: {
            int col = ((NMLISTVIEW*)nm)->iSubItem;
            if (col == g_sortCol) {
                g_sortAsc = !g_sortAsc;
            } else {
                g_sortCol = col;
                g_sortAsc = !(col == ColUsers || col == ColLatest);
            }
            RebuildRows();
            return 0;
        }
        case LVN_ITEMCHANGED:
        case LVN_ODSTATECHANGED:
            UpdateButtons();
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
            ReloadAll();
            StartRegistryWatcher(hwnd);
            StartCatalogLoad();
            SetFocus(g_list);
            return 0;
        case WM_SIZE:
            Layout();
            return 0;
        case WM_GETMINMAXINFO: {
            auto* mmi = (MINMAXINFO*)lp;
            mmi->ptMinTrackSize = {Scale(820), Scale(380)};
            return 0;
        }
        case WM_DPICHANGED: {
            g_dpi = HIWORD(wp);
            ApplyFont();
            auto* r = (RECT*)lp;
            SetWindowPos(hwnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            Layout();
            return 0;
        }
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
                    if (HIWORD(wp) == CBN_SELCHANGE) RebuildRows();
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
                case IDC_PAGE: OpenModPage(); break;
            }
            return 0;
        case WM_APP_REGCHANGED:
            // Changes come in bursts (an install writes several values):
            // reload once things settle.
            SetTimer(hwnd, TIMER_RELOAD, 400, nullptr);
            return 0;
        case WM_TIMER:
            if (wp == TIMER_RELOAD) {
                KillTimer(hwnd, TIMER_RELOAD);
                ReloadAll();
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
            if (g_busy && MessageBoxW(hwnd, L"An operation is still running. Quit anyway?", L"Windhawk Mod Manager",
                                      MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES)
                return 0;
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            if (g_watchStop) SetEvent(g_watchStop);
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, LPWSTR, int show) {
    g_inst = inst;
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

    HICON icon = nullptr, iconSmall = nullptr;
    if (!g_cfg.root.empty()) ExtractIconExW((g_cfg.root + L"\\windhawk.exe").c_str(), 0, &icon, &iconSmall, 1);

    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = L"WindhawkModManager";
    wc.hIcon = icon ? icon : LoadIconW(nullptr, IDI_APPLICATION);
    wc.hIconSm = iconSmall ? iconSmall : wc.hIcon;
    RegisterClassExW(&wc);

    UINT dpi = GetDpiForSystem();
    HWND hwnd = CreateWindowExW(WS_EX_CONTROLPARENT, wc.lpszClassName, L"Windhawk Mod Manager", WS_OVERLAPPEDWINDOW,
                                CW_USEDEFAULT, CW_USEDEFAULT, MulDiv(1200, dpi, 96), MulDiv(720, dpi, 96), nullptr,
                                nullptr, inst, nullptr);
    if (!hwnd) return 1;
    ShowWindow(hwnd, show);
    UpdateWindow(hwnd);

    ACCEL accels[] = {{FCONTROL | FVIRTKEY, 'F', IDM_FOCUS_SEARCH}, {FVIRTKEY, VK_F5, IDM_REFRESH}};
    HACCEL haccel = CreateAcceleratorTableW(accels, _countof(accels));

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (TranslateAcceleratorW(hwnd, haccel, &msg)) continue;
        if (IsDialogMessageW(hwnd, &msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    DestroyAcceleratorTable(haccel);
    return 0;
}
