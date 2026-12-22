/* formato.c - el chat con formato (RichEdit), al estilo de Claude Desktop.
 *
 * Lo que escribe Claude viene en Markdown. Se pinta por líneas:
 *   # Título              negrita y más grande
 *   - punto / * punto     viñeta
 *   ```  ...  ```         código: letra de ancho fijo, en otro color
 *   | tabla |             ancho fijo (para que cuadren las columnas)
 *   **negrita** *cursiva* `código`  dentro de una línea
 *   [Avisos de Claude98]  gris y más pequeño
 * Lo que escribe el usuario va en azul y negrita (formato_usuario).
 *
 * Windows 98 trae RichEdit 2.0 (riched20.dll); si no está, RichEdit 1.0
 * (riched32.dll); si tampoco, un EDIT normal con letra de ancho fijo. */
#include "formato.h"

#include <richedit.h>
#include <string.h>
#include <stdlib.h>

#define TAM_NORMAL 200 /* en twips: 10 puntos */
#define TAM_PEQUENO 160
#define TAM_TITULO 260

#define COLOR_TEXTO RGB(0, 0, 0)
#define COLOR_SISTEMA RGB(128, 128, 128)
#define COLOR_USUARIO RGB(0, 0, 160)
#define COLOR_CODIGO RGB(128, 0, 64)
#define COLOR_TITULO RGB(170, 70, 30)

static int g_version;           /* 0 = EDIT, 1 = RichEdit 1.0, 2 = 2.0 */
static int g_en_codigo;         /* dentro de ``` ... ``` */
static char *g_pendiente;       /* trozo de línea sin terminar */
static const char *LETRA = "Arial"; /* está en todo Windows 98; Tahoma no siempre */
static const char *LETRA_FIJA = "Courier New";

HWND formato_crear(HWND padre, HINSTANCE inst, int id, int con_formato)
{
    DWORD estilo = WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE |
                   ES_AUTOVSCROLL | ES_READONLY;
    HWND h = NULL;

    g_version = 0;
    if (con_formato) {
        if (LoadLibrary("RICHED20.DLL")) {
            h = CreateWindowEx(WS_EX_CLIENTEDGE, "RichEdit20A", "",
                               estilo | ES_NOHIDESEL, 0, 0, 0, 0, padre,
                               (HMENU)(INT_PTR)id, inst, NULL);
            g_version = h ? 2 : 0;
        }
        if (!h && LoadLibrary("RICHED32.DLL")) {
            h = CreateWindowEx(WS_EX_CLIENTEDGE, "RICHEDIT", "",
                               estilo | ES_NOHIDESEL, 0, 0, 0, 0, padre,
                               (HMENU)(INT_PTR)id, inst, NULL);
            g_version = h ? 1 : 0;
        }
    }
    if (h) {
        SendMessage(h, EM_EXLIMITTEXT, 0, 4 * 1024 * 1024);
        SendMessage(h, EM_SETBKGNDCOLOR, 0, GetSysColor(COLOR_WINDOW));
        return h;
    }
    return CreateWindowEx(WS_EX_CLIENTEDGE, "EDIT", "", estilo, 0, 0, 0, 0,
                          padre, (HMENU)(INT_PTR)id, inst, NULL);
}

int formato_activo(void)
{
    return g_version != 0;
}

/* Añade s al final con ese aspecto */
static void poner(HWND h, const char *s, int n, const char *letra, int tam,
                  COLORREF color, int negrita, int cursiva)
{
    CHARFORMAT2A cf;
    char *t;
    int fin;

    if (n <= 0) {
        return;
    }
    t = (char *)malloc((size_t)n + 1);
    if (!t) {
        return;
    }
    memcpy(t, s, (size_t)n);
    t[n] = '\0';

    fin = GetWindowTextLength(h) + 64; /* más allá del final: va al final */
    SendMessage(h, EM_SETSEL, fin, fin);
    fin = (int)SendMessage(h, EM_GETSEL, 0, 0) >> 16;
    SendMessage(h, EM_SETSEL, fin, fin);

    memset(&cf, 0, sizeof(cf));
    cf.cbSize = g_version >= 2 ? sizeof(CHARFORMAT2A) : sizeof(CHARFORMATA);
    cf.dwMask = CFM_BOLD | CFM_ITALIC | CFM_COLOR | CFM_FACE | CFM_SIZE |
                CFM_UNDERLINE | CFM_STRIKEOUT | CFM_CHARSET;
    cf.dwEffects = (negrita ? CFE_BOLD : 0) | (cursiva ? CFE_ITALIC : 0);
    cf.yHeight = tam;
    cf.crTextColor = color;
    cf.bCharSet = ANSI_CHARSET;
    lstrcpyn(cf.szFaceName, letra, LF_FACESIZE);
    SendMessage(h, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&cf);
    SendMessage(h, EM_REPLACESEL, FALSE, (LPARAM)t);
    free(t);
}

/* Una línea de Claude, sin el salto: **negrita**, *cursiva*, `código` */
static void linea_en_linea(HWND h, const char *s, int n, int tam,
                           COLORREF color, int negrita_base)
{
    int i = 0, desde = 0, negrita = 0, cursiva = 0;

    while (i < n) {
        char c = s[i];
        if (c == '`') {
            int j = i + 1;
            while (j < n && s[j] != '`') {
                j++;
            }
            if (j < n) {
                poner(h, s + desde, i - desde, LETRA, tam, color,
                      negrita || negrita_base, cursiva);
                poner(h, s + i + 1, j - i - 1, LETRA_FIJA, tam, COLOR_CODIGO,
                      0, 0);
                i = desde = j + 1;
                continue;
            }
        } else if (c == '*' && i + 1 < n && s[i + 1] == '*') {
            poner(h, s + desde, i - desde, LETRA, tam, color,
                  negrita || negrita_base, cursiva);
            negrita = !negrita;
            i = desde = i + 2;
            continue;
        } else if ((c == '*' || c == '_') &&
                   /* cursiva: *así* o _así_, no a*b ni nombre_de_fichero */
                   ((!cursiva && i + 1 < n && s[i + 1] != ' ' &&
                     (i == 0 || s[i - 1] == ' ' || s[i - 1] == '(')) ||
                    (cursiva && i > 0 && s[i - 1] != ' ' &&
                     (i + 1 == n || strchr(" .,;:!?)", s[i + 1]))))) {
            poner(h, s + desde, i - desde, LETRA, tam, color,
                  negrita || negrita_base, cursiva);
            cursiva = !cursiva;
            i = desde = i + 1;
            continue;
        }
        i++;
    }
    poner(h, s + desde, n - desde, LETRA, tam, color, negrita || negrita_base,
          cursiva);
}

static int empieza(const char *s, int n, const char *p)
{
    int k = (int)strlen(p);
    return n >= k && !memcmp(s, p, (size_t)k);
}

/* Una línea entera (sin CRLF). final: añadir el salto */
static void linea(HWND h, const char *s, int n, int usuario, int final)
{
    int sangria = 0;

    if (usuario) {
        poner(h, s, n, LETRA, TAM_NORMAL, COLOR_USUARIO, 1, 0);
    } else if (empieza(s, n, "```")) {
        g_en_codigo = !g_en_codigo;
        final = 0; /* la línea de ``` no se ve */
    } else if (g_en_codigo) {
        poner(h, s, n, LETRA_FIJA, TAM_NORMAL - 20, COLOR_CODIGO, 0, 0);
    } else if (n > 1 && s[0] == '[' && s[n - 1] == ']') {
        poner(h, s, n, LETRA, TAM_PEQUENO, COLOR_SISTEMA, 0, 0);
    } else if (n > 0 && s[0] == '|') {
        /* Tabla: la raya de separación |---|---| se queda en gris */
        int raya = strspn(s, "|-: ") == (size_t)n;
        poner(h, s, n, LETRA_FIJA, TAM_NORMAL - 20,
              raya ? COLOR_SISTEMA : COLOR_TEXTO, 0, 0);
    } else if (n > 2 && s[0] == ' ' && s[1] == ' ' && s[2] == '/') {
        poner(h, s, n, LETRA_FIJA, TAM_NORMAL - 20, COLOR_TEXTO, 0, 0);
    } else if (n > 0 && s[0] == '#') {
        int k = 0;
        while (k < n && s[k] == '#') {
            k++;
        }
        while (k < n && s[k] == ' ') {
            k++;
        }
        linea_en_linea(h, s + k, n - k, s[1] == '#' ? TAM_NORMAL + 20 :
                       TAM_TITULO, COLOR_TITULO, 1);
    } else if ((empieza(s, n, "---") || empieza(s, n, "***")) &&
               strspn(s, "-* ") == (size_t)n) {
        poner(h, "\x97\x97\x97\x97\x97\x97\x97\x97", 8, LETRA, TAM_NORMAL,
              COLOR_SISTEMA, 0, 0);
    } else {
        /* Viñetas (también sangradas) */
        while (sangria < n && s[sangria] == ' ') {
            sangria++;
        }
        if (sangria + 1 < n && strchr("-*+", s[sangria]) &&
            s[sangria + 1] == ' ') {
            poner(h, "      ", sangria / 2 * 3 + 2, LETRA, TAM_NORMAL,
                  COLOR_TEXTO, 0, 0);
            poner(h, "\x95  ", 3, LETRA, TAM_NORMAL, COLOR_TITULO, 1, 0);
            linea_en_linea(h, s + sangria + 2, n - sangria - 2, TAM_NORMAL,
                           COLOR_TEXTO, 0);
        } else if (n > 2 && s[0] == '>' && s[1] == ' ') {
            linea_en_linea(h, s + 2, n - 2, TAM_NORMAL, COLOR_SISTEMA, 0);
        } else {
            linea_en_linea(h, s, n, TAM_NORMAL, COLOR_TEXTO, 0);
        }
    }
    if (final) {
        poner(h, "\r\n", 2, LETRA, TAM_NORMAL, COLOR_TEXTO, 0, 0);
    }
}

void formato_anadir(HWND h, const char *s, int usuario)
{
    char *todo;
    const char *p, *fin;
    size_t np = g_pendiente ? strlen(g_pendiente) : 0;

    todo = (char *)malloc(np + strlen(s) + 1);
    if (!todo) {
        return;
    }
    memcpy(todo, g_pendiente ? g_pendiente : "", np);
    strcpy(todo + np, s);
    free(g_pendiente);
    g_pendiente = NULL;

    p = todo;
    while ((fin = strchr(p, '\n')) != NULL) {
        int n = (int)(fin - p);
        if (n > 0 && p[n - 1] == '\r') {
            n--;
        }
        linea(h, p, n, usuario, 1);
        p = fin + 1;
    }
    if (*p) {
        g_pendiente = _strdup(p); /* esperar al resto de la línea */
    }
    free(todo);
    SendMessage(h, EM_SCROLLCARET, 0, 0);
}

int formato_hay_pendiente(void)
{
    return g_pendiente != NULL;
}

void formato_vaciar(HWND h)
{
    if (g_pendiente) {
        char *p = g_pendiente;
        g_pendiente = NULL;
        linea(h, p, (int)strlen(p), 0, 0);
        free(p);
        SendMessage(h, EM_SCROLLCARET, 0, 0);
    }
}

void formato_borrar(HWND h)
{
    free(g_pendiente);
    g_pendiente = NULL;
    g_en_codigo = 0;
    SetWindowText(h, "");
}
