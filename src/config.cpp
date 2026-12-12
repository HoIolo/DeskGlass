#include "config.h"

#include <shlobj.h>
#include <shlwapi.h>
#include <fstream>
#include <sstream>
#include <algorithm>
#include <cwctype>

namespace dg {

std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int needed = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string out(needed, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), out.data(), needed, nullptr, nullptr);
    return out;
}

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int needed = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring out(needed, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), out.data(), needed);
    return out;
}

std::wstring ToLowerW(const std::wstring& s) {
    std::wstring out = s;
    std::transform(out.begin(), out.end(), out.begin(), [](wchar_t c) { return (wchar_t)std::towlower(c); });
    return out;
}

AppConfig AppConfig::CreateDefault() {
    AppConfig cfg;
    cfg.categories = {
        { L"apps",     L"应用软件", L".lnk;.exe;.msi;.url;.appref-ms;.msc", false, true },
        { L"folders",  L"文件夹",   L"", true, true },
        { L"images",   L"图片视觉", L".png;.jpg;.jpeg;.gif;.webp;.bmp;.svg;.ico;.psd;.tif;.tiff;.heic;.raw;.avif", false, true },
        { L"docs",     L"文档办公", L".pdf;.doc;.docx;.xls;.xlsx;.ppt;.pptx;.txt;.md;.csv;.rtf;.epub;.wps;.et;.dps;.log", false, true },
        { L"media",    L"影音媒体", L".mp4;.mkv;.avi;.mov;.wmv;.flv;.webm;.mp3;.wav;.flac;.aac;.m4a;.ogg", false, true },
        { L"archives", L"压缩脚本", L".zip;.rar;.7z;.tar;.gz;.xz;.bz2;.bat;.cmd;.ps1;.py;.sh;.js;.ts;.json;.xml;.yaml;.yml;.ini;.sql", false, true },
        { L"other",    L"其他文件", L"*", false, true }
    };
    return cfg;
}

void AppConfig::ApplyThemePreset(int presetIndex) {
    switch (presetIndex) {
        case 0: // 极夜黑玻璃 (Dark Obsidian)
            blurMode = BlurMode::Acrylic;
            tintR = 22; tintG = 26; tintB = 36;
            opacity = 155; borderAlpha = 68;
            textR = 245; textG = 248; textB = 255;
            accentR = 96; accentG = 165; accentB = 250;
            lightText = true;
            break;
        case 1: // 冰雪白玻璃 (Light Frost)
            blurMode = BlurMode::Acrylic;
            tintR = 242; tintG = 246; tintB = 252;
            opacity = 175; borderAlpha = 120;
            textR = 20; textG = 25; textB = 38;
            accentR = 37; accentG = 99; accentB = 235;
            lightText = false;
            break;
        case 2: // 晴空蓝玻璃 (Ocean Mist)
            blurMode = BlurMode::Acrylic;
            tintR = 16; tintG = 42; tintB = 68;
            opacity = 150; borderAlpha = 85;
            textR = 240; textG = 249; textB = 255;
            accentR = 56; accentG = 189; accentB = 248;
            lightText = true;
            break;
        case 3: // 极光紫玻璃 (Aurora Violet)
            blurMode = BlurMode::Acrylic;
            tintR = 38; tintG = 24; tintB = 58;
            opacity = 155; borderAlpha = 85;
            textR = 248; textG = 244; textB = 255;
            accentR = 192; accentG = 132; accentB = 252;
            lightText = true;
            break;
        case 4: // 透明极简 (Ultra Clear)
            blurMode = BlurMode::Blur;
            tintR = 18; tintG = 20; tintB = 26;
            opacity = 75; borderAlpha = 55;
            textR = 250; textG = 252; textB = 255;
            accentR = 125; accentG = 211; accentB = 252;
            lightText = true;
            break;
        default:
            break;
    }
}

std::wstring GetConfigFilePath() {
    wchar_t exePath[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    PathRemoveFileSpecW(exePath);
    std::wstring portablePath = std::wstring(exePath) + L"\\deskglass_config.json";

    // Prefer AppData\DeskGlass so desktop doesn't get cluttered if exe is on desktop,
    // unless a portable config file already exists next to the exe.
    if (GetFileAttributesW(portablePath.c_str()) != INVALID_FILE_ATTRIBUTES) {
        return portablePath;
    }

    PWSTR appData = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &appData)) && appData) {
        std::wstring dir = std::wstring(appData) + L"\\DeskGlass";
        CoTaskMemFree(appData);
        CreateDirectoryW(dir.c_str(), nullptr);
        return dir + L"\\config.json";
    }
    return portablePath;
}

// ---------- Minimal Zero-Dependency JSON Parser & Writer ----------
namespace {

std::string EscapeJson(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (unsigned char c : s) {
        switch (c) {
            case '\"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out.push_back((char)c);
                }
        }
    }
    return out;
}

struct JsonValue {
    enum Type { Null, Bool, Number, String, Array, Object } type = Null;
    bool bVal = false;
    double nVal = 0.0;
    std::string sVal;
    std::vector<JsonValue> aVal;
    std::unordered_map<std::string, JsonValue> oVal;

    int AsInt(int def) const { return type == Number ? (int)nVal : def; }
    bool AsBool(bool def) const { return type == Bool ? bVal : def; }
    std::string AsStr(const std::string& def = "") const { return type == String ? sVal : def; }
    const JsonValue* Get(const std::string& k) const {
        if (type != Object) return nullptr;
        auto it = oVal.find(k);
        return it == oVal.end() ? nullptr : &it->second;
    }
};

class JsonParser {
public:
    explicit JsonParser(const std::string& src) : s_(src), i_(0) {}

    bool Parse(JsonValue& out) {
        SkipWs();
        if (!ParseValue(out)) return false;
        SkipWs();
        return i_ == s_.size();
    }

private:
    const std::string& s_;
    size_t i_;

    void SkipWs() {
        while (i_ < s_.size() && (s_[i_] == ' ' || s_[i_] == '\t' || s_[i_] == '\r' || s_[i_] == '\n'))
            ++i_;
    }

    bool Consume(char c) {
        SkipWs();
        if (i_ < s_.size() && s_[i_] == c) { ++i_; return true; }
        return false;
    }

    bool ParseValue(JsonValue& out) {
        SkipWs();
        if (i_ >= s_.size()) return false;
        char c = s_[i_];
        if (c == '{') return ParseObject(out);
        if (c == '[') return ParseArray(out);
        if (c == '"') { out.type = JsonValue::String; return ParseString(out.sVal); }
        if (c == 't' && s_.compare(i_, 4, "true") == 0) { i_ += 4; out.type = JsonValue::Bool; out.bVal = true; return true; }
        if (c == 'f' && s_.compare(i_, 5, "false") == 0) { i_ += 5; out.type = JsonValue::Bool; out.bVal = false; return true; }
        if (c == 'n' && s_.compare(i_, 4, "null") == 0) { i_ += 4; out.type = JsonValue::Null; return true; }
        if (c == '-' || (c >= '0' && c <= '9')) return ParseNumber(out);
        return false;
    }

    bool ParseString(std::string& out) {
        if (i_ >= s_.size() || s_[i_] != '"') return false;
        ++i_;
        out.clear();
        while (i_ < s_.size()) {
            char c = s_[i_++];
            if (c == '"') return true;
            if (c == '\\') {
                if (i_ >= s_.size()) return false;
                char e = s_[i_++];
                switch (e) {
                    case '"': out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/': out.push_back('/'); break;
                    case 'b': out.push_back('\b'); break;
                    case 'f': out.push_back('\f'); break;
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    case 'u': {
                        if (i_ + 4 > s_.size()) return false;
                        unsigned int code = 0;
                        for (int k = 0; k < 4; ++k) {
                            char h = s_[i_++];
                            code <<= 4;
                            if (h >= '0' && h <= '9') code |= (h - '0');
                            else if (h >= 'a' && h <= 'f') code |= (h - 'a' + 10);
                            else if (h >= 'A' && h <= 'F') code |= (h - 'A' + 10);
                            else return false;
                        }
                        if (code < 0x80) {
                            out.push_back((char)code);
                        } else if (code < 0x800) {
                            out.push_back((char)(0xC0 | (code >> 6)));
                            out.push_back((char)(0x80 | (code & 0x3F)));
                        } else {
                            out.push_back((char)(0xE0 | (code >> 12)));
                            out.push_back((char)(0x80 | ((code >> 6) & 0x3F)));
                            out.push_back((char)(0x80 | (code & 0x3F)));
                        }
                        break;
                    }
                    default: return false;
                }
            } else {
                out.push_back(c);
            }
        }
        return false;
    }

    bool ParseNumber(JsonValue& out) {
        size_t start = i_;
        if (s_[i_] == '-') ++i_;
        while (i_ < s_.size() && s_[i_] >= '0' && s_[i_] <= '9') ++i_;
        if (i_ < s_.size() && s_[i_] == '.') {
            ++i_;
            while (i_ < s_.size() && s_[i_] >= '0' && s_[i_] <= '9') ++i_;
        }
        if (i_ < s_.size() && (s_[i_] == 'e' || s_[i_] == 'E')) {
            ++i_;
            if (i_ < s_.size() && (s_[i_] == '+' || s_[i_] == '-')) ++i_;
            while (i_ < s_.size() && s_[i_] >= '0' && s_[i_] <= '9') ++i_;
        }
        try {
            out.type = JsonValue::Number;
            out.nVal = std::stod(s_.substr(start, i_ - start));
            return true;
        } catch (...) {
            return false;
        }
    }

    bool ParseArray(JsonValue& out) {
        if (!Consume('[')) return false;
        out.type = JsonValue::Array;
        out.aVal.clear();
        SkipWs();
        if (Consume(']')) return true;
        while (true) {
            JsonValue elem;
            if (!ParseValue(elem)) return false;
            out.aVal.push_back(std::move(elem));
            if (Consume(']')) return true;
            if (!Consume(',')) return false;
        }
    }

    bool ParseObject(JsonValue& out) {
        if (!Consume('{')) return false;
        out.type = JsonValue::Object;
        out.oVal.clear();
        SkipWs();
        if (Consume('}')) return true;
        while (true) {
            SkipWs();
            std::string key;
            if (!ParseString(key)) return false;
            if (!Consume(':')) return false;
            JsonValue val;
            if (!ParseValue(val)) return false;
            out.oVal[std::move(key)] = std::move(val);
            if (Consume('}')) return true;
            if (!Consume(',')) return false;
        }
    }
};

} // namespace

bool LoadConfig(AppConfig& outConfig) {
    outConfig = AppConfig::CreateDefault();
    std::wstring path = GetConfigFilePath();
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs.is_open()) {
        outConfig.autoStart = IsAutoStartEnabled();
        return false;
    }
    std::ostringstream ss;
    ss << ifs.rdbuf();
    std::string content = ss.str();
    // Strip UTF-8 BOM if present
    if (content.size() >= 3 && (unsigned char)content[0] == 0xEF &&
        (unsigned char)content[1] == 0xBB && (unsigned char)content[2] == 0xBF) {
        content.erase(0, 3);
    }

    JsonValue root;
    JsonParser parser(content);
    if (!parser.Parse(root) || root.type != JsonValue::Object) {
        return false;
    }

    auto getInt = [&](const char* k, int def, int minV, int maxV) {
        if (auto* v = root.Get(k)) return std::clamp(v->AsInt(def), minV, maxV);
        return def;
    };
    auto getBool = [&](const char* k, bool def) {
        if (auto* v = root.Get(k)) return v->AsBool(def);
        return def;
    };

    outConfig.blurMode = (BlurMode)getInt("blurMode", (int)outConfig.blurMode, 0, 2);
    outConfig.tintR = getInt("tintR", outConfig.tintR, 0, 255);
    outConfig.tintG = getInt("tintG", outConfig.tintG, 0, 255);
    outConfig.tintB = getInt("tintB", outConfig.tintB, 0, 255);
    outConfig.opacity = getInt("opacity", outConfig.opacity, 20, 245);
    outConfig.borderAlpha = getInt("borderAlpha", outConfig.borderAlpha, 0, 255);
    outConfig.textR = getInt("textR", outConfig.textR, 0, 255);
    outConfig.textG = getInt("textG", outConfig.textG, 0, 255);
    outConfig.textB = getInt("textB", outConfig.textB, 0, 255);
    outConfig.accentR = getInt("accentR", outConfig.accentR, 0, 255);
    outConfig.accentG = getInt("accentG", outConfig.accentG, 0, 255);
    outConfig.accentB = getInt("accentB", outConfig.accentB, 0, 255);
    outConfig.cornerRadius = getInt("cornerRadius", outConfig.cornerRadius, 0, 28);
    outConfig.lightText = getBool("lightText", outConfig.lightText);

    outConfig.collapsedSize = getInt("collapsedSize", outConfig.collapsedSize, 56, 120);
    outConfig.iconSize = getInt("iconSize", outConfig.iconSize, 28, 72);
    outConfig.gridColumns = getInt("gridColumns", outConfig.gridColumns, 2, 10);
    outConfig.maxVisibleRows = getInt("maxVisibleRows", outConfig.maxVisibleRows, 2, 10);
    outConfig.expandDelayMs = getInt("expandDelayMs", outConfig.expandDelayMs, 0, 1000);
    outConfig.collapseDelayMs = getInt("collapseDelayMs", outConfig.collapseDelayMs, 80, 1500);
    outConfig.alwaysOnTop = getBool("alwaysOnTop", outConfig.alwaysOnTop);
    outConfig.hideEmptyCategories = getBool("hideEmptyCategories", outConfig.hideEmptyCategories);
    outConfig.hideNativeDesktopIcons = getBool("hideNativeDesktopIcons", outConfig.hideNativeDesktopIcons);
    outConfig.showImageThumbnails = getBool("showImageThumbnails", outConfig.showImageThumbnails);
    outConfig.autoStart = IsAutoStartEnabled();
    outConfig.arrangePreset = getInt("arrangePreset", outConfig.arrangePreset, 0, 2);

    if (auto* cats = root.Get("categories"); cats && cats->type == JsonValue::Array && !cats->aVal.empty()) {
        std::vector<CategoryConfig> parsed;
        for (const auto& item : cats->aVal) {
            if (item.type != JsonValue::Object) continue;
            CategoryConfig cc;
            if (auto* v = item.Get("id")) cc.id = Utf8ToWide(v->AsStr());
            if (auto* v = item.Get("name")) cc.name = Utf8ToWide(v->AsStr());
            if (auto* v = item.Get("extensions")) cc.extensions = Utf8ToWide(v->AsStr());
            if (auto* v = item.Get("matchFolders")) cc.matchFolders = v->AsBool(false);
            if (auto* v = item.Get("builtin")) cc.builtin = v->AsBool(false);
            if (auto* v = item.Get("posX")) cc.posX = v->AsInt(-1);
            if (auto* v = item.Get("posY")) cc.posY = v->AsInt(-1);
            if (auto* v = item.Get("hasCustomPos")) cc.hasCustomPos = v->AsBool(false);
            if (auto* v = item.Get("pinned")) cc.pinned = v->AsBool(false);
            if (!cc.id.empty() && !cc.name.empty()) {
                parsed.push_back(std::move(cc));
            }
        }
        if (!parsed.empty()) {
            outConfig.categories = std::move(parsed);
        }
    }

    if (auto* ov = root.Get("manualOverrides"); ov && ov->type == JsonValue::Object) {
        outConfig.manualOverrides.clear();
        for (const auto& [k, v] : ov->oVal) {
            if (v.type == JsonValue::String) {
                outConfig.manualOverrides[ToLowerW(Utf8ToWide(k))] = Utf8ToWide(v.sVal);
            }
        }
    }

    return true;
}

bool SaveConfig(const AppConfig& c) {
    std::wstring path = GetConfigFilePath();
    std::ostringstream o;
    o << "{\n";
    o << "  \"blurMode\": " << (int)c.blurMode << ",\n";
    o << "  \"tintR\": " << c.tintR << ",\n";
    o << "  \"tintG\": " << c.tintG << ",\n";
    o << "  \"tintB\": " << c.tintB << ",\n";
    o << "  \"opacity\": " << c.opacity << ",\n";
    o << "  \"borderAlpha\": " << c.borderAlpha << ",\n";
    o << "  \"textR\": " << c.textR << ",\n";
    o << "  \"textG\": " << c.textG << ",\n";
    o << "  \"textB\": " << c.textB << ",\n";
    o << "  \"accentR\": " << c.accentR << ",\n";
    o << "  \"accentG\": " << c.accentG << ",\n";
    o << "  \"accentB\": " << c.accentB << ",\n";
    o << "  \"cornerRadius\": " << c.cornerRadius << ",\n";
    o << "  \"lightText\": " << (c.lightText ? "true" : "false") << ",\n";
    o << "  \"collapsedSize\": " << c.collapsedSize << ",\n";
    o << "  \"iconSize\": " << c.iconSize << ",\n";
    o << "  \"gridColumns\": " << c.gridColumns << ",\n";
    o << "  \"maxVisibleRows\": " << c.maxVisibleRows << ",\n";
    o << "  \"expandDelayMs\": " << c.expandDelayMs << ",\n";
    o << "  \"collapseDelayMs\": " << c.collapseDelayMs << ",\n";
    o << "  \"alwaysOnTop\": " << (c.alwaysOnTop ? "true" : "false") << ",\n";
    o << "  \"hideEmptyCategories\": " << (c.hideEmptyCategories ? "true" : "false") << ",\n";
    o << "  \"hideNativeDesktopIcons\": " << (c.hideNativeDesktopIcons ? "true" : "false") << ",\n";
    o << "  \"showImageThumbnails\": " << (c.showImageThumbnails ? "true" : "false") << ",\n";
    o << "  \"arrangePreset\": " << c.arrangePreset << ",\n";

    o << "  \"categories\": [\n";
    for (size_t i = 0; i < c.categories.size(); ++i) {
        const auto& cat = c.categories[i];
        o << "    {\n";
        o << "      \"id\": \"" << EscapeJson(WideToUtf8(cat.id)) << "\",\n";
        o << "      \"name\": \"" << EscapeJson(WideToUtf8(cat.name)) << "\",\n";
        o << "      \"extensions\": \"" << EscapeJson(WideToUtf8(cat.extensions)) << "\",\n";
        o << "      \"matchFolders\": " << (cat.matchFolders ? "true" : "false") << ",\n";
        o << "      \"builtin\": " << (cat.builtin ? "true" : "false") << ",\n";
        o << "      \"posX\": " << cat.posX << ",\n";
        o << "      \"posY\": " << cat.posY << ",\n";
        o << "      \"hasCustomPos\": " << (cat.hasCustomPos ? "true" : "false") << ",\n";
        o << "      \"pinned\": " << (cat.pinned ? "true" : "false") << "\n";
        o << "    }" << (i + 1 < c.categories.size() ? "," : "") << "\n";
    }
    o << "  ],\n";

    o << "  \"manualOverrides\": {\n";
    size_t idx = 0;
    for (const auto& [k, v] : c.manualOverrides) {
        o << "    \"" << EscapeJson(WideToUtf8(k)) << "\": \"" << EscapeJson(WideToUtf8(v)) << "\"";
        if (++idx < c.manualOverrides.size()) o << ",";
        o << "\n";
    }
    o << "  }\n";
    o << "}\n";

    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) return false;
    std::string data = o.str();
    ofs.write(data.data(), (std::streamsize)data.size());
    return ofs.good();
}

bool SetAutoStartEnabled(bool enabled) {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_SET_VALUE, &hKey) != ERROR_SUCCESS) {
        return false;
    }
    bool ok = false;
    if (enabled) {
        wchar_t exePath[MAX_PATH] = {};
        GetModuleFileNameW(nullptr, exePath, MAX_PATH);
        std::wstring cmd = std::wstring(L"\"") + exePath + L"\"";
        ok = (RegSetValueExW(hKey, L"DeskGlass", 0, REG_SZ, (const BYTE*)cmd.c_str(), (DWORD)((cmd.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS);
    } else {
        LONG r = RegDeleteValueW(hKey, L"DeskGlass");
        ok = (r == ERROR_SUCCESS || r == ERROR_FILE_NOT_FOUND);
    }
    RegCloseKey(hKey);
    return ok;
}

bool IsAutoStartEnabled() {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_QUERY_VALUE, &hKey) != ERROR_SUCCESS) {
        return false;
    }
    DWORD type = 0;
    DWORD size = 0;
    LONG r = RegQueryValueExW(hKey, L"DeskGlass", nullptr, &type, nullptr, &size);
    RegCloseKey(hKey);
    return (r == ERROR_SUCCESS && type == REG_SZ && size > 0);
}

} // namespace dg
