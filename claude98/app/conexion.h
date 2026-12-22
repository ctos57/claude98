/*
 * conexion.h - Configuración de la conexión con el servidor (túnel o
 * directa) y su cuadro de diálogo. Lo usan Claude98.exe y SETUP.EXE.
 *
 * Ficheros, en la carpeta de Claude98:
 *   client.ini   [claude98] modo=tunel|directo; [server] ip y puertos
 *   tunel98.ini  [servidor] host/puerto, certificados y túneles (SNI)
 *   ca.pem, cliente.pem, cliente.key  (solo con túnel)
 */

#ifndef CONEXION_H
#define CONEXION_H

#include <windows.h>

typedef struct {
    int directo;            /* 0 = túnel TLS; 1 = directo en la red local */
    char servidor[256];     /* nombre o IP */
    int puerto;             /* túnel: el del servidor (443); directo: el
                               primero de los tres (5000, 5001, 5002) */
    char ca[MAX_PATH];      /* de dónde copiar los certificados ("" = no hay) */
    char cert[MAX_PATH];
    char clave[MAX_PATH];
} Conexion;

/* Lee la configuración de dir (con \ al final). Si no hay, deja los valores
 * por defecto (túnel, puerto 443, sin servidor). */
void conexion_leer(const char *dir, Conexion *c);

/* Rellena los certificados que falten con los que haya en dir */
void conexion_buscar_certs(Conexion *c, const char *dir);

/* 1 si está todo lo necesario para conectar */
int conexion_completa(const Conexion *c);

/* El cuadro de diálogo; 1 si se aceptó (y c tiene los valores nuevos) */
int conexion_dialogo(HWND padre, HINSTANCE inst, Conexion *c);

/* Copia los certificados a dir y escribe client.ini y tunel98.ini.
 * 0 si va bien; si no, -1 y el motivo en error. */
int conexion_guardar(const char *dir, const Conexion *c, char *error,
                     int tam_error);

/* "Túnel cifrado con servidor:443" o "Directo con 192.168.1.2:5000" */
void conexion_resumen(const Conexion *c, char *buf, int tam);

#endif /* CONEXION_H */
