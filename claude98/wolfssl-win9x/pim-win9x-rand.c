/* pim-win9x-rand.c -- fuente de "aleatoriedad" para WolfSSL en Windows 9x
 * real, que NO EXIGE CryptoAPI (CryptAcquireContext/CryptGenRandom) pero
 * la usa como entropia EXTRA si esta disponible en tiempo de ejecucion
 * (ver "v2" mas abajo) -- nunca como dependencia obligatoria/estatica.
 *
 * Por que empezo sin CryptoAPI: esas tres funciones de ADVAPI32.dll requieren tener instalado
 * el "proveedor criptografico" de Microsoft, que NO viene garantizado en
 * toda instalacion real de Windows 95/98 (se añadio via IE4+/actualizaciones
 * posteriores) -- si no esta presente, LoadLibrary() de la DLL entera
 * falla en tiempo de CARGA con ERROR_GEN_FAILURE (31), antes de que el
 * codigo llegue siquiera a intentar usarlas. Ver el mismo enfoque
 * ("fake random number generator", aceptado explicitamente como
 * limitacion) en el port de WolfSSL a Windows 3.1 de dialup.net
 * (wolfcrypt/src/win16_port.c, hw_rand() = GetTickCount() ^ contador) --
 * esta es la misma idea, con un diseño de pool + SHA-256 en vez de un
 * xorshift plano de una sola palabra (ver "v2" mas abajo).
 *
 * ACEPTADO A PROPOSITO: esto NO es criptograficamente seguro al nivel de
 * CryptGenRandom real (ninguna fuente de entropia de Win9x lo es, sin
 * CryptoAPI). Para un cliente PIM personal en hardware retro (no un
 * banco), la alternativa real es "nada de HTTPS en absoluto" -- disponer
 * de TLS con una semilla mas debil sigue siendo mejor que texto plano.
 *
 * v2 (sustituye a la version xorshift-de-una-palabra original, petición
 * explícita del usuario tras confirmar que el cliente ya funciona de
 * punta a punta -- ver BUILD.txt sección 5/6): en vez de derivar cada
 * palabra de 32 bits directamente de GetTickCount/QueryPerformanceCounter
 * mezclados con un xorshift (reversible, sin memoria entre llamadas, y
 * atado a la resolucion de ~55ms de GetTickCount), se mantiene un POOL
 * de 256 bits persistente entre llamadas, mezclado con SHA-256 (ya forma
 * parte del propio binario, wolfCrypt la trae compilada siempre que TLS
 * este activo). Mejoras concretas:
 *
 *   - Mas fuentes de entropia por muestra: RDTSC (contador de ciclos de
 *     CPU, resolucion muchisimo mayor que GetTickCount/QPC, disponible
 *     desde el Pentium original de 1993), posicion del cursor del raton
 *     (GetCursorPos -- variacion real ligada a interaccion del usuario,
 *     no solo temporizadores), PID/TID ademas del contador y los
 *     temporizadores que ya habia.
 *   - "Ratchet" con SHA-256 en vez de xorshift: cada llamada calcula
 *     digest = SHA256(pool || entropia_fresca), y de AHI derivan, con
 *     dominios separados (byte 0x01 vs 0x02), tanto el SIGUIENTE estado
 *     del pool como los bytes de SALIDA -- son hashes DISTINTOS del
 *     mismo digest intermedio, no el mismo valor reutilizado. Asi, ver
 *     la salida de una llamada no permite reconstruir el estado interno
 *     de la siguiente sin invertir SHA-256 (a diferencia del xorshift
 *     original, donde la salida ERA literalmente el estado interno
 *     completo). Esto no es un CSPRNG certificado, pero es un diseño de
 *     tipo Hash_DRBG simplificado, bastante mas solido que un xorshift
 *     de un solo word derivado en claro de un reloj de baja resolucion.
 *   - CryptoAPI (ADVAPI32) como fuente EXTRA, opcional, cargada en
 *     TIEMPO DE EJECUCION (LoadLibraryA/GetProcAddress, NUNCA import
 *     estatico): si el CSP de Windows esta disponible (no garantizado en
 *     Win9x real, pero SIEMPRE presente en NT/2000/XP+ y en Wine, que
 *     delega CryptGenRandom en el RNG del host) se mezclan 16 bytes de
 *     CryptGenRandom real en cada muestra, ademas de (nunca en vez de)
 *     la entropia de temporizacion de arriba. Si no esta disponible, el
 *     comportamiento es IDENTICO al descrito arriba -- por eso esto NO
 *     reintroduce el bug del error 31 de la seccion 1b/4 (ese venia de
 *     un IMPORT ESTATICO por nombre, que hace fallar LoadLibrary() de
 *     toda la DLL con ERROR_GEN_FAILURE si el simbolo no se resuelve;
 *     resolverlo en tiempo de ejecucion con GetProcAddress simplemente
 *     devuelve NULL si no existe, sin que la carga de la DLL falle).
 */

#include <windows.h>
#include <string.h>

/* Mismo orden de cabeceras que usa el propio wolfSSL en sus .c (ver p.ej.
 * wolfcrypt/src/sha256.c) -- HAVE_CONFIG_H/config.h y settings.h ANTES
 * que cualquier otra cabecera de wolfSSL, para que la struct wc_Sha256
 * que usamos abajo tenga EXACTAMENTE el mismo layout que la que ya
 * compiló el Makefile de wolfSSL en sha256.c (si no, hay riesgo real de
 * mismatch de ABI: mismo nombre de tipo, campos distintos). */
#ifdef HAVE_CONFIG_H
    #include <config.h>
#endif
#include <wolfssl/wolfcrypt/settings.h>
#include <wolfssl/wolfcrypt/sha256.h>

/* RDTSC via inline asm (mingw no expone __rdtsc() como intrinseco salvo
 * con <intrin.h>, que no esta pensado para este target) -- opcode 0x0F
 * 0x31, valido desde el Pentium original. */
static unsigned long long pim_rdtsc(void)
{
#if defined(__GNUC__)
    unsigned long lo, hi;
    __asm__ __volatile__("rdtsc" : "=a"(lo), "=d"(hi));
    return ((unsigned long long)hi << 32) | (unsigned long long)lo;
#else
    return 0;
#endif
}

static unsigned char gPool[32];
static int gPoolInit = 0;
static unsigned long gCounter = 0;

/* CryptoAPI opcional, resuelta a mano (ver comentario de cabecera --
 * NUNCA como import estatico). PROV_RSA_FULL/CRYPT_VERIFYCONTEXT son
 * constantes numericas estables de la API de Windows, no dependen de
 * ningun header de ADVAPI32 -- se definen aqui mismo para no arrastrar
 * <wincrypt.h> (que en mingw-w64 tira de mas cabeceras/declaraciones de
 * las que hacen falta solo para esto). */
#ifndef PROV_RSA_FULL
#define PROV_RSA_FULL 1
#endif
#ifndef CRYPT_VERIFYCONTEXT
#define CRYPT_VERIFYCONTEXT 0xF0000000
#endif

typedef int (WINAPI *PIM_PFN_CryptAcquireContextA)(void**, const char*, const char*, unsigned long, unsigned long);
typedef int (WINAPI *PIM_PFN_CryptGenRandom)(void*, unsigned long, unsigned char*);
typedef int (WINAPI *PIM_PFN_CryptReleaseContext)(void*, unsigned long);

#define PIM_CRYPTOAPI_EXTRA_BYTES 16

static int gCryptChecked = 0;    /* 0 = sin comprobar, 1 = ya comprobado (disponible o no) */
static int gCryptAvailable = 0;
static void* gCryptProv = NULL;
static PIM_PFN_CryptGenRandom gpCryptGenRandom = NULL;

/* Se intenta UNA sola vez por proceso -- si falla en cualquier paso, se
 * deja gCryptAvailable=0 para siempre y pim_gather_entropy() sigue
 * funcionando solo con las fuentes de temporizacion de mas abajo, igual
 * que si esta funcion no existiera. */
static void pim_try_init_cryptoapi(void)
{
    HMODULE hAdvapi;
    PIM_PFN_CryptAcquireContextA pAcquire;
    PIM_PFN_CryptReleaseContext pRelease;

    gCryptChecked = 1;

    hAdvapi = LoadLibraryA("ADVAPI32.dll");
    if (hAdvapi == NULL)
        return; /* no presente -- normal en Win9x sin proveedor CSP instalado */

    pAcquire = (PIM_PFN_CryptAcquireContextA)GetProcAddress(hAdvapi, "CryptAcquireContextA");
    gpCryptGenRandom = (PIM_PFN_CryptGenRandom)GetProcAddress(hAdvapi, "CryptGenRandom");
    pRelease = (PIM_PFN_CryptReleaseContext)GetProcAddress(hAdvapi, "CryptReleaseContext");

    if (pAcquire == NULL || gpCryptGenRandom == NULL || pRelease == NULL)
    {
        gpCryptGenRandom = NULL;
        FreeLibrary(hAdvapi);
        return;
    }

    if (!pAcquire(&gCryptProv, NULL, NULL, PROV_RSA_FULL, CRYPT_VERIFYCONTEXT))
    {
        gpCryptGenRandom = NULL;
        FreeLibrary(hAdvapi);
        return;
    }

    /* hAdvapi y gCryptProv se dejan abiertos deliberadamente mientras
     * dure el proceso -- mismo patron que LoadSqliteWin9xSafe en
     * PimDb.pas, no hace falta CryptReleaseContext/FreeLibrary hasta
     * que el proceso termine (el SO libera igualmente al salir). */
    gCryptAvailable = 1;
}

static void pim_sha256(const unsigned char* data, unsigned int len, unsigned char* out32)
{
    wc_Sha256 sha;

    /* Fallo de wc_InitSha256/Update/Final aqui no tiene un buen "modo
     * degradado" al que caer sin reintroducir codigo propio de mezcla
     * mas debil -- en la practica, con SHA-256 ya compilado y enlazado
     * en el mismo binario (requisito de TLS 1.2/1.3), esto no falla. */
    wc_InitSha256(&sha);
    wc_Sha256Update(&sha, data, (word32)len);
    wc_Sha256Final(&sha, out32);
    wc_Sha256Free(&sha);
}

/* Reune entropia "fresca" de esta llamada concreta en buf (NO incluye el
 * pool -- eso lo añade cada llamador por separado). Tamaño fijo: usar
 * PIM_ENTROPY_SAMPLE_LEN bytes de buf como minimo -- SIEMPRE reserva
 * espacio para los PIM_CRYPTOAPI_EXTRA_BYTES de CryptoAPI, esten o no
 * disponibles (si no lo estan, esos bytes se dejan a cero: no resta
 * entropia a las demas fuentes, simplemente no aporta nada extra, igual
 * que si CryptoAPI no existiera en absoluto). */
#define PIM_ENTROPY_SAMPLE_LEN (40 + PIM_CRYPTOAPI_EXTRA_BYTES)

static unsigned int pim_gather_entropy(unsigned char* buf)
{
    DWORD tick;
    LARGE_INTEGER qpc;
    unsigned long long tsc;
    POINT pt;
    DWORD pid, tid;
    unsigned int pos = 0;

    if (!gCryptChecked)
        pim_try_init_cryptoapi();

    ++gCounter;
    tick = GetTickCount();
    tsc = pim_rdtsc();
    if (!QueryPerformanceCounter(&qpc))
    {
        qpc.QuadPart = 0;
    }
    if (!GetCursorPos(&pt))
    {
        pt.x = 0;
        pt.y = 0;
    }
    pid = GetCurrentProcessId();
    tid = GetCurrentThreadId();

    memcpy(buf + pos, &gCounter, sizeof(gCounter)); pos += sizeof(gCounter);
    memcpy(buf + pos, &tick, sizeof(tick));         pos += sizeof(tick);
    memcpy(buf + pos, &tsc, sizeof(tsc));           pos += sizeof(tsc);
    memcpy(buf + pos, &qpc, sizeof(qpc));           pos += sizeof(qpc);
    memcpy(buf + pos, &pt, sizeof(pt));             pos += sizeof(pt);
    memcpy(buf + pos, &pid, sizeof(pid));           pos += sizeof(pid);
    memcpy(buf + pos, &tid, sizeof(tid));           pos += sizeof(tid);

    if (gCryptAvailable && gpCryptGenRandom(gCryptProv, PIM_CRYPTOAPI_EXTRA_BYTES, buf + pos))
    {
        pos += PIM_CRYPTOAPI_EXTRA_BYTES;
    }
    else
    {
        memset(buf + pos, 0, PIM_CRYPTOAPI_EXTRA_BYTES);
        pos += PIM_CRYPTOAPI_EXTRA_BYTES;
    }

    /* Si esto no cuadra con PIM_ENTROPY_SAMPLE_LEN, los buffers de los
     * llamadores (dimensionados a mano mas abajo) se quedarian cortos --
     * mantener sincronizado si se añade/quita algun campo de arriba. */
    return pos;
}

/* Primer arranque del proceso: ademas de una muestra de entropia normal,
 * mezcla la direccion de una variable local (el desplazamiento de pila
 * varia algo entre ejecuciones por el propio arranque del CRT, aunque
 * Win9x no tenga ASLR real) para no arrancar dos ejecuciones que
 * coincidan en tick/PID desde el mismo estado inicial. */
static void pim_pool_reseed_initial(void)
{
    unsigned char material[PIM_ENTROPY_SAMPLE_LEN + sizeof(void*) + sizeof(gPool)];
    unsigned char digest[32];
    unsigned int len;
    void* stackAddr = (void*)&material;

    len = pim_gather_entropy(material);
    memcpy(material + len, &stackAddr, sizeof(stackAddr));
    len += sizeof(stackAddr);
    /* gPool esta a cero la primera vez -- no aporta entropia por si solo,
     * pero mezclarlo ya de entrada deja el codigo simetrico con
     * pim_pool_next_block() de abajo. */
    memcpy(material + len, gPool, sizeof(gPool));
    len += sizeof(gPool);

    pim_sha256(material, len, digest);
    memcpy(gPool, digest, sizeof(gPool));
}

/* Nucleo del generador: produce sz bytes en out, mezclando y avanzando
 * gPool en bloques de 32 (una llamada a SHA-256 por bloque de hasta 32
 * bytes de salida). */
static void pim_pool_next_block(unsigned char* out, unsigned int sz)
{
    unsigned char material[PIM_ENTROPY_SAMPLE_LEN + sizeof(gPool)];
    unsigned char digest[32];
    unsigned char domainBuf[33];
    unsigned int len;
    unsigned int produced = 0;

    if (!gPoolInit)
    {
        pim_pool_reseed_initial();
        gPoolInit = 1;
    }

    while (produced < sz)
    {
        len = pim_gather_entropy(material);
        memcpy(material + len, gPool, sizeof(gPool));
        len += sizeof(gPool);

        pim_sha256(material, len, digest);

        /* Dos derivaciones del MISMO digest intermedio, con dominios
         * distintos -- el nuevo estado del pool y los bytes de salida
         * de este bloque son hashes DIFERENTES, no el mismo valor. */
        memcpy(domainBuf, digest, sizeof(digest));
        domainBuf[32] = 0x01;
        pim_sha256(domainBuf, sizeof(domainBuf), gPool); /* nuevo estado */

        memcpy(domainBuf, digest, sizeof(digest));
        domainBuf[32] = 0x02;
        pim_sha256(domainBuf, sizeof(domainBuf), digest); /* salida de este bloque */

        {
            unsigned int chunk = sizeof(digest);
            if (chunk > (sz - produced))
                chunk = sz - produced;
            memcpy(out + produced, digest, chunk);
            produced += chunk;
        }
    }
}

unsigned long pim_win9x_rand_gen(void)
{
    unsigned char buf[sizeof(unsigned long)];
    unsigned long result;

    pim_pool_next_block(buf, sizeof(buf));
    memcpy(&result, buf, sizeof(result));
    return result;
}

int pim_win9x_rand_gen_block(unsigned char* output, unsigned int sz)
{
    pim_pool_next_block(output, sz);
    return 0;
}
