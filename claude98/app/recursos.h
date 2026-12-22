/*
 * recursos.h - Identificadores de los recursos (.rc) de Claude98 y SETUP
 */

#ifndef RECURSOS_H
#define RECURSOS_H

#define IDI_CLAUDE98 1

/* Cuadro de la conexión (conexion.rc, compartido) */
#define IDD_CONEXION 100
#define IDC_MODO_TUNEL 101
#define IDC_MODO_DIRECTO 102
#define IDC_SERVIDOR 103
#define IDC_PUERTO 104
#define IDC_CA 105
#define IDC_CERT 106
#define IDC_CLAVE 107
#define IDC_EXAMINAR_CA 108
#define IDC_EXAMINAR_CERT 109
#define IDC_EXAMINAR_CLAVE 110
#define IDC_GRUPO_CERTS 111
#define IDC_TEXTO_CA 112
#define IDC_TEXTO_CERT 113
#define IDC_TEXTO_CLAVE 114
#define IDC_AVISO_CLAVE 115
#define IDC_AYUDA_PUERTO 116

/* Permiso (claude98.rc) */
#define IDD_PERMISO 200
#define IDC_PERMISO_TEXTO 201
#define IDC_PERMISO_ENTRADA 202
#define IDC_SI_A_TODO 203
#define IDC_PERMISO_ICONO 204

/* Código del móvil (2FA, claude98.rc) */
#define IDD_2FA 210
#define IDC_2FA_CODIGO 211
#define IDC_2FA_ICONO 212

/* Otra orden de Claude Code (claude98.rc) */
#define IDD_ORDEN 220
#define IDC_ORDEN 221

/* Nombres de las cuentas de Claude (claude98.rc) */
#define IDD_CUENTAS 230
#define IDC_CUENTAS 231

/* Instalador (instalar.rc) */
#define IDD_BIENVENIDA 300
#define IDC_CARPETA 301
#define IDC_EXAMINAR_CARPETA 302
#define IDC_ESCRITORIO 303
#define IDC_ABRIR_AL_TERMINAR 304
#define IDC_TEXTO_BIENVENIDA 305
#define IDC_CONEXION 306
#define IDC_RESUMEN_CONEXION 307

#define RC_CLAUDE98_EXE 400
#define RC_PIMSSL_DLL 401
#define RC_LEEME_TXT 402
#define RC_TUNEL98_INI 403
#define RC_README_TXT 404
#define RC_LISEZMOI_TXT 405
#define RC_LICENCIA_TXT 406

#endif /* RECURSOS_H */
