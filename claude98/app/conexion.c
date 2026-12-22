/*
 * conexion.c - Configuración de la conexión con el servidor de Claude
 * (ver conexion.h). Sin dependencias de cw9x: lo usa también SETUP.EXE.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include <commdlg.h>
#include "conexion.h"
#include "recursos.h"
#include "idioma.h"

#define PUERTO_TUNEL 443
#define PUERTO_DIRECTO 5000

static void junto(char *dest, const char *dir, const char *fichero)
{
    lstrcpyn(dest, dir, MAX_PATH);
    if (lstrlen(dest) + lstrlen(fichero) < MAX_PATH) {
        lstrcat(dest, fichero);
    }
}

static int existe(const char *ruta)
{
    DWORD a = GetFileAttributes(ruta);
    return a != 0xFFFFFFFF && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

void conexion_leer(const char *dir, Conexion *c)
{
    char cliente[MAX_PATH], tunel[MAX_PATH], v[64];

    memset(c, 0, sizeof(*c));
    junto(cliente, dir, "client.ini");
    junto(tunel, dir, "tunel98.ini");

    GetPrivateProfileString("claude98", "modo", "tunel", v, sizeof(v), cliente);
    c->directo = lstrcmpi(v, "directo") == 0;
    if (c->directo) {
        GetPrivateProfileString("server", "ip", "", c->servidor,
                                sizeof(c->servidor), cliente);
        c->puerto = GetPrivateProfileInt("server", "api_port", PUERTO_DIRECTO,
                                         cliente);
    } else {
        GetPrivateProfileString("servidor", "host", "", c->servidor,
                                sizeof(c->servidor), tunel);
        c->puerto = GetPrivateProfileInt("servidor", "puerto", PUERTO_TUNEL,
                                         tunel);
    }
    conexion_buscar_certs(c, dir);
}

void conexion_buscar_certs(Conexion *c, const char *dir)
{
    char f[MAX_PATH];

    junto(f, dir, "ca.pem");
    if (!c->ca[0] && existe(f)) {
        lstrcpyn(c->ca, f, MAX_PATH);
    }
    junto(f, dir, "cliente.pem");
    if (!c->cert[0] && existe(f)) {
        lstrcpyn(c->cert, f, MAX_PATH);
    }
    junto(f, dir, "cliente.key");
    if (!c->clave[0] && existe(f)) {
        lstrcpyn(c->clave, f, MAX_PATH);
    }
}

int conexion_completa(const Conexion *c)
{
    if (!c->servidor[0] || c->puerto <= 0 || c->puerto > 65535) {
        return 0;
    }
    return c->directo ||
           (existe(c->ca) && existe(c->cert) && existe(c->clave));
}

void conexion_resumen(const Conexion *c, char *buf, int tam)
{
    if (!c->servidor[0]) {
        lstrcpyn(buf, T("Sin configurar"), tam);
    } else if (c->directo) {
        _snprintf(buf, tam, T("Directo con %s:%d (red local, sin cifrar)"),
                  c->servidor, c->puerto);
        buf[tam - 1] = '\0';
    } else {
        _snprintf(buf, tam, T("Túnel cifrado con %s:%d"), c->servidor, c->puerto);
        buf[tam - 1] = '\0';
    }
}

/* ¿Contiene el fichero el texto buscado en sus primeros 8 KB? */
static int contiene(const char *ruta, const char *texto)
{
    char buf[8193];
    FILE *fp = fopen(ruta, "rb");
    size_t n;

    if (!fp) {
        return 0;
    }
    n = fread(buf, 1, sizeof(buf) - 1, fp);
    fclose(fp);
    buf[n] = '\0';
    return strstr(buf, texto) != NULL;
}

/* ---- El cuadro de diálogo ---------------------------------------------- */

static void ajustar_modo(HWND d, int directo, int cambiar_puerto)
{
    static const int certs[] = {IDC_GRUPO_CERTS, IDC_TEXTO_CA,
                                IDC_TEXTO_CERT, IDC_TEXTO_CLAVE, IDC_CA,
                                IDC_CERT, IDC_CLAVE, IDC_EXAMINAR_CA,
                                IDC_EXAMINAR_CERT, IDC_EXAMINAR_CLAVE,
                                IDC_AVISO_CLAVE};
    unsigned i;

    for (i = 0; i < sizeof(certs) / sizeof(certs[0]); i++) {
        EnableWindow(GetDlgItem(d, certs[i]), !directo);
    }
    if (cambiar_puerto) {
        /* Solo si sigue el valor por defecto del otro modo */
        int p = (int)GetDlgItemInt(d, IDC_PUERTO, NULL, FALSE);
        if (p == (directo ? PUERTO_TUNEL : PUERTO_DIRECTO) || p == 0) {
            SetDlgItemInt(d, IDC_PUERTO, directo ? PUERTO_DIRECTO : PUERTO_TUNEL,
                          FALSE);
        }
    }
    SetDlgItemText(d, IDC_AYUDA_PUERTO,
                   directo ? T("IP o nombre del PC con ClaudeWin9x-Server. Usa ese "
                             "puerto y los dos siguientes.")
                           : T("Nombre o IP del servidor en Internet. El puerto "
                             "suele ser el 443."));
}

static void examinar(HWND d, int campo, const char *titulo, const char *filtro)
{
    OPENFILENAME ofn;
    char f[MAX_PATH];

    GetDlgItemText(d, campo, f, sizeof(f));
    memset(&ofn, 0, sizeof(ofn));
    ofn.lStructSize = OPENFILENAME_SIZE_VERSION_400; /* el de Win9x */
    ofn.hwndOwner = d;
    ofn.lpstrFilter = filtro;
    ofn.lpstrFile = f;
    ofn.nMaxFile = sizeof(f);
    ofn.lpstrTitle = titulo;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY |
                OFN_EXPLORER;
    if (GetOpenFileName(&ofn)) {
        SetDlgItemText(d, campo, f);
    }
}

static int mal(HWND d, int campo, const char *msg)
{
    MessageBox(d, msg, T("Conexión"), MB_OK | MB_ICONEXCLAMATION);
    SetFocus(GetDlgItem(d, campo));
    SendDlgItemMessage(d, campo, EM_SETSEL, 0, -1);
    return 0;
}

/* Comprueba el cuadro y lo pasa a c; 0 si algo está mal (ya avisado) */
static int validar(HWND d, Conexion *c)
{
    BOOL ok;
    char *p;
    int puerto;

    c->directo = IsDlgButtonChecked(d, IDC_MODO_DIRECTO) == BST_CHECKED;
    GetDlgItemText(d, IDC_SERVIDOR, c->servidor, sizeof(c->servidor));
    for (p = c->servidor; *p == ' '; p++) {
    }
    memmove(c->servidor, p, strlen(p) + 1);
    for (p = c->servidor + strlen(c->servidor); p > c->servidor && p[-1] == ' ';) {
        *--p = '\0';
    }
    if (!c->servidor[0] || strchr(c->servidor, ' ') || strchr(c->servidor, '/')) {
        return mal(d, IDC_SERVIDOR,
                   T("Escribe el nombre o la IP del servidor, sin http:// ni "
                   "espacios. Por ejemplo: mi-servidor.es o 192.168.1.10"));
    }
    puerto = (int)GetDlgItemInt(d, IDC_PUERTO, &ok, FALSE);
    if (!ok || puerto <= 0 || puerto > (c->directo ? 65533 : 65535)) {
        return mal(d, IDC_PUERTO, T("El puerto no es válido."));
    }
    c->puerto = puerto;

    GetDlgItemText(d, IDC_CA, c->ca, sizeof(c->ca));
    GetDlgItemText(d, IDC_CERT, c->cert, sizeof(c->cert));
    GetDlgItemText(d, IDC_CLAVE, c->clave, sizeof(c->clave));
    if (c->directo) {
        return 1;
    }
    if (!existe(c->ca) || !contiene(c->ca, "-----BEGIN CERTIFICATE-----")) {
        return mal(d, IDC_CA,
                   T("Falta la CA del servidor (ca.pem), o ese fichero no es un "
                   "certificado."));
    }
    if (!existe(c->cert) || !contiene(c->cert, "-----BEGIN CERTIFICATE-----")) {
        return mal(d, IDC_CERT,
                   T("Falta el certificado de este PC (cliente.pem), o ese "
                   "fichero no es un certificado."));
    }
    if (!existe(c->clave) || !contiene(c->clave, "PRIVATE KEY-----")) {
        return mal(d, IDC_CLAVE,
                   T("Falta la clave de este PC (cliente.key), o ese fichero no "
                   "es una clave."));
    }
    return 1;
}

static BOOL CALLBACK dialogo_proc(HWND d, UINT m, WPARAM w, LPARAM l)
{
    static Conexion *c;

    switch (m) {
    case WM_INITDIALOG:
        c = (Conexion *)l;
        traducir_dialogo(d);
        CheckRadioButton(d, IDC_MODO_TUNEL, IDC_MODO_DIRECTO,
                         c->directo ? IDC_MODO_DIRECTO : IDC_MODO_TUNEL);
        SetDlgItemText(d, IDC_SERVIDOR, c->servidor);
        SetDlgItemInt(d, IDC_PUERTO,
                      c->puerto ? c->puerto
                                : (c->directo ? PUERTO_DIRECTO : PUERTO_TUNEL),
                      FALSE);
        SetDlgItemText(d, IDC_CA, c->ca);
        SetDlgItemText(d, IDC_CERT, c->cert);
        SetDlgItemText(d, IDC_CLAVE, c->clave);
        SendDlgItemMessage(d, IDC_SERVIDOR, EM_LIMITTEXT, 255, 0);
        ajustar_modo(d, c->directo, 0);
        if (!c->servidor[0]) {
            SetFocus(GetDlgItem(d, IDC_SERVIDOR));
            return FALSE;
        }
        return TRUE;
    case WM_COMMAND:
        switch (LOWORD(w)) {
        case IDC_MODO_TUNEL:
        case IDC_MODO_DIRECTO:
            ajustar_modo(d, LOWORD(w) == IDC_MODO_DIRECTO, 1);
            return TRUE;
        case IDC_EXAMINAR_CA:
            examinar(d, IDC_CA, T("CA del servidor (ca.pem)"),
                     T("Certificados (*.pem;*.crt)\0*.pem;*.crt\0"
                     "Todos los ficheros (*.*)\0*.*\0"));
            return TRUE;
        case IDC_EXAMINAR_CERT:
            examinar(d, IDC_CERT, T("Certificado de este PC (cliente.pem)"),
                     T("Certificados (*.pem;*.crt)\0*.pem;*.crt\0"
                     "Todos los ficheros (*.*)\0*.*\0"));
            return TRUE;
        case IDC_EXAMINAR_CLAVE:
            examinar(d, IDC_CLAVE, T("Clave de este PC (cliente.key)"),
                     T("Claves (*.key;*.pem)\0*.key;*.pem\0"
                     "Todos los ficheros (*.*)\0*.*\0"));
            return TRUE;
        case IDOK: {
            Conexion nueva = *c;
            if (validar(d, &nueva)) {
                *c = nueva;
                EndDialog(d, IDOK);
            }
            return TRUE;
        }
        case IDCANCEL:
            EndDialog(d, IDCANCEL);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

int conexion_dialogo(HWND padre, HINSTANCE inst, Conexion *c)
{
    return DialogBoxParam(inst, MAKEINTRESOURCE(IDD_CONEXION), padre,
                          (DLGPROC)dialogo_proc, (LPARAM)c) == IDOK;
}

/* ---- Guardar ------------------------------------------------------------ */

/* Copia origen a dir\nombre salvo que ya sea ese fichero */
static int copiar_cert(const char *origen, const char *dir, const char *nombre,
                       char *error, int tam)
{
    char destino[MAX_PATH], a[MAX_PATH], b[MAX_PATH];
    char *parte;

    junto(destino, dir, nombre);
    if (!GetFullPathName(origen, sizeof(a), a, &parte)) {
        lstrcpyn(a, origen, sizeof(a));
    }
    if (!GetFullPathName(destino, sizeof(b), b, &parte)) {
        lstrcpyn(b, destino, sizeof(b));
    }
    if (lstrcmpi(a, b) == 0) {
        return 0;
    }
    SetFileAttributes(destino, FILE_ATTRIBUTE_NORMAL);
    if (!CopyFile(origen, destino, FALSE)) {
        _snprintf(error, tam, T("No se pudo copiar %s a %s"), origen, destino);
        error[tam - 1] = '\0';
        return -1;
    }
    return 0;
}

static const char *PLANTILLA_TUNEL =
    "; tunel98.ini - configuracion del tunel TLS hacia el servidor de Claude\r\n"
    "[servidor]\r\n"
    "host=\r\n"
    "puerto=443\r\n"
    "\r\n"
    "[tls]\r\n"
    "; CA del servidor (comprueba que el servidor es quien dice ser)\r\n"
    "ca=ca.pem\r\n"
    "; Identificacion de este PC. cliente.key es la llave: no la copies a otros sitios.\r\n"
    "certificado=cliente.pem\r\n"
    "clave=cliente.key\r\n"
    "; Con version_maxima=1.2 cada sondeo reutiliza la sesion sin calcular\r\n"
    "; claves nuevas: usalo si en el Pentium va lento. 1.3 es lo mas moderno.\r\n"
    "version_minima=1.2\r\n"
    "version_maxima=1.3\r\n"
    "\r\n"
    "[tuneles]\r\n"
    "; puerto local,nombre SNI que el servidor reparte a cada servicio del puente\r\n"
    "tunel1=5000,api.claude98\r\n"
    "tunel2=5001,dl.claude98\r\n"
    "tunel3=5002,up.claude98\r\n"
    "\r\n"
    "[registro]\r\n"
    "fichero=tunel98.log\r\n"
    "; 1 = apuntar cada conexion (para diagnosticar)\r\n"
    "detalle=0\r\n";

static const char *PLANTILLA_CLIENTE =
    "; client.ini - configuracion de Claude98 (y de ClaudeWin9x-Client)\r\n"
    "[claude98]\r\n"
    "; tunel = por Internet con tunel98 (cifrado); directo = red local\r\n"
    "modo=tunel\r\n"
    "\r\n"
    "[server]\r\n"
    "ip=127.0.0.1\r\n"
    "api_port=5000\r\n"
    "download_port=5001\r\n"
    "upload_port=5002\r\n"
    "; Pedir permiso antes de que Claude escriba o ejecute algo en este PC\r\n"
    "skip_permissions=false\r\n";

static int crear_si_falta(const char *ruta, const char *texto, char *error,
                          int tam)
{
    FILE *fp;

    if (existe(ruta)) {
        return 0;
    }
    fp = fopen(ruta, "wb");
    if (!fp) {
        _snprintf(error, tam, T("No se pudo crear %s"), ruta);
        error[tam - 1] = '\0';
        return -1;
    }
    fputs(texto, fp);
    fclose(fp);
    return 0;
}

static void escribir_int(const char *sec, const char *clave, int v,
                         const char *f)
{
    char n[16];
    wsprintf(n, "%d", v);
    WritePrivateProfileString(sec, clave, n, f);
}

int conexion_guardar(const char *dir, const Conexion *c, char *error,
                     int tam_error)
{
    char cliente[MAX_PATH], tunel[MAX_PATH], v[64];

    error[0] = '\0';
    junto(cliente, dir, "client.ini");
    junto(tunel, dir, "tunel98.ini");

    if (!c->directo) {
        if (copiar_cert(c->ca, dir, "ca.pem", error, tam_error) < 0 ||
            copiar_cert(c->cert, dir, "cliente.pem", error, tam_error) < 0 ||
            copiar_cert(c->clave, dir, "cliente.key", error, tam_error) < 0) {
            return -1;
        }
    }
    if (crear_si_falta(tunel, PLANTILLA_TUNEL, error, tam_error) < 0 ||
        crear_si_falta(cliente, PLANTILLA_CLIENTE, error, tam_error) < 0) {
        return -1;
    }

    /* tunel98.ini: aunque se use el modo directo, se deja con el servidor
     * para poder volver al túnel */
    if (!c->directo) {
        WritePrivateProfileString("servidor", "host", c->servidor, tunel);
        escribir_int("servidor", "puerto", c->puerto, tunel);
        WritePrivateProfileString("tls", "ca", "ca.pem", tunel);
        WritePrivateProfileString("tls", "certificado", "cliente.pem", tunel);
        WritePrivateProfileString("tls", "clave", "cliente.key", tunel);
    }
    GetPrivateProfileString("tuneles", "tunel1", "", v, sizeof(v), tunel);
    if (!v[0]) {
        WritePrivateProfileString("tuneles", "tunel1", "5000,api.claude98", tunel);
        WritePrivateProfileString("tuneles", "tunel2", "5001,dl.claude98", tunel);
        WritePrivateProfileString("tuneles", "tunel3", "5002,up.claude98", tunel);
    }

    WritePrivateProfileString("claude98", "modo", c->directo ? "directo" : "tunel",
                              cliente);
    WritePrivateProfileString("server", "ip",
                              c->directo ? c->servidor : "127.0.0.1", cliente);
    escribir_int("server", "api_port", c->directo ? c->puerto : 5000, cliente);
    escribir_int("server", "download_port", c->directo ? c->puerto + 1 : 5001,
                 cliente);
    escribir_int("server", "upload_port", c->directo ? c->puerto + 2 : 5002,
                 cliente);

    /* Win9x guarda los .ini en caché: que se escriban ya en el disco */
    WritePrivateProfileString(NULL, NULL, NULL, tunel);
    WritePrivateProfileString(NULL, NULL, NULL, cliente);
    return 0;
}
