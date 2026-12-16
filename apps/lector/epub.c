/* epub.c - carga libros EPUB/ZIP-FB2/FB2/HTML a texto plano UTF-16
   Sin dependencias salvo miniz (ZIP) y Win32. */
#include "epub.h"
#include "miniz_zip.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <ctype.h>

/* ---------------- buffer dinamico ---------------- */
typedef struct { char *p; int len, cap; } Buf;

static void bAdd(Buf *b, const char *s, int n)
{
    if (n <= 0) return;
    if (b->len + n + 1 > b->cap) {
        int nc = (b->len + n + 1) * 2 + 256;
        char *np = (char *)realloc(b->p, nc);
        if (!np) return;
        b->p = np; b->cap = nc;
    }
    memcpy(b->p + b->len, s, n);
    b->len += n;
    b->p[b->len] = 0;
}

/* ---------------- utilidades de texto ---------------- */
static char *strI(char *h, const char *n)
{
    size_t nl = strlen(n);
    for (; *h; h++) {
        size_t i = 0;
        while (i < nl && tolower((unsigned char)h[i]) == tolower((unsigned char)n[i])) i++;
        if (i == nl) return h;
        if (!h[i]) break;
    }
    return NULL;
}

static int finConI(const char *s, const char *suf)
{
    size_t a = strlen(s), b = strlen(suf);
    if (a < b) return 0;
    return _stricmp(s + a - b, suf) == 0;
}

/* quita <tag ...> ... </tag> (case-insensitive) dejando ESPACIOS (misma longitud,
   para no romper los offsets de marcado). Si no hay cierre, deja solo la apertura. */
static void quitarBloque(char *s, const char *tag)
{
    char cierre[40];
    char *a = s;
    size_t tl = strlen(tag);
    snprintf(cierre, sizeof cierre, "</%s>", tag);
    for (;;) {
        a = strI(a, tag);
        if (!a) return;
        char *ini = a;
        while (ini > s && *ini != '<') ini--;
        if (*ini != '<') { a++; continue; }
        char c = a[tl];
        if (!(c == ' ' || c == '>' || c == '\t' || c == '\r' || c == '\n' || c == '/')) { a += tl; continue; }
        char *finA = strchr(ini, '>');
        if (!finA) return;
        char *c2 = strI(finA, cierre);
        if (!c2) { a = finA + 1; continue; }
        char *finC = strchr(c2, '>');
        if (!finC) return;
        memset(ini, ' ', (size_t)(finC + 1 - ini));
        a = ini;
    }
}

/* espacio que nunca duplica ni abre linea */
static void bSp(Buf *b)
{
    if (b->len == 0) return;
    if (b->p[b->len - 1] == '\n' || b->p[b->len - 1] == ' ') return;
    bAdd(b, " ", 1);
}
/* salto de linea, maximo una en blanco, sin espacios al final */
static void bNl(Buf *b)
{
    while (b->len > 0 && b->p[b->len - 1] == ' ') { b->len--; b->p[b->len] = 0; }
    if (b->len == 0) return;
    if (b->p[b->len - 1] != '\n') { bAdd(b, "\n", 1); return; }
    if (b->len >= 2 && b->p[b->len - 2] == '\n') return;
    bAdd(b, "\n", 1);
}

/* entidades comunes -> UTF-8 */
static const struct { const char *n; const char *u; } ENTS[] = {
    {"amp","&"}, {"lt","<"}, {"gt",">"}, {"quot","\""}, {"apos","'"}, {"nbsp"," "},
    {"mdash","\xE2\x80\x94"}, {"ndash","\xE2\x80\x93"}, {"hellip","\xE2\x80\xA6"},
    {"laquo","\xC2\xAB"}, {"raquo","\xC2\xBB"},
    {"ldquo","\xE2\x80\x9C"}, {"rdquo","\xE2\x80\x9D"}, {"lsquo","\xE2\x80\x98"}, {"rsquo","\xE2\x80\x99"},
    {"copy","\xC2\xA9"}, {"reg","\xC2\xAE"}, {"trade","\xE2\x84\xA2"},
    {"deg","\xC2\xB0"}, {"plusmn","\xC2\xB1"}, {"middot","\xC2\xB7"}, {"bull","\xE2\x80\xA2"},
    {"sect","\xC2\xA7"}, {"para","\xC2\xB6"}, {"sup2","\xC2\xB2"}, {"sup3","\xC2\xB3"},
    {"frac12","\xC2\xBD"}, {"frac14","\xC2\xBC"}, {"frac34","\xC2\xBE"},
    {"eacute","\xC3\xA9"}, {"egrave","\xC3\xA8"}, {"aacute","\xC3\xA1"}, {"agrave","\xC3\xA0"},
    {"iacute","\xC3\xAD"}, {"igrave","\xC3\xAC"}, {"oacute","\xC3\xB3"}, {"ograve","\xC3\xB2"},
    {"uacute","\xC3\xBA"}, {"ugrave","\xC3\xB9"}, {"ntilde","\xC3\xB1"}, {"uuml","\xC3\xBC"},
    {"ccedil","\xC3\xA7"}, {"Aacute","\xC3\x81"}, {"Eacute","\xC3\x89"}, {"Iacute","\xC3\x8D"},
    {"Oacute","\xC3\x93"}, {"Uacute","\xC3\x9A"}, {"Ntilde","\xC3\x91"}, {"Uuml","\xC3\x9C"},
    {"Ccedil","\xC3\x87"}, {"iexcl","\xC2\xA1"}, {"iquest","\xC3\xBF"}, {"dollar","\xC2\x24"},
    {NULL, NULL}
};

static void cpUtf8(unsigned cp, char *o)
{
    if (cp < 0x80) { o[0] = (char)cp; o[1] = 0; }
    else if (cp < 0x800) { o[0] = (char)(0xC0 | (cp >> 6)); o[1] = (char)(0x80 | (cp & 0x3F)); o[2] = 0; }
    else if (cp < 0x10000) { o[0] = (char)(0xE0 | (cp >> 12)); o[1] = (char)(0x80 | ((cp >> 6) & 0x3F)); o[2] = (char)(0x80 | (cp & 0x3F)); o[3] = 0; }
    else { o[0] = (char)(0xF0 | (cp >> 18)); o[1] = (char)(0x80 | ((cp >> 12) & 0x3F)); o[2] = (char)(0x80 | ((cp >> 6) & 0x3F)); o[3] = (char)(0x80 | (cp & 0x3F)); o[4] = 0; }
}

static void emitEnt(Buf *b, const char *e, int n)
{
    char u[8];
    if (n <= 0) return;
    if (e[0] == '#') {
        unsigned cp = 0;
        if (e[1] == 'x' || e[1] == 'X') {
            for (int i = 2; i < n && i < 10; i++) {
                char c = tolower((unsigned char)e[i]);
                if (c >= '0' && c <= '9') cp = cp * 16 + (unsigned)(c - '0');
                else if (c >= 'a' && c <= 'f') cp = cp * 16 + (unsigned)(c - 'a' + 10);
                else break;
            }
        } else {
            for (int i = 1; i < n && i < 10; i++)
                if (e[i] >= '0' && e[i] <= '9') cp = cp * 10 + (unsigned)(e[i] - '0');
                else break;
        }
        if (cp == 10 || cp == 13) { bNl(b); return; }
        if (cp == 0) return;
        cpUtf8(cp, u);
        bAdd(b, u, (int)strlen(u));
        return;
    }
    for (int i = 0; ENTS[i].n; i++)
        if ((int)strlen(ENTS[i].n) == n && _strnicmp(ENTS[i].n, e, n) == 0) {
            bAdd(b, ENTS[i].u, (int)strlen(ENTS[i].u));
            return;
        }
    /* desconocida: la dejo tal cual */
    u[0] = '&'; bAdd(b, u, 1); bAdd(b, e, n); bAdd(b, ";", 1);
}

static int esBloque(const char *n)
{
    static const char *B[] = {
        "p","div","br","hr","h1","h2","h3","h4","h5","h6","li","tr","td","th",
        "blockquote","section","article","aside","figure","figcaption","table",
        "thead","tbody","tfoot","ul","ol","dl","dt","dd","pre","address",
        "form","header","footer","nav","main","title","body","html","head",
        "caption","center","fieldset","optgroup","option","summary","details", NULL
    };
    for (int i = 0; B[i]; i++) if (strcmp(B[i], n) == 0) return 1;
    return 0;
}

/* HTML/XHTML/FB2 -> texto plano. s se modifica in-place (pero conserva longitud).
   mkIn/mkOut: marcas byte de entrada -> posicion en el texto de salida. */
static void htmlAText(char *s, Buf *out, char *titulo, int titMax,
                      const long *mkIn, long *mkOut, int nmk)
{
    if (titulo && titMax > 0) {
        titulo[0] = 0;
        char *t = strI(s, "<title");
        while (t) {                      /* saltar <title-info> */
            char c = t[6];
            if (c == '>' || c == ' ' || c == '\t' || c == '\r' || c == '\n') break;
            t = strI(t + 6, "<title");
        }
        if (t) {
            char *g = strchr(t, '>');
            if (g) {
                char *f = strI(g, "</title>");
                int n = f ? (int)(f - g - 1) : 0;
                if (n > 0) {
                    if (n > titMax - 1) n = titMax - 1;
                    memcpy(titulo, g + 1, n);
                    titulo[n] = 0;
                }
            }
        }
    }
    quitarBloque(s, "head");
    quitarBloque(s, "script");
    quitarBloque(s, "style");
    quitarBloque(s, "svg");
    quitarBloque(s, "binary");
    quitarBloque(s, "stylesheet");

    int i = 0, mk = 0;
    while (s[i]) {
        while (mk < nmk && mkIn[mk] <= i) { mkOut[mk] = out->len; mk++; }
        if (s[i] == '<') {
            if (s[i + 1] == '!' && s[i + 2] == '-') {
                char *f = strstr(s + i, "-->");
                if (!f) break;
                i = (int)(f - s) + 3;
                continue;
            }
            int j = i + 1;
            while (s[j] && s[j] != '>') j++;
            if (!s[j]) break;
            int k = i + 1;
            if (s[k] == '/') k++;
            char nm[24];
            int nn = 0;
            while (s[k] && !isspace((unsigned char)s[k]) && s[k] != '/' && s[k] != '>' && nn < 23) {
                nm[nn++] = (char)tolower((unsigned char)s[k]);
                k++;
            }
            nm[nn] = 0;
            if (esBloque(nm)) bNl(out);
            i = j + 1;
            continue;
        }
        if (s[i] == '&') {
            char e[16];
            int ne = 0, j = i + 1;
            while (s[j] && s[j] != ';' && ne < 15 && j - i < 16) e[ne++] = s[j++];
            if (s[j] == ';') { emitEnt(out, e, ne); i = j + 1; }
            else { bAdd(out, "&", 1); i++; }
            continue;
        }
        if (s[i] == '\r') { i++; continue; }
        if (s[i] == '\n' || s[i] == '\t') { bSp(out); i++; continue; }
        int ini = i;
        while (s[i] && s[i] != '<' && s[i] != '&' && s[i] != '\r' && s[i] != '\n' && s[i] != '\t') i++;
        if (i > ini) {
            int j = ini;
            while (j < i && (s[j] == ' ' || s[j] == '\t')) j++;
            if (j > ini) bSp(out);            /* espacio de separacion (uno solo) */
            if (i > j) {
                int w = 0;                     /* copia compactando espacios dobles */
                for (int r = j; r < i; r++) {
                    if (s[r] == ' ' && w > 0 && s[j + w - 1] == ' ') continue;
                    s[j + w++] = s[r];
                }
                bAdd(out, s + j, w);
            }
        }
    }
    while (mk < nmk) { mkOut[mk] = out->len; mk++; }

    /* sin espacios ni saltos sobrantes al final */
    while (out->len > 0 && (out->p[out->len - 1] == '\n' || out->p[out->len - 1] == ' ')) {
        out->len--; out->p[out->len] = 0;
    }
}

/* ---------------- UTF-8 -> UTF-16 ----------------
   Conversor propio: cada byte invalido se trata como Windows-1252 (1 char),
   de modo que utf8Units() y esta funcion siempre coincidan en longitud. */
static wchar_t *aWide(const char *s, int slen, int *outLen)
{
    wchar_t *w = (wchar_t *)malloc(((size_t)slen + 1) * sizeof(wchar_t));
    if (!w) { *outLen = 0; return NULL; }
    int o = 0, i = 0;
    while (i < slen) {
        unsigned char c = (unsigned char)s[i];
        unsigned cp; int n;
        if (c < 0x80)               { cp = c;        n = 1; }
        else if ((c & 0xE0) == 0xC0){ cp = c & 0x1F; n = 2; }
        else if ((c & 0xF0) == 0xE0){ cp = c & 0x0F; n = 3; }
        else if ((c & 0xF8) == 0xF0){ cp = c & 0x07; n = 4; }
        else                        { cp = c;        n = 0; }   /* invalido -> cp1252 */
        int ok = 1;
        if (n == 0) {
            /* Windows-1252 -> Unicode */
            static const wchar_t cp1252[32] = {
                0x20AC,0x0081,0x201A,0x0192,0x201E,0x2026,0x2020,0x2021,
                0x02C6,0x2030,0x0160,0x2039,0x0152,0x008D,0x017D,0x008F,
                0x0090,0x2018,0x2019,0x201C,0x201D,0x2022,0x2013,0x2014,
                0x02DC,0x2122,0x0161,0x203A,0x0153,0x009D,0x017E,0x0178 };
            w[o++] = (c >= 0x80 && c < 0xA0) ? cp1252[c - 0x80] : (wchar_t)c;
            i++;
            continue;
        }
        for (int k = 1; k < n; k++) {
            unsigned char cc = (unsigned char)s[i + k];
            if ((cc & 0xC0) != 0x80) { ok = 0; break; }
            cp = (cp << 6) | (cc & 0x3F);
        }
        if (!ok || (n == 2 && cp < 0x80) || (n == 3 && cp < 0x800) || (n == 4 && cp < 0x10000) ||
            cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
            w[o++] = 0xFFFD;
            i++;
            continue;
        }
        if (cp >= 0x10000) {
            cp -= 0x10000;
            w[o++] = (wchar_t)(0xD800 + (cp >> 10));
            w[o++] = (wchar_t)(0xDC00 + (cp & 0x3FF));
        } else {
            w[o++] = (wchar_t)cp;
        }
        i += n;
    }
    w[o] = 0;
    *outLen = o;
    return w;
}

/* titulo crudo (con entidades/tags) -> wide limpio */
static void tituloAWide(const char *raw, wchar_t *dst, int max)
{
    if (!dst || max <= 0) return;
    dst[0] = 0;
    if (!raw || !raw[0]) return;
    char *tmp = (char *)malloc(strlen(raw) + 1);
    if (!tmp) return;
    strcpy(tmp, raw);
    Buf b = {0};
    htmlAText(tmp, &b, NULL, 0, NULL, NULL, 0);
    int wl = 0;
    wchar_t *w = aWide(b.p ? b.p : raw, b.p ? b.len : (int)strlen(raw), &wl);
    if (w) { wcsncpy(dst, w, max - 1); dst[max - 1] = 0; free(w); }
    free(b.p);
    free(tmp);
}

/* ---------------- rutas dentro del zip ---------------- */
static void decodPct(char *s)
{
    int w = 0;
    for (int r = 0; s[r]; r++) {
        if (s[r] == '%' && s[r + 1] && s[r + 2] &&
            isxdigit((unsigned char)s[r + 1]) && isxdigit((unsigned char)s[r + 2])) {
            char h[3] = { s[r + 1], s[r + 2], 0 };
            s[w++] = (char)strtol(h, NULL, 16);
            r += 2;
        } else s[w++] = s[r];
    }
    s[w] = 0;
}

static void normalizar(const char *in, char *out, int max)
{
    char segs[32][128];
    int ns = 0, i = 0;
    out[0] = 0;
    while (in[i]) {
        char part[128];
        int np = 0;
        while (in[i] && in[i] != '/' && np < 127) part[np++] = in[i++];
        part[np] = 0;
        if (in[i] == '/') i++;
        if (!part[0] || strcmp(part, ".") == 0) continue;
        if (strcmp(part, "..") == 0) { if (ns > 0) ns--; continue; }
        if (ns < 32) { strncpy(segs[ns], part, 127); segs[ns][127] = 0; ns++; }
    }
    for (int k = 0; k < ns; k++) {
        if (k) strncat(out, "/", max - (int)strlen(out) - 1);
        strncat(out, segs[k], max - (int)strlen(out) - 1);
    }
}

/* href relativo al OPF -> ruta absoluta dentro del zip (sin #fragmento) */
static void resolverRuta(const char *dir, const char *href, char *out, int max)
{
    char tmp[900];
    if (href[0] == '/') snprintf(tmp, sizeof tmp, "%s", href + 1);
    else snprintf(tmp, sizeof tmp, "%s%s", dir, href);
    char *h = strchr(tmp, '#'); if (h) *h = 0;
    h = strchr(tmp, '?'); if (h) *h = 0;
    decodPct(tmp);
    normalizar(tmp, out, max);
}

/* extrae atributo de un tag (entre < y >). name sin '='. */
static int attrTag(const char *tag, int tagLen, const char *name, char *out, int max)
{
    int nl = (int)strlen(name);
    for (int i = 0; i + nl < tagLen; i++) {
        if (_strnicmp(tag + i, name, nl) != 0) continue;
        if (i > 0 && (isalnum((unsigned char)tag[i - 1]) || tag[i - 1] == '-')) continue;
        int j = i + nl;
        while (j < tagLen && (tag[j] == ' ' || tag[j] == '\t')) j++;
        if (j >= tagLen || tag[j] != '=') continue;
        j++;
        while (j < tagLen && (tag[j] == ' ' || tag[j] == '\t')) j++;
        if (j >= tagLen || (tag[j] != '"' && tag[j] != '\'')) continue;
        char q = tag[j++];
        int k = j;
        while (k < tagLen && tag[k] != q) k++;
        int n = k - j;
        if (n >= max) n = max - 1;
        memcpy(out, tag + j, n);
        out[n] = 0;
        return 1;
    }
    out[0] = 0;
    return 0;
}

/* fin del tag que empieza en '<' */
static const char *tagFin(const char *t)
{
    const char *g = strchr(t, '>');
    return g ? g + 1 : NULL;
}

/* ---------------- ZIP ---------------- */
static int rutasIguales(const char *a, const char *b)
{
    for (; *a && *b; a++, b++) {
        char x = *a, y = *b;
        if (x == '\\') x = '/';
        if (y == '\\') y = '/';
        if (tolower((unsigned char)x) != tolower((unsigned char)y)) return 0;
    }
    return (*a == 0 || *a == '\\') && (*b == 0 || *b == '\\');
}

static char *zipSacar(mz_zip_archive *z, const char *nombre, size_t *tam)
{
    int idx = mz_zip_reader_locate_file(z, nombre, NULL, 0);
    if (idx < 0) {
        mz_uint n = mz_zip_reader_get_num_files(z);
        for (mz_uint i = 0; i < n; i++) {
            char fn[600];
            if (mz_zip_reader_get_filename(z, i, fn, sizeof fn) && rutasIguales(fn, nombre)) {
                idx = (int)i; break;
            }
        }
    }
    if (idx < 0) return NULL;
    return (char *)mz_zip_reader_extract_to_heap(z, (mz_uint)idx, tam, 0);
}

static char *zipPrimero(mz_zip_archive *z, const char *ext, size_t *tam)
{
    mz_uint n = mz_zip_reader_get_num_files(z);
    for (mz_uint i = 0; i < n; i++) {
        char fn[600];
        if (!mz_zip_reader_get_filename(z, i, fn, sizeof fn)) continue;
        if (finConI(fn, ext)) {
            char *d = (char *)mz_zip_reader_extract_to_heap(z, i, tam, 0);
            if (d) return d;
        }
    }
    return NULL;
}

/* ---------------- TOC ---------------- */
typedef struct { char tit[300]; char src[400]; } RawToc;

typedef struct { RawToc *p; int n, cap; } TocRaw;
static void tocPush(TocRaw *t, const char *tit, const char *src)
{
    if (!src || !src[0]) return;
    if (t->n >= t->cap) {
        int nc = t->cap ? t->cap * 2 : 32;
        RawToc *np = (RawToc *)realloc(t->p, nc * sizeof(RawToc));
        if (!np) return;
        t->p = np; t->cap = nc;
    }
    strncpy(t->p[t->n].tit, tit, 299); t->p[t->n].tit[299] = 0;
    strncpy(t->p[t->n].src, src, 399); t->p[t->n].src[399] = 0;
    t->n++;
}

/* NCX: <navLabel><text>X</text></navLabel><content src="y"/> */
static void parseNcx(char *ncx, TocRaw *t)
{
    char *q = ncx;
    for (;;) {
        char *lab = strI(q, "<navLabel");
        if (!lab) break;
        char *finLab = strI(lab, "</navLabel>");
        if (!finLab) break;
        char *txt = strI(lab, "<text>");
        char tit[300]; tit[0] = 0;
        if (txt && txt < finLab) {
            char *finTxt = strstr(txt, "</text>");
            int n = finTxt ? (int)(finTxt - (txt + 6)) : 0;
            if (n > 299) n = 299;
            memcpy(tit, txt + 6, n); tit[n] = 0;
        }
        char *cont = strI(finLab, "<content");
        char *otro = strI(finLab, "<navLabel");
        char src[400]; src[0] = 0;
        if (cont && (!otro || cont < otro)) {
            const char *fin = tagFin(cont);
            if (fin) attrTag(cont, (int)(fin - cont), "src", src, sizeof src);
        }
        if (src[0]) {
            char limpio[300];
            Buf b = {0};
            htmlAText(tit, &b, NULL, 0, NULL, NULL, 0);
            strncpy(limpio, b.p ? b.p : tit, 299); limpio[299] = 0;
            free(b.p);
            tocPush(t, limpio, src);
        }
        q = finLab + 11;
    }
}

/* nav EPUB3: <a href="x">Titulo</a> dentro de <nav ... toc ...> */
static void parseNav(char *nav, TocRaw *t)
{
    char *ini = strI(nav, "toc");
    if (!ini) ini = nav;
    char *fin = strI(ini, "</nav>");
    int largo = fin ? (int)(fin - ini) : (int)strlen(ini);
    char *base = ini;
    int i = 0;
    while (i < largo) {
        char *a = strI(base + i, "<a ");
        if (!a || (fin && a >= fin)) break;
        const char *finTag = tagFin(a);
        if (!finTag) break;
        char href[400]; href[0] = 0;
        attrTag(a, (int)(finTag - a), "href", href, sizeof href);
        char *cierre = strI((char *)finTag, "</a>");
        char tit[300]; tit[0] = 0;
        if (cierre && (!fin || cierre < fin)) {
            int n = (int)(cierre - finTag);
            if (n > 299) n = 299;
            memcpy(tit, finTag, n); tit[n] = 0;
        }
        if (href[0]) {
            char limpio[300];
            Buf b = {0};
            htmlAText(tit, &b, NULL, 0, NULL, NULL, 0);
            strncpy(limpio, b.p ? b.p : tit, 299); limpio[299] = 0;
            free(b.p);
            tocPush(t, limpio, href);
        }
        i = (int)((cierre ? cierre : finTag) - base) + 1;
    }
}

/* FB2: <section ...><title><p>X</p> */
static void parseFb2Toc(char *fb2, TocRaw *t)
{
    char *q = fb2;
    for (;;) {
        char *sec = strI(q, "<section");
        if (!sec) break;
        char c = sec[8];
        if (!(c == ' ' || c == '>' || c == '\t' || c == '\n' || c == '\r')) { q = sec + 8; continue; }
        char *tit = strI(sec, "<title");
        char *sig = strI(sec + 8, "<section");
        char titTxt[300]; titTxt[0] = 0;
        if (tit && (!sig || tit < sig)) {
            char *g = strchr(tit, '>');
            if (g) {
                char *f = strI(g, "</title>");
                int n = f ? (int)(f - g - 1) : 0;
                if (n > 299) n = 299;
                memcpy(titTxt, g + 1, n); titTxt[n] = 0;
            }
        }
        char off[32];
        snprintf(off, sizeof off, "@%ld", (long)(sec - fb2));
        if (titTxt[0]) {
            char limpio[300];
            Buf b = {0};
            htmlAText(titTxt, &b, NULL, 0, NULL, NULL, 0);
            strncpy(limpio, b.p ? b.p : titTxt, 299); limpio[299] = 0;
            free(b.p);
            tocPush(t, limpio, off);
        }
        q = sec + 8;
    }
}

/* ---------------- lectura de archivo ---------------- */
BYTE *leerArchivoW(const wchar_t *ruta, DWORD *tam)
{
    *tam = 0;
    HANDLE h = CreateFileW(ruta, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);
    if (h == INVALID_HANDLE_VALUE) return NULL;
    LARGE_INTEGER sz;
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart <= 0 || sz.QuadPart > 60 * 1024 * 1024) {
        CloseHandle(h); return NULL;
    }
    DWORD rd = 0;
    BYTE *p = (BYTE *)malloc((size_t)sz.QuadPart);
    if (!p || !ReadFile(h, p, (DWORD)sz.QuadPart, &rd, 0)) {
        free(p); CloseHandle(h); return NULL;
    }
    CloseHandle(h);
    *tam = rd;
    return p;
}

int esFormatoLibro(const wchar_t *ruta)
{
    const wchar_t *p = wcsrchr(ruta, L'.');
    if (!p) return 0;
    return _wcsicmp(p, L".epub") == 0 || _wcsicmp(p, L".fb2") == 0 ||
           _wcsicmp(p, L".fbz") == 0 || _wcsicmp(p, L".html") == 0 ||
           _wcsicmp(p, L".htm") == 0 || _wcsicmp(p, L".xhtml") == 0;
}

void tocLiberar(TocEnt *t, int n)
{
    if (!t) return;
    for (int i = 0; i < n; i++) free(t[i].titulo);
    free(t);
}

/* ---------------- UTF-8: unidades UTF-16 hasta un offset byte ----------------
   Debe coincidir exactamente con aWide(): byte invalido = 1 unidad. */
static int utf8Units(const char *s, long upto)
{
    int units = 0; long i = 0;
    while (i < upto && s[i]) {
        unsigned char c = (unsigned char)s[i];
        int n;
        if (c < 0x80)                n = 1;
        else if ((c & 0xE0) == 0xC0) n = 2;
        else if ((c & 0xF0) == 0xE0) n = 3;
        else if ((c & 0xF8) == 0xF0) n = 4;
        else                         { units++; i++; continue; }
        if (i + n > upto) break;
        int ok = 1;
        for (int k = 1; k < n; k++)
            if (((unsigned char)s[i + k] & 0xC0) != 0x80) { ok = 0; break; }
        if (!ok) { units++; i++; continue; }
        units += (n == 4) ? 2 : 1;
        i += n;
    }
    return units;
}

/* ---------------- anclas id/name dentro de un documento ---------------- */
typedef struct { long pos; char id[100]; } AncIn;
typedef struct { char id[100]; long off; } Anc;

static int escAnclas(const char *s, AncIn **out)
{
    int n = 0, cap = 0;
    AncIn *v = NULL;
    const char *p = s;
    while (*p) {
        const char *lt = strchr(p, '<');
        if (!lt) break;
        const char *gt = strchr(lt, '>');
        if (!gt) break;
        int tl = (int)(gt - lt);
        char id[100];
        if (attrTag(lt, tl, "id", id, sizeof id) && id[0]) {
            if (n >= cap) {
                int nc = cap ? cap * 2 : 16;
                AncIn *nv = (AncIn *)realloc(v, nc * sizeof(AncIn));
                if (!nv) break;
                v = nv; cap = nc;
            }
            v[n].pos = (long)(lt - s);
            strncpy(v[n].id, id, 99); v[n].id[99] = 0;
            n++;
        } else if (attrTag(lt, tl, "name", id, sizeof id) && id[0]) {
            if (n >= cap) {
                int nc = cap ? cap * 2 : 16;
                AncIn *nv = (AncIn *)realloc(v, nc * sizeof(AncIn));
                if (!nv) break;
                v = nv; cap = nc;
            }
            v[n].pos = (long)(lt - s);
            strncpy(v[n].id, id, 99); v[n].id[99] = 0;
            n++;
        }
        p = gt + 1;
    }
    /* ordenar por posicion (htmlAText exige marcas ascendentes) */
    for (int i = 1; i < n; i++) {
        AncIn tmp = v[i];
        int j = i - 1;
        while (j >= 0 && v[j].pos > tmp.pos) { v[j + 1] = v[j]; j--; }
        v[j + 1] = tmp;
    }
    *out = v;
    return n;
}

/* ---------------- constructor de TOC a partir de offsets byte ---------------- */
/* byteOff[i] = offset byte en utf8 donde empieza esa entrada.
   Convierte a offset de caracter UTF-16. Pone *outN. */
static TocEnt *tocFinal(RawToc *r, long *byteOff, int n, const char *utf8, int u8len, int *outN)
{
    *outN = 0;
    if (n <= 0) return NULL;
    TocEnt *out = (TocEnt *)calloc(n, sizeof(TocEnt));
    if (!out) return NULL;
    int m = 0;
    long prevByte = 0;
    int prevUnits = 0;
    for (int i = 0; i < n; i++) {
        if (byteOff[i] < 0 || byteOff[i] > u8len) continue;
        if (byteOff[i] < prevByte) continue;          /* fuera de orden: descartar */
        int units = utf8Units(utf8, byteOff[i]);      /* unidades UTF-16 hasta aqui */
        int tlen = 0;
        out[m].titulo = aWide(r[i].tit, (int)strlen(r[i].tit), &tlen);
        if (!out[m].titulo || tlen == 0) {
            free(out[m].titulo);
            out[m].titulo = aWide("(capitulo)", 9, &tlen);
        }
        if (!out[m].titulo) continue;
        out[m].off = units;
        m++;
        prevByte = byteOff[i]; prevUnits = units;
    }
    (void)prevUnits;
    if (m == 0) { free(out); return NULL; }
    *outN = m;
    return out;
}

/* ---------------- EPUB ---------------- */
static int cargarEpub(mz_zip_archive *z, char **outText, int *outLen,
                      TocEnt **outToc, int *outNtoc, wchar_t *titulo, int titMax)
{
    char opfPath[512] = "";
    size_t cl = 0;
    char *cont = zipSacar(z, "META-INF/container.xml", &cl);
    if (cont) {
        attrTag(cont, (int)cl, "full-path", opfPath, sizeof opfPath);
        free(cont);
    }
    if (!opfPath[0]) {
        mz_uint n = mz_zip_reader_get_num_files(z);
        for (mz_uint i = 0; i < n; i++) {
            char fn[512];
            if (mz_zip_reader_get_filename(z, i, fn, sizeof fn) && finConI(fn, ".opf")) {
                strcpy(opfPath, fn); break;
            }
        }
    }
    if (!opfPath[0]) return 0;

    size_t ol = 0;
    char *opf = zipSacar(z, opfPath, &ol);
    if (!opf) return 0;

    char dir[512];
    dir[0] = 0;
    { const char *b = strrchr(opfPath, '/');
      if (b) { int n = (int)(b - opfPath + 1); if (n > 511) n = 511; memcpy(dir, opfPath, n); dir[n] = 0; } }

    /* titulo del libro */
    if (titulo && titMax > 0) {
        titulo[0] = 0;
        char *t = strI(opf, "dc:title");
        if (t) {
            char *g = strchr(t, '>');
            char *f = g ? strI(g, "</") : NULL;
            if (g && f) {
                Buf b = {0};
                int n = (int)(f - g - 1);
                char *tmp = (char *)malloc(n + 1);
                if (tmp) {
                    memcpy(tmp, g + 1, n); tmp[n] = 0;
                    htmlAText(tmp, &b, NULL, 0, NULL, NULL, 0);
                    free(tmp);
                    if (b.p && b.len > 0) {
                        int wl = 0;
                        wchar_t *w = aWide(b.p, b.len, &wl);
                        if (w) { wcsncpy(titulo, w, titMax - 1); titulo[titMax - 1] = 0; free(w); }
                    }
                    free(b.p);
                }
            }
        }
    }

    /* manifest: id -> href */
    typedef struct { char id[80]; char href[400]; char med[80]; } Man;
    enum { MAXM = 700 };
    Man *man = (Man *)calloc(MAXM, sizeof(Man));
    int nm = 0;
    if (!man) { free(opf); return 0; }
    {
        char *p = strI(opf, "<manifest");
        while (p && nm < MAXM) {
            char *it = strI(p, "<item");
            if (!it) break;
            const char *fin = tagFin(it);
            if (!fin) break;
            char c = it[5];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                attrTag(it, (int)(fin - it), "id", man[nm].id, sizeof man[nm].id);
                attrTag(it, (int)(fin - it), "href", man[nm].href, sizeof man[nm].href);
                attrTag(it, (int)(fin - it), "media-type", man[nm].med, sizeof man[nm].med);
                if (man[nm].id[0] && man[nm].href[0]) nm++;
            }
            p = (char *)fin;
            if (strI(p, "</manifest") && strI(p, "</manifest") < strI(p, "<item")) break;
        }
    }

    /* spine: lista de idref */
    enum { MAXS = 1024 };
    char (*spineId)[80] = (char (*)[80])calloc(MAXS, 80);
    int ns = 0;
    if (spineId) {
        char *p = strI(opf, "<spine");
        while (p && ns < MAXS) {
            char *it = strI(p, "<itemref");
            if (!it) break;
            const char *fin = tagFin(it);
            if (!fin) break;
            if (strI(opf, "</spine") && it > strI(opf, "</spine")) break;
            char c = it[8];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                char idref[80];
                if (attrTag(it, (int)(fin - it), "idref", idref, sizeof idref)) {
                    strncpy(spineId[ns], idref, 79); spineId[ns][79] = 0; ns++;
                }
            }
            p = (char *)fin;
        }
    }
    free(opf);

    if (ns == 0 || nm == 0) { free(man); free(spineId); return 0; }

    /* rutas y offsets del spine */
    char (*spineRuta)[400] = (char (*)[400])calloc(MAXS, 400);
    long *spineOff = (long *)calloc(MAXS, sizeof(long));
    if (!spineRuta || !spineOff) { free(man); free(spineId); free(spineRuta); free(spineOff); return 0; }

    int nsOK = 0;
    for (int i = 0; i < ns; i++) {
        int mi = -1;
        for (int j = 0; j < nm; j++)
            if (strcmp(man[j].id, spineId[i]) == 0) { mi = j; break; }
        if (mi < 0) continue;
        resolverRuta(dir, man[mi].href, spineRuta[nsOK], 400);
        nsOK++;
    }
    ns = nsOK;

    /* extraer y concatenar */
    Buf out = {0};
    long *byteOff = (long *)calloc(MAXS, sizeof(long));
    char titCap[300];

    /* mapa de anclas: ruta del doc + id -> offset global en el texto */
    typedef struct { char ruta[400]; char id[100]; long off; } AncMap;
    AncMap *amap = NULL; int nam = 0, capam = 0;

    for (int i = 0; i < ns; i++) {
        size_t tl = 0;
        char *doc = zipSacar(z, spineRuta[i], &tl);
        byteOff[i] = out.len;
        if (!doc) continue;
        char *tmp = (char *)malloc(tl + 1);
        if (tmp) {
            memcpy(tmp, doc, tl); tmp[tl] = 0;
            titCap[0] = 0;
            AncIn *ains = NULL;
            int nains = escAnclas(tmp, &ains);
            long *mkIn = NULL, *mkOut = NULL;
            if (nains > 0) {
                mkIn = (long *)calloc(nains, sizeof(long));
                mkOut = (long *)calloc(nains, sizeof(long));
                for (int k = 0; k < nains; k++) mkIn[k] = ains[k].pos;
            }
            htmlAText(tmp, &out, titCap, sizeof titCap, mkIn, mkOut, nains);
            for (int k = 0; k < nains; k++) {
                if (nam >= capam) {
                    int nc = capam ? capam * 2 : 64;
                    AncMap *na = (AncMap *)realloc(amap, nc * sizeof(AncMap));
                    if (!na) break;
                    amap = na; capam = nc;
                }
                strncpy(amap[nam].ruta, spineRuta[i], 399); amap[nam].ruta[399] = 0;
                strncpy(amap[nam].id, ains[k].id, 99); amap[nam].id[99] = 0;
                amap[nam].off = mkOut[k];
                nam++;
            }
            free(mkIn); free(mkOut); free(ains);
            free(tmp);
        }
        free(doc);
        if (out.len > byteOff[i] && out.p[out.len - 1] != '\n') bAdd(&out, "\n\n", 2);
    }

    /* --- TOC --- */
    TocRaw raw = {0};
    char ncxHref[400] = "", navHref[400] = "";
    for (int j = 0; j < nm; j++) {
        if (strstr(man[j].med, "dtbncx+xml")) strcpy(ncxHref, man[j].href);
        if (strstr(man[j].id, "nav") || strstr(man[j].med, "nav")) { }
    }
    /* EPUB3: item con properties="nav" */
    {
        FILE *f = NULL; (void)f;
        /* reabrimos el OPF solo para properties */
        size_t ol2 = 0;
        char *opf2 = zipSacar(z, opfPath, &ol2);
        if (opf2) {
            char *p = strI(opf2, "<item");
            while (p) {
                const char *fin = tagFin(p);
                if (!fin) break;
                char props[200]; props[0] = 0;
                attrTag(p, (int)(fin - p), "properties", props, sizeof props);
                if (strstr(props, "nav")) {
                    attrTag(p, (int)(fin - p), "href", navHref, sizeof navHref);
                    break;
                }
                p = (char *)fin;
                char *nx = strI(p, "<item");
                if (!nx) break;
                p = nx;
            }
            free(opf2);
        }
    }

    if (ncxHref[0]) {
        char ruta[500];
        resolverRuta(dir, ncxHref, ruta, sizeof ruta);
        size_t nl2 = 0;
        char *ncx = zipSacar(z, ruta, &nl2);
        if (ncx) { parseNcx(ncx, &raw); free(ncx); }
    }
    if (raw.n == 0 && navHref[0]) {
        char ruta[500];
        resolverRuta(dir, navHref, ruta, sizeof ruta);
        size_t nl2 = 0;
        char *nv = zipSacar(z, ruta, &nl2);
        if (nv) { parseNav(nv, &raw); free(nv); }
    }
    /* fallback: titulos de cada documento del spine */
    if (raw.n == 0) {
        for (int i = 0; i < ns && raw.n < MAXS; i++) {
            char *slash = strrchr(spineRuta[i], '/');
            tocPush(&raw, slash ? slash + 1 : spineRuta[i], "");
            strncpy(raw.p[raw.n - 1].src, "", 399);
        }
        if (raw.n > 0) {
            for (int i = 0; i < raw.n && i < ns; i++)
                snprintf(raw.p[i].src, 399, "@%ld", byteOff[i]);
        }
    }

    /* resolver TOC -> offset byte (soporta ruta#ancla) */
    TocEnt *toc = NULL;
    int ntoc = 0;
    if (raw.n > 0) {
        long *bOff = (long *)calloc(raw.n, sizeof(long));
        TocRaw *usable = (TocRaw *)calloc(1, sizeof(TocRaw));
        if (bOff && usable) {
            for (int i = 0; i < raw.n; i++) {
                long off = -1;
                char src[400];
                strncpy(src, raw.p[i].src, 399); src[399] = 0;
                char frag[120] = "";
                char *hash = strchr(src, '#');
                if (hash) { strncpy(frag, hash + 1, 119); frag[119] = 0; *hash = 0; }
                decodPct(frag);

                if (src[0] == '@') {
                    off = atol(src + 1);
                } else {
                    char ruta[500]; ruta[0] = 0;
                    if (src[0]) resolverRuta(dir, src, ruta, sizeof ruta);
                    int k = -1;
                    if (ruta[0]) {
                        for (int j = 0; j < ns; j++)
                            if (rutasIguales(spineRuta[j], ruta)) { k = j; break; }
                        if (k < 0) {
                            const char *bn = strrchr(ruta, '/'); bn = bn ? bn + 1 : ruta;
                            for (int j = 0; j < ns; j++) {
                                const char *b2 = strrchr(spineRuta[j], '/'); b2 = b2 ? b2 + 1 : spineRuta[j];
                                if (_stricmp(b2, bn) == 0) { k = j; break; }
                            }
                        }
                    }
                    if (k >= 0) {
                        off = byteOff[k];
                        /* si hay fragmento, usar el ancla exacta dentro del doc */
                        if (frag[0]) {
                            for (int j = 0; j < nam; j++)
                                if (rutasIguales(amap[j].ruta, spineRuta[k]) && strcmp(amap[j].id, frag) == 0) {
                                    off = amap[j].off; break;
                                }
                        }
                    }
                }
                if (off < 0 || off > out.len) continue;
                if (usable->n >= usable->cap) {
                    int nc = usable->cap ? usable->cap * 2 : 32;
                    RawToc *np = (RawToc *)realloc(usable->p, nc * sizeof(RawToc));
                    if (!np) break;
                    usable->p = np; usable->cap = nc;
                }
                usable->p[usable->n] = raw.p[i];
                bOff[usable->n] = off;
                usable->n++;
            }
            if (usable->n > 0) {
                toc = tocFinal(usable->p, bOff, usable->n, out.p ? out.p : "", out.len, &ntoc);
            }
        }
        free(bOff);
        if (usable) { free(usable->p); free(usable); }
    }

    if (titulo && titMax > 0 && !titulo[0]) {
        int wl = 0;
        wchar_t *w = aWide(out.p ? out.p : "", out.len > 100 ? 100 : out.len, &wl);
        if (w) { wcsncpy(titulo, w, titMax - 1); titulo[titMax - 1] = 0; free(w); }
    }

    *outText = out.p;
    *outLen = out.len;
    *outToc = toc;
    *outNtoc = ntoc;

    free(man); free(spineId); free(spineRuta); free(spineOff); free(byteOff);
    free(amap);
    free(raw.p);
    return 1;
}

/* FB2 -> texto + TOC (por marcas de seccion, en la misma pasada).
   tmp es mutable y conserva su longitud. */
static void fb2ATexto(char *tmp, Buf *out, TocEnt **toc, int *ntoc,
                      wchar_t *titulo, int titMax)
{
    /* titulo del libro: <book-title> (esta en <description>) */
    char tit[300];
    tit[0] = 0;
    char *bt = strI(tmp, "<book-title");
    if (bt) {
        char *g = strchr(bt, '>');
        char *f = g ? strI(g, "</book-title>") : NULL;
        if (g && f) {
            int n = (int)(f - g - 1);
            if (n > 299) n = 299;
            if (n > 0) { memcpy(tit, g + 1, n); tit[n] = 0; }
        }
    }
    /* metadata fuera del texto (conserva longitud) */
    if (strI(tmp, "<description")) quitarBloque(tmp, "description");

    TocRaw raw2 = {0};
    parseFb2Toc(tmp, &raw2);
    int n = raw2.n;
    long *mkIn = n > 0 ? (long *)calloc(n, sizeof(long)) : NULL;
    long *mkOut = n > 0 ? (long *)calloc(n, sizeof(long)) : NULL;
    for (int i = 0; i < n; i++) mkIn[i] = atol(raw2.p[i].src + 1);   /* src = "@offset" */

    htmlAText(tmp, out, NULL, 0, mkIn, mkOut, n);

    tituloAWide(tit, titulo, titMax);
    if (n > 0 && mkOut && out->len > 0) {
        TocEnt *t = (TocEnt *)calloc(n, sizeof(TocEnt));
        int m = 0;
        for (int i = 0; i < n && t; i++) {
            if (mkOut[i] < 0 || mkOut[i] > out->len) continue;
            if (!raw2.p[i].tit[0]) continue;
            int wl = 0;
            wchar_t *w = aWide(raw2.p[i].tit, (int)strlen(raw2.p[i].tit), &wl);
            if (!w || wl == 0) { free(w); continue; }
            t[m].titulo = w;
            t[m].off = utf8Units(out->p, mkOut[i]);
            m++;
        }
        if (m > 0) { *toc = t; *ntoc = m; }
        else free(t);
    }
    free(raw2.p);
    free(mkIn);
    free(mkOut);
}

/* ---------------- punto de entrada ---------------- */
int libroCargar(const wchar_t *ruta, wchar_t **texto, int *len,
                TocEnt **toc, int *ntoc, wchar_t *titulo, int titMax)
{
    *texto = NULL; *len = 0; *toc = NULL; *ntoc = 0;
    if (titulo && titMax > 0) titulo[0] = 0;

    DWORD tam = 0;
    BYTE *raw = leerArchivoW(ruta, &tam);
    if (!raw) return 0;

    int esZip = (tam > 3 && raw[0] == 'P' && raw[1] == 'K');
    int ok = 0;
    char *txt8 = NULL;
    int txt8len = 0;

    if (esZip) {
        mz_zip_archive z;
        memset(&z, 0, sizeof z);
        if (mz_zip_reader_init_mem(&z, raw, tam, 0)) {
            size_t cl = 0;
            char *cont = zipSacar(&z, "META-INF/container.xml", &cl);
            if (cont) { free(cont); ok = cargarEpub(&z, &txt8, &txt8len, toc, ntoc, titulo, titMax); }
            if (!ok) {
                size_t fl = 0;
                char *fb = zipPrimero(&z, ".fb2", &fl);
                if (fb) {
                    char *tmp = (char *)malloc(fl + 1);
                    if (tmp) {
                        memcpy(tmp, fb, fl); tmp[fl] = 0;
                        Buf out = {0};
                        fb2ATexto(tmp, &out, toc, ntoc, titulo, titMax);
                        txt8 = out.p; txt8len = out.len;
                        ok = (txt8 != NULL);
                        free(tmp);
                    }
                    free(fb);
                }
            }
            mz_zip_reader_end(&z);
        }
    } else {
        /* HTML/FB2 directo: el primer '<' decide */
        int i = 0;
        while (i < (int)tam && isspace(raw[i])) i++;
        if (i < (int)tam && raw[i] == '<') {
            char *tmp = (char *)malloc(tam + 1);
            if (tmp) {
                memcpy(tmp, raw, tam);
                tmp[tam] = 0;
                if (strI(tmp, "<FictionBook")) {
                    Buf out = {0};
                    fb2ATexto(tmp, &out, toc, ntoc, titulo, titMax);
                    txt8 = out.p; txt8len = out.len;
                    ok = (txt8 != NULL);
                } else {
                    Buf out = {0};
                    char tit[300];
                    htmlAText(tmp, &out, tit, sizeof tit, NULL, NULL, 0);
                    tituloAWide(tit, titulo, titMax);
                    txt8 = out.p; txt8len = out.len;
                    ok = (txt8 != NULL);
                }
                free(tmp);
            }
        }
    }

    free(raw);
    if (!ok || !txt8) {
        tocLiberar(*toc, *ntoc);
        *toc = NULL; *ntoc = 0;
        return 0;
    }
    *texto = aWide(txt8, txt8len, len);
    free(txt8);
    if (!*texto) {
        tocLiberar(*toc, *ntoc);
        *toc = NULL; *ntoc = 0;
        return 0;
    }
    return 1;
}
