/*
 * SurfaceLector v2 - lector e-ink para Windows RT 8.1 (ARM32)
 * EPUB / FB2 / HTML / TXT. Paginas, indice, buscador, marcas,
 * modo noche, auto-avance, recientes, salto por porcentaje.
 */
#include <windows.h>
#include <commdlg.h>
#include <stdio.h>
#include <wchar.h>
#include <wctype.h>
#include <stdlib.h>
#include "epub.h"

#define MAXV 600000

#define C_PAPER   RGB(250,246,238)
#define C_TEXT    RGB(34,34,34)
#define C_MENU    RGB(234,228,213)
#define C_EDGE    RGB(210,202,184)
#define C_DIM     RGB(120,114,100)
#define C_FILL    RGB(110,104,92)

#define P_NONE 0
#define P_TOC  1
#define P_REC  2
#define P_MARK 3
#define P_FIND 4
#define P_HL   5
#define P_DICT 6
#define P_LANG 7
#define P_VOC  8
#define P_OPT  9

typedef struct { int start, len, h; } VL;

static wchar_t *buf; static int blen;
static VL *vl; static int nvl;
static int *pg; static int npg, capg;
static int page = 0, fsize = 20, showMenu = 1, nightMode = 0, spacing = 0;
static int fontIdx = 0;   /* 0=Georgia 1=Times 2=Arial, se guarda por libro */
static const wchar_t *fontNames[3] = { L"Georgia", L"Times New Roman", L"Arial" };
static const wchar_t *fontShort[3] = { L"Georgia", L"Times", L"Arial" };
static int anchor = 0;   /* indice de caracter donde va el lector */
static int cW = 1000, cH = 600;
static HWND hwnd;
static wchar_t curFile[MAX_PATH] = L"";
static wchar_t menuTitle[160] = L"";
static HDC mdc; static HFONT mfont, pfont;
static int contentW;
static const int MENU_H = 66, MGX = 90, MGY = 44, MGB = 118, NAV_H = 60;
static SIZE spc;

static TocEnt *bookToc = NULL; static int bookNtoc = 0, tocIndex = 0;

/* estado de UI */
static int panel = P_NONE, autoScroll = 0, lstN = 0, lstTop = 0, lstSel = 0;
static wchar_t lstTit[300][160];
static wchar_t lstPath[300][MAX_PATH];
static int lstOff[300];
static wchar_t findTxt[64] = L""; static int findLen = 0;
static int hlStart = -1, hlLen = 0, findCur = -1;
static int skipChar = 0; static wchar_t findMsg[128] = L"";
static wchar_t *dictDefs[5]; static int dictN = 0; static wchar_t dictWord[128] = L"";
static wchar_t lastWord[128] = L"";      /* ultima palabra tocada */
static int lastStart = -1, lastLen = 0;  /* rango de esa palabra en el texto */

/* obtiene la palabra en (x,y); devuelve longitud y su offset en outStart */
static int getWordAt(int x, int y, wchar_t *out, int maxlen, int *outStart)
{
    if (!buf || npg == 0) return 0;
    int v0 = pg[page], v1 = (page + 1 < npg) ? pg[page + 1] : nvl;
    int top = MGY + (showMenu ? MENU_H : 0);   /* mismo offset que drawLines */
    for (int v = v0; v < v1; v++) {
        int lineH = vl[v].h;
        if (y >= top && y < top + lineH && vl[v].len > 0) {
            SIZE s; GetTextExtentPoint32W(mdc, buf + vl[v].start, vl[v].len, &s);
            int relX = x - MGX;
            if (relX < 0) relX = 0;
            if (relX > s.cx) relX = s.cx;
            int lo = 0, hi = vl[v].len;
            while (lo < hi) {
                int mid = (lo + hi) / 2;
                SIZE t; GetTextExtentPoint32W(mdc, buf + vl[v].start, mid, &t);
                if (t.cx <= relX) lo = mid + 1;
                else hi = mid;
            }
            int cpos = vl[v].start + lo;
            while (cpos > vl[v].start && iswalnum(buf[cpos - 1])) cpos--;
            int cstart = cpos;
            while (cpos < vl[v].start + vl[v].len && iswalnum(buf[cpos])) cpos++;
            int clen = cpos - cstart;
            if (clen > 0 && clen < maxlen) {
                wcsncpy(out, buf + cstart, clen);
                out[clen] = 0;
                if (outStart) *outStart = cstart;
                return clen;
            }
            return 0;
        }
        top += lineH;
    }
    return 0;
}

/* ---------- colores ---------- */
static COLORREF cPaper(void) { return nightMode ? RGB(28,28,28)    : C_PAPER; }
static COLORREF cText(void)  { return nightMode ? RGB(228,228,228) : C_TEXT; }
static COLORREF cMenu(void)  { return nightMode ? RGB(42,42,42)    : C_MENU; }
static COLORREF cEdge(void)  { return nightMode ? RGB(78,78,78)    : C_EDGE; }
static COLORREF cDim(void)   { return nightMode ? RGB(150,150,150) : C_DIM; }
static COLORREF cFill(void)  { return nightMode ? RGB(120,120,120) : C_FILL; }
static COLORREF cHL(void)    { return nightMode ? RGB(70,90,120)   : RGB(250,232,150); }

/* ---------- posiciones y marcas ---------- */
static struct { wchar_t path[MAX_PATH]; int idx, fs, sp, fn; } pos[64];
static int npos = 0;
static wchar_t posPath[MAX_PATH];
static wchar_t lastFile[MAX_PATH] = L"";   /* ultimo libro abierto: se reabre solo */

static struct { wchar_t path[MAX_PATH]; int idx; } bkm[128];
static int nbkm = 0;
static wchar_t bkmPath[MAX_PATH];

/* ---------- subrayados (highlights) ---------- */
static struct { wchar_t path[MAX_PATH]; int start, len; } hl[256];
static int nhl = 0;
static wchar_t hlPath[MAX_PATH];

static void hlLoad(void)
{
    wsprintfW(hlPath, L"%ls\\Documents\\surfacereader.hl", _wgetenv(L"USERPROFILE"));
    FILE *f = _wfopen(hlPath, L"r, ccs=UTF-8");
    if (!f) return;
    wchar_t ln[MAX_PATH + 60];
    while (nhl < 256 && fgetws(ln, MAX_PATH + 59, f)) {
        wchar_t *nl = wcspbrk(ln, L"\r\n"); if (nl) *nl = 0;
        wchar_t *fld[3]; int nf = 0;
        wchar_t *p = ln;
        while (nf < 3) {
            fld[nf++] = p;
            wchar_t *bar = wcschr(p, L'|');
            if (!bar) break;
            *bar = 0; p = bar + 1;
        }
        if (nf < 3) continue;
        wcsncpy(hl[nhl].path, fld[0], MAX_PATH - 1);
        hl[nhl].path[MAX_PATH - 1] = 0;
        hl[nhl].start = _wtoi(fld[1]);
        hl[nhl].len   = _wtoi(fld[2]);
        nhl++;
    }
    fclose(f);
}

static void hlSave(void)
{
    FILE *f = _wfopen(hlPath, L"w, ccs=UTF-8");
    if (!f) return;
    for (int i = 0; i < nhl; i++)
        fwprintf(f, L"%ls|%d|%d\n", hl[i].path, hl[i].start, hl[i].len);
    fclose(f);
}

static void hlAdd(int start, int len)
{
    if (len <= 0 || nhl >= 256) return;
    for (int i = 0; i < nhl; i++)
        if (_wcsicmp(hl[i].path, curFile) == 0 && hl[i].start == start && hl[i].len == len) return;
    wcsncpy(hl[nhl].path, curFile, MAX_PATH - 1);
    hl[nhl].path[MAX_PATH - 1] = 0;
    hl[nhl].start = start; hl[nhl].len = len;
    nhl++; hlSave();
}

static void hlRemove(int start, int len)
{
    for (int i = 0; i < nhl; i++)
        if (_wcsicmp(hl[i].path, curFile) == 0 && hl[i].start == start && hl[i].len == len) {
            memmove(&hl[i], &hl[i + 1], sizeof(hl[0]) * (nhl - i - 1));
            nhl--; hlSave(); return;
        }
}

/* ---------- diccionario offline (multi-idioma) ---------- */
typedef struct { FILE *f; int n; int *off; } Dict;
static Dict dict = {0};
static wchar_t dictLang[8] = L"es";
static wchar_t dictPath[MAX_PATH];
static wchar_t langPath[MAX_PATH];

static const wchar_t *langName(const wchar_t *code)
{
    if (_wcsicmp(code, L"es") == 0) return L"Español";
    if (_wcsicmp(code, L"en") == 0) return L"English";
    if (_wcsicmp(code, L"fr") == 0) return L"Français";
    if (_wcsicmp(code, L"de") == 0) return L"Deutsch";
    if (_wcsicmp(code, L"pt") == 0) return L"Português";
    if (_wcsicmp(code, L"it") == 0) return L"Italiano";
    return code;
}

static void dictDocsDir(wchar_t *out, int sz)
{
    wsprintfW(out, L"%ls\\Documents", _wgetenv(L"USERPROFILE"));
    out[sz - 1] = 0;
}

/* carpetas donde se busca el diccionario, en orden */
static int dictDirs(wchar_t dirs[][MAX_PATH], int max)
{
    const wchar_t *up = _wgetenv(L"USERPROFILE");
    int n = 0;
    wsprintfW(dirs[n++], L"%ls\\Documents", up);
    wsprintfW(dirs[n++], L"%ls\\Documents\\SurfaceLector", up);
    wsprintfW(dirs[n++], L"%ls\\Desktop", up);
    wsprintfW(dirs[n], L"%ls\\Downloads", up); n++;
    if (n < max) {
        GetModuleFileNameW(NULL, dirs[n], MAX_PATH);
        wchar_t *slash = wcsrchr(dirs[n], L'\\');
        if (slash) *slash = 0; else dirs[n][0] = 0;
        n++;
    }
    return n;
}

static int dictOpenLang(const wchar_t *code)
{
    if (dict.f) { fclose(dict.f); free(dict.off); dict.f = NULL; dict.off = NULL; dict.n = 0; }
    wcsncpy(dictLang, code, 7);
    dictLang[7] = 0;

    wchar_t name[32];
    wsprintfW(name, L"dict_%ls.dic", code);
    wchar_t dirs[5][MAX_PATH];
    int nd = dictDirs(dirs, 5);

    dict.f = NULL;
    for (int d = 0; d < nd && !dict.f; d++) {
        wsprintfW(dictPath, L"%ls\\%ls", dirs[d], name);
        dictPath[MAX_PATH - 1] = 0;
        dict.f = _wfopen(dictPath, L"rb");
    }
    if (!dict.f) {
        wsprintfW(dictPath, L"%ls\\%ls", dirs[0], name);  /* ruta a mostrar en el aviso */
        dictPath[MAX_PATH - 1] = 0;
        return 0;
    }
    fread(&dict.n, 4, 1, dict.f);
    if (dict.n <= 0 || dict.n > 2000000) {
        fclose(dict.f); free(dict.off); dict.f = NULL; dict.off = NULL; dict.n = 0;
        return 0;
    }
    dict.off = malloc(dict.n * 4);
    fread(dict.off, 4, dict.n, dict.f);
    return 1;
}

static void dictSaveLang(void);

static void dictLoadLang(void)
{
    wchar_t dir[MAX_PATH], f[MAX_PATH];
    dictDocsDir(dir, MAX_PATH);
    wsprintfW(f, L"%ls\\surfacereader.lang", dir);
    FILE *fp = _wfopen(f, L"r, ccs=UTF-8");
    if (!fp) { dictOpenLang(dictLang); return; }
    wchar_t ln[16] = L"";
    if (fgetws(ln, 15, fp)) {
        wchar_t *nl = wcspbrk(ln, L"\r\n"); if (nl) *nl = 0;
        if (ln[0]) wcsncpy(dictLang, ln, 7);
    }
    fclose(fp);
    if (dictOpenLang(dictLang)) return;

    /* el idioma guardado no tiene .dic: usar el que si exista y guardarlo */
    const wchar_t *otros[3] = { L"es", L"en", L"fr" };
    for (int i = 0; i < 3; i++) {
        if (_wcsicmp(dictLang, otros[i]) == 0) continue;
        if (dictOpenLang(otros[i])) { dictSaveLang(); return; }
    }
}

static void dictSaveLang(void)
{
    wchar_t dir[MAX_PATH], f[MAX_PATH];
    dictDocsDir(dir, MAX_PATH);
    wsprintfW(f, L"%ls\\surfacereader.lang", dir);
    FILE *fp = _wfopen(f, L"w, ccs=UTF-8");
    if (!fp) return;
    fwprintf(fp, L"%ls\n", dictLang);
    fclose(fp);
}

static void dictClose(void)
{
    if (dict.f) { fclose(dict.f); dict.f = NULL; }
    if (dict.off) { free(dict.off); dict.off = NULL; }
    dict.n = 0;
}

/* busca exacto en el .dic (UTF-8) */
static int dictFindRaw(const char *key, wchar_t **outDefs, int *ndefs)
{
    int lo = 0, hi = dict.n - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        fseek(dict.f, dict.off[mid], SEEK_SET);
        char w[128];
        int i = 0;
        int c;
        while ((c = fgetc(dict.f)) != EOF && c != 0 && i < 127) w[i++] = c;
        w[i] = 0;
        int cmp = _stricmp(w, key);
        if (cmp == 0) {
            fseek(dict.f, dict.off[mid] + i + 1, SEEK_SET);
            *ndefs = 0;
            while (*ndefs < 5) {
                char d[512];
                int j = 0;
                while ((c = fgetc(dict.f)) != EOF && c != 0 && j < 511) d[j++] = c;
                if (j == 0) break;
                d[j] = 0;
                int wlen = MultiByteToWideChar(CP_UTF8, 0, d, -1, NULL, 0);
                if (wlen > 1) {
                    outDefs[*ndefs] = malloc(wlen * sizeof(wchar_t));
                    MultiByteToWideChar(CP_UTF8, 0, d, -1, outDefs[*ndefs], wlen);
                    (*ndefs)++;
                }
            }
            return 1;
        } else if (cmp < 0) lo = mid + 1;
        else hi = mid - 1;
    }
    return 0;
}

/* corta el final de la palabra y devuelve la variante en dst */
static void stem(const char *src, int cut, const char *add, char *dst, int sz)
{
    int n = (int)strlen(src);
    if (n - cut <= 1) { dst[0] = 0; return; }
    snprintf(dst, sz, "%.*s%s", n - cut, src, add);
}

/* busca la palabra y, si no esta, sus formas mas comunes
   (plurales, femeninos, pasados, gerundios) */
static int dictLookup(const wchar_t *word, wchar_t **outDefs, int *ndefs)
{
    if (!dict.f || dict.n == 0) return 0;
    char key[128], v[128];
    int klen = WideCharToMultiByte(CP_UTF8, 0, word, -1, key, sizeof(key), NULL, NULL);
    if (klen <= 0 || klen >= 128) return 0;
    key[klen - 1] = 0;
    int n = (int)strlen(key);

    if (dictFindRaw(key, outDefs, ndefs)) return 1;

    /* orden: de la variante mas probable a la menos */
    const char *cuts[10]; const char *adds[10]; int nc = 0;
    if (n > 3 && key[n-1] == 's' && key[n-2] != 's') { cuts[nc] = "s"; adds[nc++] = ""; }
    if (n > 4 && !strcmp(key + n - 2, "es"))      { cuts[nc] = "es"; adds[nc++] = ""; }
    if (n > 4 && !strcmp(key + n - 3, "ies"))     { cuts[nc] = "ies"; adds[nc++] = "y"; }
    if (n > 3 && !strcmp(key + n - 2, "'s"))      { cuts[nc] = "'s"; adds[nc++] = ""; }
    if (n > 4 && !strcmp(key + n - 2, "ed"))      { cuts[nc] = "ed"; adds[nc++] = ""; cuts[nc] = "ed"; adds[nc++] = "e"; }
    if (n > 5 && !strcmp(key + n - 3, "ing"))     { cuts[nc] = "ing"; adds[nc++] = ""; cuts[nc] = "ing"; adds[nc++] = "e"; }

    for (int i = 0; i < nc; i++) {
        stem(key, (int)strlen(cuts[i]), adds[i], v, sizeof(v));
        if (v[0] && dictFindRaw(v, outDefs, ndefs)) return 1;
    }

    /* verbos irregulares en ingles: went->go, took->take, saw->see... */
    static const char *irr[][2] = {
        {"been","be"},{"was","be"},{"were","be"},{"had","have"},{"did","do"},{"done","do"},
        {"went","go"},{"gone","go"},{"saw","see"},{"seen","see"},{"took","take"},{"taken","take"},
        {"gave","give"},{"given","give"},{"found","find"},{"thought","think"},{"bought","buy"},
        {"brought","bring"},{"wrote","write"},{"written","write"},{"spoke","speak"},{"spoken","speak"},
        {"broke","break"},{"broken","break"},{"chose","choose"},{"chosen","choose"},
        {"drove","drive"},{"driven","drive"},{"ate","eat"},{"eaten","eat"},{"fell","fall"},
        {"fallen","fall"},{"felt","feel"},{"flew","fly"},{"flown","fly"},{"forgot","forget"},
        {"forgotten","forget"},{"got","get"},{"gotten","get"},{"grew","grow"},{"grown","grow"},
        {"knew","know"},{"known","know"},{"laid","lay"},{"led","lead"},{"left","leave"},
        {"lost","lose"},{"made","make"},{"met","meet"},{"paid","pay"},{"ran","run"},
        {"said","say"},{"sold","sell"},{"sent","send"},{"stood","stand"},{"told","tell"},
        {"understood","understand"},{"woke","wake"},{"woken","wake"},{"wore","wear"},
        {"worn","wear"},{"won","win"},{"began","begin"},{"begun","begin"},{"became","become"},
        {"came","come"},{"drank","drink"},{"drunk","drink"},{"sang","sing"},{"sung","sing"},
        {"sat","sit"},{"spent","spend"},{"taught","teach"},{"caught","catch"},{"slept","sleep"},
        {"kept","keep"},{"held","hold"},{"heard","hear"},{"threw","throw"},{"thrown","throw"},
        {"bore","bear"},{"born","bear"},{"beat","beat"},{"beaten","beat"},{"bent","bend"},
        {"built","build"},{"dealt","deal"},{"dug","dig"},{"drew","draw"},{"drawn","draw"},
        {"fed","feed"},{"fought","fight"},{"hung","hang"},{"shot","shoot"},{"swam","swim"},
        {"swung","swing"},{"tore","tear"},{"torn","tear"},{"arose","arise"},{"arisen","arise"},
        {"awoke","awake"},{"bit","bite"},{"bitten","bite"},{"blew","blow"},{"blown","blow"},
        {"burnt","burn"},{"crept","creep"},{"cut","cut"},{"dealt","deal"},{"dreamt","dream"},
        {"forbade","forbid"},{"forbidden","forbid"},{"forecast","forecast"},{"foretold","foretell"},
        {"forgave","forgive"},{"forgiven","forgive"},{"froze","freeze"},{"frozen","freeze"},
        {"hid","hide"},{"hidden","hide"},{"lay","lie"},{"lain","lie"},{"lent","lend"},
        {"meant","mean"},{"mistook","mistake"},{"mistaken","mistake"},{"overcame","overcome"},
        {"overtook","overtake"},{"proved","prove"},{"proven","prove"},{"rode","ride"},
        {"ridden","ride"},{"rang","ring"},{"rung","ring"},{"rose","rise"},{"risen","rise"},
        {"shook","shake"},{"shaken","shake"},{"shone","shine"},{"shut","shut"},{"spoke","speak"},
        {"stole","steal"},{"stolen","steal"},{"stuck","stick"},{"stung","sting"},{"swept","sweep"},
        {"swore","swear"},{"sworn","swear"},{"trod","tread"},{"trodden","tread"},{"undertook","undertake"},
        {"underwent","undergo"},{"wore","wear"},{"wept","weep"},{"wound","wind"}
    };
    for (size_t i = 0; i < sizeof(irr) / sizeof(irr[0]); i++) {
        if (_stricmp(key, irr[i][0]) == 0 && dictFindRaw(irr[i][1], outDefs, ndefs)) return 1;
    }
    return 0;
}

static void dictFreeDefs(wchar_t **defs, int n)
{
    for (int i = 0; i < n; i++) if (defs[i]) free(defs[i]);
}

static void panelOpen(int which);
static void toggleAuto(void);
static int searchNext(int from);
static void reloadKeep(void);

/* ---------- vocabulario: palabras consultadas (Mis palabras) ---------- */
static struct { wchar_t path[MAX_PATH]; wchar_t word[128]; wchar_t def[300]; wchar_t ctx[180]; } voc[500];
static int nvoc = 0;
static wchar_t vocPath[MAX_PATH];

static void vocSave(void)
{
    FILE *f = _wfopen(vocPath, L"w, ccs=UTF-8");
    if (!f) return;
    for (int i = 0; i < nvoc; i++)
        fwprintf(f, L"%ls|%ls|%ls|%ls\n", voc[i].path, voc[i].word, voc[i].def, voc[i].ctx);
    fclose(f);
}

static void vocLoad(void)
{
    wsprintfW(vocPath, L"%ls\\Documents\\surfacereader.voc", _wgetenv(L"USERPROFILE"));
    FILE *f = _wfopen(vocPath, L"r, ccs=UTF-8");
    if (!f) return;
    wchar_t ln[1024];
    while (nvoc < 500 && fgetws(ln, 1023, f)) {
        wchar_t *nl = wcspbrk(ln, L"\r\n"); if (nl) *nl = 0;
        wchar_t *fld[4]; int nf = 0;
        wchar_t *p = ln;
        while (nf < 4) {
            fld[nf++] = p;
            wchar_t *bar = wcschr(p, L'|');
            if (!bar) break;
            *bar = 0; p = bar + 1;
        }
        if (nf < 2 || !fld[0][0] || !fld[1][0]) continue;
        wcsncpy(voc[nvoc].path, fld[0], MAX_PATH - 1); voc[nvoc].path[MAX_PATH - 1] = 0;
        wcsncpy(voc[nvoc].word, fld[1], 127); voc[nvoc].word[127] = 0;
        wcsncpy(voc[nvoc].def, nf > 2 ? fld[2] : L"", 299); voc[nvoc].def[299] = 0;
        wcsncpy(voc[nvoc].ctx, nf > 3 ? fld[3] : L"", 179); voc[nvoc].ctx[179] = 0;
        nvoc++;
    }
    fclose(f);
}

/* guarda la palabra actual con su significado y la frase donde salio (top 500) */
static void vocAdd(const wchar_t *word)
{
    if (dictN == 0 || !word[0] || !curFile[0]) return;
    int k = -1;
    for (int i = 0; i < nvoc; i++)
        if (_wcsicmp(voc[i].path, curFile) == 0 && _wcsicmp(voc[i].word, word) == 0) { k = i; break; }
    if (k < 0) {
        if (nvoc >= 500) { memmove(voc, voc + 1, sizeof(voc[0]) * 499); nvoc = 499; }
        k = nvoc++;
        wcsncpy(voc[k].path, curFile, MAX_PATH - 1); voc[k].path[MAX_PATH - 1] = 0;
        wcsncpy(voc[k].word, word, 127); voc[k].word[127] = 0;
    }
    wcsncpy(voc[k].path, curFile, MAX_PATH - 1); voc[k].path[MAX_PATH - 1] = 0;
    wcsncpy(voc[k].word, word, 127); voc[k].word[127] = 0;
    voc[k].def[0] = 0;
    for (int i = 0; i < dictN; i++) {
        if (i) wcscat(voc[k].def, L" / ");
        if (wcslen(voc[k].def) + wcslen(dictDefs[i]) < 295) wcscat(voc[k].def, dictDefs[i]);
        else break;
    }
    voc[k].ctx[0] = 0;
    if (buf && lastStart >= 0 && _wcsicmp(word, lastWord) == 0) {
        int s = lastStart - 50; if (s < 0) s = 0;
        int e = lastStart + lastLen + 50; if (e > blen) e = blen;
        int w = 0;
        for (int i = s; i < e && w < 175; i++) {
            wchar_t c = buf[i];
            voc[k].ctx[w++] = (c == L'\n' || c == L'\r' || c == L'|') ? L' ' : c;
        }
        voc[k].ctx[w] = 0;
    }
    vocSave();
}

/* muestra la definicion de una palabra en el panel del diccionario */
static void showDef(const wchar_t *word)
{
    for (int i = 0; i < 5; i++) { if (dictDefs[i]) { free(dictDefs[i]); dictDefs[i] = NULL; } }
    dictN = 0;
    wcsncpy(dictWord, word, 127);
    dictWord[127] = 0;
    if (dictWord[0] && dict.f) dictLookup(dictWord, dictDefs, &dictN);

    /* no estaba en el idioma activo: probar el otro (util leyendo en ingles) */
    if (dictN == 0 && dictWord[0]) {
        wchar_t visto[8];
        wcsncpy(visto, dictLang, 7); visto[7] = 0;
        const wchar_t *alt = (_wcsicmp(visto, L"es") == 0) ? L"en" : L"es";
        if (dictOpenLang(alt)) {
            if (dictLookup(dictWord, dictDefs, &dictN)) dictSaveLang();  /* se queda en el que sirvio */
            else dictOpenLang(visto);                                    /* volver al original */
        } else {
            dictOpenLang(visto);
        }
    }
    if (dictN > 0) vocAdd(dictWord);   /* a Mis palabras */
    panelOpen(P_DICT);
}

static void posLoad(void)
{
    wsprintfW(posPath, L"%ls\\Documents\\surfacereader.pos", _wgetenv(L"USERPROFILE"));
    FILE *f = _wfopen(posPath, L"r, ccs=UTF-8");
    if (!f) return;
    wchar_t ln[MAX_PATH + 60];
    while (npos < 64 && fgetws(ln, MAX_PATH + 59, f)) {
        wchar_t *nl = wcspbrk(ln, L"\r\n"); if (nl) *nl = 0;
        wchar_t *fld[5]; int nf = 0;
        wchar_t *p = ln;
        while (nf < 5) {                      /* las rutas no llevan '|', se puede partir */
            fld[nf++] = p;
            wchar_t *bar = wcschr(p, L'|');
            if (!bar) break;
            *bar = 0; p = bar + 1;
        }
        if (nf < 2) continue;
        if (_wcsicmp(fld[0], L"ULTIMO") == 0) {   /* marca de ultimo libro, no es una posicion */
            wcsncpy(lastFile, fld[1], MAX_PATH - 1);
            lastFile[MAX_PATH - 1] = 0;
            continue;
        }
        wcsncpy(pos[npos].path, fld[0], MAX_PATH - 1);
        pos[npos].path[MAX_PATH - 1] = 0;
        pos[npos].idx = _wtoi(fld[1]);
        pos[npos].fs  = nf > 2 ? _wtoi(fld[2]) : 20;
        pos[npos].sp  = nf > 3 ? _wtoi(fld[3]) : 0;
        pos[npos].fn  = nf > 4 ? _wtoi(fld[4]) : 0;
        if (pos[npos].fs < 12 || pos[npos].fs > 40) pos[npos].fs = 20;
        if (pos[npos].sp < 0 || pos[npos].sp > 2) pos[npos].sp = 0;
        if (pos[npos].fn < 0 || pos[npos].fn > 2) pos[npos].fn = 0;
        npos++;
    }
    fclose(f);
}

static int curIdx(void)
{
    return (buf && npg > 0 && page < npg && vl) ? vl[pg[page]].start : 0;
}

static void posSave(void)
{
    if (!curFile[0]) return;
    int i, found = -1;
    for (i = 0; i < npos; i++) if (_wcsicmp(pos[i].path, curFile) == 0) { found = i; break; }
    if (found < 0) {
        if (npos >= 64) { memmove(pos, pos + 1, sizeof(pos[0]) * 63); npos = 63; found = 63; }
        else found = npos++;
        wcsncpy(pos[found].path, curFile, MAX_PATH - 1);
        pos[found].path[MAX_PATH - 1] = 0;
    }
    pos[found].idx = anchor;
    pos[found].fs  = fsize;
    pos[found].sp  = spacing;
    pos[found].fn  = fontIdx;
    wcsncpy(lastFile, curFile, MAX_PATH - 1);
    lastFile[MAX_PATH - 1] = 0;
    FILE *f = _wfopen(posPath, L"w, ccs=UTF-8");
    if (!f) return;
    for (i = 0; i < npos; i++)
        fwprintf(f, L"%ls|%d|%d|%d|%d\n", pos[i].path, pos[i].idx, pos[i].fs, pos[i].sp, pos[i].fn);
    fwprintf(f, L"ULTIMO|%ls\n", curFile);
    fclose(f);
}

/* guarda la pagina a lo sumo cada 2 s al pasar hojas (el disco no frena la lectura);
   asi la pagina exacta queda aun si se apaga la tablet sin cerrar el programa */
static void posSaveSoon(void)
{
    static DWORD ultimo = 0;
    DWORD ahora = GetTickCount();
    if (ahora - ultimo >= 2000) { ultimo = ahora; posSave(); }
}

static int posFind(const wchar_t *p)
{
    for (int i = 0; i < npos; i++) if (_wcsicmp(pos[i].path, p) == 0) return i;
    return -1;
}

static void bkmLoad(void)
{
    wsprintfW(bkmPath, L"%ls\\Documents\\surfacereader.bkm", _wgetenv(L"USERPROFILE"));
    FILE *f = _wfopen(bkmPath, L"r, ccs=UTF-8");
    if (!f) return;
    wchar_t ln[MAX_PATH + 40];
    while (nbkm < 128 && fgetws(ln, MAX_PATH + 39, f)) {
        wchar_t *nl = wcspbrk(ln, L"\r\n"); if (nl) *nl = 0;
        wchar_t *b = wcsrchr(ln, L'|'); if (!b) continue; *b = 0;
        bkm[nbkm].idx = _wtoi(b + 1);
        wcsncpy(bkm[nbkm].path, ln, MAX_PATH - 1);
        bkm[nbkm].path[MAX_PATH - 1] = 0;
        nbkm++;
    }
    fclose(f);
}

static void bkmSave(void)
{
    FILE *f = _wfopen(bkmPath, L"w, ccs=UTF-8");
    if (!f) return;
    for (int i = 0; i < nbkm; i++) fwprintf(f, L"%ls|%d\n", bkm[i].path, bkm[i].idx);
    fclose(f);
}

/* ---------- fuente ---------- */
static void setFont(void)
{
    if (mfont) DeleteObject(mfont);
    mfont = CreateFontW(-fsize, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                        0, 0, 0, 0, fontNames[fontIdx]);
    SelectObject(mdc, mfont);
    GetTextExtentPoint32W(mdc, L" ", 1, &spc);
}

/* ---------- cargar archivo ---------- */
static int loadFile(const wchar_t *path)
{
    free(buf); buf = NULL; blen = 0;
    if (bookToc) { tocLiberar(bookToc, bookNtoc); bookToc = NULL; bookNtoc = 0; }
    tocIndex = 0; hlStart = -1; hlLen = 0; findCur = -1;
    anchor = 0; page = 0;
    wcsncpy(curFile, path, MAX_PATH - 1);
    curFile[MAX_PATH - 1] = 0;

    if (esFormatoLibro(path)) {
        wchar_t *txt = NULL; int len = 0; TocEnt *toc = NULL; int ntoc = 0; wchar_t tit[256] = L"";
        if (libroCargar(path, &txt, &len, &toc, &ntoc, tit, 256)) {
            buf = txt; blen = len;
            bookToc = toc; bookNtoc = ntoc;
            menuTitle[0] = 0;
            if (tit[0]) wcsncpy(menuTitle, tit, 159);
            else {
                const wchar_t *nm = wcsrchr(path, L'\\');
                wcsncpy(menuTitle, nm ? nm + 1 : path, 159);
            }
            menuTitle[159] = 0;
            int w = 0;
            for (int r = 0; r < blen; r++) {
                wchar_t c = buf[r];
                if (c == L'\r') { if (r + 1 < blen && buf[r+1] == L'\n') r++; c = L'\n'; }
                else if (c == L'\t') { buf[w++] = L' '; buf[w++] = L' '; buf[w++] = L' '; buf[w++] = L' '; continue; }
                else if (c < 32 && c != L'\n') c = L' ';
                buf[w++] = c;
            }
            blen = w; buf[blen] = 0;
            return 1;
        }
    }

    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);
    if (h == INVALID_HANDLE_VALUE) return 0;
    LARGE_INTEGER sz;
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart <= 0 || sz.QuadPart > 40 * 1024 * 1024) { CloseHandle(h); return 0; }
    DWORD rd = 0;
    BYTE *raw = malloc((size_t)sz.QuadPart);
    if (!raw || !ReadFile(h, raw, (DWORD)sz.QuadPart, &rd, 0)) { free(raw); CloseHandle(h); return 0; }
    CloseHandle(h);

    if (rd >= 2 && raw[0] == 0xFF && raw[1] == 0xFE) {           /* UTF-16LE BOM */
        blen = (int)((rd - 2) / 2);
        buf = malloc(((size_t)blen + 1) * sizeof(wchar_t));
        memcpy(buf, raw + 2, blen * sizeof(wchar_t));
        buf[blen] = 0;
    } else {
        const char *src; int slen; UINT cp = CP_UTF8; DWORD flags = MB_ERR_INVALID_CHARS;
        int off = 0;
        if (rd >= 3 && raw[0] == 0xEF && raw[1] == 0xBB && raw[2] == 0xBF) off = 3;
        src = (const char *)raw + off; slen = (int)rd - off;
        int need = MultiByteToWideChar(cp, flags, src, slen, NULL, 0);
        if (need <= 0) { cp = CP_ACP; flags = 0;
                         need = MultiByteToWideChar(cp, 0, src, slen, NULL, 0); }
        if (need <= 0) { free(raw); return 0; }
        buf = malloc(((size_t)need + 1) * sizeof(wchar_t));
        blen = MultiByteToWideChar(cp, flags, src, slen, buf, need);
        buf[blen] = 0;
    }
    free(raw);

    int w = 0;
    for (int r = 0; r < blen; r++) {
        wchar_t c = buf[r];
        if (c == L'\r') { if (r + 1 < blen && buf[r+1] == L'\n') r++; c = L'\n'; }
        else if (c == L'\t') { buf[w++] = L' '; buf[w++] = L' '; buf[w++] = L' '; buf[w++] = L' '; continue; }
        else if (c < 32 && c != L'\n') c = L' ';
        buf[w++] = c;
    }
    blen = w; buf[blen] = 0;

    const wchar_t *nm = wcsrchr(path, L'\\');
    menuTitle[0] = 0;
    wcsncpy(menuTitle, nm ? nm + 1 : path, 159);
    menuTitle[159] = 0;
    return 1;
}

/* ---------- wrap + paginado ---------- */
static void wrapText(void)
{
    free(vl); vl = NULL; nvl = 0;
    free(pg); pg = NULL; npg = capg = 0;
    if (!buf || !blen) return;

    contentW = cW - MGX * 2;
    if (contentW < 100) contentW = 100;

    vl = malloc(sizeof(VL) * MAXV);
    if (!vl) return;
    int lh = fsize + fsize / 3 + spacing * (fsize / 2);
    int lineStart = -1, lineW = 0;

    int i = 0;
    while (i < blen) {
        if (buf[i] == L'\n') {
            if (lineStart >= 0) { vl[nvl].start = lineStart; vl[nvl].len = i - lineStart; vl[nvl].h = lh; nvl++; lineStart = -1; lineW = 0; }
            else { vl[nvl].start = i; vl[nvl].len = 0; vl[nvl].h = lh / 2; nvl++; }
            i++;
            continue;
        }
        while (i < blen && buf[i] == L' ') i++;
        if (i >= blen || buf[i] == L'\n') continue;
        if (lineStart < 0) { lineStart = i; lineW = 0; }

        int we = i;
        while (we < blen && buf[we] != L' ' && buf[we] != L'\n') we++;
        SIZE ws;
        GetTextExtentPoint32W(mdc, buf + i, we - i, &ws);

        int add = (lineW > 0 ? spc.cx : 0) + (int)ws.cx;
        if (lineW + add <= contentW) {
            lineW += add; i = we;
            if (i < blen && buf[i] == L' ') { lineW += spc.cx; i++; }
        } else if (lineW > 0) {
            vl[nvl].start = lineStart; vl[nvl].len = i - 1 - lineStart; vl[nvl].h = lh; nvl++;
            lineStart = i; lineW = 0;
        } else {
            int k = i + 1;
            while (k < we) {
                SIZE t; GetTextExtentPoint32W(mdc, buf + i, k - i + 1, &t);
                if (t.cx > contentW) break;
                k++;
            }
            vl[nvl].start = i; vl[nvl].len = k - i; vl[nvl].h = lh; nvl++;
            i = k; lineStart = -1; lineW = 0;
        }
        if (nvl >= MAXV - 2) break;
    }
    if (lineStart >= 0 && nvl < MAXV) { vl[nvl].start = lineStart; vl[nvl].len = blen - lineStart; vl[nvl].h = lh; nvl++; }

    int pageH = cH - MGY - MGB - (showMenu ? MENU_H : 0);
    if (pageH < lh) pageH = lh;
    capg = 4096; pg = malloc(sizeof(int) * capg); npg = 0;
    int y = 0;
    pg[npg++] = 0;
    for (int v = 0; v < nvl; v++) {
        if (y + vl[v].h > pageH) { if (npg >= capg) { capg *= 2; pg = realloc(pg, sizeof(int) * capg); } pg[npg++] = v; y = vl[v].h; }
        else y += vl[v].h;
    }
    if (page >= npg) page = npg ? npg - 1 : 0;
}

static int pageOf(int idx)
{
    int p = 0;
    for (int i = 0; i < npg; i++) {
        if (vl[pg[i]].start <= idx) p = i; else break;
    }
    return p;
}

static void gotoIdx(int idx)
{
    page = pageOf(idx);
    anchor = idx;
}

static int tocNear(int idx)
{
    int k = 0;
    for (int i = 0; i < bookNtoc; i++) { if (bookToc[i].off <= idx) k = i; else break; }
    return k;
}

static void setPage(int p)
{
    if (p < 0) p = 0;
    if (npg > 0 && p >= npg) p = npg - 1;
    page = p;
    anchor = (npg > 0 && vl) ? vl[pg[p]].start : 0;
    posSaveSoon();
}

/* ---------- dibujo de texto ---------- */
static void drawLines(HDC mem, int p, int top, int W, int H)
{
    if (!buf || npg == 0) return;
    if (p < 0) p = 0;
    if (p >= npg) p = npg - 1;
    SetBkMode(mem, TRANSPARENT);
    SelectObject(mem, mfont);
    int v0 = pg[p], v1 = (p + 1 < npg) ? pg[p + 1] : nvl;
    int y = top, lim = H - MGB;
    int pageStart = vl[pg[p]].start;
    int pageEnd = (p + 1 < npg) ? vl[pg[p + 1]].start : blen;
    for (int v = v0; v < v1 && y < lim; v++) {
        /* subrayados persistentes de esta pagina */
        for (int i = 0; i < nhl; i++) {
            if (_wcsicmp(hl[i].path, curFile) != 0) continue;
            if (hl[i].start >= pageEnd) break;
            if (hl[i].start + hl[i].len <= pageStart) continue;
            if (hl[i].start < vl[v].start + vl[v].len && hl[i].start + hl[i].len > vl[v].start) {
                int a = hl[i].start > vl[v].start ? hl[i].start : vl[v].start;
                int b = (hl[i].start + hl[i].len) < (vl[v].start + vl[v].len) ? (hl[i].start + hl[i].len) : (vl[v].start + vl[v].len);
                if (b > a) {
                    SIZE s1, s2;
                    GetTextExtentPoint32W(mem, buf + vl[v].start, a - vl[v].start, &s1);
                    GetTextExtentPoint32W(mem, buf + vl[v].start, b - vl[v].start, &s2);
                    HBRUSH hb = CreateSolidBrush(cHL());
                    RECT hr = { MGX + s1.cx - 2, y, MGX + s2.cx + 2, y + vl[v].h - 2 };
                    FillRect(mem, &hr, hb); DeleteObject(hb);
                }
            }
        }
        /* busqueda actual (amarillo) */
        if (hlLen > 0 && vl[v].len > 0 &&
            vl[v].start < hlStart + hlLen && vl[v].start + vl[v].len > hlStart) {
            int a = hlStart > vl[v].start ? hlStart : vl[v].start;
            int b = (hlStart + hlLen) < (vl[v].start + vl[v].len) ? (hlStart + hlLen) : (vl[v].start + vl[v].len);
            SIZE s1, s2;
            GetTextExtentPoint32W(mem, buf + vl[v].start, a - vl[v].start, &s1);
            GetTextExtentPoint32W(mem, buf + vl[v].start, b - vl[v].start, &s2);
            HBRUSH hb = CreateSolidBrush(cHL());
            RECT hr = { MGX + s1.cx - 2, y, MGX + s2.cx + 2, y + vl[v].h - 2 };
            FillRect(mem, &hr, hb); DeleteObject(hb);
        }
        SetTextColor(mem, cText());
        if (vl[v].len > 0) TextOutW(mem, MGX, y, buf + vl[v].start, vl[v].len);
        y += vl[v].h;
    }
}

/* ---------- barra de navegacion FIJA (nunca se esconde) ---------- */
static const wchar_t *navLbl[5] = { L"< Atras", L"Diccio", L"Opciones", L"Subrayar", L"Adelante >" };
static int navX[5], navW[5];

static void navLayout(int W)
{
    int gap = 8, pad = 16;
    int avail = W - pad * 2 - gap * 4;
    int w0 = (int)(avail * 0.20), w1 = (int)(avail * 0.18);
    int w2 = (int)(avail * 0.22), w3 = (int)(avail * 0.18), w4 = avail - w0 - w1 - w2 - w3;
    int wid[5] = { w0, w1, w2, w3, w4 };
    int x = pad;
    for (int i = 0; i < 5; i++) { navW[i] = wid[i]; navX[i] = x; x += wid[i] + gap; }
}

static void navDraw(HDC mem, int p, int W, int H)
{
    navLayout(W);
    /* barra de fondo */
    RECT bar = { 0, H - NAV_H, W, H };
    HBRUSH bb = CreateSolidBrush(cMenu()); FillRect(mem, &bar, bb); DeleteObject(bb);
    RECT ln = { 0, H - NAV_H - 2, W, H - NAV_H };
    HBRUSH eb = CreateSolidBrush(cEdge()); FillRect(mem, &ln, eb); DeleteObject(eb);

    /* progreso + contador arriba de la barra */
    if (buf && npg > 0) {
        int pct = (p + 1) * 100 / npg;
        wchar_t pie[96];
        wsprintfW(pie, L"%d%%  ·  pagina %d de %d%ls", pct, p + 1, npg, autoScroll ? L"  ·  auto" : L"");
        SetBkMode(mem, TRANSPARENT);
        SelectObject(mem, mfont);
        SetTextColor(mem, cDim());
        RECT pr = { 0, H - NAV_H - 30, W, H - NAV_H - 4 };
        DrawTextW(mem, pie, -1, &pr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        RECT bg = { MGX, H - NAV_H - 3, W - MGX, H - NAV_H - 1 };
        HBRUSH gb = CreateSolidBrush(cEdge()); FillRect(mem, &bg, gb); DeleteObject(gb);
        int fw = (W - MGX * 2) * (p + 1) / npg;
        RECT fg = { MGX, H - NAV_H - 3, MGX + fw, H - NAV_H - 1 };
        HBRUSH fb = CreateSolidBrush(cFill()); FillRect(mem, &fg, fb); DeleteObject(fb);
    }

    /* botones grandes, altura 44 centrada en la barra */
    for (int i = 0; i < 5; i++) {
        RECT r = { navX[i], H - NAV_H + 8, navX[i] + navW[i], H - 8 };
        HBRUSH b = CreateSolidBrush(cPaper());
        FillRect(mem, &r, b); DeleteObject(b);
        FrameRect(mem, &r, (HBRUSH)GetStockObject(GRAY_BRUSH));
        SetTextColor(mem, cText()); SetBkMode(mem, TRANSPARENT);
        SelectObject(mem, pfont);
        DrawTextW(mem, navLbl[i], -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
}

/* ---------- botones del menu ---------- */
static const wchar_t *btnLbl[15];
static int btnWid[15], btnX[15], nbtn = 15;

static void layoutButtons(void)
{
    const wchar_t *lbl[15] = { L"Abrir", L"A-", L"A+", L"Int",
        nightMode ? L"Dia" : L"Noche", L"Indice", L"Marca", L"Buscar",
        autoScroll ? L"Auto*" : L"Auto", L"Palabras", L"Cap<",
        L"Cap>", fontShort[fontIdx], L"Idioma", L"Salir" };
    int wid[15] = { 84, 48, 48, 50, 60, 78, 70, 78, 68, 88, 54, 54, 86, 68, 62 };
    int x = 12;
    for (int i = 0; i < 15; i++) { btnLbl[i] = lbl[i]; btnWid[i] = wid[i]; btnX[i] = x; x += wid[i] + 6; }
}

static void drawBtn(HDC mem, int x, int y, int w, const wchar_t *t)
{
    RECT r = { x, y, x + w, y + 40 };
    HBRUSH b = CreateSolidBrush(cMenu());
    FillRect(mem, &r, b); DeleteObject(b);
    FrameRect(mem, &r, (HBRUSH)GetStockObject(GRAY_BRUSH));
    SetTextColor(mem, cText()); SetBkMode(mem, TRANSPARENT);
    SelectObject(mem, pfont);
    DrawTextW(mem, t, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

/* ---------- listas del panel ---------- */
static void fillToc(void)
{
    lstN = 0;
    for (int i = 0; i < bookNtoc && lstN < 300; i++) {
        wcsncpy(lstTit[lstN], bookToc[i].titulo ? bookToc[i].titulo : L"", 159);
        lstTit[lstN][159] = 0;
        lstOff[lstN] = bookToc[i].off;
        lstPath[lstN][0] = 0;
        lstN++;
    }
}

static void fillRec(void)
{
    lstN = 0;
    for (int i = npos - 1; i >= 0 && lstN < 300; i--) {
        const wchar_t *nm = wcsrchr(pos[i].path, L'\\');
        wcsncpy(lstTit[lstN], nm ? nm + 1 : pos[i].path, 159);
        lstTit[lstN][159] = 0;
        wcsncpy(lstPath[lstN], pos[i].path, MAX_PATH - 1);
        lstPath[lstN][MAX_PATH - 1] = 0;
        lstOff[lstN] = pos[i].idx;
        lstN++;
    }
}

static void fillMark(void)
{
    lstN = 0;
    for (int i = nbkm - 1; i >= 0 && lstN < 300; i--) {
        if (_wcsicmp(bkm[i].path, curFile) != 0) continue;
        wsprintfW(lstTit[lstN], L"pag. %d de %d", pageOf(bkm[i].idx) + 1, npg);
        lstOff[lstN] = bkm[i].idx;
        lstPath[lstN][0] = 0;
        lstN++;
    }
}

static void fillHL(void)
{
    lstN = 0;
    for (int i = nhl - 1; i >= 0 && lstN < 300; i--) {
        if (_wcsicmp(hl[i].path, curFile) != 0) continue;
        int start = hl[i].start;
        int len = hl[i].len;
        int end = start + len;
        if (end > blen) end = blen;
        int copyLen = end - start;
        if (copyLen > 60) copyLen = 60;
        wcsncpy(lstTit[lstN], buf + start, copyLen);
        lstTit[lstN][copyLen] = 0;
        lstOff[lstN] = start;
        lstPath[lstN][0] = 0;
        lstN++;
    }
}

/* lista los diccionarios dict_*.dic disponibles en Documents */
static void fillLang(void)
{
    lstN = 0;
    wchar_t dirs[5][MAX_PATH], pat[MAX_PATH];
    int nd = dictDirs(dirs, 5);
    WIN32_FIND_DATAW fd;
    for (int d = 0; d < nd && lstN < 300; d++) {
        wsprintfW(pat, L"%ls\\dict_*.dic", dirs[d]);
        HANDLE h = FindFirstFileW(pat, &fd);
        if (h == INVALID_HANDLE_VALUE) continue;
        do {
            wchar_t code[16] = L"";
            wcsncpy(code, fd.cFileName + 5, 15);   /* quita "dict_" */
            code[15] = 0;
            wchar_t *dot = wcsrchr(code, L'.');
            if (dot) *dot = 0;
            if (!code[0] || wcslen(code) > 7) continue;
            int dup = 0;
            for (int i = 0; i < lstN; i++)
                if (_wcsicmp(lstPath[i], code) == 0) { dup = 1; break; }
            if (dup) continue;
            wcsncpy(lstTit[lstN], langName(code), 159); lstTit[lstN][159] = 0;
            wcsncpy(lstPath[lstN], code, MAX_PATH - 1); lstPath[lstN][MAX_PATH - 1] = 0;
            lstOff[lstN] = 0;
            lstN++;
        } while (FindNextFileW(h, &fd) && lstN < 300);
        FindClose(h);
    }
}

static void fillVoc(void)
{
    lstN = 0;
    for (int i = nvoc - 1; i >= 0 && lstN < 300; i--) {
        if (_wcsicmp(voc[i].path, curFile) != 0) continue;
        wcsncpy(lstTit[lstN], voc[i].word, 159); lstTit[lstN][159] = 0;
        wcsncpy(lstPath[lstN], voc[i].word, MAX_PATH - 1); lstPath[lstN][MAX_PATH - 1] = 0;
        lstOff[lstN] = 0;
        lstN++;
    }
}

static void panelOpen(int which)
{
    panel = which; lstTop = 0; lstSel = 0; skipChar = 0;
    if (which == P_TOC)  fillToc();
    if (which == P_REC)  fillRec();
    if (which == P_MARK) fillMark();
    if (which == P_HL)   fillHL();
    if (which == P_LANG) fillLang();
    if (which == P_VOC)  fillVoc();
    InvalidateRect(hwnd, NULL, FALSE);
}

static void openPath(const wchar_t *path);

static void panelSel(int i)
{
    if (i < 0 || i >= lstN) return;
    if (panel == P_REC) { panel = P_NONE; openPath(lstPath[i]); return; }
    if (panel == P_LANG) {
        dictOpenLang(lstPath[i]);
        dictSaveLang();
        panel = P_NONE;
        if (lastWord[0]) showDef(lastWord);
        else InvalidateRect(hwnd, NULL, FALSE);
        return;
    }
    if (panel == P_VOC) {
        wchar_t w[128];
        wcsncpy(w, lstPath[i], 127); w[127] = 0;
        panel = P_NONE;
        showDef(w);
        return;
    }
    if (panel == P_TOC) tocIndex = i;
    hlStart = -1; hlLen = 0;
    gotoIdx(lstOff[i]);
    panel = P_NONE;
    posSave();
    InvalidateRect(hwnd, NULL, FALSE);
}

static void panelClick(int x, int y)
{
    RECT rc; GetClientRect(hwnd, &rc);
    if (panel == P_OPT) {
        if (y < 110) { panel = P_NONE; InvalidateRect(hwnd, NULL, FALSE); return; }
        int r = (y - 150) / 56;
        if (r < 0 || r > 8 || y >= 150 + r * 56 + 48) return;
        switch (r) {
        case 0: showMenu = !showMenu; reloadKeep(); break;
        case 1: if (fsize < 40) { fsize += 2; setFont(); reloadKeep(); posSave(); } break;
        case 2: if (fsize > 12) { fsize -= 2; setFont(); reloadKeep(); posSave(); } break;
        case 3: fontIdx = (fontIdx + 1) % 3; setFont(); reloadKeep(); posSave(); break;
        case 4: spacing = (spacing + 1) % 3; reloadKeep(); posSave(); break;
        case 5: nightMode = !nightMode; InvalidateRect(hwnd, NULL, FALSE); break;
        case 6: toggleAuto(); InvalidateRect(hwnd, NULL, FALSE); break;
        case 7: panelOpen(P_MARK); return;
        case 8: panelOpen(P_LANG); return;
        }
        return;
    }
    if (panel == P_FIND) {
        if (y < 130) { panel = P_NONE; InvalidateRect(hwnd, NULL, FALSE); return; }
        int kw = (rc.right - 120) / 16; if (kw < 40) kw = 40;
        static const wchar_t *filas[3] = { L"ABCDEFGHIJKLMN", L"OPQRSTUVWXYZÑ", L"ÁÉÍÓÚÜ0123456789" };
        if (y >= 478 && y < 478 + 52) {           /* botones Borrar / Buscar */
            if (x < rc.right / 2) { if (findLen > 0) findTxt[--findLen] = 0; }
            else if (findLen > 0) {
                findTxt[findLen] = 0;
                if (searchNext(0)) panel = P_NONE;
                else wsprintfW(findMsg, L"No se encontro: %ls", findTxt);
            }
            InvalidateRect(hwnd, NULL, FALSE);
            return;
        }
        if (y >= 300 && y < 300 + 3 * 56) {       /* teclado en pantalla */
            int f = (y - 300) / 56;
            int c = (x - 60) / kw;
            if (c >= 0 && filas[f][c] && findLen < 40) {
                findTxt[findLen++] = filas[f][c]; findTxt[findLen] = 0;
                findMsg[0] = 0;
                InvalidateRect(hwnd, NULL, FALSE);
            }
        }
        return;
    }
    int y0 = 140, rh = 44;
    int maxRows = (rc.bottom - 80 - y0) / rh;
    if (maxRows < 1) maxRows = 1;
    if (y >= y0) {
        int i = (y - y0) / rh;
        if (i < maxRows && lstTop + i < lstN) { panelSel(lstTop + i); return; }
    }
    if (y < 110) { panel = P_NONE; InvalidateRect(hwnd, NULL, FALSE); }
}

static void panelMove(int d)
{
    if (lstN == 0) return;
    lstSel += d;
    if (lstSel < 0) lstSel = 0;
    if (lstSel >= lstN) lstSel = lstN - 1;
    RECT rc; GetClientRect(hwnd, &rc);
    int maxRows = (rc.bottom - 220) / 44;
    if (maxRows < 1) maxRows = 1;
    if (lstSel < lstTop) lstTop = lstSel;
    if (lstSel >= lstTop + maxRows) lstTop = lstSel - maxRows + 1;
    InvalidateRect(hwnd, NULL, FALSE);
}

static void panelDraw(HDC mem, RECT *rc)
{
    if (panel == P_NONE) return;
    HBRUSH b = CreateSolidBrush(cPaper()); FillRect(mem, rc, b); DeleteObject(b);
    SelectObject(mem, pfont); SetBkMode(mem, TRANSPARENT);
    const wchar_t *head = L"";
    if (panel == P_TOC)  head = L"Indice del libro";
    if (panel == P_REC)  head = L"Libros recientes";
    if (panel == P_MARK) head = L"Marcadores de este libro";
    if (panel == P_FIND) head = L"Buscar en el libro";
    if (panel == P_HL)   head = L"Subrayados de este libro";
    if (panel == P_VOC)  head = L"Mis palabras de este libro";
    if (panel == P_OPT)  head = L"Opciones";
    if (panel == P_LANG) head = L"Idioma del diccionario";
    wchar_t dictHead[80] = L"";
    if (panel == P_DICT) { wsprintfW(dictHead, L"Diccionario %ls", langName(dictLang)); head = dictHead; }
    SetTextColor(mem, cText());
    RECT hr = { 60, 36, rc->right - 60, 92 };
    DrawTextW(mem, head, -1, &hr, DT_LEFT | DT_SINGLELINE | DT_VCENTER);
    HBRUSH eb = CreateSolidBrush(cEdge());
    RECT e = { 60, 96, rc->right - 60, 98 }; FillRect(mem, &e, eb); DeleteObject(eb);

    if (panel == P_FIND) {
        wchar_t q[96]; wsprintfW(q, L"%ls_", findTxt);
        RECT qr = { 60, 106, rc->right - 60, 168 };
        SetTextColor(mem, cText());
        DrawTextW(mem, q, -1, &qr, DT_LEFT | DT_SINGLELINE | DT_VCENTER);
        SetTextColor(mem, cDim());
        RECT nr = { 60, 176, rc->right - 60, 230 };
        DrawTextW(mem, L"Toca las letras de abajo, o escribe con un teclado. Esc cierra.", -1, &nr, DT_LEFT | DT_SINGLELINE);
        if (findMsg[0]) {
            RECT mr = { 60, 230, rc->right - 60, 270 };
            DrawTextW(mem, findMsg, -1, &mr, DT_LEFT | DT_SINGLELINE);
        }
        /* teclado en pantalla para tablets sin teclado fisico */
        static const wchar_t *filas[3] = { L"ABCDEFGHIJKLMN", L"OPQRSTUVWXYZÑ", L"ÁÉÍÓÚÜ0123456789" };
        int kw = (rc->right - 120) / 16; if (kw < 40) kw = 40;
        SelectObject(mem, pfont);
        SetTextColor(mem, cText());
        for (int f = 0; f < 3; f++) {
            for (int c = 0; filas[f][c]; c++) {
                RECT cr = { 60 + c * kw, 300 + f * 56, 60 + (c + 1) * kw - 4, 300 + f * 56 + 48 };
                FrameRect(mem, &cr, (HBRUSH)GetStockObject(GRAY_BRUSH));
                wchar_t t[2] = { filas[f][c], 0 };
                DrawTextW(mem, t, -1, &cr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            }
        }
        RECT br1 = { 60, 478, rc->right / 2 - 10, 478 + 52 };
        RECT br2 = { rc->right / 2 + 10, 478, rc->right - 60, 478 + 52 };
        FrameRect(mem, &br1, (HBRUSH)GetStockObject(GRAY_BRUSH));
        FrameRect(mem, &br2, (HBRUSH)GetStockObject(GRAY_BRUSH));
        DrawTextW(mem, L"Borrar", -1, &br1, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        DrawTextW(mem, L"Buscar", -1, &br2, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        return;
    }

    if (panel == P_OPT) {
        wchar_t filas[9][110];
        wcscpy(filas[0], showMenu ? L"Ocultar menu de arriba" : L"Mostrar menu de arriba");
        wsprintfW(filas[1], L"Letra mas grande (ahora %d)", fsize);
        wsprintfW(filas[2], L"Letra mas chica (ahora %d)", fsize);
        wsprintfW(filas[3], L"Fuente: %ls (toca para cambiar)", fontShort[fontIdx]);
        wsprintfW(filas[4], L"Espacio entre lineas: %d (toca para cambiar)", spacing);
        wcscpy(filas[5], nightMode ? L"Modo noche: SI (toca para dia)" : L"Modo noche: NO (toca para noche)");
        wcscpy(filas[6], autoScroll ? L"Auto-avance: SI (toca para apagar)" : L"Auto-avance: NO (toca para encender)");
        wcscpy(filas[7], L"Marcadores de este libro");
        wcscpy(filas[8], L"Idioma del diccionario");
        SetTextColor(mem, cText());
        for (int i = 0; i < 9; i++) {
            RECT rr = { 60, 150 + i * 56, rc->right - 60, 150 + i * 56 + 48 };
            FrameRect(mem, &rr, (HBRUSH)GetStockObject(GRAY_BRUSH));
            DrawTextW(mem, filas[i], -1, &rr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        }
        return;
    }

    if (panel == P_DICT) {
        if (!dict.f) {
            SetTextColor(mem, cText());
            RECT nr = { 60, 130, rc->right - 60, 330 };
            wchar_t exe[MAX_PATH] = L"";
            GetModuleFileNameW(NULL, exe, MAX_PATH);
            wchar_t *sl = wcsrchr(exe, L'\\');
            if (sl) *sl = 0;
            wchar_t aviso[900];
            wsprintfW(aviso,
                L"FALTA EL DICCIONARIO\n\n"
                L"Necesita el archivo dict_%ls.dic.\n\n"
                L"Copielo en UNA de estas carpetas y reabra el lector:\n"
                L"  1) %ls\n"
                L"  2) %ls\\Documents\n"
                L"  3) junto al programa: %ls",
                dictLang, L"Documents\\SurfaceLector", _wgetenv(L"USERPROFILE"), exe);
            DrawTextW(mem, aviso, -1, &nr, DT_LEFT | DT_WORDBREAK);
            return;
        }
        if (dictWord[0] == 0) {
            SetTextColor(mem, cDim());
            RECT nr = { 60, 140, rc->right - 60, 200 };
            DrawTextW(mem, L"Toca una palabra en el texto: se subraya y sale su definicion aqui.", -1, &nr, DT_LEFT | DT_WORDBREAK);
        } else {
            SetTextColor(mem, cText());
            RECT wr = { 60, 120, rc->right - 60, 160 };
            wchar_t wt[160]; wsprintfW(wt, L"%ls", dictWord);
            DrawTextW(mem, wt, -1, &wr, DT_LEFT | DT_SINGLELINE | DT_VCENTER);
            if (dictN == 0) {
                SetTextColor(mem, cDim());
                RECT nr = { 60, 180, rc->right - 60, 220 };
                DrawTextW(mem, L"(sin definicion en este idioma)", -1, &nr, DT_LEFT | DT_SINGLELINE);
            } else {
                int y = 180;
                for (int i = 0; i < dictN; i++) {
                    if (dictDefs[i]) {
                        wchar_t pref[12]; wsprintfW(pref, L"%d. ", i + 1);
                        RECT dr = { 60, y, rc->right - 60, y + 80 };
                        SetTextColor(mem, cText());
                        DrawTextW(mem, pref, -1, &dr, DT_LEFT | DT_WORDBREAK);
                        SIZE ps; GetTextExtentPoint32W(mem, pref, wcslen(pref), &ps);
                        RECT dr2 = { 60 + ps.cx, y, rc->right - 60, y + 80 };
                        DrawTextW(mem, dictDefs[i], -1, &dr2, DT_LEFT | DT_WORDBREAK);
                        RECT tr2 = { 60, y, rc->right - 60, y + 80 };
                        int h = 0;
                        GetTextExtentPoint32W(mem, dictDefs[i], wcslen(dictDefs[i]), &ps);
                        y += 30 + (ps.cx / (rc->right - 120)) * 22;
                        if (y > rc->bottom - 60) break;
                    }
                }
            }
        }
        return;
    }

    if (lstN == 0) {
        SetTextColor(mem, cDim());
        RECT nr = { 60, 140, rc->right - 60, 200 };
        DrawTextW(mem, L"(vacio)", -1, &nr, DT_LEFT | DT_SINGLELINE);
        return;
    }
    int y0 = 140, rh = 44;
    int maxRows = (rc->bottom - 80 - y0) / rh;
    if (maxRows < 1) maxRows = 1;
    for (int i = 0; i < maxRows && lstTop + i < lstN; i++) {
        int y = y0 + i * rh;
        RECT r = { 50, y, rc->right - 50, y + rh - 4 };
        if (lstTop + i == lstSel) {
            HBRUSH sb = CreateSolidBrush(cMenu()); FillRect(mem, &r, sb); DeleteObject(sb);
        }
        SetTextColor(mem, cText());
        RECT tr = { 66, y, rc->right - 66, y + rh - 4 };
        DrawTextW(mem, lstTit[lstTop + i], -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }
}

/* ---------- pintar ---------- */
static void paint(HDC hdc)
{
    RECT rc; GetClientRect(hwnd, &rc);
    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
    HGDIOBJ old = SelectObject(mem, bmp);

    HBRUSH pb = CreateSolidBrush(cPaper());
    FillRect(mem, &rc, pb); DeleteObject(pb);

    int top = MGY + (showMenu ? MENU_H : 0);

    if (!buf) {
        SetBkMode(mem, TRANSPARENT);
        SelectObject(mem, mfont);
        SetTextColor(mem, cDim());
        RECT t = { 0, rc.bottom/2 - 60, rc.right, rc.bottom/2 + 60 };
        DrawTextW(mem, L"Toca ABRIR para cargar un libro\n(.epub  .fb2  .html  .txt)", -1, &t, DT_CENTER | DT_VCENTER);
    } else if (npg > 0) {
        if (page >= npg) page = npg - 1;
        drawLines(mem, page, top, rc.right, rc.bottom);
    }
    navDraw(mem, page, rc.right, rc.bottom);   /* barra fija siempre visible */

    if (showMenu) {
        layoutButtons();
        RECT mb = { 0, 0, rc.right, MENU_H };
        HBRUSH mb2 = CreateSolidBrush(cMenu());
        FillRect(mem, &mb, mb2); DeleteObject(mb2);
        RECT ln = { 0, MENU_H - 2, rc.right, MENU_H };
        HBRUSH eb = CreateSolidBrush(cEdge()); FillRect(mem, &ln, eb); DeleteObject(eb);

        for (int i = 0; i < nbtn; i++) drawBtn(mem, btnX[i], 13, btnWid[i], btnLbl[i]);

        SetTextColor(mem, cDim());
        SelectObject(mem, mfont);
        RECT tr = { btnX[nbtn - 1] + btnWid[nbtn - 1] + 12, 0, rc.right - 16, MENU_H };
        wchar_t ttl[180];
        wsprintfW(ttl, L"%.150ls", menuTitle);
        DrawTextW(mem, ttl, -1, &tr, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }

    panelDraw(mem, &rc);

    BitBlt(hdc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old); DeleteObject(bmp); DeleteDC(mem);
}

/* ---------- pasar hoja ---------- */
static void flipTo(int target)
{
    if (!buf || npg == 0 || target < 0 || target >= npg || target == page) return;
    page = target;
    anchor = vl[pg[target]].start;
    posSaveSoon();
    /* Repintado completo por paint() (doble buffer): antes flipTo dibujaba sin menu
       ni barra y el texto quedaba encimado sobre la pagina anterior. */
    InvalidateRect(hwnd, NULL, FALSE);
    UpdateWindow(hwnd);
}

/* ---------- abrir ---------- */
static void openPath(const wchar_t *path)
{
    if (!loadFile(path)) {
        MessageBoxW(hwnd, L"No se pudo abrir el archivo.\n(vacio, demasiado grande o formato no soportado)",
                    L"Surface Lector", MB_ICONWARNING);
        InvalidateRect(hwnd, NULL, FALSE);
        return;
    }
    int i = posFind(curFile);
    if (i >= 0 && pos[i].fs >= 12 && pos[i].fs <= 40) { fsize = pos[i].fs; setFont(); }
    if (i >= 0 && pos[i].sp >= 0 && pos[i].sp <= 2) spacing = pos[i].sp;
    if (i >= 0 && pos[i].fn >= 0 && pos[i].fn <= 2) { fontIdx = pos[i].fn; setFont(); }
    wrapText();
    if (i >= 0) gotoIdx(pos[i].idx); else page = 0;
    posSave();
    InvalidateRect(hwnd, NULL, FALSE);
}

static void askOpen(void)
{
    wchar_t f[MAX_PATH] = L"";
    OPENFILENAMEW of = { sizeof of };
    of.hwndOwner = hwnd;
    of.lpstrFilter = L"Libros (*.epub;*.fb2;*.html;*.txt)\0*.epub;*.fb2;*.fbz;*.html;*.htm;*.xhtml;*.txt;*.log;*.md\0EPUB (*.epub)\0*.epub\0FB2 (*.fb2)\0*.fb2;*.fbz\0HTML (*.html;*.htm)\0*.html;*.htm;*.xhtml\0Texto (*.txt;*.log;*.md)\0*.txt;*.log;*.md\0Todos\0*.*\0";
    of.lpstrFile = f; of.nMaxFile = MAX_PATH;
    of.lpstrTitle = L"Abrir libro";
    of.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    if (GetOpenFileNameW(&of)) openPath(f);
}

static void reloadKeep(void)
{
    wrapText();
    gotoIdx(anchor);
    InvalidateRect(hwnd, NULL, FALSE);
}

/* ---------- buscar ---------- */
static int searchNext(int from)
{
    if (!buf || findLen <= 0) return 0;
    if (from < 0) from = 0;
    for (int i = from; i + findLen <= blen; i++) {
        int k = 0;
        while (k < findLen && towlower(buf[i + k]) == towlower(findTxt[k])) k++;
        if (k == findLen) {
            hlStart = i; hlLen = findLen; findCur = i + 1;
            gotoIdx(i);
            InvalidateRect(hwnd, NULL, FALSE);
            return 1;
        }
    }
    hlStart = -1; hlLen = 0;
    return 0;
}

/* ---------- marcas ---------- */
static void bkmToggle(void)
{
    if (!curFile[0] || !buf) return;
    int idx = curIdx();
    for (int i = 0; i < nbkm; i++) {
        if (_wcsicmp(bkm[i].path, curFile) == 0 && bkm[i].idx == idx) {
            memmove(&bkm[i], &bkm[i + 1], sizeof(bkm[0]) * (nbkm - i - 1));
            nbkm--; bkmSave(); panelOpen(P_MARK); return;
        }
    }
    if (nbkm >= 128) { memmove(bkm, bkm + 1, sizeof(bkm[0]) * 127); nbkm = 127; }
    wcsncpy(bkm[nbkm].path, curFile, MAX_PATH - 1);
    bkm[nbkm].path[MAX_PATH - 1] = 0;
    bkm[nbkm].idx = idx;
    nbkm++;
    bkmSave();
    panelOpen(P_MARK);
}

/* ---------- ventana ---------- */
static void toggleAuto(void)
{
    autoScroll = !autoScroll;
    if (autoScroll) SetTimer(hwnd, 7, 20000, NULL);
    else KillTimer(hwnd, 7);
    InvalidateRect(hwnd, NULL, FALSE);
}

static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_PAINT: { PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); paint(dc); EndPaint(h, &ps); return 0; }

    case WM_SIZE:
        cW = LOWORD(lp); cH = HIWORD(lp);
        if (buf) reloadKeep();
        InvalidateRect(h, NULL, FALSE);
        return 0;

    case WM_TIMER:
        if (wp == 7 && autoScroll) {
            if (page + 1 < npg) { setPage(page + 1); InvalidateRect(h, NULL, FALSE); }
            else toggleAuto();
        }
        return 0;

    case WM_LBUTTONDOWN: {
        int x = LOWORD(lp), y = HIWORD(lp);

        if (panel != P_NONE) { panelClick(x, y); return 0; }

        if (showMenu && y < MENU_H) {
            layoutButtons();
            if (y > 13 && y < 53) {
                for (int i = 0; i < nbtn; i++) {
                    if (x < btnX[i] || x >= btnX[i] + btnWid[i]) continue;
                    switch (i) {
                    case 0: askOpen(); break;
                    case 1: if (fsize > 12) { fsize -= 2; setFont(); reloadKeep(); posSave(); } break;
                    case 2: if (fsize < 40) { fsize += 2; setFont(); reloadKeep(); posSave(); } break;
                    case 3: spacing = (spacing + 1) % 3; reloadKeep(); posSave(); break;
                    case 4: nightMode = !nightMode; InvalidateRect(h, NULL, FALSE); break;
                    case 5: if (bookToc && bookNtoc > 0) panelOpen(P_TOC);
                            else MessageBoxW(h, L"Este libro no trae indice.", L"Surface Lector", MB_ICONINFORMATION);
                            break;
                    case 6: bkmToggle(); break;
                    case 7: panelOpen(P_FIND); break;
                    case 8: toggleAuto(); break;
                    case 9: panelOpen(P_VOC); break;
                    case 10: if (bookToc && bookNtoc > 0) {
                                 int k = -1;
                                 for (int j = 0; j < bookNtoc; j++) { if (bookToc[j].off < anchor) k = j; else break; }
                                 if (k >= 0) { gotoIdx(bookToc[k].off); posSave(); InvalidateRect(h, NULL, FALSE); }
                             }
                             break;
                    case 11: if (bookToc && bookNtoc > 0) {
                                 for (int j = 0; j < bookNtoc; j++) {
                                     if (bookToc[j].off > anchor) { gotoIdx(bookToc[j].off); posSave(); InvalidateRect(h, NULL, FALSE); break; }
                                 }
                             }
                             break;
                    case 12: fontIdx = (fontIdx + 1) % 3; setFont(); reloadKeep(); posSave(); break;
                    case 13: panelOpen(P_LANG); break;
                    case 14: posSave(); PostQuitMessage(0); break;
                    }
                    break;
                }
            }
            return 0;
        }

        if (!buf || npg == 0) { showMenu = 1; InvalidateRect(h, NULL, FALSE); return 0; }

        /* --- barra fija: siempre responde, nunca se esconde --- */
        if (y >= cH - NAV_H) {
            navLayout(cW);
            for (int i = 0; i < 5; i++) {
                if (x < navX[i] || x >= navX[i] + navW[i]) continue;
                switch (i) {
                case 0: flipTo(page - 1); break;                         /* Atras */
                case 1: showDef(lastWord); break;                         /* Diccio */
                case 2: panelOpen(P_OPT); break;            /* Opciones */
                case 3: if (lastStart >= 0) {                              /* Subrayar */
                            int ex = 0;
                            for (int k = 0; k < nhl; k++)
                                if (_wcsicmp(hl[k].path, curFile) == 0 && hl[k].start == lastStart && hl[k].len == lastLen) { ex = 1; break; }
                            if (ex) hlRemove(lastStart, lastLen); else hlAdd(lastStart, lastLen);
                            InvalidateRect(h, NULL, FALSE);
                        }
                        break;
                case 4: flipTo(page + 1); break;                         /* Adelante */
                }
                return 0;
            }
            return 0;
        }

        /* --- linea de progreso: tocar ahi salta a ese punto del libro --- */
        if (y >= cH - NAV_H - 36 && y < cH - NAV_H && npg > 0) {
            int wdt = cW - MGX * 2;
            int xx = x < MGX ? MGX : (x > cW - MGX ? cW - MGX : x);
            int p = (xx - MGX) * npg / (wdt > 0 ? wdt : 1);
            if (p < 0) p = 0;
            if (p >= npg) p = npg - 1;
            flipTo(p);
            return 0;
        }

        /* --- tocar el texto: selecciona palabra, la subraya y la define --- */
        wchar_t word[128] = L"";
        int wstart = -1;
        int wlen = getWordAt(x, y, word, 127, &wstart);
        if (wlen > 0 && wstart >= 0) {
            int ex = 0;
            for (int k = 0; k < nhl; k++)
                if (_wcsicmp(hl[k].path, curFile) == 0 && hl[k].start == wstart && hl[k].len == wlen) { ex = 1; break; }
            if (ex) hlRemove(wstart, wlen); else hlAdd(wstart, wlen);
            wcsncpy(lastWord, word, 127); lastWord[127] = 0;
            lastStart = wstart; lastLen = wlen;
            showDef(lastWord);
            return 0;
        }
        /* tocar espacio en blanco NO pasa pagina: solo las flechas de la barra.
           Asi tocar el texto nunca cambia de hoja al buscar una palabra. */
        return 0;
    }

    case WM_MOUSEWHEEL:
        if (!buf) return 0;
        if (panel != P_NONE) {
            panelMove((short)GET_WHEEL_DELTA_WPARAM(wp) < 0 ? 1 : -1);
            return 0;
        }
        if ((short)GET_WHEEL_DELTA_WPARAM(wp) < 0 && page + 1 < npg) setPage(page + 1);
        else setPage(page - 1);
        InvalidateRect(h, NULL, FALSE);
        return 0;

    case WM_CHAR:
        if (panel == P_FIND) {
            if (skipChar) { skipChar = 0; return 0; }   /* la tecla que abrio el buscador */
            findMsg[0] = 0;
            if (wp == 8) { if (findLen > 0) findTxt[--findLen] = 0; }
            else if (wp == 13) {
                if (findLen > 0) {
                    findTxt[findLen] = 0;
                    if (searchNext(0)) panel = P_NONE;
                    else wsprintfW(findMsg, L"No se encontro: %ls", findTxt);
                }
            }
            else if (wp >= 32 && wp < 0x300 && findLen < 40) { findTxt[findLen++] = (wchar_t)wp; findTxt[findLen] = 0; }
            InvalidateRect(h, NULL, FALSE);
            return 0;
        }
        return 0;

    case WM_KEYDOWN:
        if (panel != P_NONE) {
            if (wp == VK_ESCAPE) { panel = P_NONE; InvalidateRect(h, NULL, FALSE); }
            else if (panel == P_FIND) { /* el texto entra por WM_CHAR */ }
            else if (wp == VK_DOWN) panelMove(1);
            else if (wp == VK_UP) panelMove(-1);
            else if (wp == VK_PRIOR) panelMove(-8);
            else if (wp == VK_NEXT) panelMove(8);
            else if (wp == VK_RETURN) panelSel(lstSel);
            return 0;
        }
        switch (wp) {
        case VK_LEFT:  case VK_PRIOR:  case VK_UP:
            if (page > 0) { setPage(page - 1); InvalidateRect(h, NULL, FALSE); } break;
        case VK_RIGHT: case VK_NEXT:   case VK_DOWN: case VK_SPACE:
            if (buf && page + 1 < npg) { setPage(page + 1); InvalidateRect(h, NULL, FALSE); } break;
        case VK_F3:
            if (findLen > 0) searchNext(findCur);
            break;
        case VK_ESCAPE:
            showMenu = !showMenu; if (buf) reloadKeep(); InvalidateRect(h, NULL, FALSE); break;
        case 'O': if (GetKeyState(VK_CONTROL) & 0x8000) askOpen(); break;
        case 'F': findMsg[0] = 0; panelOpen(P_FIND); skipChar = 1; break;
        case 'B': bkmToggle(); break;
        case 'T': if (bookToc && bookNtoc > 0) panelOpen(P_TOC); break;
        case 'R': panelOpen(P_REC); break;
        case 'M': toggleAuto(); break;
        case 'H': case 'h': panelOpen(P_HL); break;
        case 'V': case 'v': panelOpen(P_VOC); break;
        case 'D': case 'd':
            if (lastWord[0] == 0 && panel == P_NONE) {
                /* si no hay ultima palabra, usar la del centro de pantalla */
                RECT rc; GetClientRect(h, &rc);
                getWordAt(rc.right / 2, rc.bottom / 2, lastWord, 127, &lastStart);
            }
            showDef(lastWord);
            break;
        case 'L': case 'l': panelOpen(P_LANG); break;
        case 'N': case 'n':
            if (bookToc && bookNtoc > 0) {
                int k = tocNear(anchor);
                if (k + 1 < bookNtoc) k++;
                tocIndex = k;
                hlStart = -1; hlLen = 0;
                gotoIdx(bookToc[k].off);
                posSave();
                InvalidateRect(h, NULL, FALSE);
            }
            break;
        case 'P': case 'p':
            if (bookToc && bookNtoc > 0) {
                int k = tocNear(anchor);
                if (bookToc[k].off < anchor - 300) { /* ya dentro del capitulo: ir a su inicio */ }
                else if (k > 0) k--;
                tocIndex = k;
                hlStart = -1; hlLen = 0;
                gotoIdx(bookToc[k].off);
                posSave();
                InvalidateRect(h, NULL, FALSE);
            }
            break;
        }
        return 0;

    case WM_DESTROY:
        posSave();
        if (bookToc) { tocLiberar(bookToc, bookNtoc); bookToc = NULL; }
        dictClose();
        for (int i = 0; i < 5; i++) if (dictDefs[i]) { free(dictDefs[i]); dictDefs[i] = NULL; }
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

int WINAPI wWinMain(HINSTANCE hi, HINSTANCE hprev, LPWSTR cmd, int show)
{
    (void)hprev;
    WNDCLASSW wc = {0};
    wc.lpfnWndProc = WndProc; wc.hInstance = hi;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hIcon = LoadIconW(hi, MAKEINTRESOURCEW(1));   /* librito */
    wc.lpszClassName = L"SurfaceLectorCls";
    RegisterClassW(&wc);

    HDC scr = GetDC(NULL);
    mdc = CreateCompatibleDC(scr);
    int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
    ReleaseDC(NULL, scr);

    pfont = CreateFontW(-22, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                        0, 0, 0, 0, L"Georgia");

    hwnd = CreateWindowExW(0, L"SurfaceLectorCls", L"Surface Lector",
                           WS_POPUP | WS_VISIBLE, 0, 0, sw, sh, NULL, NULL, hi, NULL);

    setFont();
    posLoad();
    bkmLoad();
    hlLoad();
    vocLoad();
    dictLoadLang();

    wchar_t arg[MAX_PATH] = L"";
    if (cmd && *cmd) {
        wcsncpy(arg, cmd, MAX_PATH - 1);
        if (arg[0] == L'"') {
            memmove(arg, arg + 1, wcslen(arg) * sizeof(wchar_t));
            wchar_t *q = wcsrchr(arg, L'"'); if (q) *q = 0;
        }
    }
    if (arg[0]) openPath(arg);
    else if (lastFile[0] && GetFileAttributesW(lastFile) != INVALID_FILE_ATTRIBUTES)
        openPath(lastFile);   /* sin archivo en la mano: seguir donde ibas */

    ShowWindow(hwnd, show);
    UpdateWindow(hwnd);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    if (mdc) DeleteDC(mdc);
    return 0;
}
