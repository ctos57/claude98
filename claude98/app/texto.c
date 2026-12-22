/*
 * texto.c - Conversión entre UTF-8 (lo que habla Claude) y las páginas de
 * códigos de Windows 98: ANSI (1252, ventanas y nombres de fichero) y OEM
 * (850, lo que escriben los programas de MS-DOS).
 *
 * UTF-8 se codifica y decodifica aquí a mano: así no dependemos de que el
 * MultiByteToWideChar de cada Windows 9x sepa CP_UTF8.
 */

#include <windows.h>
#include <stdlib.h>
#include <string.h>
#include "texto.h"

/* UTF-8 -> UTF-16. Las secuencias inválidas se toman como Latin-1. */
static WCHAR *utf8_a_wide(const char *s, int *nw)
{
    const unsigned char *p = (const unsigned char *)s;
    size_t n = strlen(s);
    WCHAR *w = (WCHAR *)malloc((n + 1) * sizeof(WCHAR));
    int k = 0;

    if (!w) return NULL;
    while (*p) {
        unsigned long c = *p;
        int extra = 0, i;
        if (c < 0x80) { w[k++] = (WCHAR)c; p++; continue; }
        else if ((c & 0xE0) == 0xC0) { extra = 1; c &= 0x1F; }
        else if ((c & 0xF0) == 0xE0) { extra = 2; c &= 0x0F; }
        else if ((c & 0xF8) == 0xF0) { extra = 3; c &= 0x07; }
        else { w[k++] = (WCHAR)*p++; continue; }
        for (i = 1; i <= extra; i++)
            if ((p[i] & 0xC0) != 0x80) break;
        if (i <= extra) { w[k++] = (WCHAR)*p++; continue; }
        for (i = 1; i <= extra; i++) c = (c << 6) | (p[i] & 0x3F);
        p += extra + 1;
        w[k++] = (c > 0xFFFF) ? (WCHAR)0xFFFD : (WCHAR)c; /* fuera del BMP: emoji */
    }
    w[k] = 0;
    if (nw) *nw = k;
    return w;
}

static char *wide_a_utf8(const WCHAR *w, int nw)
{
    char *s = (char *)malloc((size_t)nw * 3 + 1), *q = s;
    int i;
    if (!s) return NULL;
    for (i = 0; i < nw; i++) {
        unsigned c = w[i];
        if (c < 0x80) *q++ = (char)c;
        else if (c < 0x800) { *q++ = (char)(0xC0 | (c >> 6)); *q++ = (char)(0x80 | (c & 0x3F)); }
        else {
            *q++ = (char)(0xE0 | (c >> 12));
            *q++ = (char)(0x80 | ((c >> 6) & 0x3F));
            *q++ = (char)(0x80 | (c & 0x3F));
        }
    }
    *q = 0;
    return s;
}

/* Caracteres que Claude usa mucho y no existen en 1252: algo parecido */
static const char *parecido(WCHAR c)
{
    switch (c) {
    case 0x2500: case 0x2501: case 0x2504: case 0x2508: case 0x254C: return "-";
    case 0x2502: case 0x2503: case 0x2506: case 0x250A: case 0x2551: return "|";
    case 0x2550: return "=";
    case 0x250C: case 0x2510: case 0x2514: case 0x2518: case 0x251C:
    case 0x2524: case 0x252C: case 0x2534: case 0x253C: case 0x2554:
    case 0x2557: case 0x255A: case 0x255D: case 0x256D: case 0x256E:
    case 0x256F: case 0x2570: return "+";
    case 0x2192: case 0x279C: case 0x27F6: return "->";
    case 0x2190: case 0x27F5: return "<-";
    case 0x2194: return "<->";
    case 0x21D2: return "=>";
    case 0x2191: return "^";
    case 0x2193: return "v";
    case 0x2264: return "<=";
    case 0x2265: return ">=";
    case 0x2260: return "!=";
    case 0x2248: return "~";
    case 0x2713: case 0x2714: case 0x2705: return "[v]";
    case 0x2717: case 0x2718: case 0x274C: return "[x]";
    case 0x23FA: case 0x25CF: case 0x25CB: case 0x25E6: case 0x25AA:
    case 0x25B8: case 0x25B6: case 0x2023: return "*";
    case 0x26A0: return "(!)";
    case 0x2022: return "\x95";
    case 0x00A0: case 0x2002: case 0x2003: case 0x2009: case 0x202F: return " ";
    case 0x200B: case 0xFE0F: case 0xFEFF: return "";
    case 0xFFFD: return "";
    }
    return NULL;
}

char *utf8_a_ansi(const char *s)
{
    int nw, i, n;
    WCHAR *w = utf8_a_wide(s, &nw);
    char *r, *q;

    if (!w) return NULL;
    r = (char *)malloc((size_t)nw * 3 + 1);
    if (!r) { free(w); return NULL; }
    q = r;
    for (i = 0; i < nw; i++) {
        const char *alt;
        BOOL def = FALSE;
        char b[8];
        if (w[i] < 0x80) { *q++ = (char)w[i]; continue; }
        alt = parecido(w[i]);
        if (alt) { size_t l = strlen(alt); memcpy(q, alt, l); q += l; continue; }
        n = WideCharToMultiByte(CP_ACP, 0, &w[i], 1, b, sizeof(b), "?", &def);
        if (n <= 0 || def) *q++ = '?';
        else { memcpy(q, b, (size_t)n); q += n; }
    }
    *q = 0;
    free(w);
    return r;
}

int utf8_cabe_en_ansi(const char *s)
{
    int nw, i, ok = 1;
    WCHAR *w = utf8_a_wide(s, &nw);
    if (!w) return 0;
    for (i = 0; i < nw && ok; i++) {
        BOOL def = FALSE;
        char b[8];
        if (w[i] < 0x80) continue;
        if (WideCharToMultiByte(CP_ACP, 0, &w[i], 1, b, sizeof(b), "?", &def) <= 0 || def)
            ok = 0;
    }
    free(w);
    return ok;
}

static char *cp_a_utf8(UINT cp, const char *s)
{
    int n = (int)strlen(s), nw;
    WCHAR *w = (WCHAR *)malloc(((size_t)n + 1) * sizeof(WCHAR));
    char *r;
    if (!w) return NULL;
    nw = n ? MultiByteToWideChar(cp, 0, s, n, w, n + 1) : 0;
    if (nw < 0) nw = 0;
    r = wide_a_utf8(w, nw);
    free(w);
    return r;
}

char *ansi_a_utf8(const char *s) { return cp_a_utf8(CP_ACP, s); }
char *oem_a_utf8(const char *s) { return cp_a_utf8(CP_OEMCP, s); }

int es_utf8(const char *s)
{
    const unsigned char *p = (const unsigned char *)s;
    while (*p) {
        int extra, i;
        if (*p < 0x80) { p++; continue; }
        if ((*p & 0xE0) == 0xC0 && *p >= 0xC2) extra = 1;
        else if ((*p & 0xF0) == 0xE0) extra = 2;
        else if ((*p & 0xF8) == 0xF0 && *p <= 0xF4) extra = 3;
        else return 0;
        for (i = 1; i <= extra; i++)
            if ((p[i] & 0xC0) != 0x80) return 0;
        p += extra + 1;
    }
    return 1;
}

char *texto_a_utf8(const char *s)
{
    return es_utf8(s) ? _strdup(s) : ansi_a_utf8(s);
}

char *saltos_crlf(const char *s)
{
    size_t n = strlen(s), extra = 0, i;
    char *r, *q;
    for (i = 0; i < n; i++)
        if (s[i] == '\n' && (i == 0 || s[i - 1] != '\r')) extra++;
    r = (char *)malloc(n + extra + 1);
    if (!r) return NULL;
    q = r;
    for (i = 0; i < n; i++) {
        if (s[i] == '\n' && (i == 0 || s[i - 1] != '\r')) *q++ = '\r';
        *q++ = s[i];
    }
    *q = 0;
    return r;
}

void quitar_escapes(char *s)
{
    char *r = s, *w = s;
    while (*r) {
        if (*r == 0x1B) {
            r++;
            if (*r == '[') {
                r++;
                while (*r && !((*r >= '@' && *r <= '~'))) r++;
                if (*r) r++;
            } else if (*r == ']') {
                while (*r && *r != 0x07) r++;
                if (*r) r++;
            } else if (*r) r++;
            continue;
        }
        if ((unsigned char)*r < 32 && *r != '\n' && *r != '\r' && *r != '\t') { r++; continue; }
        *w++ = *r++;
    }
    *w = 0;
}
