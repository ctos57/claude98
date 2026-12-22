/* idioma.h - Claude98 en español, inglés o francés.
 * T("texto en español") devuelve el texto en el idioma elegido (o el mismo
 * si no tiene traducción). Las traducciones están en
 * herramientas/traducciones.py -> idioma_tabla.h (generar_idioma.py). */
#ifndef IDIOMA_H
#define IDIOMA_H

#include <windows.h>

enum { IDIOMA_ES, IDIOMA_EN, IDIOMA_FR };

extern int g_idioma;

/* ini: client.ini ([claude98] idioma=es|en|fr), o NULL. Si no dice nada,
 * el idioma de Windows (gallego, catalán y vasco -> español; ni español ni
 * francés -> inglés) */
void idioma_elegir(const char *ini);
/* Lo guarda en client.ini ("" = el de Windows) */
void idioma_guardar(const char *ini, int idioma);
const char *T(const char *es);
/* Traduce el título y los textos de los controles de un cuadro */
void traducir_dialogo(HWND d);

#endif
