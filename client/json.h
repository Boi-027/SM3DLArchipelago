// A small JSON reader for what the Archipelago server sends.
#pragma once

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace ap {

struct Json {
    enum Type { Null, Bool, Num, Str, Arr, Obj } t = Null;
    double n = 0;
    bool b = false;
    std::string s;
    std::vector<Json> a;
    std::map<std::string, Json> o;
    const Json& operator[](const char* k) const {
        static const Json none;
        auto it = o.find(k);
        return it == o.end() ? none : it->second;
    }
    int64_t i() const { return int64_t(n); }
};

inline void skip_ws(const char*& p) {
    while (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t') ++p;
}

inline void put_utf8(std::string& out, uint32_t cp) {
    if (cp < 0x80) out += char(cp);
    else if (cp < 0x800) out += char(0xC0 | (cp >> 6)), out += char(0x80 | (cp & 0x3F));
    else if (cp < 0x10000) out += char(0xE0 | (cp >> 12)), out += char(0x80 | ((cp >> 6) & 0x3F)), out += char(0x80 | (cp & 0x3F));
    else out += char(0xF0 | (cp >> 18)), out += char(0x80 | ((cp >> 12) & 0x3F)), out += char(0x80 | ((cp >> 6) & 0x3F)),
        out += char(0x80 | (cp & 0x3F));
}

inline bool parse(const char*& p, Json& v, int depth = 0) {
    if (depth > 64) return false;
    skip_ws(p);
    if (*p == '{') {
        v.t = Json::Obj, ++p, skip_ws(p);
        if (*p == '}') return ++p, true;
        for (;;) {
            Json key;
            skip_ws(p);
            if (*p != '"' || !parse(p, key, depth + 1)) return false;
            skip_ws(p);
            if (*p++ != ':') return false;
            if (!parse(p, v.o[key.s], depth + 1)) return false;
            skip_ws(p);
            if (*p == ',') { ++p; continue; }
            if (*p == '}') return ++p, true;
            return false;
        }
    }
    if (*p == '[') {
        v.t = Json::Arr, ++p, skip_ws(p);
        if (*p == ']') return ++p, true;
        for (;;) {
            v.a.emplace_back();
            if (!parse(p, v.a.back(), depth + 1)) return false;
            skip_ws(p);
            if (*p == ',') { ++p; continue; }
            if (*p == ']') return ++p, true;
            return false;
        }
    }
    if (*p == '"') {
        v.t = Json::Str, ++p;
        while (*p && *p != '"') {
            if (*p != '\\') { v.s += *p++; continue; }
            ++p;
            switch (*p) {
                case 'n': v.s += '\n'; break;
                case 't': v.s += '\t'; break;
                case 'r': break;
                case 'b': case 'f': break;
                case 'u': {
                    if (std::strlen(p) < 5) return false;
                    uint32_t cp = uint32_t(std::strtoul(std::string(p + 1, 4).c_str(), nullptr, 16));
                    p += 4;
                    if (cp >= 0xD800 && cp < 0xDC00 && p[1] == '\\' && p[2] == 'u' && std::strlen(p) >= 7) {  // surrogate pair
                        const uint32_t lo = uint32_t(std::strtoul(std::string(p + 3, 4).c_str(), nullptr, 16));
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00), p += 6;
                    }
                    put_utf8(v.s, cp);
                    break;
                }
                case 0: return false;
                default: v.s += *p;
            }
            ++p;
        }
        if (*p != '"') return false;
        return ++p, true;
    }
    if (!std::strncmp(p, "true", 4)) return v.t = Json::Bool, v.b = true, p += 4, true;
    if (!std::strncmp(p, "false", 5)) return v.t = Json::Bool, p += 5, true;
    if (!std::strncmp(p, "null", 4)) return p += 4, true;
    char* end = nullptr;
    v.n = std::strtod(p, &end);
    if (end == p) return false;
    v.t = Json::Num, p = end;
    return true;
}

inline std::string quote(const std::string& s) {
    std::string out = "\"";
    for (unsigned char ch : s) {
        if (ch == '"' || ch == '\\') out += '\\', out += char(ch);
        else if (ch == '\n') out += "\\n";
        else if (ch < 0x20) { char b[8]; std::snprintf(b, sizeof b, "\\u%04x", ch); out += b; }
        else out += char(ch);
    }
    return out + "\"";
}

} // namespace ap
