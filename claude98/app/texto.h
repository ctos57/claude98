/*
 * texto.h - Conversión entre UTF-8 y las páginas de códigos de Windows 98
 * (ANSI 1252 y OEM 850). Todas las funciones que devuelven char * reservan
 * memoria con malloc: hay que liberarla con free. Devuelven NULL si no hay
 * memoria.
 */

#ifndef TEXTO_H
#define TEXTO_H

/* UTF-8 -> ANSI; lo que no cabe se cambia por algo parecido o por '?' */
char *utf8_a_ansi(const char *s);

/* 1 si todos los caracteres de s (UTF-8) existen en la página ANSI */
int utf8_cabe_en_ansi(const char *s);

char *ansi_a_utf8(const char *s);
char *oem_a_utf8(const char *s);

/* 1 si s es UTF-8 válido (el ASCII puro también lo es) */
int es_utf8(const char *s);

/* Copia s si ya es UTF-8; si no, la toma como ANSI y la convierte */
char *texto_a_utf8(const char *s);

/* Cambia cada LF suelto por CRLF */
char *saltos_crlf(const char *s);

/* Quita en el sitio las secuencias de escape ANSI y los caracteres de
 * control (menos tabulador y saltos de línea) */
void quitar_escapes(char *s);

#endif /* TEXTO_H */
