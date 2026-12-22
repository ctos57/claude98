/*
 * claude98.c - Claude98.exe: ventana de Windows 98 para Claude Code, con el
 * túnel TLS hacia la Pi dentro (src/tunel98.c con TUNEL_INTEGRADO).
 *
 * Hilos:
 *   - el de la ventana: nunca espera a la red;
 *   - el de sondeo: latido, operaciones de ficheros, comandos, permisos y
 *     salida de Claude (lo que en ClaudeWin9x hacía el bucle de consola);
 *   - hilos cortos para /start, /input, /stop, subir y bajar ficheros.
 * Los demás hilos solo hablan con la ventana con PostMessage (un texto
 * reservado con malloc que la ventana libera), salvo ui_preguntar_permiso,
 * que usa SendMessage para esperar la respuesta.
 *
 * Basado en el cliente de ClaudeWin9x de Ryan Deering (licencia MIT,
 * cw9x/LICENSE-claudewin9x).
 */

#include <stdarg.h>
#include "claude.h"
#include <commctrl.h>
#include <commdlg.h>
#include <process.h>
#include <shellapi.h>
#include <wincrypt.h>
#include "handlers.h"
#include "http.h"
#include "transfer.h"
#include "util.h"
#include "texto.h"
#include "conexion.h"
#include "recursos.h"
#include "idioma.h"
#include "formato.h"

/* src/tunel98.c */
extern void (*tunel_aviso)(const char *msg);
int tunel_arrancar(void);
int tunel_puerto(const char *prefijo);
const char *tunel_servidor(void);
int tunel_probar(void);

#define VERSION "1.2.2"

/* El EDIT de Win9x no pasa de 64 KB: al llegar a CHAT_MAX se recorta por el
 * principio hasta dejar unos CHAT_RECORTE */
#define CHAT_MAX 50000
#define CHAT_RECORTE 35000

/* 0 = los saltos de línea del cuadro de escribir se mandan como espacios.
 * El puente escribe el texto en Claude Code tal cual y no está comprobado
 * que un salto en medio no corte el mensaje en dos. */
#define ENVIAR_SALTOS 0

#define WM_APP_TEXTO (WM_APP + 1)    /* lParam: char * (malloc) */
#define WM_APP_PERMISO (WM_APP + 2)  /* wParam: herramienta, lParam: entrada */
#define WM_APP_ESTADO (WM_APP + 3)
#define WM_APP_PROGRESO (WM_APP + 4) /* lParam: char * (malloc) */
#define WM_APP_SALIR (WM_APP + 5)
#define WM_APP_TUNEL (WM_APP + 6)    /* lParam: char * (malloc) */
#define WM_APP_CONFIGURAR (WM_APP + 7)
#define WM_APP_COLA_VACIA (WM_APP + 8) /* acabaron las transferencias */
#define WM_APP_2FA (WM_APP + 9)        /* la puerta98 pide el código */
#define WM_APP_REINTENTAR (WM_APP + 10) /* código bueno: conectar otra vez */
static volatile LONG g_pidiendo_2fa; /* el cuadro del código está abierto o en camino */
/* El usuario canceló el código, o el servidor está bloqueado 15 min: no
 * volver a sacar el cuadro solo; se vuelve a pedir al enviar algo */
static volatile LONG g_2fa_parado;

/* WM_COPYDATA de otro Claude98 al que le han soltado ficheros encima */
#define COPIA_FICHEROS 0x43393801

/* Lo que se suba al servidor en vez de leerse desde aquí: lo binario
 * (imágenes, PDF...) y lo grande (el puente lee como mucho 64 KB de texto) */
#define TEXTO_MAXIMO 48000

#define ID_CHAT 10
#define ID_ENTRADA 11
#define ID_ENVIAR 12
#define ID_ESTADO 13
#define ID_PERMITIR 14
#define ID_TEMPORIZADOR_SALIR 20
#define ID_TEMPORIZADOR_ANIMACION 21
#define ID_TEMPORIZADOR_RELOJ 22
#define ID_TEMPORIZADOR_PENDIENTE 23
#define ID_RELOJ 15
static void reloj_en_marcha(int si);

#define IDM_CONECTAR 101
#define IDM_DESCONECTAR 102
#define IDM_PROBAR 103
#define IDM_SALIR 104
#define IDM_CONFIGURAR 105
#define IDM_PERMITIR 106
#define IDM_SUBIR 201
#define IDM_BAJAR 202
#define IDM_GUARDAR 203
#define IDM_BORRAR 204
#define IDM_ADJUNTAR 205
#define IDM_MODELO_VER 400
#define IDM_ESFUERZO 440 /* 440.. según g_esfuerzos */
#define IDM_ORDEN_CLAUDE 450 /* 450.. según g_ordenes */
#define IDM_OTRA_ORDEN 469
#define IDM_MODELO 401 /* 401.. según g_modelos */
#define IDM_ADVISOR 420 /* 420.. según g_advisors */
#define IDM_FORMATO 470
#define IDM_IDIOMA 430 /* 430 = el de Windows, 431.. es, en, fr */
#define IDM_CUENTA 480 /* 480 = la del servidor, 481.. g_cuentas */
#define IDM_CUENTAS_NOMBRES 490
#define IDM_COMANDOS 301
#define IDM_ACERCA 302

ClientState g_state = {.server_ip = "127.0.0.1",
                       .server_port = PORT_API,
                       .download_port = PORT_FILE_DOWNLOAD,
                       .upload_port = PORT_FILE_UPLOAD,
                       .running = 1,
                       .logpath = "claude98.log"};

static HINSTANCE g_inst;
static void comando_cuenta(const char *arg);
static HWND g_ventana, g_chat, g_entrada, g_enviar, g_permitir, g_barra;
static WNDPROC g_entrada_orig;
static HFONT g_letra_chat;
static int g_formato = 1; /* chat con formato (client.ini [claude98] formato) */
static HMENU g_menu;
/* Cuentas de Claude del servidor (client.ini [claude98] cuentas= y cuenta=).
 * Se manda " [cuenta:NOMBRE]" tras la versión de Windows en /start y el
 * envoltorio pi/claude98-cuenta del servidor elige la carpeta cuenta-NOMBRE.
 * "" = la que tenga el servidor por defecto. */
#define CUENTAS_MAX 9
#define CUENTA_LARGO 33
static char g_cuentas[CUENTAS_MAX][CUENTA_LARGO];
static int g_num_cuentas;
static char g_cuenta[CUENTA_LARGO];
static HMENU g_menu_cuenta;
static char g_dir[MAX_PATH];
static char g_progreso[160];
static FILE *g_registro;

static Conexion g_conexion;
static int g_iniciada;            /* conexión preparada (túnel o directa) */
static int g_tunel;               /* lo que devolvió tunel_arrancar; 0 en
                                     modo directo */
static volatile LONG g_ocupado;   /* conectando o desconectando */
static volatile LONG g_esperando; /* mensaje enviado, sin respuesta aún */
static volatile LONG g_sin_red;   /* el sondeo no llega al servidor */
static volatile LONG g_saliendo;
static volatile LONG g_tunel_al_chat = 1; /* al arrancar y en la prueba */
static char g_aviso_tunel[160];

/* Claude está con un mensaje: desde que se envía hasta que deja de llegar
 * salida un rato (lo mismo que hacía ClaudeWin9x en la consola) */
static volatile LONG g_trabajando;
static int g_fotograma;
static HANDLE g_mutex;

/* ---- Del resto de hilos a la ventana ---------------------------------- */

static void publicar(UINT msg, char *s)
{
    if (!s) {
        return;
    }
    if (!g_ventana || !PostMessage(g_ventana, msg, 0, (LPARAM)s)) {
        free(s);
    }
}

static void avisar_estado(void)
{
    if (g_ventana) {
        PostMessage(g_ventana, WM_APP_ESTADO, 0, 0);
    }
}

/* Sin fiarse de que vsnprintf diga cuánto falta: el _vsnprintf del MSVCRT de
 * Win98 devuelve -1 si no cabe. Se duplica el tamaño hasta que quepa. */
static int g_callar; /* al leer client.ini: sus "[Config: ...]" sobran */

int ui_printf(const char *fmt, ...)
{
    va_list ap;
    size_t tam = 512;
    char *s = NULL;
    int n;

    if (g_callar) {
        return 0;
    }
    for (;;) {
        char *nuevo = (char *)realloc(s, tam);
        if (!nuevo) {
            free(s);
            return -1;
        }
        s = nuevo;
        va_start(ap, fmt);
        n = vsnprintf(s, tam, fmt, ap);
        va_end(ap);
        if (n >= 0 && (size_t)n < tam) {
            break;
        }
        if (tam >= 4u * 1024 * 1024) {
            s[tam - 1] = '\0';
            n = (int)tam - 1;
            break;
        }
        tam = (n > 0 && (size_t)n >= tam) ? (size_t)n + 1 : tam * 2;
    }
    publicar(WM_APP_TEXTO, s);
    return n;
}

int ui_preguntar_permiso(const char *herramienta, const char *entrada)
{
    if (!g_ventana || g_saliendo) {
        return 0;
    }
    return (int)SendMessage(g_ventana, WM_APP_PERMISO, (WPARAM)herramienta,
                            (LPARAM)entrada);
}

/* Lo llama el túnel con su cerrojo cogido: solo PostMessage. Fuera del
 * arranque y de la prueba, a la barra de estado: con la Pi apagada (o
 * detalle=1) hay un mensaje por conexión y llenarían el chat. Completos
 * siguen en tunel98.log. */
static void aviso_tunel(const char *msg)
{
    if (g_tunel_al_chat) {
        ui_printf("[Tunel: %s]\n", msg);
    } else {
        publicar(WM_APP_TUNEL, _strdup(msg));
    }
}

static int conectado(void)
{
    int r;
    EnterCriticalSection(&g_state.output_lock);
    r = g_state.session_id[0] != '\0';
    LeaveCriticalSection(&g_state.output_lock);
    return r;
}

static void copiar_sesion(char *dest, size_t n)
{
    EnterCriticalSection(&g_state.output_lock);
    lstrcpyn(dest, g_state.session_id, (int)n);
    LeaveCriticalSection(&g_state.output_lock);
}

static void olvidar_sesion(void)
{
    EnterCriticalSection(&g_state.output_lock);
    g_state.session_id[0] = '\0';
    g_state.connected = 0;
    LeaveCriticalSection(&g_state.output_lock);
    InterlockedExchange(&g_esperando, 0);
    InterlockedExchange(&g_trabajando, 0);
}

static void en_hilo(unsigned(__stdcall *f)(void *), void *arg)
{
    unsigned id;
    HANDLE h = (HANDLE)_beginthreadex(NULL, 0, f, arg, 0, &id);
    if (h) {
        CloseHandle(h);
    } else {
        ui_printf(T("[Error: no se pudo crear un hilo]\n"));
    }
}

/* ---- Sesión (adaptado de session.c de ClaudeWin9x) -------------------- */

static unsigned __stdcall hilo_conectar(void *arg)
{
    char response[BUFFER_SIZE]; /* en la pila: puede haber varios a la vez */
    char version[128];
    char body[320];
    cJSON *json;
    const cJSON *item;
    HttpResult ret;

    (void)arg;
    if (g_conexion.directo &&
        inet_addr(g_conexion.servidor) == INADDR_NONE) {
        struct hostent *he = gethostbyname(g_conexion.servidor);
        if (!he) {
            ui_printf(T("[No se encuentra el servidor %s (DNS)]\n"),
                      g_conexion.servidor);
            goto fin;
        }
        lstrcpyn(g_state.server_ip,
                 inet_ntoa(*(struct in_addr *)he->h_addr_list[0]),
                 sizeof(g_state.server_ip));
    }
    get_windows_version(version, sizeof(version));
    ui_printf(T("[Conectando con %s (%s)...]\n"), g_conexion.servidor, version);
    if (g_cuenta[0]) {
        ui_printf(T("[Cuenta: %s]\n"), g_cuenta);
    }

    /* Sin working_directory: el servidor está en Linux y usaría la ruta
     * como carpeta suya. La carpeta de trabajo se le dice a Claude. */
    /* La cuenta va pegada a la versión: el puente la copia en las órdenes
     * de Claude Code y pi/claude98-cuenta la recoge (y la quita) */
    snprintf(body, sizeof(body), "{\"windows_version\":\"%s%s%s%s\"}", version,
             g_cuenta[0] ? " [cuenta:" : "", g_cuenta, g_cuenta[0] ? "]" : "");
    ret = http_request("POST", "/start", body, response, sizeof(response));
    if (ret == HTTP_ERR_2FA) {
        ui_printf(T("[El servidor pide el código de tu móvil]\n"));
        PostMessage(g_ventana, WM_APP_2FA, 0, 0);
        goto fin;
    }
    if (ret != HTTP_OK) {
        ui_printf(T("[No se pudo conectar: %s]\n"), http_error_string(ret));
        if (ret == HTTP_ERR_CONNECT || ret == HTTP_ERR_TIMEOUT ||
            ret == HTTP_ERR_NO_BODY) {
            ui_printf(g_tunel ? T("[Mira que el servidor esté encendido. Sesión > "
                                "Probar el túnel dice qué falla.]\n")
                              : T("[Mira que el servidor esté encendido y que "
                                "la IP y el puerto sean los suyos (Sesión > "
                                "Configuración).]\n"));
        }
        goto fin;
    }

    json = cJSON_Parse(response);
    if (!json) {
        ui_printf(T("[Respuesta rara del servidor]\n"));
        goto fin;
    }
    item = cJSON_GetObjectItem(json, "error");
    if (cJSON_IsString(item)) {
        ui_printf(T("[El servidor dice: %s]\n"), item->valuestring);
        cJSON_Delete(json);
        goto fin;
    }
    item = cJSON_GetObjectItem(json, "session_id");
    if (!cJSON_IsString(item)) {
        ui_printf(T("[El servidor no ha dado número de sesión]\n"));
        cJSON_Delete(json);
        goto fin;
    }

    EnterCriticalSection(&g_state.output_lock);
    strncpy(g_state.session_id, item->valuestring,
            sizeof(g_state.session_id) - 1);
    g_state.session_id[sizeof(g_state.session_id) - 1] = '\0';
    g_state.connected = 1;
    g_state.session_stopped = 0;
    g_state.last_heartbeat = 0;
    LeaveCriticalSection(&g_state.output_lock);
    cJSON_Delete(json);

    ui_printf(T("[Conectado. Ya puedes escribir a Claude.]\n"
              "[Para trabajar en una carpeta, díselo: \"trabaja en "
              "C:\\MIPROYECTO\".]\n\n"));

fin:
    InterlockedExchange(&g_ocupado, 0);
    avisar_estado();
    return 0;
}

static void parar_sesion(void)
{
    char response[BUFFER_SIZE]; /* en la pila: puede haber varios a la vez */
    char sid[64];
    char body[160];

    copiar_sesion(sid, sizeof(sid));
    if (sid[0]) {
        snprintf(body, sizeof(body), "{\"session_id\":\"%s\"}", sid);
        http_request("POST", "/stop", body, response, sizeof(response));
        olvidar_sesion();
        ui_printf(T("[Desconectado]\n"));
    }
}

/* Cerrar la sesión y abrir otra (al cambiar de cuenta) */
static unsigned __stdcall hilo_reconectar(void *arg)
{
    parar_sesion();
    avisar_estado();
    return hilo_conectar(arg);
}

/* arg != NULL: cerrar el programa al terminar */
static unsigned __stdcall hilo_desconectar(void *arg)
{
    parar_sesion();
    InterlockedExchange(&g_ocupado, 0);
    avisar_estado();
    if (arg && g_ventana) {
        PostMessage(g_ventana, WM_APP_SALIR, 0, 0);
    }
    return 0;
}

/* arg: texto en UTF-8 (malloc) */
static unsigned __stdcall hilo_enviar(void *arg)
{
    char response[BUFFER_SIZE]; /* en la pila: puede haber varios a la vez */
    char *texto = (char *)arg;
    char *linea;
    char *body;
    char sid[64];
    cJSON *req;
    cJSON *json;
    HttpResult ret;

    copiar_sesion(sid, sizeof(sid));
    linea = (char *)malloc(strlen(texto) + 2);
    req = cJSON_CreateObject();
    if (!linea || !req) {
        ui_printf(T("[Error: sin memoria]\n"));
        goto fin;
    }
    sprintf(linea, "%s\n", texto);
    cJSON_AddStringToObject(req, "session_id", sid);
    cJSON_AddStringToObject(req, "text", linea);
    body = cJSON_PrintUnformatted(req);
    if (!body) {
        ui_printf(T("[Error: sin memoria]\n"));
        goto fin;
    }
    ret = http_request("POST", "/input", body, response, sizeof(response));
    free(body);

    if (ret != HTTP_OK) {
        ui_printf(T("[No se pudo enviar: %s]\n"), http_error_string(ret));
        InterlockedExchange(&g_esperando, 0);
        InterlockedExchange(&g_trabajando, 0);
    } else if ((json = cJSON_Parse(response)) != NULL) {
        const cJSON *err = cJSON_GetObjectItem(json, "error");
        if (cJSON_IsString(err)) {
            ui_printf(T("[El servidor dice: %s]\n"), err->valuestring);
            InterlockedExchange(&g_esperando, 0);
            InterlockedExchange(&g_trabajando, 0);
        }
        cJSON_Delete(json);
    }

fin:
    cJSON_Delete(req);
    free(linea);
    free(texto);
    avisar_estado();
    return 0;
}

typedef struct Transferencia {
    int subir;
    char local[MAX_PATH];
    char remoto[MAX_PATH * 3]; /* UTF-8 */
    struct Transferencia *sig;
} Transferencia;

/* Cola de transferencias: un solo hilo las hace de una en una */
static CRITICAL_SECTION g_cola_cs;
static Transferencia *g_cola_ini, *g_cola_fin;
static volatile LONG g_transfiriendo; /* el hilo está en marcha */
static char *g_pendiente; /* mensaje (UTF-8) que espera a que suban */

static unsigned __stdcall hilo_transferir(void *arg)
{
    (void)arg;
    for (;;) {
        Transferencia *t;
        int r;

        EnterCriticalSection(&g_cola_cs);
        t = g_cola_ini;
        if (t) {
            g_cola_ini = t->sig;
            if (!g_cola_ini) {
                g_cola_fin = NULL;
            }
        } else {
            InterlockedExchange(&g_transfiriendo, 0);
        }
        LeaveCriticalSection(&g_cola_cs);
        if (!t) {
            break;
        }
        r = t->subir ? transfer_upload(t->local, t->remoto)
                     : transfer_download(t->remoto, t->local);
        if (r != 0) {
            ui_printf(t->subir ? T("[No se pudo subir %s]\n")
                               : T("[No se pudo bajar %s]\n"),
                      t->local);
        }
        free(t);
    }
    publicar(WM_APP_PROGRESO, _strdup(""));
    if (g_ventana) {
        PostMessage(g_ventana, WM_APP_COLA_VACIA, 0, 0);
    }
    return 0;
}

static unsigned __stdcall hilo_probar(void *arg)
{
    int r;

    (void)arg;
    ui_printf(T("[Probando el túnel con %s...]\n"), tunel_servidor());
    InterlockedExchange(&g_tunel_al_chat, 1);
    r = tunel_probar();
    InterlockedExchange(&g_tunel_al_chat, 0);
    if (r == 0) {
        ui_printf(T("[Prueba del túnel: todo bien]\n"));
    } else {
        ui_printf(T("[Prueba del túnel: ha fallado. Con detalle=1 en "
                  "tunel98.ini, tunel98.log dice más.]\n"));
    }
    return 0;
}

/* Lo que hacía el bucle de consola de ClaudeWin9x, más el latido */
static unsigned __stdcall hilo_sondeo(void *arg)
{
    static char response[BUFFER_SIZE];
    char sid[64];
    char path[160];
    char body[160];
    DWORD ultimo_latido = 0;
    int fallos = 0;
    int vacias = 0;        /* sondeos seguidos sin salida ni actividad */
    int en_herramienta = 0; /* lo último que llegó fue "[Using tool..." */
    HttpResult r_salida;

    (void)arg;
    while (g_state.running) {
        cJSON *json;
        int actividad = 0;

        copiar_sesion(sid, sizeof(sid));
        if (!sid[0]) {
            ultimo_latido = 0;
            fallos = 0;
            Sleep(POLL_SLEEP_MS);
            continue;
        }

        if (!ultimo_latido ||
            GetTickCount() - ultimo_latido >= HEARTBEAT_INTERVAL_MS) {
            snprintf(body, sizeof(body), "{\"session_id\":\"%s\"}", sid);
            if (http_request("POST", "/heartbeat", body, response,
                             sizeof(response)) == HTTP_OK) {
                ultimo_latido = GetTickCount();
            }
        }

        actividad |= handle_fileop();
        actividad |= handle_command();
        if (poll_approval()) {
            process_approval();
            actividad = 1;
        }

        snprintf(path, sizeof(path), "/output?session_id=%s", sid);
        r_salida = http_request("GET", path, NULL, response, sizeof(response));
        if (r_salida == HTTP_ERR_2FA) {
            /* Caducó el permiso de 7 días a media sesión: pedir el código;
             * la sesión sigue en el servidor */
            if (!g_pidiendo_2fa && !g_2fa_parado) {
                PostMessage(g_ventana, WM_APP_2FA, 0, 0);
            }
            Sleep(2000);
            continue;
        }
        if (r_salida != HTTP_OK) {
            /* Con el servidor caído cada vuelta tarda ~8 s (cada petición
             * fallida espera POLL_BACKOFF_MS): con una ya se avisa */
            if (++fallos == 1) {
                InterlockedExchange(&g_sin_red, 1);
                avisar_estado();
            }
            Sleep(POLL_BACKOFF_MS);
            continue;
        }
        if (fallos) {
            InterlockedExchange(&g_sin_red, 0);
            avisar_estado();
        }
        fallos = 0;

        json = cJSON_Parse(response);
        if (json) {
            const cJSON *output = cJSON_GetObjectItem(json, "output");
            const cJSON *status = cJSON_GetObjectItem(json, "status");

            if (cJSON_IsString(output) && output->valuestring[0]) {
                const char *o = output->valuestring;
                size_t n = strlen(o);
                ui_printf("%s", o);
                actividad = 1;
                /* Tras "[Using tool: X]" Claude sigue trabajando aunque no
                 * llegue nada durante un rato */
                en_herramienta = strstr(n > 300 ? o + n - 300 : o,
                                        "[Using tool") != NULL;
                if (InterlockedExchange(&g_esperando, 0)) {
                    avisar_estado();
                }
            }
            if (actividad) {
                vacias = 0;
            } else if (g_trabajando && !g_esperando &&
                       ((++vacias >= 3 && !en_herramienta) || vacias >= 180)) {
                InterlockedExchange(&g_trabajando, 0);
                avisar_estado();
            }
            if (cJSON_IsString(status) &&
                strcmp(status->valuestring, "stopped") == 0) {
                olvidar_sesion();
                ui_printf(T("\n[La sesión ha terminado. Pulsa Conectar para "
                          "empezar otra.]\n"));
                avisar_estado();
            }
            cJSON_Delete(json);
        }

        Sleep(POLL_SLEEP_MS);
    }
    return 0;
}

/* ---- La ventana --------------------------------------------------------- */

static void registrar(const char *s)
{
    if (!g_registro) {
        char ruta[MAX_PATH + 16];
        snprintf(ruta, sizeof(ruta), "%s%s", g_dir, g_state.logpath);
        g_registro = fopen(ruta, "ab");
    }
    if (g_registro) {
        fputs(s, g_registro);
        fflush(g_registro);
    }
}

/* s: ANSI con saltos CRLF. usuario: lo ha escrito el usuario */
static void chat_anadir_como(const char *s, int usuario)
{
    int largo = GetWindowTextLength(g_chat);
    int n = (int)strlen(s);

    registrar(s);
    if (n > CHAT_RECORTE) {
        s += n - CHAT_RECORTE;
        n = CHAT_RECORTE;
    }
    if (largo + n > CHAT_MAX) {
        int quitar = largo + n - CHAT_RECORTE;
        if (quitar >= largo) {
            SetWindowText(g_chat, "");
        } else {
            /* Cortar por el principio de una línea */
            int linea = (int)SendMessage(g_chat, EM_LINEFROMCHAR, quitar, 0);
            int corte = (int)SendMessage(g_chat, EM_LINEINDEX, linea + 1, 0);
            if (corte < 0 || corte > largo) {
                corte = quitar;
            }
            SendMessage(g_chat, EM_SETSEL, 0, corte);
            SendMessage(g_chat, EM_REPLACESEL, FALSE, (LPARAM) "");
        }
        largo = GetWindowTextLength(g_chat);
    }
    if (formato_activo()) {
        if (usuario) {
            formato_vaciar(g_chat); /* lo que quedara a medias de Claude */
        }
        formato_anadir(g_chat, s, usuario);
        if (formato_hay_pendiente()) {
            /* Si no llega el resto de la línea, pintarla igual */
            SetTimer(g_ventana, ID_TEMPORIZADOR_PENDIENTE, 700, NULL);
        }
        return;
    }
    SendMessage(g_chat, EM_SETSEL, largo, largo);
    SendMessage(g_chat, EM_REPLACESEL, FALSE, (LPARAM)s);
    SendMessage(g_chat, EM_SCROLLCARET, 0, 0);
}

static void chat_anadir(const char *s)
{
    chat_anadir_como(s, 0);
}

/* Texto de cualquier hilo (UTF-8 o ANSI) -> chat */
static void mostrar_texto(const char *s)
{
    char *a = es_utf8(s) ? utf8_a_ansi(s) : _strdup(s);
    char *p, *c;

    if (!a) {
        return;
    }
    quitar_escapes(a);

    /* Las líneas de progreso de transfer.c empiezan por \r y no acaban en
     * salto: van a la barra de estado */
    p = a;
    if (*p == '\r' && p[1] != '\n') {
        while (*p == '\r') {
            p++;
        }
        if (!strchr(p, '\n')) {
            lstrcpyn(g_progreso, p, sizeof(g_progreso));
            SendMessage(g_barra, SB_SETTEXT, 2, (LPARAM)g_progreso);
            free(a);
            return;
        }
    }
    /* Un \r suelto en el EDIT sale como un cuadradito */
    for (c = p; *c; c++) {
        if (*c == '\r' && c[1] != '\n') {
            *c = '\n';
        }
    }
    c = saltos_crlf(p);
    if (c) {
        chat_anadir(c);
        free(c);
    }
    free(a);
}

/* Lo de la tercera parte de la barra mientras Claude trabaja */
static void texto_animado(char *buf, int tam)
{
    static const char giro[] = "|/-\\";
    static const char *puntos[] = {"", ".", "..", "..."};

    _snprintf(buf, tam, "%c  %s%s", giro[g_fotograma % 4],
              g_esperando ? T("Claude está pensando") : T("Claude está trabajando"),
              puntos[(g_fotograma / 2) % 4]);
    buf[tam - 1] = '\0';
}

static void actualizar_estado(void)
{
    static int animando;
    int con = conectado();
    char fase[96];
    char tunel[160];
    char animacion[64];
    const char *tercera;

    if (g_ocupado) {
        lstrcpyn(fase, con ? "Desconectando..." : "Conectando...", sizeof(fase));
    } else if (con) {
        lstrcpyn(fase, g_sin_red ? T("Conectado (sin respuesta)") : T("Conectado"),
                 sizeof(fase));
    } else {
        lstrcpyn(fase, T("Sin conectar"), sizeof(fase));
    }
    if (g_cuenta[0] && lstrlen(fase) + lstrlen(g_cuenta) + 4 < (int)sizeof(fase)) {
        lstrcat(fase, " - ");
        lstrcat(fase, g_cuenta);
    }
    if (g_state.skip_permissions) {
        lstrcat(fase, T(" - PERMITE TODO"));
    }
    if (!g_iniciada) {
        lstrcpyn(tunel, T("Sin configurar (Sesión > Configuración)"), sizeof(tunel));
    } else if (g_conexion.directo) {
        snprintf(tunel, sizeof(tunel), T("Directo: %s:%d"), g_conexion.servidor,
                 g_conexion.puerto);
    } else if (g_tunel == 1 && g_sin_red && g_aviso_tunel[0]) {
        snprintf(tunel, sizeof(tunel), T("Túnel: %s"), g_aviso_tunel);
    } else if (g_tunel == 1) {
        snprintf(tunel, sizeof(tunel), T("Túnel: %s"), tunel_servidor());
    } else if (g_tunel == 2) {
        snprintf(tunel, sizeof(tunel), T("Túnel: tunel98.exe aparte"));
    } else {
        snprintf(tunel, sizeof(tunel), T("Túnel: ERROR (ver arriba)"));
    }

    reloj_en_marcha(g_trabajando != 0);
    if (g_trabajando && !animando) {
        SetTimer(g_ventana, ID_TEMPORIZADOR_ANIMACION, 250, NULL);
        animando = 1;
    } else if (!g_trabajando && animando) {
        KillTimer(g_ventana, ID_TEMPORIZADOR_ANIMACION);
        animando = 0;
    }
    if (g_progreso[0]) {
        tercera = g_progreso;
    } else if (g_trabajando) {
        texto_animado(animacion, sizeof(animacion));
        tercera = animacion;
    } else {
        tercera = "";
    }
    SendMessage(g_barra, SB_SETTEXT, 0, (LPARAM)fase);
    SendMessage(g_barra, SB_SETTEXT, 1, (LPARAM)tunel);
    SendMessage(g_barra, SB_SETTEXT, 2, (LPARAM)tercera);

    EnableMenuItem(g_menu, IDM_CONECTAR,
                   (!con && !g_ocupado && g_iniciada) ? MF_ENABLED : MF_GRAYED);
    EnableMenuItem(g_menu, IDM_DESCONECTAR,
                   (con && !g_ocupado) ? MF_ENABLED : MF_GRAYED);
    EnableMenuItem(g_menu, IDM_PROBAR, g_tunel == 1 ? MF_ENABLED : MF_GRAYED);
    CheckMenuItem(g_menu, IDM_PERMITIR,
                  g_state.skip_permissions ? MF_CHECKED : MF_UNCHECKED);
    SendMessage(g_permitir, BM_SETCHECK,
                g_state.skip_permissions ? BST_CHECKED : BST_UNCHECKED, 0);
    DrawMenuBar(g_ventana);
}

/* Activar o quitar "permitir todo". preguntar: pedir confirmación al
 * activarlo (no hace falta si viene del "Sí a todo" del permiso) */
static void permitir_todo(int si, int preguntar)
{
    if (si && !g_state.skip_permissions && preguntar &&
        MessageBox(g_ventana,
                   T("Con esto Claude podrá escribir ficheros y ejecutar órdenes "
                   "en este PC sin preguntarte nada.\n\n"
                   "Dura hasta que lo quites o cierres Claude98.\n\n"
                   "¿Lo activas?"),
                   T("Permitir todo"), MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) !=
            IDYES) {
        actualizar_estado();
        return;
    }
    if ((si != 0) != (g_state.skip_permissions != 0)) {
        InterlockedExchange((LONG *)&g_state.skip_permissions, si ? 1 : 0);
        ui_printf(si ? T("[Permitir todo: ACTIVADO. Claude no pedirá permiso.]\n")
                     : T("[Permitir todo: quitado. Claude volverá a pedir "
                       "permiso.]\n"));
    }
    actualizar_estado();
}

/* ---- 2FA: código del móvil para la puerta98 del servidor */

static void ini_2fa(char *ruta, size_t n)
{
    snprintf(ruta, n, "%sclient.ini", g_dir);
}

/* Al arrancar: el permiso guardado y el identificador de este equipo */
static void cargar_2fa(void)
{
    char ini[MAX_PATH + 16];
    ini_2fa(ini, sizeof(ini));
    GetPrivateProfileString("claude98", "token", "", g_token_2fa,
                            sizeof(g_token_2fa), ini);
}

static void equipo_2fa(char *id, size_t n)
{
    char ini[MAX_PATH + 16];
    ini_2fa(ini, sizeof(ini));
    GetPrivateProfileString("claude98", "equipo", "", id, (DWORD)n, ini);
    if (!id[0]) {
        LARGE_INTEGER q;
        QueryPerformanceCounter(&q);
        snprintf(id, n, "%08lx%08lx%08lx", (unsigned long)GetTickCount(),
                 (unsigned long)q.LowPart,
                 (unsigned long)(GetCurrentProcessId() * 2654435761u));
        WritePrivateProfileString("claude98", "equipo", id, ini);
        WritePrivateProfileString(NULL, NULL, NULL, ini);
    }
}

static unsigned __stdcall hilo_2fa(void *arg)
{
    char *codigo = (char *)arg;
    char equipo[40], nombre[MAX_COMPUTERNAME_LENGTH + 1] = "?";
    char body[256], response[1024];
    DWORD tam = sizeof(nombre);
    HttpResult r;
    cJSON *j;

    equipo_2fa(equipo, sizeof(equipo));
    GetComputerName(nombre, &tam);
    snprintf(body, sizeof(body),
             "{\"equipo\":\"%s\",\"nombre\":\"%s\",\"codigo\":\"%s\"}", equipo,
             nombre, codigo);
    free(codigo);
    r = http_request("POST", "/claude98/2fa", body, response, sizeof(response));
    j = cJSON_Parse(response);
    if (r == HTTP_OK && j &&
        cJSON_IsString(cJSON_GetObjectItem(j, "token"))) {
        char ini[MAX_PATH + 16];
        ini_2fa(ini, sizeof(ini));
        lstrcpyn(g_token_2fa, cJSON_GetObjectItem(j, "token")->valuestring,
                 sizeof(g_token_2fa));
        WritePrivateProfileString("claude98", "token", g_token_2fa, ini);
        WritePrivateProfileString(NULL, NULL, NULL, ini);
        ui_printf(T("[Código correcto. Este PC queda autorizado 7 días.]\n"));
        InterlockedExchange(&g_2fa_parado, 0);
        InterlockedExchange(&g_pidiendo_2fa, 0);
        PostMessage(g_ventana, WM_APP_REINTENTAR, 0, 0);
    } else {
        const cJSON *e = j ? cJSON_GetObjectItem(j, "error") : NULL;
        if (cJSON_IsString(e) && !strcmp(e->valuestring, "bloqueado")) {
            ui_printf(T("[Demasiados códigos malos: el servidor no acepta más "
                        "durante 15 minutos.]\n"));
            InterlockedExchange(&g_2fa_parado, 1);
            InterlockedExchange(&g_pidiendo_2fa, 0);
        } else if (cJSON_IsString(e) && !strcmp(e->valuestring, "codigo")) {
            ui_printf(T("[Código incorrecto. Prueba con el siguiente.]\n"));
            InterlockedExchange(&g_pidiendo_2fa, 0);
            PostMessage(g_ventana, WM_APP_2FA, 0, 0);
        } else {
            ui_printf(T("[No se pudo comprobar el código: %s]\n"),
                      http_error_string(r));
            InterlockedExchange(&g_pidiendo_2fa, 0);
        }
    }
    if (j) {
        cJSON_Delete(j);
    }
    return 0;
}

static BOOL CALLBACK dialogo_2fa(HWND d, UINT m, WPARAM w, LPARAM l)
{
    (void)l;
    switch (m) {
    case WM_INITDIALOG:
        traducir_dialogo(d);
        SendDlgItemMessage(d, IDC_2FA_ICONO, STM_SETICON,
                           (WPARAM)LoadIcon(NULL, IDI_QUESTION), 0);
        SendDlgItemMessage(d, IDC_2FA_CODIGO, EM_LIMITTEXT, 6, 0);
        SetFocus(GetDlgItem(d, IDC_2FA_CODIGO));
        return FALSE;
    case WM_COMMAND:
        if (LOWORD(w) == IDOK) {
            char c[8] = "";
            GetDlgItemText(d, IDC_2FA_CODIGO, c, sizeof(c));
            if (strlen(c) != 6) {
                MessageBeep(MB_ICONEXCLAMATION);
                SetFocus(GetDlgItem(d, IDC_2FA_CODIGO));
                return TRUE;
            }
            en_hilo(hilo_2fa, _strdup(c));
            EndDialog(d, IDOK);
            return TRUE;
        }
        if (LOWORD(w) == IDCANCEL) {
            EndDialog(d, IDCANCEL);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

static void pedir_2fa(void)
{
    if (InterlockedExchange(&g_pidiendo_2fa, 1)) {
        return; /* ya está el cuadro abierto, o el código en camino */
    }
    if (DialogBox(g_inst, MAKEINTRESOURCE(IDD_2FA), g_ventana, dialogo_2fa) !=
        IDOK) {
        InterlockedExchange(&g_2fa_parado, 1);
        InterlockedExchange(&g_pidiendo_2fa, 0);
        ui_printf(T("[Sin el código del móvil el servidor no deja seguir. "
                    "Para volver a intentarlo, envía un mensaje o usa "
                    "Sesión > Conectar.]\n"));
    }
}

static void conectar(void)
{
    InterlockedExchange(&g_2fa_parado, 0);
    if (conectado()) {
        ui_printf(T("[Ya estás conectado]\n"));
        return;
    }
    if (InterlockedExchange(&g_ocupado, 1)) {
        return;
    }
    actualizar_estado();
    en_hilo(hilo_conectar, NULL);
}

static void desconectar(int salir)
{
    if (!conectado()) {
        if (salir) {
            DestroyWindow(g_ventana);
        }
        return;
    }
    if (InterlockedExchange(&g_ocupado, 1)) {
        return;
    }
    actualizar_estado();
    en_hilo(hilo_desconectar, salir ? (void *)1 : NULL);
}

static const char *nombre_fichero(const char *ruta)
{
    const char *p = ruta, *r = ruta;
    for (; *p; p++) {
        if (*p == '\\' || *p == '/' || *p == ':') {
            r = p + 1;
        }
    }
    return r;
}

/* local: ANSI; remoto: ANSI, se pasa a UTF-8 para el servidor */
static void transferir(int subir, const char *local, const char *remoto)
{
    Transferencia *t;
    char *u;

    t = (Transferencia *)calloc(1, sizeof(*t));
    u = ansi_a_utf8(remoto);
    if (!t || !u) {
        free(t);
        free(u);
        return;
    }
    t->subir = subir;
    lstrcpyn(t->local, local, sizeof(t->local));
    lstrcpyn(t->remoto, u, sizeof(t->remoto));
    free(u);

    EnterCriticalSection(&g_cola_cs);
    if (g_cola_fin) {
        g_cola_fin->sig = t;
    } else {
        g_cola_ini = t;
    }
    g_cola_fin = t;
    if (!g_transfiriendo) {
        InterlockedExchange(&g_transfiriendo, 1);
        en_hilo(hilo_transferir, NULL);
    }
    LeaveCriticalSection(&g_cola_cs);
    actualizar_estado();
}

/* Añade texto al final del cuadro de escribir */
static void insertar(const char *texto)
{
    int n = GetWindowTextLength(g_entrada);
    char ultimo[2] = "";

    if (n > 0) {
        char *t = (char *)malloc((size_t)n + 1);
        if (t) {
            GetWindowText(g_entrada, t, n + 1);
            ultimo[0] = t[n - 1];
            free(t);
        }
    }
    SendMessage(g_entrada, EM_SETSEL, n, n);
    if (n > 0 && ultimo[0] != ' ' && ultimo[0] != '\n') {
        SendMessage(g_entrada, EM_REPLACESEL, TRUE, (LPARAM) " ");
    }
    SendMessage(g_entrada, EM_REPLACESEL, TRUE, (LPARAM)texto);
    SetFocus(g_entrada);
}

/* ¿Lo puede leer Claude como texto desde aquí? */
static int es_texto_pequeno(const char *ruta)
{
    unsigned char buf[4096];
    DWORD tam, leido = 0, i;
    HANDLE f = CreateFile(ruta, GENERIC_READ, FILE_SHARE_READ, NULL,
                          OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) {
        return 1; /* que lo intente Claude y diga qué pasa */
    }
    tam = GetFileSize(f, NULL);
    if (tam <= TEXTO_MAXIMO) {
        ReadFile(f, buf, sizeof(buf), &leido, NULL);
    }
    CloseHandle(f);
    if (tam > TEXTO_MAXIMO) {
        return 0;
    }
    for (i = 0; i < leido; i++) {
        if (buf[i] == 0) {
            return 0;
        }
    }
    return 1;
}

/* Un fichero o carpeta soltado en la ventana (o elegido en Adjuntar): su
 * ruta va al cuadro de escribir; si Claude no lo puede leer como texto
 * desde aquí, se sube además a su carpeta del servidor */
static void adjuntar(const char *ruta)
{
    DWORD a = GetFileAttributes(ruta);
    char texto[MAX_PATH * 2 + 128];
    const char *comillas = strchr(ruta, ' ') ? "\"" : "";

    if (a == 0xFFFFFFFF) {
        ui_printf(T("[No encuentro %s]\n"), ruta);
        return;
    }
    if ((a & FILE_ATTRIBUTE_DIRECTORY) || es_texto_pequeno(ruta)) {
        snprintf(texto, sizeof(texto), "%s%s%s ", comillas, ruta, comillas);
    } else if (!g_iniciada) {
        ui_printf(T("[Para subir %s al servidor hace falta configurar la "
                  "conexión]\n"), ruta);
        snprintf(texto, sizeof(texto), "%s%s%s ", comillas, ruta, comillas);
    } else {
        const char *nombre = nombre_fichero(ruta);
        transferir(1, ruta, nombre);
        snprintf(texto, sizeof(texto),
                 T("%s%s%s (subido a tu carpeta temporal del servidor como "
                 "%s) "), comillas, ruta, comillas, nombre);
    }
    insertar(texto);
}

static void soltar(HDROP hd)
{
    UINT i, n = DragQueryFile(hd, 0xFFFFFFFF, NULL, 0);
    char ruta[MAX_PATH];

    for (i = 0; i < n; i++) {
        if (DragQueryFile(hd, i, ruta, sizeof(ruta))) {
            adjuntar(ruta);
        }
    }
    DragFinish(hd);
    if (IsIconic(g_ventana)) {
        ShowWindow(g_ventana, SW_RESTORE);
    }
    SetForegroundWindow(g_ventana);
}

/* Win95 no tiene GetLongPathName; Win98 sí */
static void nombre_largo(char *ruta)
{
    typedef DWORD(WINAPI * Fn)(LPCSTR, LPSTR, DWORD);
    static Fn f;
    static int buscado;
    char largo[MAX_PATH];

    if (!buscado) {
        f = (Fn)GetProcAddress(GetModuleHandle("KERNEL32.DLL"),
                               "GetLongPathNameA");
        buscado = 1;
    }
    if (f && f(ruta, largo, sizeof(largo)) && largo[0]) {
        lstrcpyn(ruta, largo, MAX_PATH);
    }
}

/* Ficheros en la línea de órdenes (soltados sobre el icono de Claude98) */
static void adjuntar_linea(const char *linea)
{
    char ruta[MAX_PATH];
    const char *p = linea;

    while (*p) {
        int n = 0;
        while (*p == ' ') {
            p++;
        }
        if (!*p) {
            break;
        }
        if (*p == '"') {
            p++;
            while (*p && *p != '"' && n < MAX_PATH - 1) {
                ruta[n++] = *p++;
            }
            if (*p == '"') {
                p++;
            }
        } else {
            while (*p && *p != ' ' && n < MAX_PATH - 1) {
                ruta[n++] = *p++;
            }
        }
        ruta[n] = '\0';
        if (ruta[0] && ruta[0] != '/' &&
            GetFileAttributes(ruta) != 0xFFFFFFFF) {
            nombre_largo(ruta);
            adjuntar(ruta);
        }
    }
}

static void menu_adjuntar(void)
{
    OPENFILENAME ofn;
    char *buf = (char *)calloc(1, 16384);
    char ruta[MAX_PATH];
    char *p;

    if (!buf) {
        return;
    }
    memset(&ofn, 0, sizeof(ofn));
    ofn.lStructSize = OPENFILENAME_SIZE_VERSION_400;
    ofn.hwndOwner = g_ventana;
    ofn.lpstrFilter = T("Todos los ficheros (*.*)\0*.*\0");
    ofn.lpstrFile = buf;
    ofn.nMaxFile = 16384;
    ofn.lpstrTitle = T("Adjuntar ficheros para Claude");
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY |
                OFN_EXPLORER | OFN_ALLOWMULTISELECT;
    if (GetOpenFileName(&ofn)) {
        p = buf + strlen(buf) + 1;
        if (!*p) {
            adjuntar(buf); /* uno solo: ruta completa */
        } else {
            for (; *p; p += strlen(p) + 1) { /* carpeta\0uno\0otro\0\0 */
                snprintf(ruta, sizeof(ruta), "%s%s%s", buf,
                         buf[strlen(buf) - 1] == '\\' ? "" : "\\", p);
                adjuntar(ruta);
            }
        }
    }
    free(buf);
}

static void menu_subir(void)
{
    OPENFILENAME ofn;
    char fichero[MAX_PATH] = "";

    memset(&ofn, 0, sizeof(ofn));
    ofn.lStructSize = OPENFILENAME_SIZE_VERSION_400; /* el de Win9x */
    ofn.hwndOwner = g_ventana;
    ofn.lpstrFilter = T("Todos los ficheros (*.*)\0*.*\0");
    ofn.lpstrFile = fichero;
    ofn.nMaxFile = sizeof(fichero);
    ofn.lpstrTitle = T("Subir fichero al servidor");
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY |
                OFN_EXPLORER;
    if (GetOpenFileName(&ofn)) {
        transferir(1, fichero, nombre_fichero(fichero));
    }
}

static void menu_bajar(void)
{
    OPENFILENAME ofn;
    char remoto[MAX_PATH] = "";
    char fichero[MAX_PATH];

    GetWindowText(g_entrada, remoto, sizeof(remoto));
    if (!remoto[0] || remoto[0] == '/' || strchr(remoto, '\n')) {
        MessageBox(g_ventana,
                   T("Escribe en el cuadro de abajo la ruta del fichero en el "
                   "servidor (por ejemplo informe.txt) y vuelve a elegir "
                   "\"Bajar fichero\"."),
                   T("Bajar fichero"), MB_OK | MB_ICONINFORMATION);
        SetFocus(g_entrada);
        return;
    }
    lstrcpyn(fichero, nombre_fichero(remoto), sizeof(fichero));

    memset(&ofn, 0, sizeof(ofn));
    ofn.lStructSize = OPENFILENAME_SIZE_VERSION_400;
    ofn.hwndOwner = g_ventana;
    ofn.lpstrFilter = T("Todos los ficheros (*.*)\0*.*\0");
    ofn.lpstrFile = fichero;
    ofn.nMaxFile = sizeof(fichero);
    ofn.lpstrTitle = T("Guardar el fichero bajado como");
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY |
                OFN_EXPLORER;
    if (GetSaveFileName(&ofn)) {
        SetWindowText(g_entrada, "");
        transferir(0, fichero, remoto);
    }
}

static void menu_guardar(void)
{
    OPENFILENAME ofn;
    char fichero[MAX_PATH] = "CLAUDE.TXT";
    FILE *fp;
    char *texto;
    int n;

    memset(&ofn, 0, sizeof(ofn));
    ofn.lStructSize = OPENFILENAME_SIZE_VERSION_400;
    ofn.hwndOwner = g_ventana;
    ofn.lpstrFilter = T("Texto (*.txt)\0*.txt\0Todos los ficheros (*.*)\0*.*\0");
    ofn.lpstrFile = fichero;
    ofn.nMaxFile = sizeof(fichero);
    ofn.lpstrDefExt = "txt";
    ofn.lpstrTitle = T("Guardar la conversación");
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY |
                OFN_EXPLORER;
    if (!GetSaveFileName(&ofn)) {
        return;
    }
    n = GetWindowTextLength(g_chat);
    texto = (char *)malloc((size_t)n + 1);
    if (!texto) {
        return;
    }
    GetWindowText(g_chat, texto, n + 1);
    fp = fopen(fichero, "wb");
    if (fp) {
        char *c;
        /* RichEdit separa las líneas con \r solo */
        for (c = texto; *c; c++) {
            fputc(*c, fp);
            if (*c == '\r' && c[1] != '\n') {
                fputc('\n', fp);
            }
        }
        fclose(fp);
        ui_printf(T("[Conversación guardada en %s. La conversación entera, "
                  "sin recortar, está en %s%s]\n"),
                  fichero, g_dir, g_state.logpath);
    } else {
        MessageBox(g_ventana, T("No se pudo crear el fichero."), T("Guardar"),
                   MB_OK | MB_ICONERROR);
    }
    free(texto);
}

static void mostrar_comandos(void)
{
    ui_printf(T("\n"
              "Escribe tu mensaje y pulsa Intro. Mayús+Intro cambia de línea.\n"
              "También se pueden escribir estos comandos:\n"
              "  /conectar            empezar una sesión con Claude\n"
              "  /desconectar         terminarla\n"
              "  /estado              ver si estás conectado\n"
              "  /cuenta [NOMBRE]     ver o cambiar la cuenta de Claude\n"
              "  /subir LOCAL REMOTO  subir un fichero al servidor\n"
              "  /bajar REMOTO LOCAL  bajar un fichero del servidor\n"
              "  /prueba              probar el túnel\n"
              "  /borrar              borrar la conversación de la ventana\n"
              "  /ayuda               esta lista\n"
              "(Valen también los de ClaudeWin9x: /connect, /upload...)\n"
              "Los demás se los pasa a Claude Code, por ejemplo:\n"
              "  /model               ver el modelo; /model sonnet lo cambia\n"
              "  /advisor opus        activar el advisor (/advisor off lo quita)\n"
              "  /compact             resumir la conversación para seguir\n"
              "(También en el menú Claude.)\n\n"));
}

/* Separa "uno resto" en dos palabras; 0 si falta alguna */
static int dos_palabras(char *s, char **a, char **b)
{
    while (*s == ' ') {
        s++;
    }
    *a = s;
    while (*s && *s != ' ') {
        s++;
    }
    if (!*s) {
        return 0;
    }
    *s++ = '\0';
    while (*s == ' ') {
        s++;
    }
    *b = s;
    return **a && **b;
}

static int es_comando(const char *s, const char *es, const char *en)
{
    size_t n1 = strlen(es), n2 = strlen(en);
    return (_strnicmp(s, es, n1) == 0 && (s[n1] == ' ' || !s[n1])) ||
           (_strnicmp(s, en, n2) == 0 && (s[n2] == ' ' || !s[n2]));
}

/* Órdenes de Claude98. 0 si no es suya: entonces se le pasa a Claude Code
 * (/model, /advisor, /compact...) */
static int comando(char *s)
{
    char *a, *b;
    char *arg = strchr(s, ' ');

    if (arg) {
        arg++;
    }
    if (es_comando(s, "/conectar", "/connect")) {
        conectar();
    } else if (es_comando(s, "/desconectar", "/disconnect")) {
        desconectar(0);
    } else if (es_comando(s, "/cuenta", "/account")) {
        comando_cuenta(arg);
    } else if (es_comando(s, "/estado", "/state")) {
        char sid[64];
        copiar_sesion(sid, sizeof(sid));
        ui_printf(T("[%s%s. Servidor: %s; puertos locales %d, %d, %d]\n"),
                  sid[0] ? T("Conectado, sesión ") : T("Sin conectar"), sid,
                  g_tunel ? tunel_servidor() : g_state.server_ip,
                  g_state.server_port, g_state.download_port,
                  g_state.upload_port);
    } else if (es_comando(s, "/subir", "/upload")) {
        if (arg && dos_palabras(arg, &a, &b)) {
            transferir(1, a, b);
        } else {
            ui_printf(T("[Uso: /subir C:\\FICHERO.TXT fichero.txt]\n"));
        }
    } else if (es_comando(s, "/bajar", "/download")) {
        if (arg && dos_palabras(arg, &a, &b)) {
            transferir(0, b, a);
        } else {
            ui_printf(T("[Uso: /bajar fichero.txt C:\\FICHERO.TXT]\n"));
        }
    } else if (es_comando(s, "/prueba", "/test")) {
        if (g_tunel == 1) {
            en_hilo(hilo_probar, NULL);
        } else {
            ui_printf(T("[El túnel no está dentro de este programa]\n"));
        }
    } else if (es_comando(s, "/borrar", "/cls")) {
        SetWindowText(g_chat, "");
    } else if (es_comando(s, "/ayuda", "/help")) {
        mostrar_comandos();
    } else if (es_comando(s, "/salir", "/quit")) {
        PostMessage(g_ventana, WM_CLOSE, 0, 0);
    } else {
        return 0;
    }
    return 1;
}

static void mandar(char *u)
{
    InterlockedExchange(&g_esperando, 1);
    InterlockedExchange(&g_trabajando, 1);
    actualizar_estado();
    en_hilo(hilo_enviar, u);
}

/* Menú Claude: órdenes de Claude Code que cambian la sesión sobre la marcha
 * (no gastan cuota) */
typedef struct {
    const char *nombre;
    const char *orden;
} Opcion;

static const Opcion g_modelos[] = {
    {"&Opus (el más listo)", "/model opus"},
    {"&Sonnet (equilibrado)", "/model sonnet"},
    {"&Haiku (el más rápido y barato)", "/model haiku"},
    {"&Fable", "/model fable"},
    {"&Por defecto", "/model default"},
    {NULL, NULL}};

static const Opcion g_advisors[] = {
    {"&Desactivado", "/advisor off"},
    {"Con &Opus", "/advisor opus"},
    {"Con &Sonnet", "/advisor sonnet"},
    {"Con &Fable", "/advisor fable"},
    {NULL, NULL}};

static const Opcion g_esfuerzos[] = {
    {"&Bajo", "/effort low"},
    {"&Medio", "/effort medium"},
    {"&Alto", "/effort high"},
    {"&Muy alto", "/effort xhigh"},
    {"Má&ximo", "/effort max"},
    {"A&utomático", "/effort auto"},
    {NULL, NULL}};

static const Opcion g_ordenes[] = {
    {"&Uso de la cuota (/usage)", "/usage"},
    {"&Contexto ocupado (/context)", "/context"},
    {"&Resumir la conversación (/compact, gasta cuota)", "/compact"},
    {"Empe&zar de cero (/clear)", "/clear"},
    {"Es&tilo de respuesta (/output-style)", "/output-style"},
    {NULL, NULL}};

/* Lo que sale en el desplegable de "Otra orden" */
static const char *const g_lista_ordenes[] = {
    "/usage", "/context", "/compact", "/clear", "/model", "/advisor",
    "/effort high", "/output-style", "/mcp", "/config", "/init", "/review",
    "/security-review", NULL};

static void enviar(void);

/* Manda una orden a Claude sin perder lo que haya escrito en el cuadro */
static void orden_claude(const char *orden)
{
    int n = GetWindowTextLength(g_entrada);
    char *guardado;

    if (!conectado()) {
        ui_printf(T("[Primero hay que conectar (menú Sesión).]\n"));
        return;
    }
    guardado = (char *)malloc((size_t)n + 1);
    if (guardado) {
        GetWindowText(g_entrada, guardado, n + 1);
    }
    SetWindowText(g_entrada, orden);
    enviar();
    if (guardado) {
        SetWindowText(g_entrada, guardado);
        SendMessage(g_entrada, EM_SETSEL, n, n);
        free(guardado);
    }
}

static void orden_claude(const char *orden);

static BOOL CALLBACK dialogo_orden(HWND d, UINT m, WPARAM w, LPARAM l)
{
    static char *resultado;
    int i;

    switch (m) {
    case WM_INITDIALOG:
        resultado = (char *)l;
        traducir_dialogo(d);
        for (i = 0; g_lista_ordenes[i]; i++) {
            SendDlgItemMessage(d, IDC_ORDEN, CB_ADDSTRING, 0,
                               (LPARAM)g_lista_ordenes[i]);
        }
        SetDlgItemText(d, IDC_ORDEN, "/");
        SetFocus(GetDlgItem(d, IDC_ORDEN));
        SendDlgItemMessage(d, IDC_ORDEN, CB_SETEDITSEL, 0, MAKELPARAM(1, 1));
        return FALSE;
    case WM_COMMAND:
        if (LOWORD(w) == IDOK) {
            GetDlgItemText(d, IDC_ORDEN, resultado, 200);
            EndDialog(d, IDOK);
            return TRUE;
        }
        if (LOWORD(w) == IDCANCEL) {
            EndDialog(d, IDCANCEL);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

static void otra_orden(void)
{
    char o[200] = "";
    if (DialogBoxParam(g_inst, MAKEINTRESOURCE(IDD_ORDEN), g_ventana,
                       dialogo_orden, (LPARAM)o) == IDOK &&
        o[0] == '/' && o[1]) {
        orden_claude(o);
    }
}

static void enviar(void)
{
    if (InterlockedExchange(&g_2fa_parado, 0) && conectado()) {
        PostMessage(g_ventana, WM_APP_2FA, 0, 0); /* pedirlo otra vez */
    }
    int n = GetWindowTextLength(g_entrada);
    char *t, *eco, *u, *p;

    if (n <= 0) {
        return;
    }
    t = (char *)malloc((size_t)n + 1);
    if (!t) {
        return;
    }
    GetWindowText(g_entrada, t, n + 1);

    for (p = t; *p == ' ' || *p == '\r' || *p == '\n'; p++) {
    }
    if (!*p) {
        free(t);
        return;
    }
    if (*p == '/' && !strchr(p, '\n') && comando(p)) {
        SetWindowText(g_entrada, "");
        free(t);
        return;
    }
    if (!conectado()) {
        ui_printf(T("[No estás conectado. Elige Conectar en el menú Sesión.]\n"));
        free(t);
        return;
    }

    eco = (char *)malloc(strlen(t) + 8);
    if (eco) {
        char *c;
        sprintf(eco, "\n> %s\n", t);
        c = saltos_crlf(eco);
        if (c) {
            chat_anadir_como(c, 1);
            free(c);
        }
        free(eco);
    }
#if !ENVIAR_SALTOS
    for (p = t; *p; p++) {
        if (*p == '\r' || *p == '\n') {
            *p = ' ';
        }
    }
#endif
    u = ansi_a_utf8(t); /* lo que se escribe en Win98 llega en ANSI */
    free(t);
    if (!u) {
        return;
    }
    SetWindowText(g_entrada, "");
    if (g_transfiriendo) {
        /* Que Claude no busque un fichero que aún no ha llegado */
        if (g_pendiente) {
            char *junto = (char *)malloc(strlen(g_pendiente) + strlen(u) + 2);
            if (junto) {
                sprintf(junto, "%s %s", g_pendiente, u);
                free(g_pendiente);
                g_pendiente = junto;
            }
            free(u);
        } else {
            g_pendiente = u;
        }
        ui_printf(T("[Se lo mando a Claude en cuanto acaben de subir los "
                  "ficheros]\n"));
        return;
    }
    mandar(u);
}

typedef struct {
    const char *herramienta; /* ANSI */
    const char *entrada;     /* ANSI con CRLF */
} Permiso;

static BOOL CALLBACK permiso_proc(HWND d, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_INITDIALOG: {
        Permiso *p = (Permiso *)l;
        char t[300];
        traducir_dialogo(d);
        _snprintf(t, sizeof(t), T("Claude quiere usar la herramienta %s:"),
                  p->herramienta);
        t[sizeof(t) - 1] = '\0';
        SetDlgItemText(d, IDC_PERMISO_TEXTO, t);
        SetDlgItemText(d, IDC_PERMISO_ENTRADA, p->entrada);
        SendDlgItemMessage(d, IDC_PERMISO_ICONO, STM_SETICON,
                           (WPARAM)LoadIcon(NULL, IDI_QUESTION), 0);
        SetFocus(GetDlgItem(d, IDNO));
        return FALSE;
    }
    case WM_COMMAND:
        switch (LOWORD(w)) {
        case IDYES:
        case IDNO:
        case IDC_SI_A_TODO:
            EndDialog(d, LOWORD(w));
            return TRUE;
        case IDCANCEL:
            EndDialog(d, IDNO);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

static int preguntar(const char *herramienta, const char *entrada)
{
    char *h = utf8_a_ansi(herramienta);
    char *e = utf8_a_ansi(entrada ? entrada : "");
    char *e2 = e ? saltos_crlf(e) : NULL;
    Permiso p;
    int r = IDNO;

    if (h && e2) {
        if (strlen(e2) > 20000) {
            strcpy(e2 + 20000, "...");
        }
        p.herramienta = h;
        p.entrada = e2;
        FlashWindow(g_ventana, TRUE);
        MessageBeep(MB_ICONQUESTION);
        r = DialogBoxParam(g_inst, MAKEINTRESOURCE(IDD_PERMISO), g_ventana,
                           (DLGPROC)permiso_proc, (LPARAM)&p);
        if (r == IDC_SI_A_TODO) {
            permitir_todo(1, 0);
        }
    }
    free(h);
    free(e);
    free(e2);
    return r == IDYES || r == IDC_SI_A_TODO;
}

/* Prepara la conexión según la configuración: arranca el túnel o, en modo
 * directo, apunta al servidor. 0 si falta configurarla. */
/* pimssl.dll saca su aleatoriedad de CryptoAPI si la hay; sin ella solo
 * tiene relojes, y el cifrado del túnel queda débil */
static int hay_cryptoapi(void)
{
    typedef BOOL(WINAPI * Adquirir)(HCRYPTPROV *, LPCSTR, LPCSTR, DWORD, DWORD);
    typedef BOOL(WINAPI * Soltar)(HCRYPTPROV, DWORD);
    HMODULE m = LoadLibrary("ADVAPI32.DLL");
    Adquirir a;
    Soltar r;
    HCRYPTPROV p;
    int ok = 0;

    if (!m) {
        return 0;
    }
    a = (Adquirir)GetProcAddress(m, "CryptAcquireContextA");
    r = (Soltar)GetProcAddress(m, "CryptReleaseContext");
    if (a && r && a(&p, NULL, NULL, PROV_RSA_FULL, CRYPT_VERIFYCONTEXT)) {
        r(p, 0);
        ok = 1;
    }
    FreeLibrary(m);
    return ok;
}

static int iniciar_conexion(void)
{
    char ruta[MAX_PATH + 16];
    int p;

    conexion_leer(g_dir, &g_conexion);
    if (!conexion_completa(&g_conexion)) {
        return 0;
    }
    cargar_2fa();
    snprintf(ruta, sizeof(ruta), "%sclient.ini", g_dir);
    g_callar = 1;
    config_load(ruta);
    g_callar = 0;

    if (g_conexion.directo) {
        g_tunel = 0;
        lstrcpyn(g_state.server_ip, g_conexion.servidor,
                 sizeof(g_state.server_ip));
    } else {
        if (!hay_cryptoapi()) {
            ui_printf(T("[AVISO: este Windows no tiene CryptoAPI (el proveedor "
                      "criptográfico de Microsoft). El túnel funciona, pero "
                      "su cifrado es más débil. Se arregla instalando "
                      "Internet Explorer 5 o posterior.]\n"));
        }
        /* El túnel: o lo abrimos aquí, o ya hay un tunel98.exe aparte */
        InterlockedExchange(&g_tunel_al_chat, 1);
        tunel_aviso = aviso_tunel;
        g_tunel = tunel_arrancar();
        InterlockedExchange(&g_tunel_al_chat, 0);
        if (g_tunel) {
            strcpy(g_state.server_ip, "127.0.0.1");
            if ((p = tunel_puerto("api.")) != 0) {
                g_state.server_port = p;
            }
            if ((p = tunel_puerto("dl.")) != 0) {
                g_state.download_port = p;
            }
            if ((p = tunel_puerto("up.")) != 0) {
                g_state.upload_port = p;
            }
        } else {
            ui_printf(T("[El túnel no ha arrancado: revisa la configuración "
                      "(Sesión > Configuración) y tunel98.log en %s]\n"),
                      g_dir);
        }
    }
    g_iniciada = 1;
    return 1;
}

static int g_reiniciar;

static void configurar(void)
{
    Conexion c;
    char error[MAX_PATH * 2 + 64];
    int habia_tunel = g_iniciada && !g_conexion.directo && g_tunel;

    conexion_leer(g_dir, &c);
    if (!conexion_dialogo(g_ventana, g_inst, &c)) {
        if (!g_iniciada) {
            ui_printf(T("[Sin configurar. Cuando quieras: Sesión > "
                      "Configuración.]\n"));
        }
        return;
    }
    if (conexion_guardar(g_dir, &c, error, sizeof(error)) < 0) {
        MessageBox(g_ventana, error, T("Configuración"), MB_OK | MB_ICONERROR);
        return;
    }
    {
        char r[300];
        conexion_resumen(&c, r, sizeof(r));
        ui_printf(T("[Configuración guardada: %s]\n"), r);
    }
    if (!g_iniciada || (!habia_tunel && c.directo && !conectado())) {
        /* Nada en marcha que cambiar: se aplica ya */
        g_iniciada = 0;
        if (iniciar_conexion()) {
            actualizar_estado();
            conectar();
        }
        actualizar_estado();
        return;
    }
    /* El túnel no se puede rearrancar dentro del mismo programa */
    if (MessageBox(g_ventana,
                   T("Para usar la nueva configuración hay que reiniciar "
                   "Claude98.\n\n¿Reiniciarlo ahora?"),
                   T("Configuración"), MB_YESNO | MB_ICONQUESTION) == IDYES) {
        g_reiniciar = 1;
        PostMessage(g_ventana, WM_CLOSE, 0, 0);
    }
}

/* Ayuda > Idioma: n = -1 (el de Windows), IDIOMA_ES, _EN o _FR */
static void cambiar_idioma(int n)
{
    char ini[MAX_PATH + 16];
    int antes = g_idioma;

    snprintf(ini, sizeof(ini), "%sclient.ini", g_dir);
    idioma_guardar(ini, n);
    idioma_elegir(ini);
    if (g_idioma == antes) {
        return;
    }
    if (MessageBox(g_ventana,
                   g_idioma == IDIOMA_EN
                       ? "Claude98 has to restart to change the language.\n\n"
                         "Restart it now?"
                   : g_idioma == IDIOMA_FR
                       ? "Claude98 doit redémarrer pour changer de langue.\n\n"
                         "Le redémarrer maintenant ?"
                       : "Para cambiar de idioma hay que reiniciar Claude98.\n\n"
                         "¿Reiniciarlo ahora?",
                   "Claude98", MB_YESNO | MB_ICONQUESTION) == IDYES) {
        g_reiniciar = 1;
        PostMessage(g_ventana, WM_CLOSE, 0, 0);
    }
}

static LRESULT CALLBACK entrada_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    int mayus = GetKeyState(VK_SHIFT) & 0x8000;

    if (m == WM_KEYDOWN && w == VK_RETURN && !mayus) {
        enviar();
        return 0;
    }
    if (m == WM_CHAR && (w == '\r' || w == '\n') && !mayus) {
        return 0; /* que no suene ni meta un salto */
    }
    return CallWindowProc(g_entrada_orig, h, m, w, l);
}

/* El reloj de arena animado de Windows (si está) mientras Claude trabaja.
 * El .ANI se lee a mano (RIFF "ACON": anih, rate, seq, LIST fram de iconos)
 * y cada fotograma se vuelve un HICON: DrawIconEx no anima en todas partes */
#define MAX_FOTOGRAMAS 64
static HWND g_reloj;
static HICON g_fotos[MAX_FOTOGRAMAS];
static int g_num_fotos;
static int g_secuencia[MAX_FOTOGRAMAS]; /* orden de fotogramas */
static int g_ritmo[MAX_FOTOGRAMAS];     /* duración de cada paso, 1/60 s */
static int g_num_pasos;
static int g_paso_reloj;
static int g_reloj_visible;

static DWORD leer32(const BYTE *p)
{
    return p[0] | (p[1] << 8) | (p[2] << 16) | ((DWORD)p[3] << 24);
}

/* Un fichero .ico/.cur entero -> HICON con su primera imagen */
static HICON icono_de(const BYTE *d, DWORD n)
{
    DWORD tam, pos;
    if (n < 22 || d[0] || d[1] || (d[2] != 1 && d[2] != 2)) {
        return NULL;
    }
    tam = leer32(d + 6 + 8);
    pos = leer32(d + 6 + 12);
    if (pos > n || tam > n - pos) {
        return NULL;
    }
    return CreateIconFromResourceEx((BYTE *)d + pos, tam, TRUE, 0x00030000, 32,
                                    32, 0);
}

static void leer_ani(const BYTE *d, DWORD n)
{
    DWORD pos = 12, ritmo_defecto = 10;
    const BYTE *rate = NULL, *seq = NULL;
    DWORD n_rate = 0, n_seq = 0;
    int i;

    if (n < 12 || memcmp(d, "RIFF", 4) || memcmp(d + 8, "ACON", 4)) {
        return;
    }
    while (pos + 8 <= n) {
        const BYTE *id = d + pos;
        DWORD tam = leer32(d + pos + 4);
        const BYTE *c = d + pos + 8;
        if (tam > n - pos - 8) {
            break;
        }
        if (!memcmp(id, "anih", 4) && tam >= 36) {
            ritmo_defecto = leer32(c + 28) ? leer32(c + 28) : 10;
        } else if (!memcmp(id, "rate", 4)) {
            rate = c;
            n_rate = tam / 4;
        } else if (!memcmp(id, "seq ", 4)) {
            seq = c;
            n_seq = tam / 4;
        } else if (!memcmp(id, "LIST", 4) && tam >= 4 &&
                   !memcmp(c, "fram", 4)) {
            DWORD p = 4;
            while (p + 8 <= tam && g_num_fotos < MAX_FOTOGRAMAS) {
                DWORD t = leer32(c + p + 4);
                if (t > tam - p - 8) {
                    break;
                }
                if (!memcmp(c + p, "icon", 4)) {
                    HICON h = icono_de(c + p + 8, t);
                    if (h) {
                        g_fotos[g_num_fotos++] = h;
                    }
                }
                p += 8 + t + (t & 1);
            }
        }
        pos += 8 + tam + (tam & 1);
    }
    g_num_pasos = seq ? (int)n_seq : g_num_fotos;
    if (g_num_pasos > MAX_FOTOGRAMAS) {
        g_num_pasos = MAX_FOTOGRAMAS;
    }
    for (i = 0; i < g_num_pasos; i++) {
        DWORD f = seq ? leer32(seq + 4 * i) : (DWORD)i;
        DWORD r = (rate && (DWORD)i < n_rate) ? leer32(rate + 4 * i)
                                              : ritmo_defecto;
        g_secuencia[i] = f < (DWORD)g_num_fotos ? (int)f : 0;
        g_ritmo[i] = r ? (int)r : 1;
    }
}

static void cargar_reloj(void)
{
    static const char *nombres[] = {"HOURGLAS.ANI", "Hourglass.ani",
                                    "BUSY_L.ANI", NULL};
    char ruta[MAX_PATH];
    UINT n = GetWindowsDirectory(ruta, MAX_PATH - 32);
    int i;

    if (!n || n >= MAX_PATH - 32) {
        return;
    }
    for (i = 0; nombres[i] && !g_num_fotos; i++) {
        HANDLE f;
        DWORD tam, leido = 0;
        BYTE *d;

        snprintf(ruta + n, MAX_PATH - n, "%sCursors\\%s",
                 ruta[n - 1] == '\\' ? "" : "\\", nombres[i]);
        f = CreateFile(ruta, GENERIC_READ, FILE_SHARE_READ, NULL,
                       OPEN_EXISTING, 0, NULL);
        if (f == INVALID_HANDLE_VALUE) {
            continue;
        }
        tam = GetFileSize(f, NULL);
        d = (tam > 0 && tam < 1024 * 1024) ? (BYTE *)malloc(tam) : NULL;
        if (d && ReadFile(f, d, tam, &leido, NULL) && leido == tam) {
            leer_ani(d, tam);
        }
        free(d);
        CloseHandle(f);
    }
    if (!g_num_pasos) {
        g_num_fotos = 0;
    }
}

static void pintar_reloj(const DRAWITEMSTRUCT *d)
{
    FillRect(d->hDC, &d->rcItem, GetSysColorBrush(COLOR_BTNFACE));
    if (g_num_fotos && g_reloj_visible) {
        DrawIconEx(d->hDC, d->rcItem.left, d->rcItem.top,
                   g_fotos[g_secuencia[g_paso_reloj]], 32, 32, 0, NULL,
                   DI_NORMAL);
    }
}

static void siguiente_paso(void)
{
    SetTimer(g_ventana, ID_TEMPORIZADOR_RELOJ,
             (UINT)g_ritmo[g_paso_reloj] * 1000 / 60, NULL);
}

static void reloj_en_marcha(int si)
{
    if (!g_reloj || si == g_reloj_visible) {
        return;
    }
    g_reloj_visible = si;
    g_paso_reloj = 0;
    if (si) {
        siguiente_paso();
    } else {
        KillTimer(g_ventana, ID_TEMPORIZADOR_RELOJ);
    }
    InvalidateRect(g_reloj, NULL, FALSE);
}

static void colocar(int ancho, int alto)
{
    RECT r;
    int alto_barra, partes[3];
    const int m = 4, alto_entrada = 58, ancho_boton = 92;
    int y_entrada;

    SendMessage(g_barra, WM_SIZE, 0, 0);
    GetWindowRect(g_barra, &r);
    alto_barra = r.bottom - r.top;
    partes[0] = ancho * 3 / 10;
    partes[1] = ancho * 6 / 10;
    partes[2] = -1;
    SendMessage(g_barra, SB_SETPARTS, 3, (LPARAM)partes);

    y_entrada = alto - alto_barra - m - alto_entrada;
    MoveWindow(g_chat, m, m, ancho - 2 * m, y_entrada - 2 * m, TRUE);
    {
        int hueco = g_reloj ? 32 + m : 0;
        MoveWindow(g_entrada, m, y_entrada, ancho - 3 * m - ancho_boton - hueco,
                   alto_entrada, TRUE);
        if (g_reloj) {
            MoveWindow(g_reloj, ancho - 2 * m - ancho_boton - 32,
                       y_entrada + (alto_entrada - 32) / 2, 32, 32, TRUE);
        }
    }
    MoveWindow(g_enviar, ancho - m - ancho_boton, y_entrada, ancho_boton,
               alto_entrada - 24, TRUE);
    MoveWindow(g_permitir, ancho - m - ancho_boton, y_entrada + alto_entrada - 22,
               ancho_boton, 22, TRUE);
}

/* ---- Cuentas de Claude ------------------------------------------------ */

static int nombre_cuenta_valido(const char *s)
{
    size_t n = strlen(s), i;
    if (n < 1 || n >= CUENTA_LARGO) {
        return 0;
    }
    for (i = 0; i < n; i++) {
        char c = s[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '-' || c == '_')) {
            return 0;
        }
    }
    return 1;
}

/* "casa, trabajo" -> nombres. Devuelve cuántos no valen (malos o de más);
 * en *malo, el primero de ellos */
static int separar_cuentas(const char *lista, char nombres[][CUENTA_LARGO],
                           int *n, char *malo, int tam_malo)
{
    char copia[512];
    char *p;
    int malos = 0, i, repetido;

    *n = 0;
    if (malo) {
        malo[0] = '\0';
    }
    lstrcpyn(copia, lista, sizeof(copia));
    for (p = strtok(copia, ", ;\t"); p; p = strtok(NULL, ", ;\t")) {
        repetido = 0;
        for (i = 0; i < *n; i++) {
            repetido |= strcmp(nombres[i], p) == 0;
        }
        if (repetido) {
            continue;
        }
        if (!nombre_cuenta_valido(p) || *n >= CUENTAS_MAX) {
            if (malos++ == 0 && malo) {
                lstrcpyn(malo, p, tam_malo);
            }
            continue;
        }
        lstrcpyn(nombres[(*n)++], p, CUENTA_LARGO);
    }
    return malos;
}

static int buscar_cuenta(const char *nombre)
{
    int i;
    for (i = 0; i < g_num_cuentas; i++) {
        if (strcmp(g_cuentas[i], nombre) == 0) {
            return i;
        }
    }
    return -1;
}

static void cargar_cuentas(const char *ini)
{
    char lista[512];
    GetPrivateProfileString("claude98", "cuentas", "", lista, sizeof(lista), ini);
    separar_cuentas(lista, g_cuentas, &g_num_cuentas, NULL, 0);
    GetPrivateProfileString("claude98", "cuenta", "", g_cuenta, sizeof(g_cuenta),
                            ini);
    if (buscar_cuenta(g_cuenta) < 0) {
        g_cuenta[0] = '\0';
    }
}

static void guardar_cuentas(void)
{
    char ini[MAX_PATH + 16];
    char lista[CUENTAS_MAX * (CUENTA_LARGO + 1) + 1] = "";
    int i;

    for (i = 0; i < g_num_cuentas; i++) {
        if (i) {
            lstrcat(lista, ",");
        }
        lstrcat(lista, g_cuentas[i]);
    }
    snprintf(ini, sizeof(ini), "%sclient.ini", g_dir);
    WritePrivateProfileString("claude98", "cuentas", lista, ini);
    WritePrivateProfileString("claude98", "cuenta", g_cuenta, ini);
    WritePrivateProfileString(NULL, NULL, NULL, ini);
}

static void rellenar_menu_cuenta(void)
{
    char t[CUENTA_LARGO + 8];
    int i;

    while (GetMenuItemCount(g_menu_cuenta) > 0) {
        DeleteMenu(g_menu_cuenta, 0, MF_BYPOSITION);
    }
    AppendMenu(g_menu_cuenta, MF_STRING | (g_cuenta[0] ? 0 : MF_CHECKED),
               IDM_CUENTA, T("La del &servidor (sin elegir)"));
    for (i = 0; i < g_num_cuentas; i++) {
        snprintf(t, sizeof(t), "&%d %s", i + 1, g_cuentas[i]);
        AppendMenu(g_menu_cuenta,
                   MF_STRING | (strcmp(g_cuenta, g_cuentas[i]) ? 0 : MF_CHECKED),
                   IDM_CUENTA + 1 + i, t);
    }
    AppendMenu(g_menu_cuenta, MF_SEPARATOR, 0, NULL);
    AppendMenu(g_menu_cuenta, MF_STRING, IDM_CUENTAS_NOMBRES,
               T("&Nombres de las cuentas..."));
}

/* nombre "" = la del servidor */
static void elegir_cuenta(const char *nombre)
{
    int con = conectado();

    if (strcmp(nombre, g_cuenta) == 0) {
        if (!con) {
            conectar();
        }
        return;
    }
    if (g_ocupado) {
        ui_printf(T("[Espera a que acabe de conectar o desconectar]\n"));
        return;
    }
    if (con && MessageBox(g_ventana,
                          T("Para cambiar de cuenta hay que cerrar esta sesión "
                            "y abrir otra: Claude empezará de cero (lo que ves "
                            "en la ventana se queda).\n\n¿Cambiar ahora?"),
                          T("Cuenta de Claude"),
                          MB_YESNO | MB_ICONQUESTION) != IDYES) {
        return;
    }
    lstrcpyn(g_cuenta, nombre, sizeof(g_cuenta));
    guardar_cuentas();
    rellenar_menu_cuenta();
    if (!con) {
        if (g_cuenta[0]) {
            ui_printf(T("[Cuenta: %s]\n"), g_cuenta);
        } else {
            ui_printf(T("[Cuenta: la del servidor]\n"));
        }
        if (g_iniciada) {
            conectar();
        }
        return;
    }
    if (InterlockedExchange(&g_ocupado, 1)) {
        return;
    }
    actualizar_estado();
    en_hilo(hilo_reconectar, NULL);
}

static BOOL CALLBACK dialogo_cuentas(HWND d, UINT m, WPARAM w, LPARAM l)
{
    char lista[512];
    char nombres[CUENTAS_MAX][CUENTA_LARGO];
    char malo[64], aviso[300];
    int n, i;

    (void)l;
    switch (m) {
    case WM_INITDIALOG:
        traducir_dialogo(d);
        lista[0] = '\0';
        for (i = 0; i < g_num_cuentas; i++) {
            if (i) {
                lstrcat(lista, ", ");
            }
            lstrcat(lista, g_cuentas[i]);
        }
        SetDlgItemText(d, IDC_CUENTAS, lista);
        SendDlgItemMessage(d, IDC_CUENTAS, EM_LIMITTEXT, sizeof(lista) - 1, 0);
        SetFocus(GetDlgItem(d, IDC_CUENTAS));
        SendDlgItemMessage(d, IDC_CUENTAS, EM_SETSEL, 0, -1);
        return FALSE;
    case WM_COMMAND:
        if (LOWORD(w) == IDOK) {
            GetDlgItemText(d, IDC_CUENTAS, lista, sizeof(lista));
            if (separar_cuentas(lista, nombres, &n, malo, sizeof(malo))) {
                if (n >= CUENTAS_MAX && nombre_cuenta_valido(malo)) {
                    snprintf(aviso, sizeof(aviso), T("Como mucho %d cuentas."),
                             CUENTAS_MAX);
                } else {
                    snprintf(aviso, sizeof(aviso),
                             T("\"%s\" no vale como nombre: solo letras sin "
                               "acentos, números, - y _ (hasta 32)."),
                             malo);
                }
                MessageBox(d, aviso, T("Cuenta de Claude"),
                           MB_OK | MB_ICONEXCLAMATION);
                SetFocus(GetDlgItem(d, IDC_CUENTAS));
                return TRUE;
            }
            g_num_cuentas = n;
            memcpy(g_cuentas, nombres, sizeof(nombres));
            if (buscar_cuenta(g_cuenta) < 0) {
                g_cuenta[0] = '\0';
            }
            guardar_cuentas();
            rellenar_menu_cuenta();
            EndDialog(d, IDOK);
            return TRUE;
        }
        if (LOWORD(w) == IDCANCEL) {
            EndDialog(d, IDCANCEL);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

static void nombres_cuentas(void)
{
    DialogBoxParam(g_inst, MAKEINTRESOURCE(IDD_CUENTAS), g_ventana,
                   dialogo_cuentas, 0);
}

/* /cuenta [NOMBRE | -] */
static void comando_cuenta(const char *arg)
{
    char lista[CUENTAS_MAX * (CUENTA_LARGO + 2) + 1] = "";
    int i;

    while (arg && *arg == ' ') {
        arg++;
    }
    if (arg && *arg) {
        if (strcmp(arg, "-") == 0) {
            elegir_cuenta("");
        } else if (buscar_cuenta(arg) >= 0) {
            elegir_cuenta(arg);
        } else {
            ui_printf(T("[No hay ninguna cuenta \"%s\". Se añaden en Sesión > "
                        "Cuenta de Claude > Nombres de las cuentas.]\n"),
                      arg);
        }
        return;
    }
    for (i = 0; i < g_num_cuentas; i++) {
        if (i) {
            lstrcat(lista, ", ");
        }
        lstrcat(lista, g_cuentas[i]);
    }
    ui_printf(T("[Cuenta: %s. Hay: %s]\n"),
              g_cuenta[0] ? g_cuenta : T("la del servidor"),
              lista[0] ? lista : T("ninguna más (Sesión > Cuenta de Claude)"));
}

static HMENU crear_menu(void)
{
    HMENU barra = CreateMenu();
    HMENU sesion = CreatePopupMenu();
    HMENU ficheros = CreatePopupMenu();
    HMENU ayuda = CreatePopupMenu();
    HMENU claude = CreatePopupMenu();
    HMENU modelo = CreatePopupMenu();
    HMENU advisor = CreatePopupMenu();
    HMENU idioma = CreatePopupMenu();
    HMENU esfuerzo = CreatePopupMenu();
    HMENU ver = CreatePopupMenu();
    int i;

    AppendMenu(sesion, MF_STRING, IDM_CONECTAR, T("&Conectar"));
    AppendMenu(sesion, MF_STRING, IDM_DESCONECTAR, T("&Desconectar"));
    AppendMenu(sesion, MF_SEPARATOR, 0, NULL);
    AppendMenu(sesion, MF_STRING, IDM_PERMITIR, T("Permitir &todo sin preguntar"));
    AppendMenu(sesion, MF_SEPARATOR, 0, NULL);
    g_menu_cuenta = CreatePopupMenu();
    rellenar_menu_cuenta();
    AppendMenu(sesion, MF_POPUP, (UINT_PTR)g_menu_cuenta, T("C&uenta de Claude"));
    AppendMenu(sesion, MF_SEPARATOR, 0, NULL);
    AppendMenu(sesion, MF_STRING, IDM_CONFIGURAR, T("Con&figuración..."));
    AppendMenu(sesion, MF_STRING, IDM_PROBAR, T("&Probar el túnel"));
    AppendMenu(sesion, MF_SEPARATOR, 0, NULL);
    AppendMenu(sesion, MF_STRING, IDM_SALIR, T("&Salir"));
    AppendMenu(ficheros, MF_STRING, IDM_ADJUNTAR,
               T("&Adjuntar ficheros para Claude..."));
    AppendMenu(ficheros, MF_SEPARATOR, 0, NULL);
    AppendMenu(ficheros, MF_STRING, IDM_SUBIR, T("&Subir fichero al servidor..."));
    AppendMenu(ficheros, MF_STRING, IDM_BAJAR, T("&Bajar fichero del servidor..."));
    AppendMenu(ficheros, MF_SEPARATOR, 0, NULL);
    AppendMenu(ficheros, MF_STRING, IDM_GUARDAR, T("&Guardar la conversación..."));
    AppendMenu(ficheros, MF_STRING, IDM_BORRAR, T("Bo&rrar la conversación"));
    AppendMenu(ayuda, MF_STRING, IDM_COMANDOS, T("&Comandos"));
    AppendMenu(ayuda, MF_STRING, IDM_ACERCA, T("&Acerca de Claude98"));
    AppendMenu(barra, MF_POPUP, (UINT_PTR)sesion, T("&Sesión"));
    AppendMenu(barra, MF_POPUP, (UINT_PTR)ficheros, T("&Ficheros"));
    for (i = 0; g_modelos[i].nombre; i++) {
        AppendMenu(modelo, MF_STRING, IDM_MODELO + i, T(g_modelos[i].nombre));
    }
    for (i = 0; g_advisors[i].nombre; i++) {
        AppendMenu(advisor, MF_STRING, IDM_ADVISOR + i,
                   T(g_advisors[i].nombre));
    }
    AppendMenu(claude, MF_POPUP, (UINT_PTR)modelo, T("&Modelo"));
    AppendMenu(claude, MF_POPUP, (UINT_PTR)advisor, "&Advisor");
    for (i = 0; g_esfuerzos[i].nombre; i++) {
        AppendMenu(esfuerzo, MF_STRING, IDM_ESFUERZO + i,
                   T(g_esfuerzos[i].nombre));
    }
    AppendMenu(claude, MF_POPUP, (UINT_PTR)esfuerzo, T("&Esfuerzo"));
    AppendMenu(claude, MF_STRING, IDM_MODELO_VER, T("&Ver el modelo actual"));
    AppendMenu(claude, MF_SEPARATOR, 0, NULL);
    for (i = 0; g_ordenes[i].nombre; i++) {
        AppendMenu(claude, MF_STRING, IDM_ORDEN_CLAUDE + i,
                   T(g_ordenes[i].nombre));
    }
    AppendMenu(claude, MF_SEPARATOR, 0, NULL);
    AppendMenu(claude, MF_STRING, IDM_OTRA_ORDEN, T("&Otra orden..."));
    AppendMenu(barra, MF_POPUP, (UINT_PTR)claude, "&Claude");
    AppendMenu(ver, MF_STRING | (g_formato ? MF_CHECKED : 0), IDM_FORMATO,
               T("&Texto con formato (si no, letra de ancho fijo)"));
    AppendMenu(barra, MF_POPUP, (UINT_PTR)ver, T("&Ver"));
    AppendMenu(idioma, MF_STRING, IDM_IDIOMA, T("El de &Windows"));
    AppendMenu(idioma, MF_SEPARATOR, 0, NULL);
    AppendMenu(idioma, MF_STRING, IDM_IDIOMA + 1 + IDIOMA_ES, "&Español");
    AppendMenu(idioma, MF_STRING, IDM_IDIOMA + 1 + IDIOMA_EN, "E&nglish");
    AppendMenu(idioma, MF_STRING, IDM_IDIOMA + 1 + IDIOMA_FR, "&Français");
    CheckMenuItem(idioma, IDM_IDIOMA + 1 + g_idioma, MF_CHECKED);
    AppendMenu(ayuda, MF_SEPARATOR, 0, NULL);
    AppendMenu(ayuda, MF_POPUP, (UINT_PTR)idioma,
               T("&Idioma / Language / Langue"));
    AppendMenu(barra, MF_POPUP, (UINT_PTR)ayuda, T("A&yuda"));
    return barra;
}

static LRESULT CALLBACK ventana_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_CREATE: {
        HINSTANCE inst = ((LPCREATESTRUCT)l)->hInstance;
        HFONT gui = (HFONT)GetStockObject(DEFAULT_GUI_FONT);

        g_chat = formato_crear(h, inst, ID_CHAT, g_formato);
        g_entrada = CreateWindowEx(WS_EX_CLIENTEDGE, "EDIT", "",
                                   WS_CHILD | WS_VISIBLE | WS_VSCROLL |
                                       ES_MULTILINE | ES_AUTOVSCROLL |
                                       ES_WANTRETURN,
                                   0, 0, 0, 0, h, (HMENU)ID_ENTRADA, inst,
                                   NULL);
        g_enviar = CreateWindow("BUTTON", T("Enviar"),
                                WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON, 0, 0,
                                0, 0, h, (HMENU)ID_ENVIAR, inst, NULL);
        g_permitir = CreateWindow("BUTTON", T("Permitir todo"),
                                  WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX |
                                      BS_PUSHLIKE,
                                  0, 0, 0, 0, h, (HMENU)ID_PERMITIR, inst, NULL);
        cargar_reloj();
        if (g_num_fotos) {
            g_reloj = CreateWindow("STATIC", "",
                                   WS_CHILD | WS_VISIBLE | SS_OWNERDRAW, 0, 0,
                                   32, 32, h, (HMENU)ID_RELOJ, inst, NULL);
        }
        g_barra = CreateStatusWindow(WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP,
                                     "", h, ID_ESTADO);

        /* Letra de ancho fijo: Claude escribe código y tablas */
        g_letra_chat = CreateFont(-13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                  ANSI_CHARSET, OUT_DEFAULT_PRECIS,
                                  CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY,
                                  FIXED_PITCH | FF_MODERN, "Courier New");
        if (!formato_activo()) {
            SendMessage(g_chat, WM_SETFONT,
                        (WPARAM)(g_letra_chat ? g_letra_chat : gui), FALSE);
            SendMessage(g_chat, EM_SETLIMITTEXT, 0xFFFF, 0);
        }
        SendMessage(g_entrada, WM_SETFONT, (WPARAM)gui, FALSE);
        SendMessage(g_entrada, EM_SETLIMITTEXT, 8000, 0);
        SendMessage(g_enviar, WM_SETFONT, (WPARAM)gui, FALSE);
        SendMessage(g_permitir, WM_SETFONT, (WPARAM)gui, FALSE);
        g_entrada_orig = (WNDPROC)SetWindowLong(g_entrada, GWL_WNDPROC,
                                                (LONG)entrada_proc);
        return 0;
    }
    case WM_SIZE:
        colocar(LOWORD(l), HIWORD(l));
        return 0;
    case WM_SETFOCUS:
        SetFocus(g_entrada);
        return 0;
    case WM_CTLCOLORSTATIC:
        /* El chat es de solo lectura, pero mejor en blanco que en gris */
        if ((HWND)l == g_chat) {
            SetBkColor((HDC)w, GetSysColor(COLOR_WINDOW));
            SetTextColor((HDC)w, GetSysColor(COLOR_WINDOWTEXT));
            return (LRESULT)GetSysColorBrush(COLOR_WINDOW);
        }
        break;
    case WM_COMMAND:
        if (LOWORD(w) >= IDM_MODELO && LOWORD(w) < IDM_MODELO + 10) {
            orden_claude(g_modelos[LOWORD(w) - IDM_MODELO].orden);
            return 0;
        }
        if (LOWORD(w) >= IDM_ESFUERZO && LOWORD(w) < IDM_ESFUERZO + 10) {
            orden_claude(g_esfuerzos[LOWORD(w) - IDM_ESFUERZO].orden);
            return 0;
        }
        if (LOWORD(w) >= IDM_ORDEN_CLAUDE && LOWORD(w) < IDM_OTRA_ORDEN) {
            orden_claude(g_ordenes[LOWORD(w) - IDM_ORDEN_CLAUDE].orden);
            return 0;
        }
        if (LOWORD(w) == IDM_FORMATO) {
            char ini[MAX_PATH + 16];
            snprintf(ini, sizeof(ini), "%sclient.ini", g_dir);
            WritePrivateProfileString("claude98", "formato",
                                      g_formato ? "0" : "1", ini);
            WritePrivateProfileString(NULL, NULL, NULL, ini);
            if (MessageBox(h, T("Para cambiar la letra del chat hay que "
                                "reiniciar Claude98.\n\n¿Reiniciarlo ahora?"),
                           "Claude98", MB_YESNO | MB_ICONQUESTION) == IDYES) {
                g_reiniciar = 1;
                PostMessage(h, WM_CLOSE, 0, 0);
            }
            return 0;
        }
        if (LOWORD(w) == IDM_OTRA_ORDEN) {
            otra_orden();
            return 0;
        }
        if (LOWORD(w) >= IDM_CUENTA && LOWORD(w) <= IDM_CUENTA + CUENTAS_MAX) {
            int i = (int)LOWORD(w) - IDM_CUENTA - 1;
            elegir_cuenta(i >= 0 && i < g_num_cuentas ? g_cuentas[i] : "");
            return 0;
        }
        if (LOWORD(w) == IDM_CUENTAS_NOMBRES) {
            nombres_cuentas();
            return 0;
        }
        if (LOWORD(w) >= IDM_IDIOMA && LOWORD(w) <= IDM_IDIOMA + 3) {
            cambiar_idioma((int)LOWORD(w) - IDM_IDIOMA - 1);
            return 0;
        }
        if (LOWORD(w) >= IDM_ADVISOR && LOWORD(w) < IDM_ADVISOR + 10) {
            orden_claude(g_advisors[LOWORD(w) - IDM_ADVISOR].orden);
            return 0;
        }
        switch (LOWORD(w)) {
        case ID_ENVIAR:
            enviar();
            SetFocus(g_entrada);
            return 0;
        case IDM_CONECTAR:
            conectar();
            return 0;
        case IDM_DESCONECTAR:
            desconectar(0);
            return 0;
        case IDM_PROBAR:
            en_hilo(hilo_probar, NULL);
            return 0;
        case ID_PERMITIR:
            /* BS_AUTOCHECKBOX ya ha cambiado su marca: decide permitir_todo */
            permitir_todo(SendMessage(g_permitir, BM_GETCHECK, 0, 0) ==
                              BST_CHECKED,
                          1);
            SetFocus(g_entrada);
            return 0;
        case IDM_PERMITIR:
            permitir_todo(!g_state.skip_permissions, 1);
            return 0;
        case IDM_CONFIGURAR:
            configurar();
            return 0;
        case IDM_SALIR:
            PostMessage(h, WM_CLOSE, 0, 0);
            return 0;
        case IDM_MODELO_VER:
            orden_claude("/model");
            return 0;
        case IDM_ADJUNTAR:
            menu_adjuntar();
            return 0;
        case IDM_SUBIR:
            menu_subir();
            return 0;
        case IDM_BAJAR:
            menu_bajar();
            return 0;
        case IDM_GUARDAR:
            menu_guardar();
            return 0;
        case IDM_BORRAR:
            formato_borrar(g_chat);
            return 0;
        case IDM_COMANDOS:
            mostrar_comandos();
            return 0;
        case IDM_ACERCA: {
            char acerca[700];
            snprintf(acerca, sizeof(acerca), "Claude98 %s%s", VERSION,
                     T("\n\nClaude Code en Windows 98: Claude trabaja en un "
                     "servidor y lee, escribe y ejecuta en este PC.\n\n"
                     "Autor de Claude98: http://www.gundias.es/~carlos/\n"
                     "Software libre con licencia GNU GPL v3 o posterior "
                     "(LICENCIA.TXT).\n\n"
                     "Basado en ClaudeWin9x de Ryan Deering (licencia MIT).\n"
                     "TLS con wolfSSL (pimssl.dll)."));
            MessageBox(h,
                       acerca,
                       T("Acerca de Claude98"), MB_OK | MB_ICONINFORMATION);
            return 0;
        }
        }
        break;
    case WM_APP_TEXTO:
        mostrar_texto((char *)l);
        free((char *)l);
        return 0;
    case WM_APP_PROGRESO:
        lstrcpyn(g_progreso, (char *)l, sizeof(g_progreso));
        free((char *)l);
        actualizar_estado();
        return 0;
    case WM_APP_TUNEL:
        lstrcpyn(g_aviso_tunel, (char *)l, sizeof(g_aviso_tunel));
        free((char *)l);
        actualizar_estado();
        return 0;
    case WM_APP_PERMISO:
        return preguntar((const char *)w, (const char *)l);
    case WM_APP_ESTADO:
        actualizar_estado();
        return 0;
    case WM_CLOSE:
        if (g_saliendo) {
            DestroyWindow(h);
        } else if (conectado()) {
            /* Cerrar la sesión en el servidor antes de salir, sin esperar
             * más de 15 s */
            InterlockedExchange(&g_saliendo, 1);
            ui_printf(T("[Desconectando antes de salir...]\n"));
            SetTimer(h, ID_TEMPORIZADOR_SALIR, 15000, NULL);
            InterlockedExchange(&g_ocupado, 0);
            desconectar(1);
        } else {
            DestroyWindow(h);
        }
        return 0;
    case WM_DRAWITEM:
        if (w == ID_RELOJ) {
            pintar_reloj((const DRAWITEMSTRUCT *)l);
            return TRUE;
        }
        break;
    case WM_TIMER:
        if (w == ID_TEMPORIZADOR_PENDIENTE) {
            KillTimer(h, ID_TEMPORIZADOR_PENDIENTE);
            formato_vaciar(g_chat);
            return 0;
        }
        if (w == ID_TEMPORIZADOR_RELOJ) {
            g_paso_reloj = (g_paso_reloj + 1) % g_num_pasos;
            InvalidateRect(g_reloj, NULL, FALSE);
            siguiente_paso();
            return 0;
        }
        if (w == ID_TEMPORIZADOR_ANIMACION) {
            char t[64];
            g_fotograma++;
            if (!g_progreso[0] && g_trabajando) {
                texto_animado(t, sizeof(t));
                SendMessage(g_barra, SB_SETTEXT, 2, (LPARAM)t);
            }
            return 0;
        }
        DestroyWindow(h);
        return 0;
    case WM_APP_SALIR:
        DestroyWindow(h);
        return 0;
    case WM_APP_CONFIGURAR:
        configurar();
        return 0;
    case WM_DROPFILES:
        soltar((HDROP)w);
        return 0;
    case WM_COPYDATA: {
        const COPYDATASTRUCT *c = (const COPYDATASTRUCT *)l;
        char *linea;
        if (c->dwData != COPIA_FICHEROS || !c->lpData || !c->cbData) {
            return FALSE;
        }
        linea = (char *)malloc(c->cbData + 1);
        if (linea) {
            memcpy(linea, c->lpData, c->cbData);
            linea[c->cbData] = '\0';
            adjuntar_linea(linea);
            free(linea);
        }
        return TRUE;
    }
    case WM_APP_2FA:
        pedir_2fa();
        return 0;
    case WM_APP_REINTENTAR:
        if (!conectado()) {
            conectar();
        }
        return 0;
    case WM_APP_COLA_VACIA:
        if (g_pendiente && !g_transfiriendo) {
            char *u = g_pendiente;
            g_pendiente = NULL;
            if (conectado()) {
                mandar(u);
            } else {
                free(u);
                ui_printf(T("[No se ha mandado: no estás conectado]\n"));
            }
        }
        return 0;
    case WM_DESTROY:
        g_state.running = 0;
        g_ventana = NULL;
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProc(h, m, w, l);
}

int WINAPI WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR linea, int mostrar)
{
    WNDCLASSEX wc;
    MSG msg;
    char *barra;
    unsigned id;
    HANDLE sondeo;
    WSADATA wsa;

    (void)prev;
    g_inst = inst;

    /* Un solo Claude98 a la vez (los dos querrían los mismos puertos). Al
     * reiniciar, el nuevo espera a que el viejo termine. */
    g_mutex = CreateMutex(NULL, TRUE, "Claude98.Instancia");
    if (g_mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        if (strstr(linea, "/reiniciado")) {
            WaitForSingleObject(g_mutex, 30000);
        } else {
            HWND otra = FindWindow("Claude98", NULL);
            int i;
            /* Puede que el otro aún esté arrancando */
            for (i = 0; !otra && i < 40; i++) {
                Sleep(250);
                otra = FindWindow("Claude98", NULL);
            }
            if (otra && linea[0]) {
                /* Le han soltado ficheros al icono: para el que ya está */
                COPYDATASTRUCT c;
                c.dwData = COPIA_FICHEROS;
                c.cbData = (DWORD)strlen(linea);
                c.lpData = linea;
                SendMessage(otra, WM_COPYDATA, 0, (LPARAM)&c);
            }
            if (otra) {
                if (IsIconic(otra)) {
                    ShowWindow(otra, SW_RESTORE);
                }
                SetForegroundWindow(otra);
            }
            return 0;
        }
    }

    InitCommonControls();
    InitializeCriticalSection(&g_state.output_lock);
    InitializeCriticalSection(&g_cola_cs);
    GetModuleFileName(NULL, g_dir, sizeof(g_dir));
    barra = strrchr(g_dir, '\\');
    if (barra) {
        barra[1] = '\0';
    } else {
        g_dir[0] = '\0';
    }
    {
        char ini[MAX_PATH + 16];
        snprintf(ini, sizeof(ini), "%sclient.ini", g_dir);
        idioma_elegir(ini);
        g_formato = GetPrivateProfileInt("claude98", "formato", 1, ini) != 0;
        cargar_cuentas(ini);
    }

    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = ventana_proc;
    wc.hInstance = inst;
    wc.hIcon = LoadIcon(inst, MAKEINTRESOURCE(IDI_CLAUDE98));
    if (!wc.hIcon) {
        wc.hIcon = LoadIcon(NULL, IDI_APPLICATION);
    }
    /* El de 16x16 dibujado a mano, no el de 32 encogido por Windows */
    wc.hIconSm = (HICON)LoadImage(inst, MAKEINTRESOURCE(IDI_CLAUDE98),
                                  IMAGE_ICON, 16, 16, 0);
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = "Claude98";
    if (!RegisterClassEx(&wc)) {
        return 1;
    }
    g_menu = crear_menu();
    g_ventana = CreateWindow("Claude98", "Claude98", WS_OVERLAPPEDWINDOW,
                             CW_USEDEFAULT, CW_USEDEFAULT, 640, 460, NULL,
                             g_menu, inst, NULL);
    if (!g_ventana) {
        return 1;
    }
    ShowWindow(g_ventana, mostrar);
    UpdateWindow(g_ventana);

    ui_printf(T("Claude98 %s - Claude Code en Windows 98\n"
              "Basado en ClaudeWin9x de Ryan Deering. /ayuda para ver los "
              "comandos.\n\n"), VERSION);

    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        MessageBox(g_ventana,
                   T("Hace falta Winsock 2 (actualización de Windows 95, o "
                   "Windows 98)."),
                   "Claude98", MB_OK | MB_ICONERROR);
        return 1;
    }

    sondeo = (HANDLE)_beginthreadex(NULL, 0, hilo_sondeo, NULL, 0, &id);
    if (sondeo) {
        SetThreadPriority(sondeo, THREAD_PRIORITY_BELOW_NORMAL);
        CloseHandle(sondeo);
    }

    if (iniciar_conexion()) {
        actualizar_estado();
        if (g_conexion.directo || g_tunel) {
            conectar();
        }
    } else {
        ui_printf(T("[Falta configurar la conexión con el servidor de Claude.]\n"));
        PostMessage(g_ventana, WM_APP_CONFIGURAR, 0, 0);
    }
    actualizar_estado();
    DragAcceptFiles(g_ventana, TRUE);
    if (!strstr(linea, "/reiniciado")) {
        adjuntar_linea(linea); /* ficheros soltados sobre el icono */
    }

    while (GetMessage(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }

    if (g_registro) {
        fclose(g_registro);
    }
    if (g_reiniciar) {
        char exe[MAX_PATH];
        STARTUPINFO si;
        PROCESS_INFORMATION pi;
        char orden[MAX_PATH + 32];

        GetModuleFileName(NULL, exe, sizeof(exe));
        snprintf(orden, sizeof(orden), "\"%s\" /reiniciado", exe);
        memset(&si, 0, sizeof(si));
        si.cb = sizeof(si);
        if (CreateProcess(exe, orden, NULL, NULL, FALSE, 0, NULL, g_dir, &si,
                          &pi)) {
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        }
    }
    return 0;
}
