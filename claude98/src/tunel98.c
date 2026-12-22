/*
 * tunel98.c - Túnel TLS para ClaudeWin9x en Windows 95/98.
 *
 * Escucha en 127.0.0.1 (un puerto por túnel) y reenvía cada conexión,
 * cifrada con TLS 1.2/1.3 (wolfSSL, pimssl.dll), a un único puerto del
 * servidor. Cada túnel manda un nombre SNI distinto, y así el servidor
 * (por ejemplo stunnel, que elige el destino por SNI) sabe a qué puerto
 * interno va cada conexión.
 *
 *   - Comprueba el certificado del servidor contra ca.pem y su nombre.
 *   - Se identifica con un certificado de cliente (cliente.pem/.key).
 *   - Reutiliza la sesión TLS entre conexiones (el cliente de ClaudeWin9x
 *     abre una conexión nueva en cada sondeo).
 *
 * No usa la biblioteca C de mingw (ni printf ni stdio): solo KERNEL32,
 * USER32, WS2_32 y pimssl.dll, para que cargue en el Windows 98 original.
 *
 * Uso:  tunel98.exe            túnel normal (Ctrl+C para salir)
 *       tunel98.exe /prueba    prueba un handshake por túnel y sale
 */
#define _WIN32_WINNT 0x0400
#define WINVER 0x0400
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <windows.h>
#include <stdarg.h>

/* ---- API de wolfSSL (pimssl.dll), declarada a mano: solo punteros opacos */
typedef struct WOLFSSL WOLFSSL;
typedef struct WOLFSSL_CTX WOLFSSL_CTX;
typedef struct WOLFSSL_METHOD WOLFSSL_METHOD;
typedef struct WOLFSSL_SESSION WOLFSSL_SESSION;

int wolfSSL_Init(void);
WOLFSSL_METHOD *wolfSSLv23_client_method(void);
WOLFSSL_METHOD *wolfTLSv1_2_client_method(void);
WOLFSSL_CTX *wolfSSL_CTX_new(WOLFSSL_METHOD *);
int wolfSSL_CTX_SetMinVersion(WOLFSSL_CTX *, int);
int wolfSSL_CTX_load_verify_locations(WOLFSSL_CTX *, const char *, const char *);
int wolfSSL_CTX_use_certificate_file(WOLFSSL_CTX *, const char *, int);
int wolfSSL_CTX_use_PrivateKey_file(WOLFSSL_CTX *, const char *, int);
void wolfSSL_CTX_set_verify(WOLFSSL_CTX *, int, void *);
WOLFSSL *wolfSSL_new(WOLFSSL_CTX *);
int wolfSSL_set_fd(WOLFSSL *, int);
int wolfSSL_UseSNI(WOLFSSL *, unsigned char, const void *, unsigned short);
int wolfSSL_check_domain_name(WOLFSSL *, const char *);
int wolfSSL_set_session(WOLFSSL *, WOLFSSL_SESSION *);
WOLFSSL_SESSION *wolfSSL_get1_session(WOLFSSL *);
void wolfSSL_SESSION_free(WOLFSSL_SESSION *);
int wolfSSL_session_reused(WOLFSSL *);
int wolfSSL_connect(WOLFSSL *);
int wolfSSL_read(WOLFSSL *, void *, int);
int wolfSSL_write(WOLFSSL *, const void *, int);
int wolfSSL_pending(WOLFSSL *);
int wolfSSL_get_error(WOLFSSL *, int);
int wolfSSL_shutdown(WOLFSSL *);
void wolfSSL_free(WOLFSSL *);
const char *wolfSSL_get_version(WOLFSSL *);
const char *wolfSSL_get_cipher_name(WOLFSSL *);
char *wolfSSL_ERR_error_string(unsigned long, char *);

#define SSL_OK 1
#define SSL_FILETYPE_PEM 1
#define SSL_VERIFY_PEER 1
#define SSL_SNI_HOST_NAME 0
#define SSL_TLSV1_2 3
#define SSL_TLSV1_3 4
#define SSL_ERROR_WANT_READ 2
#define SSL_ERROR_WANT_WRITE 3

/* ---- Configuración --------------------------------------------------- */
#define MAX_TUNELES 8
#define TAM_BUF 16384
#define SEG_CONEXION 15
#define SEG_HANDSHAKE 30
#define SEG_CACHE_DNS 600

typedef struct {
    unsigned short puerto_local;
    char sni[128];
    SOCKET escucha;
    WOLFSSL_SESSION *sesion;
} tunel_t;

static tunel_t g_tun[MAX_TUNELES];
static int g_ntun;
static char g_host[256];
static unsigned short g_puerto;
static char g_dir[MAX_PATH];
static WOLFSSL_CTX *g_ctx;
static CRITICAL_SECTION g_cerrojo;
static HANDLE g_log = INVALID_HANDLE_VALUE;
static int g_detalle;
static LONG g_num;
static unsigned long g_ip;        /* caché DNS, orden de red */
static DWORD g_ip_cuando;

#ifdef TUNEL_INTEGRADO
/* Dentro de Claude98.exe: los avisos van a la ventana en vez de a la consola */
void (*tunel_aviso)(const char *msg) = NULL;
#endif

/* ---- Utilidades sin CRT --------------------------------------------- */
static void registro(const char *fmt, ...)
{
    char msg[900], linea[1024];
    SYSTEMTIME st;
    va_list ap;
    DWORD n;
    HANDLE out;

    va_start(ap, fmt);
    wvsprintfA(msg, fmt, ap);
    va_end(ap);
    GetLocalTime(&st);
    n = (DWORD)wsprintfA(linea, "%02d:%02d:%02d %s\r\n", st.wHour, st.wMinute,
                         st.wSecond, msg);
    EnterCriticalSection(&g_cerrojo);
#ifdef TUNEL_INTEGRADO
    (void)out;
    if (tunel_aviso != NULL) tunel_aviso(msg);
#else
    out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (out != INVALID_HANDLE_VALUE && out != NULL)
        WriteFile(out, linea, n, &n, NULL);
#endif
    if (g_log != INVALID_HANDLE_VALUE) {
        n = (DWORD)lstrlenA(linea);
        SetFilePointer(g_log, 0, NULL, FILE_END);
        WriteFile(g_log, linea, n, &n, NULL);
    }
    LeaveCriticalSection(&g_cerrojo);
}

static int a_entero(const char *s)
{
    int v = 0;
    while (*s == ' ') s++;
    while (*s >= '0' && *s <= '9') v = v * 10 + (*s++ - '0');
    return v;
}

static void ruta(char *dest, const char *fichero)
{
    /* Ruta absoluta junto al .exe salvo que ya lo sea (C:\... o \\...) */
    if ((fichero[0] && fichero[1] == ':') || fichero[0] == '\\') {
        lstrcpynA(dest, fichero, MAX_PATH);
    } else {
        lstrcpynA(dest, g_dir, MAX_PATH);
        if (lstrlenA(dest) + lstrlenA(fichero) < MAX_PATH - 1)
            lstrcatA(dest, fichero);
    }
}

static void ini(const char *sec, const char *clave, const char *def, char *dest,
                DWORD tam)
{
    char f[MAX_PATH];
    ruta(f, "tunel98.ini");
    GetPrivateProfileStringA(sec, clave, def, dest, tam, f);
}

static const char *error_ssl(WOLFSSL *ssl, int ret, char *buf)
{
    int e = wolfSSL_get_error(ssl, ret);
    wolfSSL_ERR_error_string((unsigned long)e, buf);
    return buf;
}

/* ---- Red ------------------------------------------------------------- */
static int resolver(unsigned long *ip)
{
    struct hostent *h;
    unsigned long a;
    DWORD ahora = GetTickCount();

    EnterCriticalSection(&g_cerrojo);
    if (g_ip != 0 && ahora - g_ip_cuando < SEG_CACHE_DNS * 1000UL) {
        *ip = g_ip;
        LeaveCriticalSection(&g_cerrojo);
        return 1;
    }
    LeaveCriticalSection(&g_cerrojo);

    a = inet_addr(g_host);
    if (a == INADDR_NONE) {
        h = gethostbyname(g_host); /* no reentrante: copia en seguida */
        if (h == NULL || h->h_addrtype != AF_INET || h->h_addr_list[0] == NULL)
            return 0;
        CopyMemory(&a, h->h_addr_list[0], 4);
    }
    EnterCriticalSection(&g_cerrojo);
    g_ip = a;
    g_ip_cuando = ahora;
    LeaveCriticalSection(&g_cerrojo);
    *ip = a;
    return 1;
}

static SOCKET conectar_servidor(void)
{
    struct sockaddr_in sa;
    unsigned long ip;
    SOCKET s;
    u_long nb = 1;
    fd_set wf, ef;
    struct timeval tv;
    int r;

    if (!resolver(&ip)) {
        registro("ERROR: no se resuelve %s (DNS)", g_host);
        return INVALID_SOCKET;
    }
    s = socket(AF_INET, SOCK_STREAM, 0);
    if (s == INVALID_SOCKET) return s;
    ZeroMemory(&sa, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(g_puerto);
    sa.sin_addr.s_addr = ip;

    ioctlsocket(s, FIONBIO, &nb);
    r = connect(s, (struct sockaddr *)&sa, sizeof(sa));
    if (r != 0 && WSAGetLastError() != WSAEWOULDBLOCK) goto fallo;
    if (r != 0) {
        FD_ZERO(&wf); FD_SET(s, &wf);
        FD_ZERO(&ef); FD_SET(s, &ef);
        tv.tv_sec = SEG_CONEXION; tv.tv_usec = 0;
        if (select(0, NULL, &wf, &ef, &tv) <= 0 || FD_ISSET(s, &ef)) goto fallo;
    }
    nb = 0;
    ioctlsocket(s, FIONBIO, &nb);
    return s;

fallo:
    registro("ERROR: no se puede conectar a %s:%d (error %d)", g_host,
             (int)g_puerto, WSAGetLastError());
    closesocket(s);
    EnterCriticalSection(&g_cerrojo);
    g_ip = 0; /* por si cambió la IP */
    LeaveCriticalSection(&g_cerrojo);
    return INVALID_SOCKET;
}

static void plazo(SOCKET s, int seg)
{
    int ms = seg * 1000;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char *)&ms, sizeof(ms));
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (const char *)&ms, sizeof(ms));
}

/* Abre la conexión TLS de un túnel. Devuelve NULL si falla. */
static WOLFSSL *abrir_tls(tunel_t *t, SOCKET *rs, int num)
{
    WOLFSSL *ssl;
    SOCKET s;
    int r;
    char eb[96];

    s = conectar_servidor();
    if (s == INVALID_SOCKET) return NULL;
    plazo(s, SEG_HANDSHAKE);

    ssl = wolfSSL_new(g_ctx);
    if (ssl == NULL) {
        registro("[%d] ERROR: wolfSSL_new", num);
        closesocket(s);
        return NULL;
    }
    wolfSSL_set_fd(ssl, (int)s);
    wolfSSL_UseSNI(ssl, SSL_SNI_HOST_NAME, t->sni, (unsigned short)lstrlenA(t->sni));
    wolfSSL_check_domain_name(ssl, t->sni);

    EnterCriticalSection(&g_cerrojo);
    if (t->sesion) wolfSSL_set_session(ssl, t->sesion);
    LeaveCriticalSection(&g_cerrojo);

    r = wolfSSL_connect(ssl);
    if (r != SSL_OK) {
        registro("[%d] ERROR TLS con %s: %s", num, t->sni, error_ssl(ssl, r, eb));
        wolfSSL_free(ssl);
        closesocket(s);
        return NULL;
    }
    plazo(s, 0);
    if (g_detalle)
        registro("[%d] %s %s %s%s", num, t->sni, wolfSSL_get_version(ssl),
                 wolfSSL_get_cipher_name(ssl),
                 wolfSSL_session_reused(ssl) ? " (sesion reutilizada)" : "");
    *rs = s;
    return ssl;
}

static void cerrar_tls(tunel_t *t, WOLFSSL *ssl, SOCKET s)
{
    WOLFSSL_SESSION *nueva = wolfSSL_get1_session(ssl), *vieja;
    if (nueva) {
        EnterCriticalSection(&g_cerrojo);
        vieja = t->sesion;
        t->sesion = nueva;
        LeaveCriticalSection(&g_cerrojo);
        if (vieja) wolfSSL_SESSION_free(vieja);
    }
    wolfSSL_shutdown(ssl);
    wolfSSL_free(ssl);
    closesocket(s);
}

static int enviar_todo(SOCKET s, const char *b, int n)
{
    int r;
    while (n > 0) {
        r = send(s, b, n, 0);
        if (r <= 0) return 0;
        b += r; n -= r;
    }
    return 1;
}

/* Espera a que el socket (no bloqueante) se pueda leer o escribir */
static int esperar(SOCKET s, int para_escribir)
{
    fd_set f;
    FD_ZERO(&f);
    FD_SET(s, &f);
    return select(0, para_escribir ? NULL : &f, para_escribir ? &f : NULL,
                  NULL, NULL) > 0;
}

static int escribir_tls(WOLFSSL *ssl, SOCKET s, const char *b, int n)
{
    int r;
    while (n > 0) {
        r = wolfSSL_write(ssl, b, n);
        if (r <= 0) {
            int e = wolfSSL_get_error(ssl, r);
            if (e != SSL_ERROR_WANT_READ && e != SSL_ERROR_WANT_WRITE) return 0;
            if (!esperar(s, e == SSL_ERROR_WANT_WRITE)) return 0;
            continue;
        }
        b += r; n -= r;
    }
    return 1;
}

/* ---- Una conexión ---------------------------------------------------- */
typedef struct {
    tunel_t *t;
    SOCKET local;
} trabajo_t;

static DWORD WINAPI hilo_conexion(LPVOID p)
{
    trabajo_t *tr = (trabajo_t *)p;
    tunel_t *t = tr->t;
    SOCKET local = tr->local, remoto;
    WOLFSSL *ssl;
    char *buf;
    int n, num = (int)InterlockedIncrement(&g_num);
    unsigned long subido = 0, bajado = 0;
    int local_cerrado = 0;
    u_long nb = 1;
    struct timeval espera;
    fd_set rf;

    HeapFree(GetProcessHeap(), 0, tr);
    buf = (char *)HeapAlloc(GetProcessHeap(), 0, TAM_BUF);
    if (buf == NULL) { closesocket(local); return 0; }

    ssl = abrir_tls(t, &remoto, num);
    if (ssl == NULL) {
        closesocket(local);
        HeapFree(GetProcessHeap(), 0, buf);
        return 0;
    }

    /* No bloqueante: con TLS 1.3 el servidor manda tickets de sesión después
       del saludo. select() avisa, pero no traen datos, y un wolfSSL_read()
       bloqueante se quedaría esperándolos sin atender al cliente: las subidas
       se paraban a medias (el servidor no contesta hasta tener el fichero). */
    ioctlsocket(remoto, FIONBIO, &nb);

    for (;;) {
        /* Datos ya descifrados en wolfSSL que select() no ve */
        if (wolfSSL_pending(ssl) <= 0) {
            FD_ZERO(&rf);
            if (!local_cerrado) FD_SET(local, &rf);
            FD_SET(remoto, &rf);
            /* Si el cliente ya cerró su envío, se espera la respuesta
               un máximo de 2 minutos */
            espera.tv_sec = 120;
            espera.tv_usec = 0;
            if (select(0, &rf, NULL, NULL, local_cerrado ? &espera : NULL) <= 0)
                break;
        } else {
            FD_ZERO(&rf);
            FD_SET(remoto, &rf);
        }
        if (FD_ISSET(local, &rf)) {
            n = recv(local, buf, TAM_BUF, 0);
            if (n <= 0) {
                /* El cliente cerró (o solo su envío): se sigue
                   entregando lo que mande el servidor */
                local_cerrado = 1;
            } else {
                if (!escribir_tls(ssl, remoto, buf, n)) break;
                subido += (unsigned long)n;
            }
        }
        if (FD_ISSET(remoto, &rf)) {
            n = wolfSSL_read(ssl, buf, TAM_BUF);
            if (n <= 0) {
                int e = wolfSSL_get_error(ssl, n);
                if (e == SSL_ERROR_WANT_READ || e == SSL_ERROR_WANT_WRITE) continue;
                break; /* el servidor cerró */
            }
            if (!enviar_todo(local, buf, n)) break;
            bajado += (unsigned long)n;
        }
    }
    if (g_detalle)
        registro("[%d] fin %s: %lu bytes enviados, %lu recibidos", num, t->sni,
                 subido, bajado);
    cerrar_tls(t, ssl, remoto);
    closesocket(local);
    HeapFree(GetProcessHeap(), 0, buf);
    return 0;
}

static DWORD WINAPI hilo_escucha(LPVOID p)
{
    tunel_t *t = (tunel_t *)p;
    for (;;) {
        SOCKET c = accept(t->escucha, NULL, NULL);
        trabajo_t *tr;
        HANDLE h;
        DWORD id;
        if (c == INVALID_SOCKET) {
            Sleep(200);
            continue;
        }
        tr = (trabajo_t *)HeapAlloc(GetProcessHeap(), 0, sizeof(*tr));
        if (tr == NULL) { closesocket(c); continue; }
        tr->t = t;
        tr->local = c;
        h = CreateThread(NULL, 0, hilo_conexion, tr, 0, &id);
        if (h == NULL) {
            HeapFree(GetProcessHeap(), 0, tr);
            closesocket(c);
            continue;
        }
        CloseHandle(h);
    }
    return 0;
}

/* ---- Arranque -------------------------------------------------------- */
static int cargar_config(void)
{
    char v[256], clave[16], f[MAX_PATH];
    int i;
    char *coma;

    ini("servidor", "host", "", g_host, sizeof(g_host));
    ini("servidor", "puerto", "443", v, sizeof(v));
    g_puerto = (unsigned short)a_entero(v);
    ini("registro", "detalle", "0", v, sizeof(v));
    g_detalle = a_entero(v);
    ini("registro", "fichero", "tunel98.log", v, sizeof(v));
    if (v[0]) {
        ruta(f, v);
        g_log = CreateFileA(f, GENERIC_WRITE, FILE_SHARE_READ, NULL,
                            OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    }
    if (!g_host[0] || !g_puerto) {
        registro("ERROR: falta [servidor] host/puerto en tunel98.ini");
        return 0;
    }
    for (i = 1; i <= MAX_TUNELES; i++) {
        wsprintfA(clave, "tunel%d", i);
        ini("tuneles", clave, "", v, sizeof(v));
        if (!v[0]) continue;
        coma = v;
        while (*coma && *coma != ',') coma++;
        if (*coma != ',') {
            registro("ERROR: %s debe ser 'puerto,nombre'", clave);
            return 0;
        }
        *coma++ = '\0';
        while (*coma == ' ') coma++;
        g_tun[g_ntun].puerto_local = (unsigned short)a_entero(v);
        lstrcpynA(g_tun[g_ntun].sni, coma, sizeof(g_tun[g_ntun].sni));
        g_tun[g_ntun].escucha = INVALID_SOCKET;
        g_ntun++;
    }
    if (g_ntun == 0) {
        registro("ERROR: no hay ningun tunel en [tuneles]");
        return 0;
    }
    return 1;
}

static int preparar_tls(void)
{
    char v[64], f[MAX_PATH];
    int minima;

    if (wolfSSL_Init() != SSL_OK) {
        registro("ERROR: wolfSSL_Init");
        return 0;
    }
    /* version_maxima=1.2: sin TLS 1.3, las sesiones se reanudan sin calcular
       claves (más barato en un Pentium); 1.3 (por defecto): lo más moderno */
    ini("tls", "version_maxima", "1.3", v, sizeof(v));
    if (v[0] == '1' && v[1] == '.' && v[2] == '2')
        g_ctx = wolfSSL_CTX_new(wolfTLSv1_2_client_method());
    else
        g_ctx = wolfSSL_CTX_new(wolfSSLv23_client_method());
    if (g_ctx == NULL) {
        registro("ERROR: wolfSSL_CTX_new");
        return 0;
    }
    ini("tls", "version_minima", "1.2", v, sizeof(v));
    minima = (v[0] == '1' && v[1] == '.' && v[2] == '3') ? SSL_TLSV1_3 : SSL_TLSV1_2;
    wolfSSL_CTX_SetMinVersion(g_ctx, minima);

    ini("tls", "ca", "ca.pem", v, sizeof(v));
    ruta(f, v);
    if (wolfSSL_CTX_load_verify_locations(g_ctx, f, NULL) != SSL_OK) {
        registro("ERROR: no se puede leer la CA %s", f);
        return 0;
    }
    ini("tls", "certificado", "cliente.pem", v, sizeof(v));
    ruta(f, v);
    if (wolfSSL_CTX_use_certificate_file(g_ctx, f, SSL_FILETYPE_PEM) != SSL_OK) {
        registro("ERROR: no se puede leer el certificado %s", f);
        return 0;
    }
    ini("tls", "clave", "cliente.key", v, sizeof(v));
    ruta(f, v);
    if (wolfSSL_CTX_use_PrivateKey_file(g_ctx, f, SSL_FILETYPE_PEM) != SSL_OK) {
        registro("ERROR: no se puede leer la clave %s", f);
        return 0;
    }
    wolfSSL_CTX_set_verify(g_ctx, SSL_VERIFY_PEER, NULL);
    return 1;
}

static int abrir_escuchas(void)
{
    int i;
    struct sockaddr_in sa;
    for (i = 0; i < g_ntun; i++) {
        SOCKET s = socket(AF_INET, SOCK_STREAM, 0);
        HANDLE h;
        DWORD id;
        ZeroMemory(&sa, sizeof(sa));
        sa.sin_family = AF_INET;
        sa.sin_port = htons(g_tun[i].puerto_local);
        sa.sin_addr.s_addr = inet_addr("127.0.0.1"); /* nunca hacia la red */
        if (s == INVALID_SOCKET || bind(s, (struct sockaddr *)&sa, sizeof(sa)) != 0 ||
            listen(s, 16) != 0) {
            registro("ERROR: no se puede escuchar en 127.0.0.1:%d (ya esta abierto?)",
                     (int)g_tun[i].puerto_local);
            return 0;
        }
        g_tun[i].escucha = s;
        h = CreateThread(NULL, 0, hilo_escucha, &g_tun[i], 0, &id);
        if (h == NULL) return 0;
        CloseHandle(h);
        registro("127.0.0.1:%d -> %s:%d (%s)", (int)g_tun[i].puerto_local, g_host,
                 (int)g_puerto, g_tun[i].sni);
    }
    return 1;
}

static int prueba(void)
{
    int i, fallos = 0;
    g_detalle = 1;
    for (i = 0; i < g_ntun; i++) {
        SOCKET s;
        WOLFSSL *ssl;
        int vuelta;
        /* dos veces: la segunda debería reutilizar la sesión */
        for (vuelta = 0; vuelta < 2; vuelta++) {
            DWORD t0 = GetTickCount();
            ssl = abrir_tls(&g_tun[i], &s, i * 2 + vuelta + 1);
            if (ssl == NULL) { fallos++; break; }
            registro("    %s: handshake en %lu ms", g_tun[i].sni,
                     (unsigned long)(GetTickCount() - t0));
            cerrar_tls(&g_tun[i], ssl, s);
        }
    }
    registro(fallos ? "PRUEBA: %d tunel(es) con fallo" : "PRUEBA: todo bien", fallos);
    return fallos ? 1 : 0;
}

#ifndef TUNEL_INTEGRADO
static int tiene_opcion(const char *op)
{
    const char *c = GetCommandLineA();
    int n = lstrlenA(op), i;
    for (; *c; c++) {
        for (i = 0; i < n; i++) {
            char a = c[i], b = op[i];
            if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
            if (a != b) break;
        }
        if (i == n) return 1;
    }
    return 0;
}
#endif

#ifdef TUNEL_INTEGRADO
static int g_arrancado;

/* Puerto local del túnel cuyo nombre empieza por prefijo ("api.", "dl.", "up.") */
int tunel_puerto(const char *prefijo)
{
    int i, n = lstrlenA(prefijo);
    for (i = 0; i < g_ntun; i++)
        if (CompareStringA(LOCALE_SYSTEM_DEFAULT, NORM_IGNORECASE, g_tun[i].sni, n,
                           prefijo, n) == CSTR_EQUAL)
            return (int)g_tun[i].puerto_local;
    return 0;
}

const char *tunel_servidor(void) { return g_host; }

/* 1 = túnel abierto; 2 = los puertos ya los tiene otro programa (un tunel98.exe
   abierto aparte: se usa ese); 0 = error (ya avisado con registro()). */
int tunel_arrancar(void)
{
    WSADATA wsa;
    char *barra;
    int i;

    if (g_arrancado) return g_arrancado;
    InitializeCriticalSection(&g_cerrojo);
    GetModuleFileNameA(NULL, g_dir, MAX_PATH);
    barra = g_dir;
    for (i = 0; g_dir[i]; i++)
        if (g_dir[i] == '\\') barra = &g_dir[i + 1];
    *barra = '\0';
    if (WSAStartup(MAKEWORD(2, 0), &wsa) != 0) {
        registro("ERROR: hace falta Winsock 2");
        return 0;
    }
    if (!cargar_config() || !preparar_tls()) return 0;
    if (!abrir_escuchas()) {
        for (i = 0; i < g_ntun; i++)
            if (g_tun[i].escucha != INVALID_SOCKET) {
                closesocket(g_tun[i].escucha);
                g_tun[i].escucha = INVALID_SOCKET;
            }
        registro("Los puertos estan ocupados: se usara el tunel98.exe que ya esta abierto");
        g_arrancado = 2;
        return 2;
    }
    g_arrancado = 1;
    return 1;
}

/* Dos handshakes por túnel, como "tunel98 /prueba". 0 = todo bien */
int tunel_probar(void)
{
    int d = g_detalle, r;
    if (g_ctx == NULL) return 1;
    r = prueba();
    g_detalle = d;
    return r;
}
#else
void entrada(void)
{
    WSADATA wsa;
    char *barra;
    int i, cod;

    InitializeCriticalSection(&g_cerrojo);
    GetModuleFileNameA(NULL, g_dir, MAX_PATH);
    barra = g_dir;
    for (i = 0; g_dir[i]; i++)
        if (g_dir[i] == '\\') barra = &g_dir[i + 1];
    *barra = '\0';

    if (WSAStartup(MAKEWORD(2, 0), &wsa) != 0) {
        registro("ERROR: hace falta Winsock 2");
        ExitProcess(2);
    }
    if (!cargar_config() || !preparar_tls()) ExitProcess(2);

    registro("tunel98 1.0 - servidor %s:%d", g_host, (int)g_puerto);
    if (tiene_opcion("/prueba")) {
        cod = prueba();
        ExitProcess((UINT)cod);
    }
    if (!abrir_escuchas()) ExitProcess(2);
    registro("Listo. Deja esta ventana abierta mientras uses ClaudeWin9x.");
    Sleep(INFINITE);
    ExitProcess(0);
}
#endif /* TUNEL_INTEGRADO */
