// Luna Encoder (C++) - un petit lecteur / ecrivain JSON pour les reglages.
#pragma once
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

struct JVal {
    enum Type { Null, Bool, Num, Str, Arr, Obj } t = Null;
    bool b = false;
    double n = 0;
    std::string s;
    std::vector<JVal> a;
    std::vector<std::pair<std::string, JVal>> o;

    const JVal* get(const std::string& k) const {
        for (auto& p : o) if (p.first == k) return &p.second;
        return nullptr;
    }
    double num(const std::string& k, double d) const {
        auto v = get(k);
        if (v && v->t == Num) return v->n;
        if (v && v->t == Bool) return v->b ? 1 : 0;
        return d;
    }
    std::string str(const std::string& k, const std::string& d = "") const {
        auto v = get(k);
        return v && v->t == Str ? v->s : d;
    }
    bool flag(const std::string& k, bool d = false) const {
        auto v = get(k);
        if (v && v->t == Bool) return v->b;
        if (v && v->t == Num) return v->n != 0;
        return d;
    }
    bool is_null_or_missing(const std::string& k) const {
        auto v = get(k);
        return !v || v->t == Null;
    }
    void set(const std::string& k, JVal v) {
        for (auto& p : o) if (p.first == k) { p.second = std::move(v); return; }
        o.push_back({k, std::move(v)});
    }
    static JVal S(const std::string& x) { JVal v; v.t = Str; v.s = x; return v; }
    static JVal N(double x) { JVal v; v.t = Num; v.n = x; return v; }
    static JVal B(bool x) { JVal v; v.t = Bool; v.b = x; return v; }
    static JVal O() { JVal v; v.t = Obj; return v; }
    static JVal A() { JVal v; v.t = Arr; return v; }
};

namespace jsondetail {
struct Parser {
    const char* p;
    const char* e;
    void ws() { while (p < e && (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t')) p++; }
    static void put_utf8(std::string& s, unsigned cp) {
        if (cp < 0x80) s += (char)cp;
        else if (cp < 0x800) { s += (char)(0xC0 | (cp >> 6)); s += (char)(0x80 | (cp & 0x3F)); }
        else if (cp < 0x10000) { s += (char)(0xE0 | (cp >> 12)); s += (char)(0x80 | ((cp >> 6) & 0x3F)); s += (char)(0x80 | (cp & 0x3F)); }
        else { s += (char)(0xF0 | (cp >> 18)); s += (char)(0x80 | ((cp >> 12) & 0x3F)); s += (char)(0x80 | ((cp >> 6) & 0x3F)); s += (char)(0x80 | (cp & 0x3F)); }
    }
    unsigned hex4() {
        unsigned v = 0;
        for (int i = 0; i < 4 && p < e; i++, p++) {
            char c = *p;
            v <<= 4;
            if (c >= '0' && c <= '9') v |= c - '0';
            else if (c >= 'a' && c <= 'f') v |= c - 'a' + 10;
            else if (c >= 'A' && c <= 'F') v |= c - 'A' + 10;
        }
        return v;
    }
    bool str(std::string& out) {
        if (p >= e || *p != '"') return false;
        p++;
        while (p < e && *p != '"') {
            if (*p == '\\' && p + 1 < e) {
                p++;
                char c = *p++;
                switch (c) {
                case 'n': out += '\n'; break;
                case 't': out += '\t'; break;
                case 'r': out += '\r'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'u': {
                    unsigned cp = hex4();
                    if (cp >= 0xD800 && cp < 0xDC00 && p + 1 < e && p[0] == '\\' && p[1] == 'u') {
                        p += 2;
                        unsigned lo = hex4();
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    }
                    put_utf8(out, cp);
                    break;
                }
                default: out += c;
                }
            } else out += *p++;
        }
        if (p < e) p++;
        return true;
    }
    bool val(JVal& v) {
        ws();
        if (p >= e) return false;
        char c = *p;
        if (c == '{') {
            v.t = JVal::Obj; p++; ws();
            if (p < e && *p == '}') { p++; return true; }
            while (p < e) {
                ws();
                std::string k;
                if (!str(k)) return false;
                ws();
                if (p >= e || *p != ':') return false;
                p++;
                JVal x;
                if (!val(x)) return false;
                v.o.push_back({k, std::move(x)});
                ws();
                if (p < e && *p == ',') { p++; continue; }
                if (p < e && *p == '}') { p++; return true; }
                return false;
            }
            return false;
        }
        if (c == '[') {
            v.t = JVal::Arr; p++; ws();
            if (p < e && *p == ']') { p++; return true; }
            while (p < e) {
                JVal x;
                if (!val(x)) return false;
                v.a.push_back(std::move(x));
                ws();
                if (p < e && *p == ',') { p++; continue; }
                if (p < e && *p == ']') { p++; return true; }
                return false;
            }
            return false;
        }
        if (c == '"') { v.t = JVal::Str; return str(v.s); }
        if (e - p >= 4 && !strncmp(p, "true", 4)) { v.t = JVal::Bool; v.b = true; p += 4; return true; }
        if (e - p >= 5 && !strncmp(p, "false", 5)) { v.t = JVal::Bool; v.b = false; p += 5; return true; }
        if (e - p >= 4 && !strncmp(p, "null", 4)) { v.t = JVal::Null; p += 4; return true; }
        char* end = nullptr;
        double d = strtod(p, &end);
        if (end == p) return false;
        v.t = JVal::Num; v.n = d; p = end;
        return true;
    }
};

inline void esc(std::string& out, const std::string& s) {
    out += '"';
    for (unsigned char c : s) {
        if (c == '"') out += "\\\"";
        else if (c == '\\') out += "\\\\";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (c == '\t') out += "\\t";
        else if (c < 0x20) { char b[8]; snprintf(b, sizeof(b), "\\u%04x", c); out += b; }
        else out += (char)c;
    }
    out += '"';
}

inline void write(std::string& out, const JVal& v, int ind) {
    std::string pad(ind * 1, ' '), pad2((ind + 1) * 1, ' ');
    switch (v.t) {
    case JVal::Null: out += "null"; break;
    case JVal::Bool: out += v.b ? "true" : "false"; break;
    case JVal::Num: {
        char b[64];
        if (v.n == (long long)v.n && v.n > -1e15 && v.n < 1e15) snprintf(b, sizeof(b), "%lld", (long long)v.n);
        else snprintf(b, sizeof(b), "%.10g", v.n);
        out += b;
        break;
    }
    case JVal::Str: esc(out, v.s); break;
    case JVal::Arr:
        out += "[";
        for (size_t i = 0; i < v.a.size(); i++) { out += i ? ",\n" : "\n"; out += pad2; write(out, v.a[i], ind + 1); }
        out += v.a.empty() ? "]" : "\n" + pad + "]";
        break;
    case JVal::Obj:
        out += "{";
        for (size_t i = 0; i < v.o.size(); i++) {
            out += i ? ",\n" : "\n"; out += pad2;
            esc(out, v.o[i].first); out += ": ";
            write(out, v.o[i].second, ind + 1);
        }
        out += v.o.empty() ? "}" : "\n" + pad + "}";
        break;
    }
}
} // namespace jsondetail

inline bool json_parse(const std::string& text, JVal& out) {
    jsondetail::Parser ps{text.data(), text.data() + text.size()};
    // saute un eventuel BOM UTF-8
    if (text.size() >= 3 && (unsigned char)text[0] == 0xEF && (unsigned char)text[1] == 0xBB && (unsigned char)text[2] == 0xBF) ps.p += 3;
    return ps.val(out);
}

inline std::string json_write(const JVal& v) {
    std::string out;
    jsondetail::write(out, v, 0);
    out += "\n";
    return out;
}
