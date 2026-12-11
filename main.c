/*
 * FanCurve PS4 Payload 1.10 - curva de temperatura -> ventoinha (PS4 desbloqueado).
 *
 * Novidades da 1.10: medidor da pagina atualiza sozinho a cada 5 s
 * (consulta leve a /status, sem recarregar a pagina nem apagar o que
 * esta sendo editado nos sliders); log menos verboso (sem os dumps
 * hexadecimais a cada aplicacao nem linha de reaplicacao); o curve.ini
 * so e relido quando o arquivo muda (mtime/tamanho/inode); aviso na
 * pagina e no log se o Minimo estiver acima do T0 de fabrica (nesse
 * caso a curva nao faz efeito).
 *
 * Novidades da 1.09: correcoes da auditoria da 1.08. A pagina web nao
 * chama mais gmtime ao mesmo tempo que o loop (gmtime_r em tudo) - era
 * a principal suspeita do congelamento ao abrir a pagina no navegador
 * do PS4. Abrir a pagina nao mexe mais na histerese (modo degraus). A
 * restauracao confere so o byte do threshold (sem falso alarme). Um
 * arquivo stop velho nao derruba mais a carga, e uma segunda instancia
 * (AutoRun + LaunchPad) sai sem tocar na fan (flock). Buffer da pagina
 * maior e com limite no retorno. A pagina avisa quando ha versao nova
 * no GitHub (consulta feita pelo navegador, nao pelo payload).
 *
 * Novidades da 1.08: botao "Parar payload" na pagina web (cria o
 * arquivo stop; o loop restaura o threshold de fabrica e sai) e botao
 * "Atualizar" com a hora da leitura ao lado do medidor. Nome do app
 * passa a "FanCurve PS4" (repositorio FanCurve-PS4).
 *
 * Novidades da 1.07: fix do favicon - a pagina diz <link rel="icon"
 * href="data:,"> para o navegador nem pedir o favicon, e o servidor
 * responde 204 vazio em /favicon.ico. O resto e identico a 1.06.
 *
 * Novidades da 1.04: interface web com layout estilo MSI Afterburner
 * (tema escuro, medidor circular de temperatura, grafico da curva e
 * sliders). Mesma curva e mesmo servidor da 1.03.
 *
 * Novidades da 1.03: interface web - o payload serve uma pagina no
 * navegador (PC/celular) para ajustar a curva ao vivo, sem USB nem
 * Xplorer. O servidor escuta na porta 8080 (tenta 8081/8082 se ocupada)
 * e grava o curve.ini; o loop aplica a nova curva em ate 5 s.
 * A curva padrao e a mesma da 1.02.
 *
 * Payload ELF carregado pelo GoldHEN (elfldr / loader de payload na porta
 * 9021). Ele roda em segundo plano: le a temperatura da CPU a cada 5 s e
 * ajusta o THRESHOLD (limite de temperatura) da ventoinha por faixa.
 * Quanto mais quente, mais cedo a fan trabalha. Nao e um controle de %
 * direto - leia "Limites honestos" no README antes de usar.
 *
 * Por que um payload: a versao .pkg do FanCurve 1.00 instala mas nao abre
 * no console (o iniciador do sistema rejeita o pacote; ~25 variantes de
 * SFO/licenca/SELF foram testadas sem sucesso). O payload pula o problema
 * inteiro: nao ha pacote, SFO, licenca nem cheque de SKU.
 *
 * Mecanismo (via unica, provada no firmware 12.52):
 *   /dev/icc_fan, ioctl 0xC01C8F07 (set) / 0xC01C8F08 (get), perfil de
 *   10 bytes. Le o perfil atual, troca SOMENTE o byte 5 (graus inteiros
 *   do setpoint da zona 0), escreve de volta e confirma por releitura.
 *   A abordagem (read-modify-write + verificacao) e a do grimstatic
 *   ("Fan control v1.1", payload-fan-control-ps4), testado num PS4 Pro
 *   na 12.52; o mesmo mecanismo aparece em Scene-Collective
 *   ps4-fan-threshold e RetroGamer74 PS4_Fan_Booster. O caminho da
 *   tabela de 28 bytes do FanCurve 1.00 (.pkg) NAO e usado aqui - ele
 *   nunca foi testado em hardware e fica como opcao futura.
 *
 * Temperatura: sceKernelGetCpuTemperature (primaria); op 8 do
 * /dev/icc_fan (u16 @16) como reserva.
 *
 * O threshold de referencia (T0) e SEMPRE lido do console em runtime -
 * nada aqui assume o padrao do Pro (79 C) nem de nenhum outro modelo.
 * A curva padrao e relativa a T0. Minimo absoluto: 50 C (threshold 0
 * faz a fan girar em RPM extremo e pode danificar as pas - Zer0xFF).
 *
 * Parada: nao ha botao OPTIONS num payload. Para parar, use o botao
 * "Parar payload" na pagina web, crie o arquivo /data/fancurve/stop
 * (via FTP) ou mate o processo pelo PID em /data/fancurve/fancurve.pid
 * - o payload restaura o threshold de fabrica antes de sair. Desligar
 * a fonte da tomada tambem reseta o padrao de fabrica (Zer0xFF).
 *
 * Privilegio: payloads carregados pelo GoldHEN ja rodam com acesso de
 * root; nao ha jailbreak neste codigo (o .pkg usava libjbc, aqui nao
 * precisa). Sem video e sem controle: o acompanhamento e pelo log
 * (/data/fancurve/fancurve.log) e pelas notificacoes.
 */

#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/file.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

/* Exports de libkernel.sprx resolvidos em runtime pelo loader (o SDK
 * resolve os simbolos pelo nome via NID). Nomes conferidos nos stubs do
 * ps4-payload-dev/sdk (sce_stubs/libkernel.c) e no FanCurve 1.00. */
extern int32_t sceKernelGetCpuTemperature(uint64_t *res);
extern int sceKernelSendNotificationRequest(int, void *, size_t, int);
extern int sceKernelUsleep(unsigned int microseconds);

/* Exports de libSceNet.sprx / libSceNetCtl.sprx (mesmo padrao de
 * resolucao por NID; assinaturas do OpenOrbis / ps4-payload-dev/sdk).
 * Usados pela interface web (1.03). */
extern int sceNetSocket(const char *name, int domain, int type, int protocol);
extern int sceNetBind(int s, const struct sockaddr *addr, unsigned int addrlen);
extern int sceNetListen(int s, int backlog);
extern int sceNetAccept(int s, struct sockaddr *addr, unsigned int *addrlen);
extern int sceNetRecv(int s, void *buf, size_t len, int flags);
extern int sceNetSend(int s, const void *buf, size_t len, int flags);
extern int sceNetSocketClose(int s);
extern int sceNetSetsockopt(int s, int level, int optname, const void *optval, unsigned int optlen);
extern uint16_t sceNetHtons(uint16_t hostshort);
extern int sceNetInit(void);
extern int sceNetCtlGetInfo(int code, void *info);

#define PAYLOAD_VERSION "1.10"
#define WORK_DIR "/data/fancurve"
#define CONFIG_FILE WORK_DIR "/curve.ini"
#define LOG_FILE WORK_DIR "/fancurve.log"
#define LOG_MAX_BYTES (100 * 1024) /* rotacao: o log recomeça ao passar de 100 KB */
#define STATUS_FILE WORK_DIR "/status.txt"
#define STOCK_FILE WORK_DIR "/stock.txt"
#define PID_FILE WORK_DIR "/fancurve.pid"
#define STOP_FILE WORK_DIR "/stop"
#define LOCK_FILE WORK_DIR "/fancurve.lock"

#define ICC_DEV "/dev/icc_fan"
#define ICC_SET 0xC01C8F07UL /* set: escreve o perfil */
#define ICC_GET 0xC01C8F08UL /* get: le o perfil */
#define ICC_GET_TEMP 0xC0148F09UL /* op 8: temp medida (u16 @16) */

#define PROFILE_BYTES 10
#define TABLE_BYTES 28
#define TEMP_BYTE 5 /* graus inteiros do setpoint da zona 0 (byte alto do d0 8.8) */
#define TABLE_D0_OFF 4 /* offset do setpoint d0 (u32 LE, 8.8) na tabela 28B */

#define FAN_MIN_THRESHOLD 50 /* NUNCA abaixo disto (Zer0xFF) */
#define FAN_MAX_DELTA 40
#define LOOP_SEC 5
#define REAPPLY_SEC 60
#define TEMP_FAIL_MAX 3
#define HYST_DEG 2 /* histerese na troca de faixa: 2 C p/ subir ou descer */
#define WARN_TEMP 75 /* avisa quando a CPU passa disto */
#define WARN_CLEAR 72 /* libera o aviso quando cai abaixo disto */

#define WEB_PORT_FIRST 8080 /* primeira porta tentada p/ a interface web */
#define WEB_PORT_LAST 8082 /* ultima porta tentada */
#define WEB_REQ_MAX 8192 /* tamanho maximo de uma requisicao HTTP */
#define WEB_HTML_MAX 12288 /* tamanho maximo da pagina HTML */

/* ------------------------------------------------------------------ */
/* Curva padrao: deltas RELATIVOS ao T0 lido do console.              */
/* temp < 55 -> T0 | 55-60 -> T0-4 | 60-65 -> T0-9 | 65-70 -> T0-14 |  */
/* 70-75 -> T0-19 | > 75 -> T0-24. Minimo absoluto 50 C.              */
/* ------------------------------------------------------------------ */
typedef struct {
    int delta_below55; /* < 55 C */
    int delta_55_60;
    int delta_60_65;
    int delta_65_70;
    int delta_70_75;
    int delta_above75; /* > 75 C */
    int min_threshold; /* piso, nunca < 50 */
    int continuous; /* 1 = curva continua (rampa), 0 = degraus por faixa */
    int table28; /* 1 = tabela 28B (opt-in), 0 = legado 10B */
} Curve;

static const Curve CURVE_DEFAULT = {0, 4, 9, 14, 19, 24, 50, 1, 0};

/* Presets (deltas + minimo 50). Retorna o nome do preset que bate com a
   curva atual, ou NULL se for uma curva personalizada. */
static const char *preset_name_for(const Curve *c)
{
    if (c->min_threshold != 50) return NULL;
    int d[6] = { c->delta_below55, c->delta_55_60, c->delta_60_65,
                 c->delta_65_70, c->delta_70_75, c->delta_above75 };
    static const int sil[6] = {0, 2, 4, 6, 8, 10};
    static const int pad[6] = {0, 4, 9, 14, 19, 24};
    static const int fri[6] = {0, 6, 12, 18, 24, 30};
    int i, ok;
    ok = 1; for (i = 0; i < 6; i++) if (d[i] != sil[i]) ok = 0;
    if (ok) return "Silencioso";
    ok = 1; for (i = 0; i < 6; i++) if (d[i] != pad[i]) ok = 0;
    if (ok) return "Padrao";
    ok = 1; for (i = 0; i < 6; i++) if (d[i] != fri[i]) ok = 0;
    if (ok) return "Frio";
    return NULL;
}

/* ------------------------------------------------------------------ */
/* Estado global                                                      */
/* ------------------------------------------------------------------ */
static FILE *g_log = NULL;
/* O log e escrito pelo loop da fan E pela thread web. Sem mutex, dois
   fprintf/fflush no mesmo FILE* ao mesmo tempo corrompem o buffer e
   derrubam o processo (e o fclose da rotacao, pior ainda, fecha o
   arquivo enquanto a outra thread escreve). */
static pthread_mutex_t g_log_mutex = PTHREAD_MUTEX_INITIALIZER;
static int g_icc_fd = -1;
static Curve g_curve;
static Curve g_curve_logged; /* ultima curva registrada no log */
static int g_t0_deg = -1; /* threshold de fabrica lido do console */
static uint8_t g_stock_profile10[PROFILE_BYTES]; /* perfil exato, como capturado */
static uint8_t g_stock_table28[TABLE_BYTES]; /* tabela 28B exata, como capturada */
static int g_have_table = 0; /* conseguimos ler a tabela 28B na captura */
static int g_use_table = 0; /* via ativa: 1 = tabela 28B, 0 = legado 10B */
static int g_applied_deg = -1; /* ultimo threshold aplicado */
static int g_temp_fail = 0;
static int g_band = -1; /* faixa atual (com histerese); -1 = ainda nao definida */
static int g_warned_hot = 0; /* 1 = aviso de temperatura alta ja enviado */
static int g_last_temp_c = -1; /* ultima temperatura lida (p/ a pagina web) */
static time_t g_last_temp_time = 0; /* quando a ultima temperatura foi lida (p/ a pagina web) */
static int g_web_port = -1; /* porta da interface web; -1 = desativada */
static char g_web_ip[32] = ""; /* IP do PS4, se descoberto */
static int g_web_listen_fd = -1; /* socket de escuta da interface web */
static volatile int g_web_stop = 0; /* 1 = encerrar o servidor web */
static volatile sig_atomic_t g_stop_requested = 0;
static int g_lock_fd = -1; /* trava de instancia unica (flock), aberta a vida toda */
static time_t g_curve_mtime = 0; /* stat do curve.ini na ultima leitura */
static long g_curve_size = -1;
static unsigned long g_curve_ino = 0;
static int g_curve_stat_valid = 0;
static int g_min_warned = 0; /* aviso "Minimo acima do T0" ja registrado */

/* ------------------------------------------------------------------ */
/* Log                                                                */
/* ------------------------------------------------------------------ */
static void log_write(const char *level, const char *fmt, ...)
{
    pthread_mutex_lock(&g_log_mutex);
    if (!g_log) {
        pthread_mutex_unlock(&g_log_mutex);
        return;
    }
    char msg[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);

    time_t now = time(NULL);
    struct tm tmv;
    struct tm *t = gmtime_r(&now, &tmv);
    if (t)
        fprintf(g_log, "[%04d-%02d-%02d %02d:%02d:%02d] [%-5s] %s\n",
                t->tm_year + 1900, t->tm_mon + 1, t->tm_mday,
                t->tm_hour, t->tm_min, t->tm_sec, level, msg);
    else
        fprintf(g_log, "[sem hora] [%-5s] %s\n", level, msg);
    fflush(g_log);

    /* Rotacao: se o log passou do limite, fecha e recomeça do zero. */
    long pos = ftell(g_log);
    if (pos > LOG_MAX_BYTES) {
        fclose(g_log);
        g_log = fopen(LOG_FILE, "w");
        if (g_log) {
            fprintf(g_log, "[log rotacionado: passou de %d KB]\n",
                    LOG_MAX_BYTES / 1024);
            fflush(g_log);
        }
    }
    pthread_mutex_unlock(&g_log_mutex);
}

static void log_hex(const char *level, const char *what, const uint8_t *b, size_t n)
{
    char buf[256];
    size_t pos = 0;
    buf[0] = '\0';
    for (size_t i = 0; i < n && pos + 4 < sizeof(buf); i++)
        pos += (size_t)snprintf(buf + pos, sizeof(buf) - pos, "%02X ", b[i]);
    log_write(level, "%s: %s", what, buf);
}

/* ------------------------------------------------------------------ */
/* Notificacao do sistema (toast). Melhor esforco: falha nao trava.   */
/* Layout do pedido: 0xC30 bytes, o mesmo usado por grimstatic         */
/* ("Fan control v1.1") e provado no 12.52.                           */
/* ------------------------------------------------------------------ */
typedef struct {
    int32_t type;
    uint32_t req_id;
    uint32_t priority;
    uint32_t msg_id;
    int32_t target_id;
    uint32_t user_id;
    uint32_t device_id;
    uint32_t addressing_user_id;
    uint32_t app_id;
    uint32_t error_number;
    uint32_t attribute;
    uint8_t use_icon_uri;
    char message[0x400];
    char icon_uri[0x800];
    uint8_t reserved[3];
} SceNotificationRequest;

_Static_assert(sizeof(SceNotificationRequest) == 0xC30,
               "SceNotificationRequest tem que ter 0xC30 bytes");

static void vnotify(int delay_us, const char *fmt, va_list ap)
{
    char text[0x400];
    vsnprintf(text, sizeof(text), fmt, ap);

    if (delay_us > 0)
        sceKernelUsleep((unsigned int)delay_us); /* p/ a ShellUI acompanhar */

    SceNotificationRequest req;
    memset(&req, 0, sizeof(req));
    req.type = 0;
    req.target_id = -1;
    req.use_icon_uri = 1;
    strncpy(req.message, text, sizeof(req.message) - 1);
    strncpy(req.icon_uri, "cxml://psnotification/tex_icon_system",
            sizeof(req.icon_uri) - 1);
    sceKernelSendNotificationRequest(0, &req, sizeof(req), 0);
}

/* Notificacao com espera de 2 s (inicializacao, p/ a ShellUI acompanhar). */
static void notify(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vnotify(2000000, fmt, ap);
    va_end(ap);
}

/* Notificacao imediata (durante a operacao: nao trava o loop da fan). */
static void notify_fast(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vnotify(0, fmt, ap);
    va_end(ap);
}

/* ------------------------------------------------------------------ */
/* Sinais: SIGTERM/SIGINT/SIGHUP pedem parada limpa (restaurar e     */
/* sair). O handler so marca a flag; o loop faz o trabalho. O         */
/* mecanismo principal de parada e o arquivo /data/fancurve/stop.     */
/* ------------------------------------------------------------------ */
static void on_stop_signal(int sig)
{
    (void)sig;
    g_stop_requested = 1;
}

/* ------------------------------------------------------------------ */
/* /dev/icc_fan - perfil legado de 10 bytes                           */
/* Le o perfil, troca SOMENTE o byte 5 e confirma por releitura.      */
/* A verificacao por releitura dispensa checar a palavra de status:   */
/* se o SYSCON recusasse a escrita, a releitura nao bateria.         */
/* ------------------------------------------------------------------ */
static int fan_get_profile10(uint8_t out10[PROFILE_BYTES])
{
    uint8_t buf[PROFILE_BYTES];
    memset(buf, 0, sizeof(buf));
    buf[2] = 0; /* zona 0 (CPU) */
    if (ioctl(g_icc_fd, ICC_GET, buf) != 0)
        return -1;
    memcpy(out10, buf, PROFILE_BYTES);
    return 0;
}

static int fan_set_profile10(const uint8_t in10[PROFILE_BYTES])
{
    uint8_t buf[PROFILE_BYTES];
    memcpy(buf, in10, PROFILE_BYTES);
    buf[2] = 0; /* zona 0 (CPU) */
    if (ioctl(g_icc_fd, ICC_SET, buf) != 0)
        return -1;
    return 0;
}

/* ------------------------------------------------------------------ */
/* Tabela de 28 bytes (via opcional, tabela=28)                       */
/* Mesmos ioctls do perfil legado; a diferenca e o tamanho do buffer */
/* e o layout. Buffer (WebRTE server.c): bytes 0-1 = u16 status       */
/* (0 = aceito pelo SYSCON), byte 2 = zona, byte 3 = reservado,       */
/* offsets 4,8,12,16,20,24 = 6x u32 LE (d0 setpoint, d1/d2 ganhos,    */
/* d3-d5 demais campos, em 8.8 ponto fixo). O d0 e u32 LE no offset   */
/* 4: byte 4 = fracao, byte 5 = graus inteiros. O perfil de 10 bytes  */
/* e os primeiros 10 bytes da mesma estrutura (byte 5 = graus do d0). */
/* ------------------------------------------------------------------ */
static uint32_t rd32le(const uint8_t *b)
{
    return (uint32_t)b[0] | ((uint32_t)b[1] << 8) |
           ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24);
}

static void wr32le(uint8_t *b, uint32_t v)
{
    b[0] = (uint8_t)(v & 0xFF);
    b[1] = (uint8_t)((v >> 8) & 0xFF);
    b[2] = (uint8_t)((v >> 16) & 0xFF);
    b[3] = (uint8_t)((v >> 24) & 0xFF);
}

/* Le a tabela de 28 bytes de uma zona. Retorna 0 ok, -1 erro. */
static int fan_get_table(int zone, uint8_t out28[TABLE_BYTES])
{
    uint8_t buf[TABLE_BYTES];
    memset(buf, 0, sizeof(buf));
    buf[2] = (uint8_t)zone;
    if (ioctl(g_icc_fd, ICC_GET, buf) != 0)
        return -1;
    if (*(uint16_t *)buf != 0) /* status SYSCON != 0 */
        return -1;
    memcpy(out28, buf, TABLE_BYTES);
    return 0;
}

/* Escreve a tabela de 28 bytes de uma zona. Retorna 0 ok, -1 erro. */
static int fan_set_table(int zone, const uint8_t in28[TABLE_BYTES])
{
    uint8_t buf[TABLE_BYTES];
    memcpy(buf, in28, TABLE_BYTES);
    buf[2] = (uint8_t)zone;
    if (ioctl(g_icc_fd, ICC_SET, buf) != 0)
        return -1;
    if (*(uint16_t *)buf != 0)
        return -1;
    return 0;
}

/* Aplica o threshold alvo pela tabela 28B: le a tabela, troca SOMENTE
 * o d0 (setpoint zona 0) preservando a fracao (byte baixo do 8.8),
 * escreve e confirma por releitura. Retorna 0 ok, -1 erro. */
static int apply_table(int target_deg)
{
    uint8_t cur[TABLE_BYTES];
    if (fan_get_table(0, cur) != 0) {
        log_write("ERRO", "tabela 28B: leitura falhou");
        return -1;
    }
    uint32_t old_d0 = rd32le(cur + TABLE_D0_OFF);
    uint32_t new_d0 = ((uint32_t)target_deg << 8) | (old_d0 & 0xFF);
    if (new_d0 == 0) {
        log_write("ERRO", "tabela 28B: d0 zerado, recusado por seguranca");
        return -1;
    }
    uint8_t set[TABLE_BYTES];
    memcpy(set, cur, TABLE_BYTES);
    wr32le(set + TABLE_D0_OFF, new_d0);
    if (fan_set_table(0, set) != 0) {
        log_write("ERRO", "tabela 28B: escrita falhou (alvo %d C)", target_deg);
        return -1;
    }
    uint8_t back[TABLE_BYTES];
    if (fan_get_table(0, back) != 0) {
        log_write("ERRO", "tabela 28B: releitura falhou");
        return -1;
    }
    if (rd32le(back + TABLE_D0_OFF) != new_d0) {
        log_write("ERRO", "tabela 28B: verificacao falhou (lido 0x%08X, esperado 0x%08X)",
                  rd32le(back + TABLE_D0_OFF), new_d0);
        return -1;
    }
    return 0;
}

/* Aplica o threshold alvo: le o perfil atual, troca so o byte 5,
 * escreve e confirma por releitura. Retorna 0 ok, -1 erro. */
static int apply_profile10(int target_deg)
{
    uint8_t cur[PROFILE_BYTES];
    if (fan_get_profile10(cur) != 0) {
        log_write("ERRO", "legado: leitura falhou");
        return -1;
    }
    uint8_t set[PROFILE_BYTES];
    memcpy(set, cur, PROFILE_BYTES);
    set[TEMP_BYTE] = (uint8_t)target_deg;
    if (fan_set_profile10(set) != 0) {
        log_write("ERRO", "legado: escrita falhou (alvo %d C)", target_deg);
        return -1;
    }
    uint8_t back[PROFILE_BYTES];
    if (fan_get_profile10(back) != 0) {
        log_write("ERRO", "legado: releitura falhou");
        return -1;
    }
    if (back[TEMP_BYTE] != (uint8_t)target_deg) {
        log_write("ERRO", "legado: verificacao falhou (lido %d, esperado %d)",
                  back[TEMP_BYTE], target_deg);
        return -1;
    }
    return 0;
}

/* Aplica o threshold alvo pela via ativa. Se a tabela 28B falhar, volta
 * para o legado 10B sozinho e nao tenta a tabela de novo. Retorna 0 ok. */
static int apply_target(int target_deg)
{
    if (g_use_table) {
        if (apply_table(target_deg) == 0)
            return 0;
        log_write("ERRO", "tabela 28B falhou; voltando p/ legado 10B");
        g_use_table = 0;
    }
    return apply_profile10(target_deg);
}

/* Restaura o perfil/tabela exato capturado na inicializacao. Retorna 0 ok. */
static int restore_stock(void)
{
    if (g_use_table && g_have_table) {
        if (fan_set_table(0, g_stock_table28) != 0) {
            log_write("ERRO", "restauracao (tabela): escrita falhou");
            return -1;
        }
        uint8_t back[TABLE_BYTES];
        if (fan_get_table(0, back) != 0) {
            log_write("ERRO", "restauracao (tabela): releitura falhou");
            return -1;
        }
        if (rd32le(back + TABLE_D0_OFF) != rd32le(g_stock_table28 + TABLE_D0_OFF)) {
            log_write("ERRO", "restauracao (tabela): verificacao falhou");
            return -1;
        }
        log_write("INFO", "tabela restaurada: T0=%d C", g_t0_deg);
        return 0;
    }
    if (fan_set_profile10(g_stock_profile10) != 0) {
        log_write("ERRO", "restauracao: escrita falhou");
        return -1;
    }
    uint8_t back[PROFILE_BYTES];
    if (fan_get_profile10(back) != 0) {
        log_write("ERRO", "restauracao: releitura falhou");
        return -1;
    }
    if (back[TEMP_BYTE] != g_stock_profile10[TEMP_BYTE]) {
        log_write("ERRO", "restauracao: verificacao falhou");
        return -1;
    }
    log_write("INFO", "threshold restaurado: T0=%d C", g_t0_deg);
    return 0;
}

/* Temperatura medida, via op 8 (u16 @16). Em 8.8 se > 200, senao graus.
 * Retorna 0 ok, -1 erro. */
static int fan_get_temp_op8(int *temp_c)
{
    uint8_t buf[20];
    memset(buf, 0, sizeof(buf));
    buf[2] = 0;
    if (ioctl(g_icc_fd, ICC_GET_TEMP, buf) != 0)
        return -1;
    uint16_t raw = (uint16_t)(buf[16] | (buf[17] << 8));
    if (raw > 200) /* 8.8 ponto fixo: 55 C = 14080 */
        *temp_c = (int)(raw / 256);
    else
        *temp_c = (int)raw;
    return 0;
}

/* ------------------------------------------------------------------ */
/* Temperatura da CPU                                                 */
/* ------------------------------------------------------------------ */
static int read_cpu_temp(int *temp_c)
{
    uint64_t t = 0;
    if (sceKernelGetCpuTemperature(&t) == 0 && t > 0 && t < 150) {
        *temp_c = (int)t;
        return 0;
    }
    /* Reserva: op 8 do /dev/icc_fan (zona 0 = CPU). */
    if (fan_get_temp_op8(temp_c) == 0 && *temp_c > 0 && *temp_c < 150)
        return 0;
    return -1;
}

/* ------------------------------------------------------------------ */
/* Curva (config)                                                     */
/* ------------------------------------------------------------------ */
/* Escreve o curve.ini a partir de uma Curve (valores ja validados).
 * Usado tanto pelo padrao (curve_write_default) quanto pela interface
 * web (web_write_config). O parser (curve_load) le as mesmas chaves. */
static void curve_fprint(FILE *f, const Curve *c)
{
    fprintf(f,
        "# FanCurve PS4 - curva temperatura -> threshold da ventoinha\n"
        "# delta = quantos graus ABAIXO do threshold de fabrica (T0) aplicar.\n"
        "# T0 e lido do console a cada carga; nunca assuma o valor de outro modelo.\n"
        "# Edite os deltas e salve: o payload rele a cada ciclo, sem reiniciar.\n"
        "# min_threshold nunca fica abaixo de 50.\n"
        "# modo=continuo: rampa suave (interpola os deltas); modo=degraus:\n"
        "#   faixas de 5 C com histerese de 2 C. Padrao: continuo.\n"
        "# tabela=28: usa a tabela de 28 bytes (experimental, precisa\n"
        "#   reiniciar o payload p/ valer; volta p/ 10B sozinho se falhar).\n"
        "#   tabela=10: perfil legado de 10 bytes (provado). Padrao: 10.\n"
        "modo=%s\n"
        "tabela=%d\n"
        "delta_below_55=%d\n"
        "delta_55_60=%d\n"
        "delta_60_65=%d\n"
        "delta_65_70=%d\n"
        "delta_70_75=%d\n"
        "delta_above_75=%d\n"
        "min_threshold=%d\n",
        c->continuous ? "continuo" : "degraus",
        c->table28 ? 28 : 10,
        c->delta_below55, c->delta_55_60, c->delta_60_65,
        c->delta_65_70, c->delta_70_75, c->delta_above75,
        c->min_threshold);
}

static void curve_write_default(void)
{
    FILE *f = fopen(CONFIG_FILE, "w");
    if (!f) {
        log_write("ERRO", "nao consegui criar %s", CONFIG_FILE);
        return;
    }
    curve_fprint(f, &CURVE_DEFAULT);
    fclose(f);
    log_write("INFO", "curve.ini padrao criado em %s", CONFIG_FILE);
}

static int curve_parse_int(const char *line, const char *key, int *out)
{
    size_t klen = strlen(key);
    if (strncmp(line, key, klen) != 0 || line[klen] != '=')
        return 0;
    *out = atoi(line + klen + 1);
    return 1;
}

/* Le (ou rele) o curve.ini. A curva so e registrada no log quando muda,
 * para nao poluir o log a cada ciclo de 5 s. */
static void curve_load(void)
{
    g_curve = CURVE_DEFAULT;
    FILE *f = fopen(CONFIG_FILE, "r");
    if (!f) {
        curve_write_default();
    } else {
        char line[128];
        while (fgets(line, sizeof(line), f)) {
            if (line[0] == '#' || line[0] == '\n' || line[0] == '\r')
                continue;
            int v = 0;
            if (curve_parse_int(line, "delta_below_55", &v)) g_curve.delta_below55 = v;
            else if (curve_parse_int(line, "delta_55_60", &v)) g_curve.delta_55_60 = v;
            else if (curve_parse_int(line, "delta_60_65", &v)) g_curve.delta_60_65 = v;
            else if (curve_parse_int(line, "delta_65_70", &v)) g_curve.delta_65_70 = v;
            else if (curve_parse_int(line, "delta_70_75", &v)) g_curve.delta_70_75 = v;
            else if (curve_parse_int(line, "delta_above_75", &v)) g_curve.delta_above75 = v;
            else if (curve_parse_int(line, "min_threshold", &v)) g_curve.min_threshold = v;
            else if (strncmp(line, "modo=continuo", 13) == 0) g_curve.continuous = 1;
            else if (strncmp(line, "modo=degraus", 12) == 0) g_curve.continuous = 0;
            else if (curve_parse_int(line, "tabela", &v)) g_curve.table28 = (v == 28);
        }
        fclose(f);
    }

    /* Trava de seguranca: deltas so subtraem, piso nunca < 50. */
    int *deltas[6] = {&g_curve.delta_below55, &g_curve.delta_55_60,
                      &g_curve.delta_60_65, &g_curve.delta_65_70,
                      &g_curve.delta_70_75, &g_curve.delta_above75};
    for (int i = 0; i < 6; i++) {
        if (*deltas[i] < 0) *deltas[i] = 0;
        if (*deltas[i] > FAN_MAX_DELTA) *deltas[i] = FAN_MAX_DELTA;
    }
    if (g_curve.min_threshold < FAN_MIN_THRESHOLD) g_curve.min_threshold = FAN_MIN_THRESHOLD;
    if (g_curve.min_threshold > 80) g_curve.min_threshold = 80;

    if (memcmp(&g_curve, &g_curve_logged, sizeof(g_curve)) != 0) {
        log_write("INFO", "curva: modo=%s tabela=%s deltas %d/%d/%d/%d/%d/%d min=%d",
                  g_curve.continuous ? "continuo" : "degraus",
                  g_curve.table28 ? "28B" : "10B",
                  g_curve.delta_below55, g_curve.delta_55_60, g_curve.delta_60_65,
                  g_curve.delta_65_70, g_curve.delta_70_75, g_curve.delta_above75,
                  g_curve.min_threshold);
        g_curve_logged = g_curve;
    }
}

/* Rele o curve.ini so se o arquivo mudou (mtime, tamanho ou inode).
 * Salvar pela pagina grava via rename, entao o inode muda a cada
 * salvamento; editar na mao muda mtime/tamanho. Retorna 1 se releu. */
static int curve_maybe_reload(void)
{
    struct stat st;
    if (stat(CONFIG_FILE, &st) != 0) {
        if (g_curve_stat_valid) {
            g_curve_stat_valid = 0;
            curve_load(); /* arquivo sumiu: volta ao padrao */
            return 1;
        }
        return 0;
    }
    if (!g_curve_stat_valid || st.st_mtime != g_curve_mtime ||
        (long)st.st_size != g_curve_size ||
        (unsigned long)st.st_ino != g_curve_ino) {
        g_curve_mtime = st.st_mtime;
        g_curve_size = (long)st.st_size;
        g_curve_ino = (unsigned long)st.st_ino;
        g_curve_stat_valid = 1;
        curve_load();
        return 1;
    }
    return 0;
}

/* Faixa 0..5 a partir da temperatura. */
static int curve_band(int temp_c)
{
    if (temp_c < 55) return 0;
    if (temp_c < 60) return 1;
    if (temp_c < 65) return 2;
    if (temp_c < 70) return 3;
    if (temp_c < 75) return 4;
    return 5;
}

static const char *band_name(int band)
{
    switch (band) {
        case 0: return "Estoque";
        case 1: return "Suave";
        case 2: return "Moderado";
        case 3: return "Forte";
        case 4: return "Muito forte";
        default: return "Maximo";
    }
}

static const char *band_range(int band)
{
    switch (band) {
        case 0: return "<55 C";
        case 1: return "55-60 C";
        case 2: return "60-65 C";
        case 3: return "65-70 C";
        case 4: return "70-75 C";
        default: return ">75 C";
    }
}

static int curve_delta(int band)
{
    switch (band) {
        case 0: return g_curve.delta_below55;
        case 1: return g_curve.delta_55_60;
        case 2: return g_curve.delta_60_65;
        case 3: return g_curve.delta_65_70;
        case 4: return g_curve.delta_70_75;
        default: return g_curve.delta_above75;
    }
}

/* Fronteira inferior de cada faixa: faixa 1 -> 55, 2 -> 60, 3 -> 65,
 * 4 -> 70, 5 -> 75. A faixa 0 (<55 C) nao tem fronteira inferior. */
static int band_lower_bound(int band)
{
    if (band <= 0) return 0;
    return 50 + band * 5;
}

/* Faixa com histerese: a faixa so muda quando a temperatura cruza a
 * fronteira com a margem HYST_DEG, para o cooler nao ficar subindo e
 * descendo quando a temperatura ronda a borda da faixa. Sobe e desce
 * uma faixa por vez (o laco trata saltos de varias faixas de uma vez).
 * Na primeira chamada, adota a faixa crua. */
static int curve_band_hyst(int temp_c)
{
    int raw = curve_band(temp_c);
    if (g_band < 0) {
        g_band = raw;
        return g_band;
    }
    while (raw > g_band && temp_c >= band_lower_bound(g_band + 1) + HYST_DEG)
        g_band++;
    while (raw < g_band && temp_c <= band_lower_bound(g_band) - HYST_DEG)
        g_band--;
    return g_band;
}

/* Curva continua: interpola o delta linearmente entre os nos
 * (55, d0), (60, d1), (65, d2), (70, d3), (75, d4), (80, d5), onde
 * d0..d5 sao os deltas do curve.ini. Abaixo de 55 C: d0. Acima de
 * 80 C: d5. A cada 1 C o delta sobe ~1 (rampa suave, sem saltos). */
static int curve_delta_continuous(int temp_c)
{
    static const int knots_temp[6] = {55, 60, 65, 70, 75, 80};
    int deltas[6] = {g_curve.delta_below55, g_curve.delta_55_60,
                     g_curve.delta_60_65, g_curve.delta_65_70,
                     g_curve.delta_70_75, g_curve.delta_above75};
    if (temp_c <= knots_temp[0]) return deltas[0];
    if (temp_c >= knots_temp[5]) return deltas[5];
    for (int i = 0; i < 5; i++) {
        if (temp_c >= knots_temp[i] && temp_c < knots_temp[i + 1]) {
            int t0 = knots_temp[i], t1 = knots_temp[i + 1];
            int d0 = deltas[i], d1 = deltas[i + 1];
            return d0 + (d1 - d0) * (temp_c - t0) / (t1 - t0);
        }
    }
    return deltas[5];
}

/* Threshold alvo para a temperatura atual: T0 - delta, com piso.
 * Em modo continuo, interpola o delta (sem faixa, sem histerese);
 * em degraus, usa a faixa com histerese. *band_out recebe a faixa
 * (-1 em continuo). Retorna tambem o delta usado, via *delta_out. */
static int curve_target_for_temp(int temp_c, int *band_out, int *delta_out)
{
    int delta;
    if (g_curve.continuous) {
        delta = curve_delta_continuous(temp_c);
        *band_out = -1;
    } else {
        int band = curve_band_hyst(temp_c);
        delta = curve_delta(band);
        *band_out = band;
    }
    if (delta_out)
        *delta_out = delta;
    int target = g_t0_deg - delta;
    if (target < g_curve.min_threshold) target = g_curve.min_threshold;
    if (target > g_t0_deg) target = g_t0_deg;
    return target;
}

/* Aviso de temperatura alta: notifica uma vez ao passar de WARN_TEMP e
 * so libera para avisar de novo quando cair abaixo de WARN_CLEAR. */
static void check_hot_warning(int temp_c)
{
    if (!g_warned_hot && temp_c >= WARN_TEMP) {
        g_warned_hot = 1;
        log_write("AVISO", "temperatura alta: %d C (aviso em %d C)", temp_c, WARN_TEMP);
        notify_fast("FanCurve PS4: atencao, PS4 a %d C.", temp_c);
    } else if (g_warned_hot && temp_c <= WARN_CLEAR) {
        g_warned_hot = 0;
        log_write("INFO", "temperatura voltou a %d C; aviso de calor liberado", temp_c);
    }
}

/* Status atual em uma linha, para ver no Xplorer sem abrir o log.
 * Reescrito a cada ciclo. band < 0 = curva continua (sem faixa). */
static void status_write(int temp_c, int band, int target_deg)
{
    FILE *f = fopen(STATUS_FILE, "w");
    if (!f)
        return;
    time_t now = time(NULL);
    struct tm tmv;
    struct tm *t = gmtime_r(&now, &tmv);
    if (t)
        fprintf(f, "%04d-%02d-%02d %02d:%02d:%02d UTC | ",
                t->tm_year + 1900, t->tm_mon + 1, t->tm_mday,
                t->tm_hour, t->tm_min, t->tm_sec);
    if (band >= 0)
        fprintf(f, "temp=%d C | faixa=%s (%s) | threshold=%d C | T0=%d C | aplicado=%d C | via=%s\n",
                temp_c, band_name(band), band_range(band), target_deg, g_t0_deg,
                g_applied_deg, g_use_table ? "tabela 28B" : "legado 10B");
    else
        fprintf(f, "temp=%d C | curva=continua | threshold=%d C | T0=%d C | aplicado=%d C | via=%s\n",
                temp_c, target_deg, g_t0_deg,
                g_applied_deg, g_use_table ? "tabela 28B" : "legado 10B");
    fclose(f);
}

/* Salva o perfil de fabrica no stock.txt, com linhas legiveis por
 * maquina (T0_FABRICA=, PERFIL10= e TABELA28= quando houver) para a
 * proxima carga poder reusar o valor mesmo que o console tenha
 * reiniciado quente. Usa os globais g_stock_table28/g_have_table
 * para a linha da tabela (sempre setados antes, em capture_stock). */
static void stock_save(const uint8_t p10[PROFILE_BYTES], int t0_deg)
{
    FILE *sf = fopen(STOCK_FILE, "w");
    if (!sf) {
        log_write("ERRO", "nao consegui escrever %s", STOCK_FILE);
        return;
    }
    time_t now = time(NULL);
    struct tm tmv;
    struct tm *t = gmtime_r(&now, &tmv);
    fprintf(sf, "FanCurve PS4 Payload %s - threshold de fabrica capturado na carga\n",
            PAYLOAD_VERSION);
    if (t)
        fprintf(sf, "data (UTC): %04d-%02d-%02d %02d:%02d:%02d\n",
                t->tm_year + 1900, t->tm_mon + 1, t->tm_mday,
                t->tm_hour, t->tm_min, t->tm_sec);
    fprintf(sf, "T0 (zona 0): %d C\n", t0_deg);
    fprintf(sf, "T0_FABRICA=%d\n", t0_deg);
    fprintf(sf, "PERFIL10=");
    for (int i = 0; i < PROFILE_BYTES; i++)
        fprintf(sf, "%02X ", p10[i]);
    fprintf(sf, "\nperfil 10B: ");
    for (int i = 0; i < PROFILE_BYTES; i++)
        fprintf(sf, "%02X ", p10[i]);
    if (g_have_table) {
        fprintf(sf, "\nTABELA28=");
        for (int i = 0; i < TABLE_BYTES; i++)
            fprintf(sf, "%02X ", g_stock_table28[i]);
    }
    fprintf(sf, "\nPara voltar ao padrao de fabrica: crie o arquivo %s\n"
                "ou mate o processo (PID em %s), ou desligue a fonte da tomada.\n",
            STOP_FILE, PID_FILE);
    fclose(sf);
}

/* Le o perfil de fabrica salvo no stock.txt (formato v1.01+).
 * Retorna 0 ok (preenche out10 e *t0), -1 se nao houver ou invalido.
 * A tabela 28B salva (TABELA28=) e opcional: se presente e valida,
 * preenche out28 e *have_table28. O stock.txt da 1.00 nao tem as
 * linhas T0_FABRICA=/PERFIL10= e e tratado como ausente (a captura
 * usa o perfil atual e salva no formato novo). */
static int stock_load_saved(uint8_t out10[PROFILE_BYTES], int *t0,
                            uint8_t out28[TABLE_BYTES], int *have_table28)
{
    FILE *f = fopen(STOCK_FILE, "r");
    if (!f)
        return -1;
    char line[256];
    int have_t0 = 0, have_perfil = 0;
    int saved_t0 = -1;
    uint8_t saved10[PROFILE_BYTES];
    uint8_t saved28[TABLE_BYTES];
    int got28 = 0;
    memset(saved10, 0, sizeof(saved10));
    memset(saved28, 0, sizeof(saved28));
    while (fgets(line, sizeof(line), f)) {
        if (strncmp(line, "T0_FABRICA=", 11) == 0) {
            saved_t0 = atoi(line + 11);
            have_t0 = 1;
        } else if (strncmp(line, "PERFIL10=", 9) == 0) {
            char *p = line + 9;
            int ok = 1;
            for (int i = 0; i < PROFILE_BYTES; i++) {
                char *end = NULL;
                long v = strtol(p, &end, 16);
                if (end == p || v < 0 || v > 255) {
                    ok = 0;
                    break;
                }
                saved10[i] = (uint8_t)v;
                p = end;
            }
            if (ok)
                have_perfil = 1;
        } else if (strncmp(line, "TABELA28=", 9) == 0) {
            char *p = line + 9;
            int ok = 1;
            for (int i = 0; i < TABLE_BYTES; i++) {
                char *end = NULL;
                long v = strtol(p, &end, 16);
                if (end == p || v < 0 || v > 255) {
                    ok = 0;
                    break;
                }
                saved28[i] = (uint8_t)v;
                p = end;
            }
            if (ok)
                got28 = 1;
        }
    }
    fclose(f);
    if (!have_t0 || !have_perfil)
        return -1;
    if (saved_t0 < 40 || saved_t0 > 100)
        return -1;
    if (saved10[TEMP_BYTE] != (uint8_t)saved_t0)
        return -1; /* inconsistente: byte 5 nao bate com o T0 salvo */
    /* A tabela salva, se houver, precisa concordar com o T0 salvo. */
    if (got28 && (int)(rd32le(saved28 + TABLE_D0_OFF) >> 8) != saved_t0)
        got28 = 0;
    memcpy(out10, saved10, PROFILE_BYTES);
    if (got28)
        memcpy(out28, saved28, TABLE_BYTES);
    *t0 = saved_t0;
    *have_table28 = got28;
    return 0;
}

/* ------------------------------------------------------------------ */
/* Captura do threshold de fabrica (T0)                               */
/* ------------------------------------------------------------------ */
static int capture_stock(void)
{
    uint8_t t28[TABLE_BYTES];
    uint8_t p10[PROFILE_BYTES];
    int live_t0 = -1;

    /* Tabela 28B primeiro: o T0 vem do d0 (parte inteira do 8.8). */
    if (fan_get_table(0, t28) == 0) {
        memcpy(g_stock_table28, t28, TABLE_BYTES);
        g_have_table = 1;
        live_t0 = (int)(rd32le(t28 + TABLE_D0_OFF) >> 8);
        log_hex("INFO", "tabela zona 0 capturada", t28, TABLE_BYTES);
        log_write("INFO", "zona 0: setpoint d0=0x%08X (%.1f C) d1=0x%08X d2=0x%08X",
                  rd32le(t28 + TABLE_D0_OFF),
                  rd32le(t28 + TABLE_D0_OFF) / 256.0,
                  rd32le(t28 + 8), rd32le(t28 + 12));
    } else {
        log_write("AVISO", "tabela 28B: leitura zona 0 falhou");
    }

    if (fan_get_profile10(p10) == 0) {
        memcpy(g_stock_profile10, p10, PROFILE_BYTES);
        log_hex("INFO", "perfil 10B capturado", p10, PROFILE_BYTES);
        if (live_t0 < 0) {
            live_t0 = p10[TEMP_BYTE];
            log_write("INFO", "T0 pelo perfil legado: %d C", live_t0);
        }
    } else {
        log_write("AVISO", "perfil 10B: leitura falhou");
    }

    if (live_t0 < 0) {
        log_write("ERRO", "nao consegui ler o threshold atual do console");
        return -1;
    }
    if (live_t0 < 40 || live_t0 > 100) {
        log_write("ERRO", "T0 lido (%d C) fora da faixa plausivel; saindo sem tocar na fan",
                  live_t0);
        return -1;
    }

    /* Se existe um T0 de fabrica salvo e ele e maior ou igual ao atual,
     * usa o salvo: o atual pode estar baixado por uma execucao anterior
     * que nao restaurou (reinicio com o console quente). Os deltas so
     * abaixam o threshold, entao o de fabrica nunca e menor que o atual;
     * se o salvo for menor que o atual, ele e suspeito e o atual vence. */
    uint8_t saved10[PROFILE_BYTES];
    uint8_t saved28[TABLE_BYTES];
    int saved_t0 = -1, saved_have_table = 0;
    if (stock_load_saved(saved10, &saved_t0, saved28, &saved_have_table) == 0) {
        if (saved_t0 >= live_t0) {
            memcpy(g_stock_profile10, saved10, PROFILE_BYTES);
            if (saved_have_table) {
                memcpy(g_stock_table28, saved28, TABLE_BYTES);
                g_have_table = 1;
            }
            g_t0_deg = saved_t0;
            log_write("INFO", "T0 de fabrica do stock.txt: %d C (atual lido: %d C)",
                      saved_t0, live_t0);
            g_use_table = (g_curve.table28 && g_have_table) ? 1 : 0;
            log_write("INFO", "via ativa: %s", g_use_table ? "tabela 28B" : "legado 10B");
            stock_save(g_stock_profile10, g_t0_deg);
            return 0;
        }
        log_write("AVISO", "stock.txt salvo (%d C) abaixo do atual (%d C); usando o atual",
                  saved_t0, live_t0);
    }

    g_t0_deg = live_t0;
    if (g_t0_deg < FAN_MIN_THRESHOLD) {
        log_write("AVISO", "T0 lido (%d C) abaixo do piso; usando piso %d C como base",
                  g_t0_deg, FAN_MIN_THRESHOLD);
        g_t0_deg = FAN_MIN_THRESHOLD;
    }
    log_write("INFO", "T0=%d C (threshold de fabrica, zona 0)", g_t0_deg);

    /* Via inicial: tabela 28B so se pedida no curve.ini e lida com
     * sucesso; senao, o legado 10B (provado). */
    g_use_table = (g_curve.table28 && g_have_table) ? 1 : 0;
    log_write("INFO", "via ativa: %s", g_use_table ? "tabela 28B" : "legado 10B");
    stock_save(g_stock_profile10, g_t0_deg);
    return 0;
}

/* ------------------------------------------------------------------ */
/* Interface web (1.03): servidor HTTP minimo para ajustar a curva    */
/* pelo navegador (PC/celular) na rede local.                         */
/*                                                                    */
/* Thread separada: nao bloqueia o loop da fan. A pagina (GET /)      */
/* mostra temperatura/threshold atuais e um formulario com os 6       */
/* deltas, o minimo, o modo e a tabela. O POST /save grava o          */
/* curve.ini (arquivo temporario + rename, atomico) e o loop aplica   */
/* a nova curva em ate 5 s. Tudo e limitado (delta 0-40, min 50-80).  */
/* Sem senha: rede domestica apenas, como o proprio GoldHEN.          */
/* Se a rede/porta falhar, o servidor desliga sozinho e a fan         */
/* continua funcionando normalmente.                                  */
/* ------------------------------------------------------------------ */

/* Valida uma string como IPv4 (a.b.c.d, cada 0-255). */
static int valid_ipv4(const char *s)
{
    if (!s || !*s) return 0;
    int parts = 0, cur = -1;
    for (const char *p = s; ; p++) {
        char c = *p;
        if (c >= '0' && c <= '9') {
            if (cur < 0) cur = 0;
            cur = cur * 10 + (c - '0');
            if (cur > 255) return 0;
        } else if (c == '.' || c == '\0') {
            if (cur < 0) return 0;
            parts++;
            cur = -1;
            if (c == '\0') break;
        } else {
            return 0;
        }
    }
    return parts == 4;
}

/* Descobre o IP do PS4 via sceNetCtlGetInfo (codigo 1 = IP). O
 * resultado e validado como IPv4; qualquer coisa estranha e ignorada
 * (o IP serve so p/ a notificacao; a pagina funciona sem ele). */
static int web_get_ip(char *out, size_t outsz)
{
    char buf[256];
    memset(buf, 0, sizeof(buf));
    if (sceNetCtlGetInfo(1, buf) != 0)
        return -1;
    buf[sizeof(buf) - 1] = '\0';
    if (!valid_ipv4(buf))
        return -1;
    snprintf(out, outsz, "%s", buf);
    return 0;
}

/* Extrai um campo inteiro do corpo do formulario (chave=valor), com
 * padrao e limites. */
static int form_int(const char *body, const char *key, int def, int lo, int hi)
{
    size_t klen = strlen(key);
    const char *p = body;
    while (p) {
        const char *hit = strstr(p, key);
        if (!hit) break;
        /* a chave precisa comecar no inicio ou apos '&', e ser seguida de '=' */
        if ((hit == body || hit[-1] == '&') && hit[klen] == '=') {
            int v = atoi(hit + klen + 1);
            if (v < lo) v = lo;
            if (v > hi) v = hi;
            return v;
        }
        p = hit + klen;
    }
    return def;
}

/* Verdadeiro se o campo tem exatamente o valor dado. */
static int form_is(const char *body, const char *key, const char *val)
{
    size_t klen = strlen(key);
    const char *p = body;
    while (p) {
        const char *hit = strstr(p, key);
        if (!hit) break;
        if ((hit == body || hit[-1] == '&') && hit[klen] == '=') {
            const char *v = hit + klen + 1;
            size_t vlen = strlen(val);
            return strncmp(v, val, vlen) == 0 &&
                   (v[vlen] == '&' || v[vlen] == '\0');
        }
        p = hit + klen;
    }
    return 0;
}

/* Grava a curva em curve.ini via arquivo temporario + rename (atomico:
 * o loop nunca le um arquivo pela metade). Retorna 0 ok. */
static int web_write_config(const Curve *c)
{
    char tmp[256];
    snprintf(tmp, sizeof(tmp), "%s.tmp", CONFIG_FILE);
    FILE *f = fopen(tmp, "w");
    if (!f) {
        log_write("ERRO", "web: nao consegui criar %s", tmp);
        return -1;
    }
    curve_fprint(f, c);
    if (fclose(f) != 0) {
        log_write("ERRO", "web: falha ao fechar %s", tmp);
        remove(tmp);
        return -1;
    }
    if (rename(tmp, CONFIG_FILE) != 0) {
        log_write("ERRO", "web: falha ao renomear %s p/ %s", tmp, CONFIG_FILE);
        remove(tmp);
        return -1;
    }
    return 0;
}

/* Threshold alvo para a temperatura atual, sem mexer no estado de
 * controle: curve_target_for_temp avanca a histerese (g_band) no modo
 * degraus, entao salva e restaura. -1 se nao ha leitura ou T0 ainda.
 * Usado pela pagina e pelo /status (medidor ao vivo). */
static int current_target_deg(void)
{
    if (g_t0_deg <= 0 || g_last_temp_c < 0)
        return -1;
    int band = -1, delta = 0;
    int saved_band = g_band;
    int target = curve_target_for_temp(g_last_temp_c, &band, &delta);
    g_band = saved_band;
    return target;
}

/* Monta a pagina HTML com os valores atuais. saved=1 mostra o aviso
 * de "curva salva". Retorna o tamanho escrito. */
/* Pagina HTML estilo MSI Afterburner (tema escuro, medidor circular,
 * grafico da curva e sliders). Campos mantidos: d0-d5, min, modo, tabela. */
static size_t web_page(char *buf, size_t bufsz, int saved)
{
    char temp_str[16], target_str[16];
    if (g_last_temp_c >= 0)
        snprintf(temp_str, sizeof(temp_str), "%d", g_last_temp_c);
    else
        snprintf(temp_str, sizeof(temp_str), "--");
    int cur_target = current_target_deg();
    if (cur_target >= 0)
        snprintf(target_str, sizeof(target_str), "%d", cur_target);
    else
        snprintf(target_str, sizeof(target_str), "--");
    char time_str[16] = "--:--:--";
    time_t lt = g_last_temp_time;
    if (lt > 0) {
        struct tm tmv;
        struct tm *tt = gmtime_r(&lt, &tmv);
        if (tt) snprintf(time_str, sizeof(time_str), "%02d:%02d:%02d", tt->tm_hour, tt->tm_min, tt->tm_sec);
    }
    const char *saved_msg = saved ? "<p class=\"ok\">Curva salva e aplicada!</p>\n" : "";
    char warn_buf[384] = "";
    if (g_t0_deg > 0 && g_curve.min_threshold > g_t0_deg)
        snprintf(warn_buf, sizeof(warn_buf),
            "<div style=\"background:#3a2a00;border:1px solid #ff6a00;border-radius:8px;padding:10px;margin:10px 0\">"
            "Atencao: o <b>Minimo</b> (%d &deg;C) esta acima do T0 de fabrica (%d &deg;C). "
            "Assim a curva nao faz efeito e o threshold fica no padrao de fabrica. "
            "Baixe o Minimo para abaixo de %d &deg;C.</div>\n",
            g_curve.min_threshold, g_t0_deg, g_t0_deg);
    const char *modo_disp = g_curve.continuous ? "continua" : "degraus";
    const char *via_disp = g_use_table ? "tabela 28B" : "legado 10B";
    const char *chk_cont = g_curve.continuous ? " checked" : "";
    const char *chk_degr = g_curve.continuous ? "" : " checked";
    const char *chk_t10 = g_curve.table28 ? "" : " checked";
    const char *chk_t28 = g_curve.table28 ? " checked" : "";
    const char *modo_str = g_curve.continuous ? "continuo" : "degraus";
    int tab_val = g_curve.table28 ? 28 : 10;

    /* Preset atual (para marcar o botao) e classes .on dos pills/botoes.
       O navegador do PS4 as vezes nao mostra bem o radio marcado, entao a
       opcao ativa fica laranja — fica claro o que esta selecionado. */
    const char *preset = preset_name_for(&g_curve);
    char preset_msg[64];
    if (preset)
        snprintf(preset_msg, sizeof(preset_msg), "Preset atual: <b>%s</b>", preset);
    else
        snprintf(preset_msg, sizeof(preset_msg), "Curva personalizada");
    const char *cls_cont = g_curve.continuous ? "pill on" : "pill";
    const char *cls_degr = g_curve.continuous ? "pill" : "pill on";
    const char *cls_t10 = g_curve.table28 ? "pill" : "pill on";
    const char *cls_t28 = g_curve.table28 ? "pill on" : "pill";
    const char *cls_sil = (preset && strcmp(preset, "Silencioso") == 0) ? "btn on" : "btn";
    const char *cls_pad = (preset && strcmp(preset, "Padrao") == 0) ? "btn on" : "btn";
    const char *cls_fri = (preset && strcmp(preset, "Frio") == 0) ? "btn on" : "btn";

    /* Medidor circular: raio 70 -> circunferencia ~440. */
    int t = g_last_temp_c;
    if (t < 0) t = 0;
    if (t > 100) t = 100;
    int gauge_fill = (t * 440) / 100;

    /* Grafico da curva: temp 50-85 -> x 20-290; delta 0-40 -> y 110-10. */
    int kd[8] = { g_curve.delta_below55, g_curve.delta_below55,
                  g_curve.delta_55_60, g_curve.delta_60_65,
                  g_curve.delta_65_70, g_curve.delta_70_75,
                  g_curve.delta_above75, g_curve.delta_above75 };
    int kt[8] = { 50, 55, 60, 65, 70, 75, 80, 85 };
    char points[256];
    int px = 0;
    for (int i = 0; i < 8; i++) {
        int x = 20 + (kt[i] - 50) * 270 / 35;
        int y = 110 - (kd[i] * 5) / 2;
        px += snprintf(points + px, sizeof(points) - (size_t)px, "%d,%d ", x, y);
    }
    int ct = g_last_temp_c;
    if (ct < 50) ct = 50;
    if (ct > 85) ct = 85;
    int cur_x = 20 + (ct - 50) * 270 / 35;

    int n = snprintf(buf, bufsz,
        "<!DOCTYPE html>\n"
        "<html lang=\"pt-BR\">\n"
        "<head><meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width, initial-scale=1\"><link rel=\"icon\" href=\"data:,\"><title>FanCurve PS4</title><style>"
        "body{font-family:sans-serif;background:#0b0b0d;color:#d8d8d8;max-width:560px;margin:0 auto;padding:14px}"
        "h1{font-size:22px;margin:4px 0 2px;color:#fff}.ver{font-size:12px;color:#ff6a00;font-weight:bold}"
        ".sub{color:#999;font-size:13px;margin:0 0 8px}"
        ".gauge{text-align:center;margin:6px 0}"
        ".row{display:flex;gap:8px;margin:10px 0}"
        ".stat{flex:1;background:#16161a;border:1px solid #26262b;border-radius:8px;padding:8px;text-align:center}"
        ".stat b{display:block;font-size:18px;color:#fff}"
        ".stat span{font-size:11px;color:#999}"
        ".card{background:#16161a;border:1px solid #26262b;border-radius:10px;padding:12px;margin:12px 0}"
        ".card h2{font-size:15px;margin:0 0 10px;color:#fff}"
        ".band{display:flex;align-items:center;gap:10px;margin:9px 0}"
        ".band label{width:72px;font-size:13px;color:#bbb;flex:none}"
        ".band span{width:32px;text-align:center;font-weight:bold;color:#ff6a00;flex:none}"
        "input[type=range]{-webkit-appearance:none;appearance:none;flex:1;height:6px;background:#2a2a2e;border-radius:3px;outline:none}"
        "input[type=range]::-webkit-slider-thumb{-webkit-appearance:none;width:18px;height:18px;border-radius:50%%;background:#ff6a00;border:2px solid #fff;cursor:pointer}"
        ".pill{display:inline-block;background:#222226;border:1px solid #333;padding:10px 16px;border-radius:16px;margin:2px;font-size:13px;color:#ddd;cursor:pointer}"
        "input[type=radio]{width:20px;height:20px;vertical-align:middle}"
        ".btn{display:inline-block;background:#222226;color:#eee;border:1px solid #444;border-radius:8px;padding:12px 18px;font-size:14px;margin:4px 4px 0 0;cursor:pointer}"
        ".pill.on{background:#ff6a00;border-color:#ff6a00;color:#fff}"
        ".btn.on{background:#ff6a00;border-color:#ff6a00;color:#fff}"
        ".save{display:block;width:100%%;background:#ff6a00;color:#fff;border:0;border-radius:8px;padding:13px;font-size:17px;font-weight:bold;margin-top:12px;cursor:pointer}"
        ".ok{color:#4ade80;font-weight:bold}"
        "small{color:#888}a{color:#ff8c42}"
        "</style></head>\n"
        "<body>\n"
        "<h1>FanCurve PS4 <span class=\"ver\">v%s</span></h1>\n"
        "<p class=\"sub\">Curva de temperatura -&gt; ventoinha do PS4</p>\n"
        "<div id=\"upd\" style=\"display:none;background:#3a2a00;border:1px solid #ff6a00;border-radius:8px;padding:10px;margin:10px 0\"></div>\n"
        "<div class=\"gauge\">"
        "<svg width=\"180\" height=\"180\" viewBox=\"0 0 180 180\">"
        "<circle cx=\"90\" cy=\"90\" r=\"70\" fill=\"none\" stroke=\"#222\" stroke-width=\"12\"/>"
        "<circle id=\"garc\" cx=\"90\" cy=\"90\" r=\"70\" fill=\"none\" stroke=\"#ff6a00\" stroke-width=\"12\" stroke-linecap=\"round\" stroke-dasharray=\"%d 440\" transform=\"rotate(-90 90 90)\"/>"
        "<text id=\"gtemp\" x=\"90\" y=\"96\" text-anchor=\"middle\" fill=\"#fff\" font-size=\"34\" font-weight=\"bold\">%s &deg;C</text>"
        "<text x=\"90\" y=\"122\" text-anchor=\"middle\" fill=\"#888\" font-size=\"12\">TEMP</text>"
        "</svg></div>\n"
        "<p style=\"text-align:center;margin:0 0 6px\"><small id=\"gtime\">Leitura as %s (UTC)</small> &nbsp;<a class=\"btn\" href=\"/\">Atualizar</a></p>\n"
        "<div class=\"row\">"
        "<div class=\"stat\"><b id=\"gthr\">%s &deg;C</b><span>Threshold</span></div>"
        "<div class=\"stat\"><b>%d &deg;C</b><span>T0 fabrica</span></div>"
        "<div class=\"stat\"><b>%s</b><span>Modo</span></div>"
        "<div class=\"stat\"><b>%s</b><span>Via</span></div>"
        "</div>\n"
        "%s"
        "%s"
        "<div class=\"card\"><h2>Grafico da curva</h2>"
        "<svg width=\"100%%\" viewBox=\"0 0 300 120\" style=\"display:block\">"
        "<line x1=\"20\" y1=\"110\" x2=\"290\" y2=\"110\" stroke=\"#333\"/>"
        "<line x1=\"20\" y1=\"10\" x2=\"20\" y2=\"110\" stroke=\"#333\"/>"
        "<polyline points=\"%s\" fill=\"none\" stroke=\"#ff6a00\" stroke-width=\"2\"/>"
        "<line id=\"gline\" x1=\"%d\" y1=\"10\" x2=\"%d\" y2=\"110\" stroke=\"#4ade80\" stroke-dasharray=\"4 3\"/>"
        "</svg>"
        "<small>Delta (&deg;C a menos no threshold) por temperatura. Linha verde = temp atual.</small></div>\n"
        "<form method=\"post\" action=\"/save\">\n"
        "<div class=\"card\"><h2>Curva (delta por faixa)</h2>\n"
        "<div class=\"band\"><label>&lt;55 &deg;C</label><input type=\"range\" name=\"d0\" min=\"0\" max=\"40\" value=\"%d\" oninput=\"document.getElementById('v0').textContent=this.value\"><span id=\"v0\">%d</span></div>\n"
        "<div class=\"band\"><label>55-60 &deg;C</label><input type=\"range\" name=\"d1\" min=\"0\" max=\"40\" value=\"%d\" oninput=\"document.getElementById('v1').textContent=this.value\"><span id=\"v1\">%d</span></div>\n"
        "<div class=\"band\"><label>60-65 &deg;C</label><input type=\"range\" name=\"d2\" min=\"0\" max=\"40\" value=\"%d\" oninput=\"document.getElementById('v2').textContent=this.value\"><span id=\"v2\">%d</span></div>\n"
        "<div class=\"band\"><label>65-70 &deg;C</label><input type=\"range\" name=\"d3\" min=\"0\" max=\"40\" value=\"%d\" oninput=\"document.getElementById('v3').textContent=this.value\"><span id=\"v3\">%d</span></div>\n"
        "<div class=\"band\"><label>70-75 &deg;C</label><input type=\"range\" name=\"d4\" min=\"0\" max=\"40\" value=\"%d\" oninput=\"document.getElementById('v4').textContent=this.value\"><span id=\"v4\">%d</span></div>\n"
        "<div class=\"band\"><label>&gt;75 &deg;C</label><input type=\"range\" name=\"d5\" min=\"0\" max=\"40\" value=\"%d\" oninput=\"document.getElementById('v5').textContent=this.value\"><span id=\"v5\">%d</span></div>\n"
        "<div class=\"band\"><label>Minimo</label><input type=\"range\" name=\"min\" min=\"50\" max=\"80\" value=\"%d\" oninput=\"document.getElementById('vmin').textContent=this.value\"><span id=\"vmin\">%d</span></div>\n"
        "</div>\n"
        "<div class=\"card\"><h2>Modo e tabela</h2>\n"
        "<label class=\"%s\" for=\"modo_cont\"><input type=\"radio\" id=\"modo_cont\" name=\"modo\" value=\"continuo\"%s> Continua</label>\n"
        "<label class=\"%s\" for=\"modo_degr\"><input type=\"radio\" id=\"modo_degr\" name=\"modo\" value=\"degraus\"%s> Degraus</label><br>\n"
        "<label class=\"%s\" for=\"tab_10\"><input type=\"radio\" id=\"tab_10\" name=\"tabela\" value=\"10\"%s> 10B (provada)</label>\n"
        "<label class=\"%s\" for=\"tab_28\"><input type=\"radio\" id=\"tab_28\" name=\"tabela\" value=\"28\"%s> 28B (experimental)</label>\n"
        "</div>\n"
        "<button class=\"save\" type=\"submit\">Salvar curva</button>\n"
        "</form>\n"
        "<div class=\"card\"><h2>Presets</h2>\n"
        "<p>%s</p>\n"
        "<form style=\"display:inline\" method=\"post\" action=\"/save\">"
        "<input type=\"hidden\" name=\"d0\" value=\"0\"><input type=\"hidden\" name=\"d1\" value=\"2\">"
        "<input type=\"hidden\" name=\"d2\" value=\"4\"><input type=\"hidden\" name=\"d3\" value=\"6\">"
        "<input type=\"hidden\" name=\"d4\" value=\"8\"><input type=\"hidden\" name=\"d5\" value=\"10\">"
        "<input type=\"hidden\" name=\"min\" value=\"50\">"
        "<input type=\"hidden\" name=\"modo\" value=\"%s\"><input type=\"hidden\" name=\"tabela\" value=\"%d\">"
        "<button class=\"%s\" type=\"submit\">Silencioso</button></form>\n"
        "<form style=\"display:inline\" method=\"post\" action=\"/save\">"
        "<input type=\"hidden\" name=\"d0\" value=\"0\"><input type=\"hidden\" name=\"d1\" value=\"4\">"
        "<input type=\"hidden\" name=\"d2\" value=\"9\"><input type=\"hidden\" name=\"d3\" value=\"14\">"
        "<input type=\"hidden\" name=\"d4\" value=\"19\"><input type=\"hidden\" name=\"d5\" value=\"24\">"
        "<input type=\"hidden\" name=\"min\" value=\"50\">"
        "<input type=\"hidden\" name=\"modo\" value=\"%s\"><input type=\"hidden\" name=\"tabela\" value=\"%d\">"
        "<button class=\"%s\" type=\"submit\">Padrao</button></form>\n"
        "<form style=\"display:inline\" method=\"post\" action=\"/save\">"
        "<input type=\"hidden\" name=\"d0\" value=\"0\"><input type=\"hidden\" name=\"d1\" value=\"6\">"
        "<input type=\"hidden\" name=\"d2\" value=\"12\"><input type=\"hidden\" name=\"d3\" value=\"18\">"
        "<input type=\"hidden\" name=\"d4\" value=\"24\"><input type=\"hidden\" name=\"d5\" value=\"30\">"
        "<input type=\"hidden\" name=\"min\" value=\"50\">"
        "<input type=\"hidden\" name=\"modo\" value=\"%s\"><input type=\"hidden\" name=\"tabela\" value=\"%d\">"
        "<button class=\"%s\" type=\"submit\">Frio</button></form>\n"
        "</div>\n"
        "<div class=\"card\"><h2>Parar o payload</h2>\n"
        "<p><small>Restaura o threshold de fabrica e encerra o payload. Para ligar de novo, rode pelo LaunchPad.</small></p>\n"
        "<form method=\"post\" action=\"/stop\"><button class=\"btn\" type=\"submit\" style=\"border-color:#c0392b;color:#ff6b5e\">Parar payload</button></form>\n"
        "</div>\n"
        "<p><a href=\"/\">Atualizar</a> &middot; <a href=\"https://github.com/ItsNotNILO/FanCurve-PS4\">FanCurve PS4 no GitHub</a></p>\n"
        "<p><small>Interface local (rede domestica, sem senha). Valores limitados: delta 0-40, minimo 50-80 &deg;C. A curva vale em ate 5 s; trocar a tabela exige reiniciar o payload.</small></p>\n"
        "<script>\n"
        "setTimeout(function(){try{\n"
        "if(!window.fetch)return;\n"
        "var CUR='%s';\n"
        "function cmp(a,b){var x=a.split('.'),y=b.split('.');for(var i=0;i<3;i++){var d=(parseInt(x[i]||'0',10)||0)-(parseInt(y[i]||'0',10)||0);if(d)return d;}return 0;}\n"
        "fetch('https://api.github.com/repos/ItsNotNILO/FanCurve-PS4/releases/latest').then(function(r){return r.json();}).then(function(j){\n"
        "if(!j||!j.tag_name||!j.html_url)return;\n"
        "var latest=String(j.tag_name).replace(/^v/,'');\n"
        "if(!/^[0-9.]+$/.test(latest))return;\n"
        "if(String(j.html_url).indexOf('https://github.com/')!==0)return;\n"
        "if(cmp(latest,CUR)>0){var d=document.getElementById('upd');if(d){d.innerHTML='Nova versao disponivel: <b>'+latest+'</b> (voce esta na '+CUR+'). <a href=\"'+j.html_url+'\">Baixar no GitHub</a>';d.style.display='block';}}\n"
        "}).catch(function(){});\n"
        "}catch(e){}},600);\n"
        "</script>\n"
        "<script>\n"
        "setInterval(function(){try{\n"
        "if(!window.fetch)return;\n"
        "fetch('/status').then(function(r){return r.json();}).then(function(j){\n"
        "if(!j)return;\n"
        "var t=j.temp,thr=j.thr;\n"
        "var gt=document.getElementById('gtemp');if(gt)gt.textContent=(t>=0?t:'--')+' \\u00b0C';\n"
        "var ga=document.getElementById('garc');if(ga){var f=t<0?0:(t>100?100:t);ga.setAttribute('stroke-dasharray',Math.round(f*440/100)+' 440');}\n"
        "var gh=document.getElementById('gthr');if(gh)gh.textContent=(thr>=0?thr:'--')+' \\u00b0C';\n"
        "var gm=document.getElementById('gtime');if(gm&&j.time)gm.textContent='Leitura as '+j.time+' (UTC)';\n"
        "var gl=document.getElementById('gline');if(gl&&t>=0){var ct=t<50?50:(t>85?85:t);var x=Math.round(20+(ct-50)*270/35);gl.setAttribute('x1',x);gl.setAttribute('x2',x);}\n"
        "}).catch(function(){});\n"
        "}catch(e){}},5000);\n"
        "</script>\n"
        "</body></html>\n",
        PAYLOAD_VERSION, gauge_fill, temp_str, time_str, target_str, g_t0_deg, modo_disp, via_disp, warn_buf, saved_msg, points, cur_x, cur_x,
        g_curve.delta_below55, g_curve.delta_below55,
        g_curve.delta_55_60, g_curve.delta_55_60,
        g_curve.delta_60_65, g_curve.delta_60_65,
        g_curve.delta_65_70, g_curve.delta_65_70,
        g_curve.delta_70_75, g_curve.delta_70_75,
        g_curve.delta_above75, g_curve.delta_above75,
        g_curve.min_threshold, g_curve.min_threshold,
        cls_cont, chk_cont, cls_degr, chk_degr, cls_t10, chk_t10, cls_t28, chk_t28,
        preset_msg,
        modo_str, tab_val, cls_sil, modo_str, tab_val, cls_pad, modo_str, tab_val, cls_fri, PAYLOAD_VERSION);
    if (n < 0) return 0;
    if ((size_t)n >= bufsz) return bufsz - 1; /* truncado: nunca passa do buffer */
    return (size_t)n;
}

/* Envia tudo (repete send ate completar ou falhar). */
static int web_send_all(int fd, const char *buf, size_t len)
{
    size_t sent = 0;
    while (sent < len) {
        int r = sceNetSend(fd, buf + sent, len - sent, 0);
        if (r <= 0) return -1;
        sent += (size_t)r;
    }
    return 0;
}

static int web_send_str(int fd, const char *s)
{
    return web_send_all(fd, s, strlen(s));
}

/* Procura Content-Length nos headers (duas casings comuns). */
static int web_content_length(const char *headers)
{
    const char *keys[2] = {"Content-Length:", "content-length:"};
    for (int k = 0; k < 2; k++) {
        const char *hit = strstr(headers, keys[k]);
        if (hit)
            return atoi(hit + strlen(keys[k]));
    }
    return 0;
}

/* Le uma requisicao HTTP (headers + corpo, se POST). Retorna 0 ok. */
static int web_read_request(int fd, char *buf, size_t bufsz, size_t *out_len)
{
    size_t n = 0;
    buf[0] = '\0';
    while (n < bufsz - 1) {
        char *hdr_end = strstr(buf, "\r\n\r\n");
        if (hdr_end) {
            size_t hdr_len = (size_t)(hdr_end + 4 - buf);
            int clen = web_content_length(buf);
            if (clen < 0) clen = 0;
            while (n < hdr_len + (size_t)clen && n < bufsz - 1) {
                int r = sceNetRecv(fd, buf + n, bufsz - 1 - n, 0);
                if (r <= 0) break;
                n += (size_t)r;
                buf[n] = '\0';
            }
            *out_len = n;
            return 0;
        }
        int r = sceNetRecv(fd, buf + n, bufsz - 1 - n, 0);
        if (r <= 0) {
            *out_len = n;
            return (n > 0) ? 0 : -1;
        }
        n += (size_t)r;
        buf[n] = '\0';
    }
    *out_len = n;
    return 0;
}

/* Atende um cliente (uma requisicao, depois fecha). */
static void web_handle_client(int fd)
{
    char req[WEB_REQ_MAX];
    size_t req_len = 0;
    if (web_read_request(fd, req, sizeof(req), &req_len) != 0 || req_len == 0)
        return;

    char method[8] = "", path[128] = "";
    sscanf(req, "%7s %127s", method, path);

    char *body = strstr(req, "\r\n\r\n");
    if (body) body += 4;
    else body = req + req_len;

    if (strcmp(method, "GET") == 0 &&
        (strcmp(path, "/") == 0 || strcmp(path, "/?ok=1") == 0)) {
        int saved = (strstr(path, "ok=1") != NULL);
        char html[WEB_HTML_MAX];
        size_t hlen = web_page(html, sizeof(html), saved);
        char hdr[256];
        int h = snprintf(hdr, sizeof(hdr),
            "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\n"
            "Content-Length: %zu\r\nConnection: close\r\n\r\n", hlen);
        if (h > 0) web_send_all(fd, hdr, (size_t)h);
        web_send_all(fd, html, hlen);
        return;
    }

    if (strcmp(method, "POST") == 0 && strcmp(path, "/save") == 0) {
        Curve nc = g_curve;
        nc.delta_below55 = form_int(body, "d0", nc.delta_below55, 0, FAN_MAX_DELTA);
        nc.delta_55_60 = form_int(body, "d1", nc.delta_55_60, 0, FAN_MAX_DELTA);
        nc.delta_60_65 = form_int(body, "d2", nc.delta_60_65, 0, FAN_MAX_DELTA);
        nc.delta_65_70 = form_int(body, "d3", nc.delta_65_70, 0, FAN_MAX_DELTA);
        nc.delta_70_75 = form_int(body, "d4", nc.delta_70_75, 0, FAN_MAX_DELTA);
        nc.delta_above75 = form_int(body, "d5", nc.delta_above75, 0, FAN_MAX_DELTA);
        nc.min_threshold = form_int(body, "min", nc.min_threshold, FAN_MIN_THRESHOLD, 80);
        if (form_is(body, "modo", "degraus")) nc.continuous = 0;
        else if (form_is(body, "modo", "continuo")) nc.continuous = 1;
        nc.table28 = (form_int(body, "tabela", nc.table28 ? 28 : 10, 10, 28) == 28);
        if (web_write_config(&nc) == 0) {
            log_write("INFO", "web: curva salva (deltas %d/%d/%d/%d/%d/%d min=%d modo=%s tabela=%s)",
                      nc.delta_below55, nc.delta_55_60, nc.delta_60_65,
                      nc.delta_65_70, nc.delta_70_75, nc.delta_above75,
                      nc.min_threshold, nc.continuous ? "continuo" : "degraus",
                      nc.table28 ? "28B" : "10B");
            web_send_str(fd, "HTTP/1.1 303 See Other\r\nLocation: /?ok=1\r\n"
                              "Content-Length: 0\r\nConnection: close\r\n\r\n");
        } else {
            web_send_str(fd, "HTTP/1.1 500 Internal Server Error\r\n"
                              "Content-Type: text/plain\r\nContent-Length: 11\r\n"
                              "Connection: close\r\n\r\nsave failed");
        }
        return;
    }

    if (strcmp(method, "POST") == 0 && strcmp(path, "/stop") == 0) {
        /* Responde primeiro e so depois cria o arquivo stop: o loop
           principal ve o arquivo em ate 500 ms, restaura o threshold de
           fabrica, notifica e sai. O arquivo e o mesmo mecanismo de
           parada ja usado via FTP/sinal. */
        const char *stop_html =
            "<!DOCTYPE html>\n<html lang=\"pt-BR\">\n<head><meta charset=\"utf-8\">"
            "<title>FanCurve PS4</title></head>\n"
            "<body style=\"font-family:sans-serif;background:#0b0b0d;color:#d8d8d8;padding:14px\">"
            "<h1>FanCurve PS4</h1>"
            "<p>O payload esta parando. O threshold de fabrica sera restaurado.</p>"
            "<p>A pagina sai do ar quando o payload encerrar.</p>"
            "</body></html>\n";
        char hdr[128];
        int h = snprintf(hdr, sizeof(hdr),
            "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\n"
            "Content-Length: %zu\r\nConnection: close\r\n\r\n", strlen(stop_html));
        if (h > 0) web_send_all(fd, hdr, (size_t)h);
        web_send_str(fd, stop_html);
        FILE *sf = fopen(STOP_FILE, "w");
        if (sf) fclose(sf);
        log_write("INFO", "web: parada pedida pela pagina (arquivo stop criado)");
        return;
    }

    /* Medidor ao vivo: a pagina consulta /status a cada 5 s e atualiza
       temperatura/threshold/hora sem recarregar (nao apaga os sliders
       em edicao). Resposta pequena em JSON. */
    if (strcmp(method, "GET") == 0 && strcmp(path, "/status") == 0) {
        char time_str[16] = "--:--:--";
        time_t lt = g_last_temp_time;
        if (lt > 0) {
            struct tm tmv;
            struct tm *tt = gmtime_r(&lt, &tmv);
            if (tt) snprintf(time_str, sizeof(time_str), "%02d:%02d:%02d",
                             tt->tm_hour, tt->tm_min, tt->tm_sec);
        }
        char json[128];
        int j = snprintf(json, sizeof(json),
            "{\"temp\":%d,\"thr\":%d,\"time\":\"%s\"}",
            g_last_temp_c, current_target_deg(), time_str);
        char hdr[192];
        int h = snprintf(hdr, sizeof(hdr),
            "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n"
            "Content-Length: %d\r\nConnection: close\r\n\r\n", j > 0 ? j : 0);
        if (h > 0) web_send_all(fd, hdr, (size_t)h);
        if (j > 0) web_send_all(fd, json, (size_t)j);
        return;
    }

    /* Favicon: o navegador do PS4 pede /favicon.ico a cada abertura e o
       servidor atende uma conexao por vez, entao o pedido somava uma
       espera inteira ao carregamento. A pagina ja diz <link rel="icon"
       href="data:,"> para ele nem pedir; se pedir mesmo assim, responde
       204 vazio na hora, sem corpo e sem bloquear a pagina. */
    if (strcmp(method, "GET") == 0 && strcmp(path, "/favicon.ico") == 0) {
        web_send_str(fd, "HTTP/1.1 204 No Content\r\nContent-Length: 0\r\n"
                         "Connection: close\r\n\r\n");
        return;
    }

    web_send_str(fd, "HTTP/1.1 404 Not Found\r\nContent-Type: text/plain\r\n"
                      "Content-Length: 9\r\nConnection: close\r\n\r\nNot found");
}

/* Thread do servidor web: aceita uma conexao por vez e atende. */
static void *web_server_thread(void *arg)
{
    (void)arg;
    while (!g_web_stop) {
        struct sockaddr_in client;
        unsigned int clen = sizeof(client);
        int cfd = sceNetAccept(g_web_listen_fd, (struct sockaddr *)&client, &clen);
        if (cfd < 0) {
            if (g_web_stop) break;
            sceKernelUsleep(100000); /* evita giro rapido em erro repetido */
            continue;
        }
        struct timeval tv;
        tv.tv_sec = 5;
        tv.tv_usec = 0;
        sceNetSetsockopt(cfd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        web_handle_client(cfd);
        sceNetSocketClose(cfd);
    }
    return NULL;
}

/* Sobe o servidor web (thread). Falha silenciosa (log + aviso): a fan
 * continua funcionando mesmo sem a interface. */
static void web_start(void)
{
    sceNetInit();

    int sfd = sceNetSocket("FanCurveWeb", AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (sfd < 0) {
        log_write("AVISO", "web: sceNetSocket falhou; interface web desativada");
        return;
    }
    int opt = 1;
    sceNetSetsockopt(sfd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    int bound_port = -1;
    for (int port = WEB_PORT_FIRST; port <= WEB_PORT_LAST; port++) {
        addr.sin_port = sceNetHtons((uint16_t)port);
        if (sceNetBind(sfd, (struct sockaddr *)&addr, sizeof(addr)) == 0) {
            bound_port = port;
            break;
        }
    }
    if (bound_port < 0 || sceNetListen(sfd, 4) != 0) {
        log_write("AVISO", "web: nao consegui escutar (portas %d-%d); interface web desativada",
                  WEB_PORT_FIRST, WEB_PORT_LAST);
        sceNetSocketClose(sfd);
        return;
    }

    g_web_listen_fd = sfd;
    g_web_port = bound_port;
    if (web_get_ip(g_web_ip, sizeof(g_web_ip)) != 0)
        g_web_ip[0] = '\0';

    pthread_t th;
    if (pthread_create(&th, NULL, web_server_thread, NULL) != 0) {
        log_write("AVISO", "web: pthread_create falhou; interface web desativada");
        sceNetSocketClose(sfd);
        g_web_listen_fd = -1;
        g_web_port = -1;
        return;
    }
    pthread_detach(th);

    if (g_web_ip[0]) {
        log_write("INFO", "web: interface em http://%s:%d/", g_web_ip, g_web_port);
        notify("FanCurve PS4 web: http://%s:%d/", g_web_ip, g_web_port);
    } else {
        log_write("INFO", "web: interface na porta %d (veja o IP em Configuracoes > Rede)", g_web_port);
        notify("FanCurve PS4 web na porta %d.", g_web_port);
    }
}

/* ------------------------------------------------------------------ */
/* Payload principal                                                  */
/* ------------------------------------------------------------------ */
int main(void)
{
    signal(SIGTERM, on_stop_signal);
    signal(SIGINT, on_stop_signal);
    signal(SIGHUP, on_stop_signal);

    mkdir(WORK_DIR, 0777);

    /* Uma instancia so: se outro FanCurve ja esta rodando (AutoRun +
       rodar de novo pelo LaunchPad), sai sem tocar na fan. O flock e
       liberado pelo kernel quando o processo morre, entao nao sobra
       trava velha depois de um crash ou falta de luz. Se o flock nao
       for suportado, segue sem a trava (comportamento anterior). */
    g_lock_fd = open(LOCK_FILE, O_CREAT | O_RDWR, 0644);
    if (g_lock_fd >= 0 && flock(g_lock_fd, LOCK_EX | LOCK_NB) != 0 &&
        errno == EWOULDBLOCK) {
        notify("FanCurve PS4 ja esta rodando.");
        return 0;
    }
    /* Um stop presente na carga e sempre velho (a instancia anterior
       ja morreu); nao pode derrubar esta carga. */
    if (access(STOP_FILE, F_OK) == 0)
        unlink(STOP_FILE);

    g_log = fopen(LOG_FILE, "a");
    log_write("INFO", "FanCurve PS4 Payload %s iniciando", PAYLOAD_VERSION);

    /* PID para encerrar o payload por sinal (SIGTERM/SIGINT/SIGHUP). */
    FILE *pf = fopen(PID_FILE, "w");
    if (pf) {
        fprintf(pf, "%d\n", (int)getpid());
        fclose(pf);
    }

    curve_load();

    g_icc_fd = open(ICC_DEV, O_RDWR);
    if (g_icc_fd < 0) {
        log_write("INFO", "open O_RDWR falhou; tentando O_RDONLY");
        g_icc_fd = open(ICC_DEV, O_RDONLY);
    }
    if (g_icc_fd < 0) {
        log_write("ERRO", "nao consegui abrir %s", ICC_DEV);
        notify("FanCurve PS4: nao consegui abrir /dev/icc_fan.");
        if (g_log) fclose(g_log);
        return 1;
    }
    log_write("INFO", "%s aberto (fd %d)", ICC_DEV, g_icc_fd);

    if (capture_stock() != 0) {
        notify("FanCurve PS4: nao consegui ler o threshold atual.");
        close(g_icc_fd);
        if (g_log) fclose(g_log);
        return 1;
    }

    /* Primeira aplicacao imediata (nao espera o primeiro ciclo de 5 s). */
    int temp_c = 0;
    int have_temp = (read_cpu_temp(&temp_c) == 0);
    if (!have_temp) {
        log_write("AVISO", "primeira leitura de temperatura falhou; mantendo T0");
    }
    int band = -1;
    int delta = 0;
    int target = have_temp ? curve_target_for_temp(temp_c, &band, &delta) : g_t0_deg;
    if (have_temp && target != g_t0_deg) {
        if (apply_target(target) == 0) {
            g_applied_deg = target;
            if (band >= 0)
                log_write("INFO", "temp %d C faixa %s (%s) -> threshold %d C (T0 %d - %d)",
                          temp_c, band_name(band), band_range(band), target,
                          g_t0_deg, delta);
            else
                log_write("INFO", "temp %d C continua -> threshold %d C (T0 %d - %d)",
                          temp_c, target, g_t0_deg, delta);
        } else {
            log_write("ERRO", "falha ao aplicar threshold inicial %d C", target);
            g_applied_deg = g_t0_deg;
        }
    } else {
        g_applied_deg = g_t0_deg;
        if (have_temp) {
            if (band >= 0)
                log_write("INFO", "temp %d C faixa %s (%s): threshold segue T0=%d C",
                          temp_c, band_name(band), band_range(band), g_t0_deg);
            else
                log_write("INFO", "temp %d C continua: threshold segue T0=%d C",
                          temp_c, g_t0_deg);
        }
    }
    if (have_temp)
        status_write(temp_c, band, target);
    if (have_temp) {
        g_last_temp_c = temp_c;
        g_last_temp_time = time(NULL);
    }
    notify("FanCurve PS4 ativo - T0 %d C.", g_t0_deg);
    log_write("INFO", "loop ativo: ciclo %d s, reaplicacao %d s, pare com %s",
              LOOP_SEC, REAPPLY_SEC, STOP_FILE);
    web_start(); /* interface web (nao bloqueia; falha silenciosa) */

    time_t last_apply = time(NULL);
    time_t last_tick = 0;
    int stop_by_file = 0;

    /* Loop: fatias de 500 ms para o arquivo stop / sinal responderem
     * rapido; a curva e avaliada a cada LOOP_SEC segundos. */
    for (;;) {
        for (int i = 0; i < LOOP_SEC * 2; i++) {
            sceKernelUsleep(500000);
            if (g_stop_requested || access(STOP_FILE, F_OK) == 0)
                goto stop;
        }

        time_t now = time(NULL);
        if (now - last_tick < LOOP_SEC)
            continue;
        last_tick = now;

        curve_maybe_reload(); /* rele o config so se o arquivo mudou */
        if (g_t0_deg > 0 && g_curve.min_threshold > g_t0_deg) {
            if (!g_min_warned) {
                log_write("AVISO", "minimo %d C acima do T0 %d C: a curva nao faz efeito",
                          g_curve.min_threshold, g_t0_deg);
                g_min_warned = 1;
            }
        } else {
            g_min_warned = 0;
        }

        have_temp = (read_cpu_temp(&temp_c) == 0);
        if (!have_temp) {
            g_temp_fail++;
            log_write("AVISO", "leitura de temperatura falhou (%d/%d)",
                      g_temp_fail, TEMP_FAIL_MAX);
            if (g_temp_fail >= TEMP_FAIL_MAX) {
                log_write("AVISO", "sem leitura de temperatura - mantendo threshold %d C",
                          g_applied_deg);
                continue;
            }
            continue;
        }
        g_temp_fail = 0;
        g_last_temp_c = temp_c;
        g_last_temp_time = time(NULL);

        check_hot_warning(temp_c);

        band = -1;
        delta = 0;
        target = curve_target_for_temp(temp_c, &band, &delta);

        int need_apply = (target != g_applied_deg) ||
                         (now - last_apply >= REAPPLY_SEC);
        if (need_apply) {
            if (apply_target(target) == 0) {
                if (target != g_applied_deg) {
                    if (band >= 0)
                        log_write("INFO", "temp %d C faixa %s (%s) -> threshold %d C (T0 %d - %d)",
                                  temp_c, band_name(band), band_range(band), target,
                                  g_t0_deg, delta);
                    else
                        log_write("INFO", "temp %d C continua -> threshold %d C (T0 %d - %d)",
                                  temp_c, target, g_t0_deg, delta);
                }
                g_applied_deg = target;
                last_apply = now;
            } else {
                log_write("ERRO", "falha ao aplicar threshold %d C; tentando de novo em %d s",
                          target, LOOP_SEC);
            }
        }
        status_write(temp_c, band, target);
    }

stop:
    stop_by_file = (access(STOP_FILE, F_OK) == 0);
    log_write("INFO", "parada pedida (%s); restaurando o threshold de fabrica",
              stop_by_file ? "arquivo stop" : "sinal");
    g_web_stop = 1; /* encerra o servidor web (o accept sai sozinho) */
    if (g_web_listen_fd >= 0)
        sceNetSocketClose(g_web_listen_fd);
    if (restore_stock() == 0) {
        notify_fast("FanCurve PS4: threshold restaurado p/ %d C.", g_t0_deg);
    } else {
        notify_fast("FanCurve PS4: FALHA ao restaurar - desligue a fonte p/ resetar.");
    }
    if (stop_by_file)
        unlink(STOP_FILE);
    unlink(PID_FILE);
    if (g_icc_fd >= 0)
        close(g_icc_fd);
    log_write("INFO", "FanCurve PS4 Payload encerrado");
    if (g_log)
        fclose(g_log);
    return 0;
}
