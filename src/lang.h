// Languages of the interface. The English text is the key: tr("Armory") gives "Zbrojownia" in Polish.
// The Polish texts are in src/lang/pl_*.inc, one file per part of the game.
#pragma once
#include <set>
#include <string>

enum Lang { LANG_EN, LANG_PL, LANG_COUNT };
extern int g_lang;
const char* langName(int lang); // "English", "Polski"
int systemLang();               // the language of the computer (Polish or else English)

// mark a string stored in a table (item names, building names ...) as one to translate where it is shown
#define N_(s) s

// translate a text. Anything from "##" on (an ImGui id) is kept as it is, so ids don't change with the language.
const char* tr(const char* en);
inline const char* tr(const std::string& en) { return tr(en.c_str()); }
// printf with a translated format: the translation keeps the same %d / %s in the same order
std::string trf(const char* fmt, ...);
// a count with its noun: trn(n, "%d man", "%d men"). The Polish text of the plural key has three forms
// "one|few|many" (1 żołnierz | 2-4 żołnierzy ... ), chosen by the Polish rule
std::string trn(int n, const char* one, const char* many);
// a window title that keeps the same window when the language changes ("Zbrojownia###Armory")
std::string trw(const char* en);

// texts shown in Polish that have no translation yet (the test modes write them out)
const std::set<std::string>& trMissing();
