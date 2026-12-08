// Languages of the interface: look-up of the Polish texts (see lang.h).
#include "lang.h"

#include <cctype>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unordered_map>
#include <vector>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

int g_lang = LANG_EN;

namespace {

struct TrPair {
    const char* en;
    const char* pl;
};

// English text -> Polish text. A plural (trn) key gives three forms: "one|few|many"
const TrPair PL[] = {
#include "lang/pl_ui.inc"
#include "lang/pl_designer.inc"
#include "lang/pl_squads.inc"
#include "lang/pl_blueprint.inc"
#include "lang/pl_defs.inc"
#include "lang/pl_game.inc"
#include "lang/pl_versus.inc"
    {nullptr, nullptr}};

const std::unordered_map<std::string, const char*>& table() {
    static const std::unordered_map<std::string, const char*> t = [] {
        std::unordered_map<std::string, const char*> m;
        for (const TrPair& p : PL)
            if (p.en) m.emplace(p.en, p.pl); // the first one wins
        return m;
    }();
    return t;
}

std::set<std::string> g_missing;

const char* lookup(const std::string& key) {
    auto& t = table();
    auto it = t.find(key);
    if (it != t.end()) return it->second;
    bool letter = false;
    for (char c : key) letter = letter || std::isalpha((unsigned char)c);
    if (letter) g_missing.insert(key);
    return nullptr;
}

std::string vformat(const char* fmt, va_list ap) {
    va_list ap2;
    va_copy(ap2, ap);
    char buf[512];
    int n = vsnprintf(buf, sizeof buf, fmt, ap);
    std::string s;
    if (n < 0) s = fmt;
    else if (n < (int)sizeof buf) s.assign(buf, n);
    else {
        s.resize(n + 1);
        vsnprintf(&s[0], n + 1, fmt, ap2);
        s.resize(n);
    }
    va_end(ap2);
    return s;
}

std::string format1(const char* fmt, int n) {
    char buf[256];
    snprintf(buf, sizeof buf, fmt, n);
    return buf;
}

} // namespace

const char* langName(int lang) { return lang == LANG_PL ? "Polski" : "English"; }

int systemLang() {
#if defined(_WIN32)
    if (PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_POLISH) return LANG_PL;
#else
    for (const char* v : {"LC_ALL", "LC_MESSAGES", "LANG"}) {
        const char* s = getenv(v);
        if (s && *s) return std::strncmp(s, "pl", 2) == 0 ? LANG_PL : LANG_EN;
    }
#endif
    return LANG_EN;
}

const char* tr(const char* en) {
    if (g_lang == LANG_EN || !en || !*en) return en;
    const char* id = std::strstr(en, "##");
    if (!id) {
        const char* p = lookup(en);
        return p ? p : en;
    }
    static std::unordered_map<std::string, std::string> withId; // nodes stay put, so the texts do too
    auto it = withId.find(en);
    if (it != withId.end()) return it->second.c_str();
    const char* p = lookup(std::string(en, id - en));
    if (!p) return en;
    return withId.emplace(en, std::string(p) + id).first->second.c_str();
}

std::string trf(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    std::string s = vformat(tr(fmt), ap);
    va_end(ap);
    return s;
}

std::string trn(int n, const char* one, const char* many) {
    if (g_lang == LANG_PL) {
        if (const char* p = lookup(many)) {
            int a = n < 0 ? -n : n;
            int form = a == 1 ? 0 : (a % 10 >= 2 && a % 10 <= 4 && (a % 100 < 12 || a % 100 > 14) ? 1 : 2);
            std::string s(p);
            size_t b = 0;
            for (int k = 0; k < form; k++) {
                size_t bar = s.find('|', b);
                if (bar == std::string::npos) break;
                b = bar + 1;
            }
            size_t e = s.find('|', b);
            return format1(s.substr(b, e == std::string::npos ? std::string::npos : e - b).c_str(), n);
        }
    }
    return format1(n == 1 ? one : many, n);
}

std::string trw(const char* en) { return std::string(tr(en)) + "###" + en; }

const std::set<std::string>& trMissing() { return g_missing; }
