/* formato.h - chat con formato (RichEdit) */
#ifndef FORMATO_H
#define FORMATO_H

#include <windows.h>

/* Crea el control del chat: RichEdit si con_formato y lo hay, si no EDIT */
HWND formato_crear(HWND padre, HINSTANCE inst, int id, int con_formato);
/* 1 si el chat es RichEdit (hay que usar formato_anadir) */
int formato_activo(void);
/* Añade texto ANSI (CRLF). usuario: lo que ha escrito el usuario */
void formato_anadir(HWND h, const char *s, int usuario);
/* Queda un trozo de línea sin terminar (se pinta con formato_vaciar) */
int formato_hay_pendiente(void);
void formato_vaciar(HWND h);
void formato_borrar(HWND h);

#endif
