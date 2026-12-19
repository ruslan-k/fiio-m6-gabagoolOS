/* Interface translations for Settings > Language: each row is the English text as in the
 * code, then Spanish, French, German, Hebrew and Arabic; languages 6 to 13 have a table each
 * keyed by the same English (sloppy-dev/lang/gen-zh.py, gen-langs.py). NULL falls back to English. */
struct sl_phrase { const char *en, *t[5]; };
static struct sl_phrase sl_phrases[] = {
#include "sloppy_lang_table.h"
};
struct sl_phrase_one { const char *en, *tr; };
static struct sl_phrase_one sl_phrases_zh[] = {
#include "sloppy_lang_zh.h"
}, sl_phrases_it[] = {
#include "sloppy_lang_it.h"
}, sl_phrases_nl[] = {
#include "sloppy_lang_nl.h"
}, sl_phrases_pt[] = {
#include "sloppy_lang_pt.h"
}, sl_phrases_pl[] = {
#include "sloppy_lang_pl.h"
}, sl_phrases_cs[] = {
#include "sloppy_lang_cs.h"
}, sl_phrases_ru[] = {
#include "sloppy_lang_ru.h"
}, sl_phrases_ja[] = {
#include "sloppy_lang_ja.h"
};
/* 0 English, 1 Spanish, 2 French, 3 German, 4 Hebrew, 5 Arabic, 6 Chinese,
 * 7 Italian, 8 Dutch, 9 Portuguese (Brazil), 10 Polish, 11 Czech,
 * 12 Russian, 13 Japanese: global_settings.sloppy_language */
enum { SL_LANG_ZH = 6, SL_LANG_IT, SL_LANG_NL, SL_LANG_PT, SL_LANG_PL, SL_LANG_CS, SL_LANG_RU, SL_LANG_JA };
#define SL_LANG_LAST SL_LANG_JA
static struct sl_lang_one { struct sl_phrase_one *p; size_t n; bool sorted; } sl_one[] = {
    { sl_phrases_zh, ARRAYLEN(sl_phrases_zh), false }, { sl_phrases_it, ARRAYLEN(sl_phrases_it), false },
    { sl_phrases_nl, ARRAYLEN(sl_phrases_nl), false }, { sl_phrases_pt, ARRAYLEN(sl_phrases_pt), false },
    { sl_phrases_pl, ARRAYLEN(sl_phrases_pl), false }, { sl_phrases_cs, ARRAYLEN(sl_phrases_cs), false },
    { sl_phrases_ru, ARRAYLEN(sl_phrases_ru), false }, { sl_phrases_ja, ARRAYLEN(sl_phrases_ja), false },
};
/* a language's ISO code: the phone remote's page and the update notes */
static const char *sl_lang_code(int lang)
{
    static const char *const codes[SL_LANG_LAST + 1] = { "en", "es", "fr", "de", "he", "ar", "zh", "it", "nl", "pt", "pl", "cs", "ru", "ja" };
    return codes[lang >= 0 && lang <= SL_LANG_LAST ? lang : 0];
}
static int sl_phrase_one_cmp(const void *a, const void *b)
{
    return strcmp(((const struct sl_phrase_one *)a)->en, ((const struct sl_phrase_one *)b)->en);
}

static int sl_phrase_cmp(const void *a, const void *b)
{
    return strcmp(((const struct sl_phrase *)a)->en, ((const struct sl_phrase *)b)->en);
}

static const char *sl_tr_find(const char *s, int lang)
{
    static bool sorted;
    if (lang >= SL_LANG_ZH && lang <= SL_LANG_LAST)
    {
        struct sl_lang_one *t = &sl_one[lang - SL_LANG_ZH];
        if (!t->sorted)
        {
            qsort(t->p, t->n, sizeof t->p[0], sl_phrase_one_cmp);
            t->sorted = true;
        }
        struct sl_phrase_one key = { s, NULL };
        const struct sl_phrase_one *p = bsearch(&key, t->p, t->n, sizeof t->p[0], sl_phrase_one_cmp);
        return p ? p->tr : NULL;
    }
    if (!sorted)
    {
        qsort(sl_phrases, ARRAYLEN(sl_phrases), sizeof sl_phrases[0], sl_phrase_cmp);
        sorted = true;
    }
    struct sl_phrase key = { s, { NULL } };
    const struct sl_phrase *p = bsearch(&key, sl_phrases, ARRAYLEN(sl_phrases), sizeof sl_phrases[0], sl_phrase_cmp);
    return p ? p->t[lang - 1] : NULL;
}
/* an LVGL symbol: U+F000 to U+F8FF, three bytes from EF 80 */
static bool sl_tr_symbol(const unsigned char *u) { return u[0] == 0xef && u[1] >= 0x80 && u[1] <= 0xa3 && u[2]; }
static const char *sl_tr(const char *s)
{
    int lang = global_settings.sloppy_language;
    if (lang <= 0 || lang > SL_LANG_LAST || !s || !s[0]) return s;
    const char *t = sl_tr_find(s, lang);
    if (t) return t;
    /* a symbol and its word, "<play>  Play" or "More  <arrow>": the word
     * translated, the symbol kept; in Hebrew and Arabic an arrow points
     * the way the page reads */
    size_t n = strlen(s);
    const unsigned char *u = (const unsigned char *)s;
    bool lead = n > 3 && sl_tr_symbol(u), trail = n > 3 && sl_tr_symbol(u + n - 3);
    if (!(lead || trail) || n >= 120) return s;
    size_t a = lead ? 3 : 0, b = trail ? n - 3 : n;
    while (a < b && s[a] == ' ') a++;
    while (b > a && s[b - 1] == ' ') b--;
    char word[120];
    if (b <= a || b - a >= sizeof word) return s;
    memcpy(word, s + a, b - a);
    word[b - a] = '\0';
    const char *w = sl_tr_find(word, lang);
    if (!w) return s;
    static char buf[8][200];
    static int k;
    k = (k + 1) & 7;
    snprintf(buf[k], sizeof buf[k], "%.*s%s%s", (int)a, s, w, s + b);
    if (lang == 4 || lang == 5)
        for (char *q = buf[k]; (q = strstr(q, "\xef\x81")) != NULL; q += 3)
            if ((unsigned char)q[2] == 0x93 || (unsigned char)q[2] == 0x94) q[2] = (char)(0x93 + 0x94 - (unsigned char)q[2]);   /* LV_SYMBOL_LEFT and RIGHT */
    return buf[k];
}
/* A word that means two things in English and not in other languages:
 * looked up by its own key ("Open (action)"), English shows en */
static const char *sl_trk(const char *key, const char *en)
{
    int lang = global_settings.sloppy_language;
    if (lang <= 0 || lang > SL_LANG_LAST) return en;
    const char *t = sl_tr_find(key, lang);
    return t ? t : sl_tr(en);
}
/* Dates as each language writes them: "de" in Spanish and Portuguese, a point after the
 * day in German and Czech, the month's date form in Czech, Polish and Russian (own table
 * here), "ב" in Hebrew, a comma after the day in Arabic, month first in Chinese and Japanese. */
static const char *sl_date_month(int mon, const char *month)
{
    static const char *const gen[3][12] = {
        { "stycznia", "lutego", "marca", "kwietnia", "maja", "czerwca", "lipca", "sierpnia", "września", "października", "listopada", "grudnia" },
        { "ledna", "února", "března", "dubna", "května", "června", "července", "srpna", "září", "října", "listopadu", "prosince" },
        { "января", "февраля", "марта", "апреля", "мая", "июня", "июля", "августа", "сентября", "октября", "ноября", "декабря" },
    };
    int lang = global_settings.sloppy_language;
    if (mon < 0 || mon > 11) mon = 0;
    if (lang == SL_LANG_PL || lang == SL_LANG_CS || lang == SL_LANG_RU)
        return gen[lang == SL_LANG_PL ? 0 : lang == SL_LANG_CS ? 1 : 2][mon];
    return sl_tr(month);
}
/* "11 December", "11 de diciembre", "12月11日"; with a year when year > 0 */
static void sl_date_dm(char *b, size_t n, int mday, int mon, const char *month, int year)
{
    int lang = global_settings.sloppy_language;
    const char *m = sl_date_month(mon, month);
    char y[16] = "";
    if (lang == SL_LANG_ZH || lang == SL_LANG_JA)
    {
        if (year > 0) snprintf(y, sizeof y, "%d年", year);
        snprintf(b, n, "%s%d月%d日", y, (mon < 0 || mon > 11 ? 0 : mon) + 1, mday);
        return;
    }
    if (year > 0) snprintf(y, sizeof y, lang == 1 || lang == SL_LANG_PT ? " de %d" : " %d", year);
    if (lang == 1 || lang == SL_LANG_PT) snprintf(b, n, "%d de %s%s", mday, m, y);
    else if (lang == 3 || lang == SL_LANG_CS) snprintf(b, n, "%d. %s%s", mday, m, y);
    else if (lang == 4) snprintf(b, n, "%d ב%s%s", mday, m, y);
    else snprintf(b, n, "%d %s%s", mday, m, y);
}
/* "Thursday 11 December" */
static void sl_date_line(char *b, size_t n, const char *day, int mday, int mon, const char *month)
{
    int lang = global_settings.sloppy_language;
    char dm[64];
    sl_date_dm(dm, sizeof dm, mday, mon, month, 0);
    const char *d = sl_tr(day);
    if (lang == SL_LANG_ZH || lang == SL_LANG_JA) snprintf(b, n, "%s %s", dm, d);
    else if (lang == 5) snprintf(b, n, "%s، %s", d, dm);
    else if (lang == 1 || lang == 3 || lang == 4 || lang == SL_LANG_PT || lang == SL_LANG_PL || lang == SL_LANG_RU)
        snprintf(b, n, "%s, %s", d, dm);
    else snprintf(b, n, "%s %s", d, dm);
}
/* A count's word in the form that number takes. Polish, Czech, Russian: a 2-4 form (Polish
 * and Russian also 22-24, never 12-14; Russian 21, 31 as 1), the table holds 1 and 5+. Arabic:
 * pair for 2, plural for 3-10 (and 103-110), singular from 11. Others: singular for 1 only. */
static const char *sl_tr_count(int n, const char *one, const char *many)
{
    int lang = global_settings.sloppy_language;
    unsigned u = n < 0 ? (unsigned)-n : (unsigned)n, m10 = u % 10, m100 = u % 100;
    if (lang == SL_LANG_RU && m10 == 1 && m100 != 11) return sl_tr(one);
    bool few = lang == SL_LANG_CS ? u >= 2 && u <= 4
             : (lang == SL_LANG_PL || lang == SL_LANG_RU) && m10 >= 2 && m10 <= 4 && (m100 < 12 || m100 > 14);
    if (few)
    {
        static const char *const f[][4] = {   /* English, Polish, Czech, Russian */
            { "songs", "utwory", "skladby", "песни" },
            { "albums", "albumy", "alba", "альбома" },
            { "artists", "wykonawcy", "interpreti", "артиста" },
            { "listeners", "słuchacze", "posluchači", "слушателя" },
        };
        for (size_t i = 0; i < ARRAYLEN(f); i++)
            if (!strcmp(many, f[i][0])) return f[i][lang == SL_LANG_PL ? 1 : lang == SL_LANG_CS ? 2 : 3];
    }
    if (lang == 5 && (u == 2 || (m100 >= 3 && m100 <= 10)))
    {
        static const char *const f[][3] = {   /* English, the pair, 3 to 10 */
            { "songs", "أغنيتان", "أغاني" },
            { "albums", "ألبومان", "ألبومات" },
            { "artists", "فنانان", "فنانين" },
            { "listeners", "مستمعان", "مستمعين" },
        };
        for (size_t i = 0; i < ARRAYLEN(f); i++)
            if (!strcmp(many, f[i][0])) return f[i][u == 2 ? 1 : 2];
    }
    return sl_tr(u == 1 ? one : many);
}
