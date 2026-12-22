/* idioma.c - ver idioma.h */
#include "idioma.h"

#include <string.h>

#include "idioma_tabla.h" /* static const char *const g_tabla[][3] */

int g_idioma = IDIOMA_ES;

static const char *const g_codigos[] = {"es", "en", "fr"};

void idioma_elegir(const char *ini)
{
    char c[8] = "";
    int i;

    if (ini) {
        GetPrivateProfileString("claude98", "idioma", "", c, sizeof(c), ini);
        for (i = 0; i < 3; i++) {
            if (!lstrcmpi(c, g_codigos[i])) {
                g_idioma = i;
                return;
            }
        }
    }
    switch (PRIMARYLANGID(GetUserDefaultLangID())) {
    case LANG_SPANISH:
    case 0x56: /* gallego */
    case LANG_CATALAN:
    case LANG_BASQUE:
        g_idioma = IDIOMA_ES;
        break;
    case LANG_FRENCH:
        g_idioma = IDIOMA_FR;
        break;
    default:
        g_idioma = IDIOMA_EN;
    }
}

void idioma_guardar(const char *ini, int idioma)
{
    WritePrivateProfileString("claude98", "idioma",
                              idioma >= 0 && idioma < 3 ? g_codigos[idioma]
                                                        : NULL,
                              ini);
    WritePrivateProfileString(NULL, NULL, NULL, ini); /* vaciar la caché */
}

const char *T(const char *es)
{
    size_t i;

    if (g_idioma == IDIOMA_ES || !es) {
        return es;
    }
    for (i = 0; i < sizeof(g_tabla) / sizeof(g_tabla[0]); i++) {
        if (!strcmp(g_tabla[i][0], es)) {
            return g_tabla[i][g_idioma];
        }
    }
    return es;
}

static BOOL CALLBACK traducir_control(HWND h, LPARAM l)
{
    char t[512];
    (void)l;
    if (GetWindowText(h, t, sizeof(t)) > 0) {
        const char *n = T(t);
        if (n != t) {
            SetWindowText(h, n);
        }
    }
    return TRUE;
}

void traducir_dialogo(HWND d)
{
    if (g_idioma == IDIOMA_ES) {
        return;
    }
    traducir_control(d, 0);
    EnumChildWindows(d, traducir_control, 0);
}
