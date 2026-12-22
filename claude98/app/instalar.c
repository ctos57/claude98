/*
 * instalar.c - SETUP.EXE de Claude98 para Windows 95/98 (y posteriores).
 *
 * Lleva dentro Claude98.exe, pimssl.dll y LEEME.TXT (recursos RCDATA). Pide
 * la carpeta, la conexión con el servidor y los certificados (si están junto
 * a SETUP.EXE o en una instalación anterior, los coge solos), crea los
 * accesos directos en Inicio y, si se quiere, en el escritorio, y se apunta
 * en Agregar o quitar programas. Copiado como DESINST.EXE, con /desinstalar,
 * lo quita todo.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include <shlobj.h>
#include <objbase.h>
#include "conexion.h"
#include "recursos.h"
#include "idioma.h"

#define VERSION "1.2.2"
#define CLAVE_DESINSTALAR \
    "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Claude98"
#define TITULO T("Instalar Claude98")

static HINSTANCE g_inst;
static char g_origen[MAX_PATH];   /* carpeta de SETUP.EXE, con \ */
static char g_carpeta[MAX_PATH];  /* donde se instala, sin \ final */
static Conexion g_conexion;
static int g_conexion_tocada;     /* la ha cambiado el usuario */
static int g_escritorio = 1;
static int g_abrir = 1;

/* ---- Utilidades -------------------------------------------------------- */

static void con_barra(char *dir)
{
    int n = lstrlen(dir);
    if (n && dir[n - 1] != '\\' && n < MAX_PATH - 1) {
        lstrcat(dir, "\\");
    }
}

static void sin_barra(char *dir)
{
    int n = lstrlen(dir);
    while (n > 3 && dir[n - 1] == '\\') {
        dir[--n] = '\0';
    }
}

static void junto(char *dest, const char *dir, const char *fichero)
{
    lstrcpyn(dest, dir, MAX_PATH);
    con_barra(dest);
    if (lstrlen(dest) + lstrlen(fichero) < MAX_PATH) {
        lstrcat(dest, fichero);
    }
}

static int existe(const char *ruta)
{
    return GetFileAttributes(ruta) != 0xFFFFFFFF;
}

/* Crea la carpeta y las de encima */
static int crear_carpeta(const char *dir)
{
    char t[MAX_PATH];
    char *p;

    lstrcpyn(t, dir, sizeof(t));
    for (p = t + 3; *p; p++) {
        if (*p == '\\') {
            *p = '\0';
            CreateDirectory(t, NULL);
            *p = '\\';
        }
    }
    CreateDirectory(t, NULL);
    return existe(t);
}

static int carpeta_especial(int csidl, char *dest)
{
    LPITEMIDLIST pidl;
    int ok = 0;

    dest[0] = '\0';
    if (SHGetSpecialFolderLocation(NULL, csidl, &pidl) == S_OK) {
        ok = SHGetPathFromIDList(pidl, dest);
        CoTaskMemFree(pidl);
    }
    return ok && dest[0];
}

static int crear_acceso(const char *lnk, const char *destino, const char *args,
                        const char *dir, const char *icono,
                        const char *descripcion)
{
    IShellLinkA *sl;
    IPersistFile *pf;
    WCHAR w[MAX_PATH];
    HRESULT hr;

    hr = CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER,
                          &IID_IShellLinkA, (void **)&sl);
    if (FAILED(hr)) {
        return 0;
    }
    sl->lpVtbl->SetPath(sl, destino);
    sl->lpVtbl->SetWorkingDirectory(sl, dir);
    if (args) {
        sl->lpVtbl->SetArguments(sl, args);
    }
    if (icono) {
        sl->lpVtbl->SetIconLocation(sl, icono, 0);
    }
    sl->lpVtbl->SetDescription(sl, descripcion);
    hr = sl->lpVtbl->QueryInterface(sl, &IID_IPersistFile, (void **)&pf);
    if (SUCCEEDED(hr)) {
        MultiByteToWideChar(CP_ACP, 0, lnk, -1, w, MAX_PATH);
        hr = pf->lpVtbl->Save(pf, w, TRUE);
        pf->lpVtbl->Release(pf);
    }
    sl->lpVtbl->Release(sl);
    return SUCCEEDED(hr);
}

/* Saca un recurso RCDATA a un fichero */
static int extraer(int id, const char *destino)
{
    HRSRC r = FindResource(g_inst, MAKEINTRESOURCE(id), RT_RCDATA);
    HGLOBAL g;
    const void *datos;
    DWORD tam, escrito = 0;
    HANDLE f;

    if (!r || !(g = LoadResource(g_inst, r)) || !(datos = LockResource(g))) {
        return 0;
    }
    tam = SizeofResource(g_inst, r);
    SetFileAttributes(destino, FILE_ATTRIBUTE_NORMAL);
    f = CreateFile(destino, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                   FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) {
        return 0;
    }
    WriteFile(f, datos, tam, &escrito, NULL);
    CloseHandle(f);
    return escrito == tam;
}

/* Si Claude98 está abierto, pide cerrarlo; 0 si sigue abierto */
static int cerrar_claude98(HWND padre)
{
    HWND v = FindWindow("Claude98", NULL);
    int i;

    if (!v) {
        return 1;
    }
    if (MessageBox(padre,
                   T("Claude98 está abierto. Hay que cerrarlo para seguir.\n\n"
                   "¿Lo cierro ahora? (Si estaba conectado, cierra la sesión.)"),
                   TITULO, MB_OKCANCEL | MB_ICONQUESTION) != IDOK) {
        return 0;
    }
    PostMessage(v, WM_CLOSE, 0, 0);
    for (i = 0; i < 40 && IsWindow(v); i++) {
        Sleep(500);
    }
    Sleep(1000); /* que termine el proceso y suelte los ficheros */
    return !IsWindow(v);
}

static void leer_registro(const char *valor, char *dest, DWORD tam)
{
    HKEY k;
    DWORD tipo;

    dest[0] = '\0';
    if (RegOpenKeyEx(HKEY_LOCAL_MACHINE, CLAVE_DESINSTALAR, 0, KEY_READ, &k) ==
        ERROR_SUCCESS) {
        if (RegQueryValueEx(k, valor, NULL, &tipo, (BYTE *)dest, &tam) !=
                ERROR_SUCCESS ||
            tipo != REG_SZ) {
            dest[0] = '\0';
        }
        RegCloseKey(k);
    }
}

static void poner_registro(HKEY k, const char *valor, const char *dato)
{
    RegSetValueEx(k, valor, 0, REG_SZ, (const BYTE *)dato, lstrlen(dato) + 1);
}

/* "C:\Archivos de programa\Claude98" o como se llame en este Windows */
static void carpeta_programas(char *dest)
{
    char p[MAX_PATH];
    DWORD tam = sizeof(p), tipo;
    HKEY k;

    p[0] = '\0';
    if (RegOpenKeyEx(HKEY_LOCAL_MACHINE,
                     "Software\\Microsoft\\Windows\\CurrentVersion", 0,
                     KEY_READ, &k) == ERROR_SUCCESS) {
        if (RegQueryValueEx(k, "ProgramFilesDir", NULL, &tipo, (BYTE *)p,
                            &tam) != ERROR_SUCCESS ||
            tipo != REG_SZ) {
            p[0] = '\0';
        }
        RegCloseKey(k);
    }
    if (!p[0] || !existe(p)) {
        lstrcpyn(p, "C:\\Archivos de programa", sizeof(p));
    }
    junto(dest, p, "Claude98");
}

/* ---- Instalar ----------------------------------------------------------- */

static int instalar(HWND padre)
{
    char dir[MAX_PATH], f[MAX_PATH], exe[MAX_PATH], desinst[MAX_PATH];
    char programas[MAX_PATH], grupo[MAX_PATH], lnk[MAX_PATH], nombre[64];
    char error[MAX_PATH * 2 + 64], orden[MAX_PATH + 32];
    HKEY k;
    HCURSOR antes;

    lstrcpyn(dir, g_carpeta, sizeof(dir));
    con_barra(dir);
    if (!crear_carpeta(g_carpeta)) {
        MessageBox(padre, T("No se pudo crear la carpeta."), TITULO, MB_OK | MB_ICONERROR);
        return 0;
    }
    if (!cerrar_claude98(padre)) {
        return 0;
    }
    antes = SetCursor(LoadCursor(NULL, IDC_WAIT));

    junto(exe, dir, "Claude98.exe");
    if (!extraer(RC_CLAUDE98_EXE, exe)) {
        SetCursor(antes);
        MessageBox(padre, T("No se pudo escribir Claude98.exe. ¿Está abierto?"),
                   TITULO, MB_OK | MB_ICONERROR);
        return 0;
    }
    junto(f, dir, "pimssl.dll");
    if (!extraer(RC_PIMSSL_DLL, f)) {
        SetCursor(antes);
        MessageBox(padre, T("No se pudo escribir pimssl.dll."), TITULO,
                   MB_OK | MB_ICONERROR);
        return 0;
    }
    junto(f, dir, T("LEEME.TXT"));
    extraer(g_idioma == IDIOMA_EN   ? RC_README_TXT
            : g_idioma == IDIOMA_FR ? RC_LISEZMOI_TXT
                                    : RC_LEEME_TXT,
            f);
    junto(f, dir, "LICENCIA.TXT");
    extraer(RC_LICENCIA_TXT, f);

    if (conexion_guardar(dir, &g_conexion, error, sizeof(error)) < 0) {
        SetCursor(antes);
        MessageBox(padre, error, TITULO, MB_OK | MB_ICONERROR);
        return 0;
    }

    /* El desinstalador es este mismo programa */
    GetModuleFileName(NULL, f, sizeof(f));
    junto(desinst, dir, "DESINST.EXE");
    if (lstrcmpi(f, desinst) != 0) {
        SetFileAttributes(desinst, FILE_ATTRIBUTE_NORMAL);
        CopyFile(f, desinst, FALSE);
    }

    /* Accesos directos */
    if (carpeta_especial(CSIDL_PROGRAMS, programas)) {
        junto(grupo, programas, "Claude98");
        CreateDirectory(grupo, NULL);
        junto(lnk, grupo, "Claude98.lnk");
        crear_acceso(lnk, exe, NULL, g_carpeta, exe,
                     T("Claude Code en Windows 98"));
        snprintf(nombre, sizeof(nombre), "%s.lnk", T("Léeme"));
        junto(lnk, grupo, nombre);
        junto(f, dir, T("LEEME.TXT"));
        crear_acceso(lnk, f, NULL, g_carpeta, NULL, T("Instrucciones de Claude98"));
        snprintf(nombre, sizeof(nombre), "%s.lnk", T("Licencia"));
        junto(lnk, grupo, nombre);
        junto(f, dir, "LICENCIA.TXT");
        crear_acceso(lnk, f, NULL, g_carpeta, NULL,
                     T("Licencia de Claude98 (GNU GPL v3)"));
        snprintf(nombre, sizeof(nombre), "%s.lnk", T("Desinstalar Claude98"));
        junto(lnk, grupo, nombre);
        crear_acceso(lnk, desinst, "/desinstalar", g_carpeta, exe,
                     T("Quitar Claude98 de este PC"));
    }
    if (carpeta_especial(CSIDL_DESKTOPDIRECTORY, f)) {
        junto(lnk, f, "Claude98.lnk");
        if (g_escritorio) {
            crear_acceso(lnk, exe, NULL, g_carpeta, exe,
                         T("Claude Code en Windows 98"));
        } else {
            DeleteFile(lnk);
        }
    }
    /* Clic derecho en un fichero > Enviar a > Claude98 */
    if (carpeta_especial(CSIDL_SENDTO, f)) {
        junto(lnk, f, "Claude98.lnk");
        crear_acceso(lnk, exe, NULL, g_carpeta, exe,
                     T("Pasarle este fichero a Claude"));
    }

    /* Agregar o quitar programas */
    if (RegCreateKeyEx(HKEY_LOCAL_MACHINE, CLAVE_DESINSTALAR, 0, NULL, 0,
                       KEY_WRITE, NULL, &k, NULL) == ERROR_SUCCESS) {
        poner_registro(k, "DisplayName", "Claude98 (Claude Code para Windows 98)");
        snprintf(orden, sizeof(orden), "\"%s\" /desinstalar", desinst);
        poner_registro(k, "UninstallString", orden);
        poner_registro(k, "DisplayIcon", exe);
        poner_registro(k, "DisplayVersion", VERSION);
        poner_registro(k, "InstallLocation", g_carpeta);
        RegCloseKey(k);
    }
    SetCursor(antes);
    return 1;
}

/* ---- El cuadro principal ------------------------------------------------ */

static void mostrar_conexion(HWND d)
{
    char r[400];

    if (!g_conexion.servidor[0]) {
        lstrcpyn(r, T("Sin configurar: pulsa \"Configurar...\"."), sizeof(r));
    } else {
        conexion_resumen(&g_conexion, r, sizeof(r) - 60);
        if (!g_conexion.directo) {
            lstrcat(r, conexion_completa(&g_conexion)
                           ? ". Certificados: listos."
                           : ". Faltan certificados.");
        }
    }
    SetDlgItemText(d, IDC_RESUMEN_CONEXION, r);
}

/* Configuración de partida: la de la carpeta (si ya estaba instalado) y los
 * certificados de junto a SETUP.EXE si faltan */
static void leer_conexion(void)
{
    char dir[MAX_PATH];

    lstrcpyn(dir, g_carpeta, sizeof(dir));
    con_barra(dir);
    conexion_leer(dir, &g_conexion);
    if (!g_conexion.servidor[0]) {
        /* La instalación de antes del instalador: el zip en C:\CLAUDE98 */
        Conexion vieja;
        conexion_leer("C:\\CLAUDE98\\", &vieja);
        if (vieja.servidor[0]) {
            g_conexion = vieja;
        }
    }
    conexion_buscar_certs(&g_conexion, g_origen);
}

static void examinar_carpeta(HWND d)
{
    BROWSEINFO bi;
    LPITEMIDLIST pidl;
    char f[MAX_PATH];

    memset(&bi, 0, sizeof(bi));
    bi.hwndOwner = d;
    bi.pszDisplayName = f;
    bi.lpszTitle = T("Carpeta donde instalar Claude98 (se creará dentro de la "
                   "que elijas una llamada Claude98):");
    bi.ulFlags = BIF_RETURNONLYFSDIRS;
    pidl = SHBrowseForFolder(&bi);
    if (pidl) {
        if (SHGetPathFromIDList(pidl, f)) {
            junto(g_carpeta, f, "Claude98");
            SetDlgItemText(d, IDC_CARPETA, g_carpeta);
            if (!g_conexion_tocada) {
                leer_conexion();
                mostrar_conexion(d);
            }
        }
        CoTaskMemFree(pidl);
    }
}

static BOOL CALLBACK principal_proc(HWND d, UINT m, WPARAM w, LPARAM l)
{
    (void)l;
    switch (m) {
    case WM_INITDIALOG:
        traducir_dialogo(d);
        SendMessage(d, WM_SETICON, ICON_BIG,
                    (LPARAM)LoadIcon(g_inst, MAKEINTRESOURCE(IDI_CLAUDE98)));
        SendMessage(d, WM_SETICON, ICON_SMALL,
                    (LPARAM)LoadImage(g_inst, MAKEINTRESOURCE(IDI_CLAUDE98),
                                      IMAGE_ICON, 16, 16, 0));
        SetDlgItemText(d, IDC_CARPETA, g_carpeta);
        CheckDlgButton(d, IDC_ESCRITORIO, g_escritorio ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(d, IDC_ABRIR_AL_TERMINAR, g_abrir ? BST_CHECKED : BST_UNCHECKED);
        mostrar_conexion(d);
        return TRUE;
    case WM_COMMAND:
        switch (LOWORD(w)) {
        case IDC_EXAMINAR_CARPETA:
            examinar_carpeta(d);
            return TRUE;
        case IDC_CARPETA:
            if (HIWORD(w) == EN_KILLFOCUS && !g_conexion_tocada) {
                char antes[MAX_PATH];
                lstrcpyn(antes, g_carpeta, sizeof(antes));
                GetDlgItemText(d, IDC_CARPETA, g_carpeta, sizeof(g_carpeta));
                sin_barra(g_carpeta);
                if (lstrcmpi(antes, g_carpeta) != 0) {
                    leer_conexion();
                    mostrar_conexion(d);
                }
            }
            return TRUE;
        case IDC_CONEXION:
            if (conexion_dialogo(d, g_inst, &g_conexion)) {
                g_conexion_tocada = 1;
            }
            mostrar_conexion(d);
            return TRUE;
        case IDOK:
            GetDlgItemText(d, IDC_CARPETA, g_carpeta, sizeof(g_carpeta));
            sin_barra(g_carpeta);
            if (lstrlen(g_carpeta) < 3 || g_carpeta[1] != ':' ||
                g_carpeta[2] != '\\') {
                MessageBox(d, T("Escribe una carpeta completa, por ejemplo "
                              "C:\\Archivos de programa\\Claude98"), TITULO,
                           MB_OK | MB_ICONEXCLAMATION);
                return TRUE;
            }
            if (!conexion_completa(&g_conexion)) {
                MessageBox(d, T("Falta configurar la conexión con el servidor "
                              "(y, por Internet, sus certificados)."),
                           TITULO, MB_OK | MB_ICONINFORMATION);
                if (!conexion_dialogo(d, g_inst, &g_conexion)) {
                    mostrar_conexion(d);
                    return TRUE;
                }
                g_conexion_tocada = 1;
                mostrar_conexion(d);
            }
            g_escritorio = IsDlgButtonChecked(d, IDC_ESCRITORIO) == BST_CHECKED;
            g_abrir = IsDlgButtonChecked(d, IDC_ABRIR_AL_TERMINAR) == BST_CHECKED;
            if (instalar(d)) {
                EndDialog(d, IDOK);
            }
            return TRUE;
        case IDCANCEL:
            EndDialog(d, IDCANCEL);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

/* ---- Desinstalar -------------------------------------------------------- */

static void borrar(const char *dir, const char *fichero)
{
    char f[MAX_PATH];
    junto(f, dir, fichero);
    SetFileAttributes(f, FILE_ATTRIBUTE_NORMAL);
    DeleteFile(f);
}

/* Que se borre el fichero al reiniciar (no se puede borrar uno mismo) */
static void borrar_al_reiniciar(const char *f)
{
    char corto[MAX_PATH];
    if (GetVersion() < 0x80000000) {
        MoveFileEx(f, NULL, MOVEFILE_DELAY_UNTIL_REBOOT);
    } else if (GetShortPathName(f, corto, sizeof(corto))) {
        WritePrivateProfileString("Rename", "NUL", corto, "wininit.ini");
    }
}

static int desinstalar(const char *linea)
{
    char dir[MAX_PATH], yo[MAX_PATH], f[MAX_PATH], temp[MAX_PATH];
    char orden[MAX_PATH * 2 + 32];
    const char *desde = strstr(linea, "/desde=");
    int config;

    GetModuleFileName(NULL, yo, sizeof(yo));
    if (desde) {
        lstrcpyn(dir, desde + 7, sizeof(dir));
    } else {
        leer_registro("InstallLocation", dir, sizeof(dir));
        if (!dir[0]) {
            char *b;
            lstrcpyn(dir, yo, sizeof(dir));
            b = strrchr(dir, '\\');
            if (b) {
                *b = '\0';
            }
        }
    }
    sin_barra(dir);

    /* Si este programa está dentro de la carpeta, se copia a TEMP y sigue
     * desde allí, para poder borrar la carpeta */
    if (!desde) {
        STARTUPINFO si;
        PROCESS_INFORMATION pi;
        char tdir[MAX_PATH];
        GetTempPath(sizeof(tdir), tdir);
        junto(temp, tdir, "C98DESIN.EXE");
        if (CopyFile(yo, temp, FALSE)) {
            snprintf(orden, sizeof(orden), "\"%s\" /desinstalar /desde=%s",
                     temp, dir);
            memset(&si, 0, sizeof(si));
            si.cb = sizeof(si);
            if (CreateProcess(temp, orden, NULL, NULL, FALSE, 0, NULL, tdir,
                              &si, &pi)) {
                CloseHandle(pi.hThread);
                CloseHandle(pi.hProcess);
                return 0;
            }
        }
    }

    snprintf(orden, sizeof(orden), T("¿Quitar Claude98 de %s?"), dir);
    if (MessageBox(NULL, orden, T("Desinstalar Claude98"),
                   MB_YESNO | MB_ICONQUESTION) != IDYES) {
        if (desde) {
            borrar_al_reiniciar(yo);
        }
        return 0;
    }
    if (!cerrar_claude98(NULL)) {
        return 1;
    }
    config = MessageBox(NULL,
                        T("¿Borrar también la configuración y los certificados "
                        "(incluida la clave cliente.key)?\n\n"
                        "Si vas a volver a instalarlo, contesta No."),
                        T("Desinstalar Claude98"),
                        MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES;

    borrar(dir, "Claude98.exe");
    borrar(dir, "pimssl.dll");
    borrar(dir, "LEEME.TXT");
    borrar(dir, "README.TXT");
    borrar(dir, "LISEZMOI.TXT");
    borrar(dir, "LICENCIA.TXT");
    borrar(dir, "DESINST.EXE");
    borrar(dir, "tunel98.log");
    if (config) {
        borrar(dir, "client.ini");
        borrar(dir, "tunel98.ini");
        borrar(dir, "ca.pem");
        borrar(dir, "cliente.pem");
        borrar(dir, "cliente.key");
        borrar(dir, "claude98.log");
    }
    RemoveDirectory(dir); /* solo si ha quedado vacía */

    if (carpeta_especial(CSIDL_PROGRAMS, f)) {
        char grupo[MAX_PATH];
        junto(grupo, f, "Claude98");
        borrar(grupo, "Claude98.lnk");
        /* Los nombres de los tres idiomas: se pudo instalar en otro */
        borrar(grupo, "Léeme.lnk");
        borrar(grupo, "Read me.lnk");
        borrar(grupo, "Lisez-moi.lnk");
        borrar(grupo, "Licencia.lnk");
        borrar(grupo, "Licence.lnk");
        borrar(grupo, "Desinstalar Claude98.lnk");
        borrar(grupo, "Uninstall Claude98.lnk");
        borrar(grupo, "Désinstaller Claude98.lnk");
        RemoveDirectory(grupo);
    }
    if (carpeta_especial(CSIDL_DESKTOPDIRECTORY, f)) {
        borrar(f, "Claude98.lnk");
    }
    if (carpeta_especial(CSIDL_SENDTO, f)) {
        borrar(f, "Claude98.lnk");
    }
    RegDeleteKey(HKEY_LOCAL_MACHINE, CLAVE_DESINSTALAR);

    MessageBox(NULL,
               existe(dir) ? T("Claude98 se ha quitado. En la carpeta han "
                             "quedado los ficheros que no son suyos (o la "
                             "configuración, si la has guardado).")
                           : T("Claude98 se ha quitado."),
               T("Desinstalar Claude98"), MB_OK | MB_ICONINFORMATION);
    if (desde) {
        borrar_al_reiniciar(yo);
    }
    return 0;
}

int WINAPI WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR linea, int mostrar)
{
    char *b;
    char exe[MAX_PATH];
    int r;

    (void)prev;
    (void)mostrar;
    g_inst = inst;
    idioma_elegir(NULL);
    CoInitialize(NULL);

    if (strstr(linea, "/desinstalar")) {
        r = desinstalar(linea);
        CoUninitialize();
        return r;
    }

    GetModuleFileName(NULL, g_origen, sizeof(g_origen));
    b = strrchr(g_origen, '\\');
    if (b) {
        b[1] = '\0';
    }
    leer_registro("InstallLocation", g_carpeta, sizeof(g_carpeta));
    if (!g_carpeta[0]) {
        carpeta_programas(g_carpeta);
    }
    leer_conexion();

    r = DialogBox(inst, MAKEINTRESOURCE(IDD_BIENVENIDA), NULL,
                  (DLGPROC)principal_proc);
    if (r == IDOK) {
        junto(exe, g_carpeta, "Claude98.exe");
        if (g_abrir) {
            STARTUPINFO si;
            PROCESS_INFORMATION pi;
            memset(&si, 0, sizeof(si));
            si.cb = sizeof(si);
            if (CreateProcess(exe, NULL, NULL, NULL, FALSE, 0, NULL, g_carpeta,
                              &si, &pi)) {
                CloseHandle(pi.hThread);
                CloseHandle(pi.hProcess);
            }
        } else {
            MessageBox(NULL,
                       T("Claude98 está instalado.\n\nLo tienes en Inicio > "
                       "Programas > Claude98."),
                       TITULO, MB_OK | MB_ICONINFORMATION);
        }
    }
    CoUninitialize();
    return 0;
}
