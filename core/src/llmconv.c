#include "e200/llmconv.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "e200/complete.h"
#include "e200/utf8.h"

/* Japanese takes about a token a character, and each phrase is written
 * twice, as text and as reading: 64 kana need about 300. */
#define MAX_TOKENS 400

static const char system_prompt[] =
    "You are the kana-kanji converter of a Japanese input method. Each user message gives the "
    "text before the cursor after \"Context:\" and a reading after \"Reading:\". Write the "
    "reading as natural Japanese, with kanji, hiragana and katakana where they belong, so "
    "that it continues the context. Use the context only to choose between words; never "
    "repeat or change it. Keep every sound of the reading: do not add, drop or change any "
    "kana, and keep digits, letters and signs such as \xE3\x80\x81\xE3\x80\x82\xE3\x83\xBC"
    "\xEF\xBC\x81 as they are. Answer with the sentence cut into phrases, one phrase per line: "
    "the phrase as written, a vertical bar, then its reading in hiragana. The readings, joined, "
    "must give the reading exactly. Write nothing else.";

/* Worked examples, sent as earlier turns of the conversation. The third
 * shows the context deciding between words that sound alike. */
static const e200_chat_example examples[] = {
    /* (none) / わたしのなまえはたなかです。 ->
       私の|わたしの 名前は|なまえは 田中です。|たなかです。 */
    {"Context: \nReading: \xE3\x82\x8F\xE3\x81\x9F\xE3\x81\x97\xE3\x81\xAE\xE3\x81\xAA"
     "\xE3\x81\xBE\xE3\x81\x88\xE3\x81\xAF\xE3\x81\x9F\xE3\x81\xAA\xE3\x81\x8B"
     "\xE3\x81\xA7\xE3\x81\x99\xE3\x80\x82",
     "\xE7\xA7\x81\xE3\x81\xAE|\xE3\x82\x8F\xE3\x81\x9F\xE3\x81\x97\xE3\x81\xAE\n"
     "\xE5\x90\x8D\xE5\x89\x8D\xE3\x81\xAF|\xE3\x81\xAA\xE3\x81\xBE\xE3\x81\x88"
     "\xE3\x81\xAF\n\xE7\x94\xB0\xE4\xB8\xAD\xE3\x81\xA7\xE3\x81\x99\xE3\x80\x82|"
     "\xE3\x81\x9F\xE3\x81\xAA\xE3\x81\x8B\xE3\x81\xA7\xE3\x81\x99\xE3\x80\x82"},
    /* 駅に着いたら、 / かいしゃにでんわします ->
       会社に|かいしゃに 電話します|でんわします */
    {"Context: \xE9\xA7\x85\xE3\x81\xAB\xE7\x9D\x80\xE3\x81\x84\xE3\x81\x9F\xE3\x82\x89"
     "\xE3\x80\x81\nReading: \xE3\x81\x8B\xE3\x81\x84\xE3\x81\x97\xE3\x82\x83\xE3\x81\xAB"
     "\xE3\x81\xA7\xE3\x82\x93\xE3\x82\x8F\xE3\x81\x97\xE3\x81\xBE\xE3\x81\x99",
     "\xE4\xBC\x9A\xE7\xA4\xBE\xE3\x81\xAB|\xE3\x81\x8B\xE3\x81\x84\xE3\x81\x97"
     "\xE3\x82\x83\xE3\x81\xAB\n\xE9\x9B\xBB\xE8\xA9\xB1\xE3\x81\x97\xE3\x81\xBE"
     "\xE3\x81\x99|\xE3\x81\xA7\xE3\x82\x93\xE3\x82\x8F\xE3\x81\x97\xE3\x81\xBE"
     "\xE3\x81\x99"},
    /* ご飯を食べるときは / はしをつかう ->
       箸を|はしを 使う|つかう */
    {"Context: \xE3\x81\x94\xE9\xA3\xAF\xE3\x82\x92\xE9\xA3\x9F\xE3\x81\xB9\xE3\x82\x8B"
     "\xE3\x81\xA8\xE3\x81\x8D\xE3\x81\xAF\nReading: \xE3\x81\xAF\xE3\x81\x97\xE3\x82\x92"
     "\xE3\x81\xA4\xE3\x81\x8B\xE3\x81\x86",
     "\xE7\xAE\xB8\xE3\x82\x92|\xE3\x81\xAF\xE3\x81\x97\xE3\x82\x92\n\xE4\xBD\xBF"
     "\xE3\x81\x86|\xE3\x81\xA4\xE3\x81\x8B\xE3\x81\x86"},
    /* (none) / こーひーを2はいのんだ！ ->
       コーヒーを|こーひーを 2杯|2はい 飲んだ！|のんだ！ */
    {"Context: \nReading: \xE3\x81\x93\xE3\x83\xBC\xE3\x81\xB2\xE3\x83\xBC\xE3\x82\x92"
     "2\xE3\x81\xAF\xE3\x81\x84\xE3\x81\xAE\xE3\x82\x93\xE3\x81\xA0\xEF\xBC\x81",
     "\xE3\x82\xB3\xE3\x83\xBC\xE3\x83\x92\xE3\x83\xBC\xE3\x82\x92|\xE3\x81\x93"
     "\xE3\x83\xBC\xE3\x81\xB2\xE3\x83\xBC\xE3\x82\x92\n2\xE6\x9D\xAF|2\xE3\x81\xAF"
     "\xE3\x81\x84\n\xE9\xA3\xB2\xE3\x82\x93\xE3\x81\xA0\xEF\xBC\x81|\xE3\x81\xAE"
     "\xE3\x82\x93\xE3\x81\xA0\xEF\xBC\x81"},
};

char *e200_llmconv_request(const e200_settings *s, const char *context, size_t context_len,
                           const char *kana, size_t kana_len)
{
    if (context_len > E200_LLMCONV_CONTEXT_MAX) {
        context += context_len - E200_LLMCONV_CONTEXT_MAX;
        context_len = E200_LLMCONV_CONTEXT_MAX;
        while (context_len > 0 && ((unsigned char)*context & 0xC0u) == 0x80u) {
            context++;
            context_len--;
        }
    }
    static const char a[] = "Context: ", b[] = "\nReading: ";
    size_t n = sizeof a - 1 + context_len + sizeof b - 1 + kana_len;
    char *text = malloc(n);
    if (!text) return NULL;
    char *p = text;
    memcpy(p, a, sizeof a - 1);
    p += sizeof a - 1;
    memcpy(p, context, context_len);
    p += context_len;
    memcpy(p, b, sizeof b - 1);
    p += sizeof b - 1;
    memcpy(p, kana, kana_len);
    char *body = e200_complete_chat_body(s, MAX_TOKENS, system_prompt, examples,
                                         sizeof examples / sizeof examples[0], text, n);
    free(text);
    return body;
}

/* ---- The answer --------------------------------------------------------- */

/* The form a character is compared in: katakana as hiragana, full-width
 * ASCII as ASCII. */
static uint32_t fold(uint32_t cp)
{
    if (cp >= 0x30A1 && cp <= 0x30F6) return cp - 0x60;
    if (cp >= 0xFF01 && cp <= 0xFF5E) return cp - 0xFEE0;
    return cp;
}

static void trim(const char **from, const char **to)
{
    while (*from < *to && (**from == ' ' || **from == '\t')) (*from)++;
    while (*to > *from && ((*to)[-1] == ' ' || (*to)[-1] == '\t' || (*to)[-1] == '\r')) (*to)--;
}

/* The separator: the last "|" or full-width "｜" of the line. Sets *after
 * to the byte after it. */
static const char *find_bar(const char *line, const char *end, const char **after)
{
    for (const char *p = end; p > line;) {
        p--;
        if (*p == '|') {
            *after = p + 1;
            return p;
        }
        if (end - p >= 3 && memcmp(p, "\xEF\xBD\x9C", 3) == 0) {
            *after = p + 3;
            return p;
        }
    }
    return NULL;
}

bool e200_llmconv_parse(const char *reply, size_t len, const char *kana, size_t kana_len,
                        e200_kkc_sentence *out)
{
    memset(out, 0, sizeof *out);
    const char *p = reply, *end = reply + len;
    size_t pos = 0; /* bytes of the kana accounted for */
    while (p < end) {
        const char *line = p, *eol = memchr(p, '\n', (size_t)(end - p));
        if (!eol) eol = end;
        p = eol < end ? eol + 1 : end;
        const char *line_end = eol;
        trim(&line, &line_end);
        if (line == line_end || (line_end - line >= 3 && memcmp(line, "```", 3) == 0)) continue;

        const char *reading, *bar = find_bar(line, line_end, &reading);
        if (!bar) return false;
        const char *text = line, *text_end = bar, *reading_end = line_end;
        trim(&text, &text_end);
        trim(&reading, &reading_end);
        size_t text_len = (size_t)(text_end - text);
        if (text_len == 0 || reading == reading_end) return false;
        for (const char *t = text; t < text_end; t++)
            if ((unsigned char)*t < 0x20 || *t == 0x7F) return false;

        /* Walk the kana as far as this reading goes. */
        size_t from = pos;
        const char *kp = kana + pos, *kend = kana + kana_len;
        while (reading < reading_end) {
            if (kp == kend) return false;
            uint32_t r = fold(e200_utf8_next(&reading, reading_end));
            uint32_t k = fold(e200_utf8_next(&kp, kend));
            if (r != k) return false;
        }
        pos = (size_t)(kp - kana);

        /* Phrases past the most a conversion holds join the last one. */
        int i = out->n < E200_KKC_SEGMENTS_MAX ? out->n++ : out->n - 1;
        size_t have = out->text_len[i];
        if (out->len + text_len + 1 > sizeof out->text || have + text_len >= E200_KKC_TEXT_MAX)
            return false;
        memcpy(out->text + out->len, text, text_len);
        out->len += text_len;
        out->text[out->len] = '\0';
        out->text_len[i] = (uint16_t)(have + text_len);
        out->reading_len[i] = (uint16_t)(out->reading_len[i] + (pos - from));
    }
    return out->n > 0 && pos == kana_len;
}
