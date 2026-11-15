#include "e200/romaji.h"

#include <string.h>

#include "e200/utf8.h"

typedef struct {
    const char *key;
    const char *kana;
} rule;

/* No key is the beginning of another, apart from "n", which is handled in
 * the code. */
static const rule rules[] = {
    {"a", "あ"}, {"i", "い"}, {"u", "う"}, {"e", "え"}, {"o", "お"},
    {"ka", "か"}, {"ki", "き"}, {"ku", "く"}, {"ke", "け"}, {"ko", "こ"},
    {"sa", "さ"}, {"si", "し"}, {"su", "す"}, {"se", "せ"}, {"so", "そ"},
    {"ta", "た"}, {"ti", "ち"}, {"tu", "つ"}, {"te", "て"}, {"to", "と"},
    {"na", "な"}, {"ni", "に"}, {"nu", "ぬ"}, {"ne", "ね"}, {"no", "の"},
    {"ha", "は"}, {"hi", "ひ"}, {"hu", "ふ"}, {"he", "へ"}, {"ho", "ほ"},
    {"ma", "ま"}, {"mi", "み"}, {"mu", "む"}, {"me", "め"}, {"mo", "も"},
    {"ya", "や"}, {"yu", "ゆ"}, {"yo", "よ"}, {"yi", "い"}, {"ye", "いぇ"},
    {"ra", "ら"}, {"ri", "り"}, {"ru", "る"}, {"re", "れ"}, {"ro", "ろ"},
    {"wa", "わ"}, {"wi", "うぃ"}, {"wu", "う"}, {"we", "うぇ"}, {"wo", "を"},
    {"ga", "が"}, {"gi", "ぎ"}, {"gu", "ぐ"}, {"ge", "げ"}, {"go", "ご"},
    {"za", "ざ"}, {"zi", "じ"}, {"zu", "ず"}, {"ze", "ぜ"}, {"zo", "ぞ"},
    {"da", "だ"}, {"di", "ぢ"}, {"du", "づ"}, {"de", "で"}, {"do", "ど"},
    {"ba", "ば"}, {"bi", "び"}, {"bu", "ぶ"}, {"be", "べ"}, {"bo", "ぼ"},
    {"pa", "ぱ"}, {"pi", "ぴ"}, {"pu", "ぷ"}, {"pe", "ぺ"}, {"po", "ぽ"},
    {"nn", "ん"}, {"n'", "ん"}, {"xn", "ん"},

    {"shi", "し"}, {"chi", "ち"}, {"tsu", "つ"}, {"fu", "ふ"}, {"ji", "じ"},
    {"ca", "か"}, {"ci", "し"}, {"cu", "く"}, {"ce", "せ"}, {"co", "こ"},
    {"qa", "くぁ"}, {"qi", "くぃ"}, {"qu", "く"}, {"qe", "くぇ"}, {"qo", "くぉ"},

    {"kya", "きゃ"}, {"kyi", "きぃ"}, {"kyu", "きゅ"}, {"kye", "きぇ"}, {"kyo", "きょ"},
    {"gya", "ぎゃ"}, {"gyi", "ぎぃ"}, {"gyu", "ぎゅ"}, {"gye", "ぎぇ"}, {"gyo", "ぎょ"},
    {"sya", "しゃ"}, {"syi", "しぃ"}, {"syu", "しゅ"}, {"sye", "しぇ"}, {"syo", "しょ"},
    {"sha", "しゃ"}, {"shu", "しゅ"}, {"she", "しぇ"}, {"sho", "しょ"},
    {"zya", "じゃ"}, {"zyi", "じぃ"}, {"zyu", "じゅ"}, {"zye", "じぇ"}, {"zyo", "じょ"},
    {"ja", "じゃ"}, {"ju", "じゅ"}, {"je", "じぇ"}, {"jo", "じょ"},
    {"jya", "じゃ"}, {"jyi", "じぃ"}, {"jyu", "じゅ"}, {"jye", "じぇ"}, {"jyo", "じょ"},
    {"tya", "ちゃ"}, {"tyi", "ちぃ"}, {"tyu", "ちゅ"}, {"tye", "ちぇ"}, {"tyo", "ちょ"},
    {"cha", "ちゃ"}, {"chu", "ちゅ"}, {"che", "ちぇ"}, {"cho", "ちょ"},
    {"cya", "ちゃ"}, {"cyi", "ちぃ"}, {"cyu", "ちゅ"}, {"cye", "ちぇ"}, {"cyo", "ちょ"},
    {"dya", "ぢゃ"}, {"dyi", "ぢぃ"}, {"dyu", "ぢゅ"}, {"dye", "ぢぇ"}, {"dyo", "ぢょ"},
    {"nya", "にゃ"}, {"nyi", "にぃ"}, {"nyu", "にゅ"}, {"nye", "にぇ"}, {"nyo", "にょ"},
    {"hya", "ひゃ"}, {"hyi", "ひぃ"}, {"hyu", "ひゅ"}, {"hye", "ひぇ"}, {"hyo", "ひょ"},
    {"bya", "びゃ"}, {"byi", "びぃ"}, {"byu", "びゅ"}, {"bye", "びぇ"}, {"byo", "びょ"},
    {"pya", "ぴゃ"}, {"pyi", "ぴぃ"}, {"pyu", "ぴゅ"}, {"pye", "ぴぇ"}, {"pyo", "ぴょ"},
    {"mya", "みゃ"}, {"myi", "みぃ"}, {"myu", "みゅ"}, {"mye", "みぇ"}, {"myo", "みょ"},
    {"rya", "りゃ"}, {"ryi", "りぃ"}, {"ryu", "りゅ"}, {"rye", "りぇ"}, {"ryo", "りょ"},

    {"fa", "ふぁ"}, {"fi", "ふぃ"}, {"fe", "ふぇ"}, {"fo", "ふぉ"},
    {"fya", "ふゃ"}, {"fyu", "ふゅ"}, {"fyo", "ふょ"},
    {"va", "ゔぁ"}, {"vi", "ゔぃ"}, {"vu", "ゔ"}, {"ve", "ゔぇ"}, {"vo", "ゔぉ"},
    {"tsa", "つぁ"}, {"tsi", "つぃ"}, {"tse", "つぇ"}, {"tso", "つぉ"},
    {"tha", "てゃ"}, {"thi", "てぃ"}, {"thu", "てゅ"}, {"the", "てぇ"}, {"tho", "てょ"},
    {"dha", "でゃ"}, {"dhi", "でぃ"}, {"dhu", "でゅ"}, {"dhe", "でぇ"}, {"dho", "でょ"},
    {"twa", "とぁ"}, {"twi", "とぃ"}, {"twu", "とぅ"}, {"twe", "とぇ"}, {"two", "とぉ"},
    {"dwa", "どぁ"}, {"dwi", "どぃ"}, {"dwu", "どぅ"}, {"dwe", "どぇ"}, {"dwo", "どぉ"},
    {"wha", "うぁ"}, {"whi", "うぃ"}, {"whu", "う"}, {"whe", "うぇ"}, {"who", "うぉ"},
    {"kwa", "くぁ"}, {"gwa", "ぐぁ"},

    {"xa", "ぁ"}, {"xi", "ぃ"}, {"xu", "ぅ"}, {"xe", "ぇ"}, {"xo", "ぉ"},
    {"la", "ぁ"}, {"li", "ぃ"}, {"lu", "ぅ"}, {"le", "ぇ"}, {"lo", "ぉ"},
    {"xya", "ゃ"}, {"xyu", "ゅ"}, {"xyo", "ょ"}, {"lya", "ゃ"}, {"lyu", "ゅ"}, {"lyo", "ょ"},
    {"xtu", "っ"}, {"ltu", "っ"}, {"xtsu", "っ"}, {"ltsu", "っ"},
    {"xwa", "ゎ"}, {"lwa", "ゎ"}, {"xka", "ヵ"}, {"xke", "ヶ"},

    {"-", "ー"}, {",", "、"}, {".", "。"}, {"[", "「"}, {"]", "」"},
    {"/", "・"}, {"~", "〜"}, {"!", "！"}, {"?", "？"},
};

#define RULE_COUNT (sizeof rules / sizeof rules[0])

static bool is_consonant(char c)
{
    return c >= 'a' && c <= 'z' && !strchr("aiueon", c);
}

static bool put(char *out, size_t cap, size_t *len, const char *text, size_t n)
{
    if (*len + n > cap) return false;
    memcpy(out + *len, text, n);
    *len += n;
    return true;
}

bool e200_romaji_feed(char *pending, char *out, size_t out_cap, size_t *out_len, bool flush)
{
    for (;;) {
        size_t n = strlen(pending);
        if (n == 0) return true;

        const rule *match = NULL;
        size_t match_len = 0;
        bool grows = false; /* some key starts with all of pending and is longer */
        for (size_t i = 0; i < RULE_COUNT; i++) {
            size_t k = strlen(rules[i].key);
            if (k > n && strncmp(rules[i].key, pending, n) == 0) grows = true;
            if (k <= n && k > match_len && strncmp(rules[i].key, pending, k) == 0) {
                match = &rules[i];
                match_len = k;
            }
        }
        if (grows && !flush) return true;

        const char *text = pending;
        size_t text_len = 1, used = 1;
        if (match) {
            text = match->kana;
            text_len = strlen(text);
            used = match_len;
        } else if (pending[0] == 'n' && (n > 1 || flush)) {
            text = "ん"; /* before a consonant, or at the end */
            text_len = strlen(text);
        } else if (n > 1 && is_consonant(pending[0]) &&
                   (pending[1] == pending[0] || (pending[0] == 't' && pending[1] == 'c'))) {
            text = "っ"; /* a doubled consonant */
            text_len = strlen(text);
        }
        if (!put(out, out_cap, out_len, text, text_len)) return false;
        memmove(pending, pending + used, n - used + 1);
    }
}

size_t e200_kana_to_katakana(const char *in, size_t n, char *out, size_t cap)
{
    const char *p = in, *end = in + n;
    size_t len = 0;
    while (p < end) {
        const char *at = p;
        uint32_t cp = e200_utf8_next(&p, end);
        char enc[4];
        int k;
        if (cp >= 0x3041 && cp <= 0x3096) {
            k = e200_utf8_encode(cp + 0x60, enc);
        } else {
            k = (int)(p - at); /* copied as it is, well-formed or not */
            memcpy(enc, at, (size_t)k);
        }
        if (len + (size_t)k > cap) break;
        memcpy(out + len, enc, (size_t)k);
        len += (size_t)k;
    }
    return len;
}
