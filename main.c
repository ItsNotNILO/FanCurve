/*
 * FanCurve Payload 1.01 - curva de temperatura -> ventoinha (PS4 desbloqueado).
 *
 * Novidades da 1.01: histerese de 2 C na troca de faixa (o cooler nao
 * oscila na borda da faixa), T0 de fabrica persistido no stock.txt
 * (reiniciar com o console quente nao confunde o threshold baixado com
 * o de fabrica) e aviso por notificacao quando a CPU passa de 75 C.
 * A curva padrao e a mesma da 1.00.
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
 * Parada: nao ha botao OPTIONS num payload. Para parar, crie o arquivo
 * /data/fancurve/stop (via FTP) ou mate o processo pelo PID em
 * /data/fancurve/fancurve.pid - o payload restaura o threshold de
 * fabrica antes de sair. Desligar a fonte da tomada tambem reseta o
 * padrao de fabrica (Zer0xFF).
 *
 * Privilegio: payloads carregados pelo GoldHEN ja rodam com acesso de
 * root; nao ha jailbreak neste codigo (o .pkg usava libjbc, aqui nao
 * precisa). Sem video e sem controle: o acompanhamento e pelo log
 * (/data/fancurve/fancurve.log) e pelas notificacoes.
 */

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* Exports de libkernel.sprx resolvidos em runtime pelo loader (o SDK
 * resolve os simbolos pelo nome via NID). Nomes conferidos nos stubs do
 * ps4-payload-dev/sdk (sce_stubs/libkernel.c) e no FanCurve 1.00. */
extern int32_t sceKernelGetCpuTemperature(uint64_t *res);
extern int sceKernelSendNotificationRequest(int, void *, size_t, int);
extern int sceKernelUsleep(unsigned int microseconds);

#define PAYLOAD_VERSION "1.01"
#define WORK_DIR "/data/fancurve"
#define CONFIG_FILE WORK_DIR "/curve.ini"
#define LOG_FILE WORK_DIR "/fancurve.log"
#define STOCK_FILE WORK_DIR "/stock.txt"
#define PID_FILE WORK_DIR "/fancurve.pid"
#define STOP_FILE WORK_DIR "/stop"

#define ICC_DEV "/dev/icc_fan"
#define ICC_SET 0xC01C8F07UL /* set: escreve o perfil */
#define ICC_GET 0xC01C8F08UL /* get: le o perfil */
#define ICC_GET_TEMP 0xC0148F09UL /* op 8: temp medida (u16 @16) */

#define PROFILE_BYTES 10
#define TEMP_BYTE 5 /* graus inteiros do setpoint da zona 0 */

#define FAN_MIN_THRESHOLD 50 /* NUNCA abaixo disto (Zer0xFF) */
#define FAN_MAX_DELTA 40
#define LOOP_SEC 5
#define REAPPLY_SEC 60
#define TEMP_FAIL_MAX 3
#define HYST_DEG 2 /* histerese na troca de faixa: 2 C p/ subir ou descer */
#define WARN_TEMP 75 /* avisa quando a CPU passa disto */
#define WARN_CLEAR 72 /* libera o aviso quando cai abaixo disto */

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
} Curve;

static const Curve CURVE_DEFAULT = {0, 4, 9, 14, 19, 24, 50};

/* ------------------------------------------------------------------ */
/* Estado global                                                      */
/* ------------------------------------------------------------------ */
static FILE *g_log = NULL;
static int g_icc_fd = -1;
static Curve g_curve;
static Curve g_curve_logged; /* ultima curva registrada no log */
static int g_t0_deg = -1; /* threshold de fabrica lido do console */
static uint8_t g_stock_profile10[PROFILE_BYTES]; /* perfil exato, como capturado */
static int g_applied_deg = -1; /* ultimo threshold aplicado */
static int g_temp_fail = 0;
static int g_band = -1; /* faixa atual (com histerese); -1 = ainda nao definida */
static int g_warned_hot = 0; /* 1 = aviso de temperatura alta ja enviado */
static volatile sig_atomic_t g_stop_requested = 0;

/* ------------------------------------------------------------------ */
/* Log                                                                */
/* ------------------------------------------------------------------ */
static void log_write(const char *level, const char *fmt, ...)
{
    if (!g_log)
        return;
    char msg[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);

    time_t now = time(NULL);
    struct tm *t = gmtime(&now);
    if (t)
        fprintf(g_log, "[%04d-%02d-%02d %02d:%02d:%02d] [%-5s] %s\n",
                t->tm_year + 1900, t->tm_mon + 1, t->tm_mday,
                t->tm_hour, t->tm_min, t->tm_sec, level, msg);
    else
        fprintf(g_log, "[sem hora] [%-5s] %s\n", level, msg);
    fflush(g_log);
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

static void notify(const char *fmt, ...)
{
    char text[0x400];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(text, sizeof(text), fmt, ap);
    va_end(ap);

    sceKernelUsleep(2000000); /* 2 s p/ a ShellUI acompanhar */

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

/* Aplica o threshold alvo: le o perfil atual, troca so o byte 5,
 * escreve e confirma por releitura. Retorna 0 ok, -1 erro. */
static int apply_profile10(int target_deg)
{
    uint8_t cur[PROFILE_BYTES];
    if (fan_get_profile10(cur) != 0) {
        log_write("ERRO", "legado: leitura falhou");
        return -1;
    }
    log_hex("INFO", "ICC antes", cur, PROFILE_BYTES);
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
    log_hex("INFO", "ICC depois", back, PROFILE_BYTES);
    if (back[TEMP_BYTE] != (uint8_t)target_deg) {
        log_write("ERRO", "legado: verificacao falhou (lido %d, esperado %d)",
                  back[TEMP_BYTE], target_deg);
        return -1;
    }
    return 0;
}

/* Restaura o perfil exato capturado na inicializacao. Retorna 0 ok. */
static int restore_stock(void)
{
    if (fan_set_profile10(g_stock_profile10) != 0) {
        log_write("ERRO", "restauracao: escrita falhou");
        return -1;
    }
    uint8_t back[PROFILE_BYTES];
    if (fan_get_profile10(back) != 0) {
        log_write("ERRO", "restauracao: releitura falhou");
        return -1;
    }
    if (memcmp(back, g_stock_profile10, PROFILE_BYTES) != 0) {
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
static void curve_write_default(void)
{
    FILE *f = fopen(CONFIG_FILE, "w");
    if (!f) {
        log_write("ERRO", "nao consegui criar %s", CONFIG_FILE);
        return;
    }
    fprintf(f,
        "# FanCurve - curva temperatura -> threshold da ventoinha\n"
        "# delta = quantos graus ABAIXO do threshold de fabrica (T0) aplicar.\n"
        "# T0 e lido do console a cada carga; nunca assuma o valor de outro modelo.\n"
        "# Edite os deltas e salve: o payload rele a cada ciclo, sem reiniciar.\n"
        "# min_threshold nunca fica abaixo de 50.\n"
        "delta_below_55=0\n"
        "delta_55_60=4\n"
        "delta_60_65=9\n"
        "delta_65_70=14\n"
        "delta_70_75=19\n"
        "delta_above_75=24\n"
        "min_threshold=50\n");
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
        log_write("INFO", "curva: deltas %d/%d/%d/%d/%d/%d min=%d",
                  g_curve.delta_below55, g_curve.delta_55_60, g_curve.delta_60_65,
                  g_curve.delta_65_70, g_curve.delta_70_75, g_curve.delta_above75,
                  g_curve.min_threshold);
        g_curve_logged = g_curve;
    }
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

/* Threshold alvo para uma faixa: T0 - delta, com piso. */
static int curve_target_for_band(int band)
{
    int target = g_t0_deg - curve_delta(band);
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
        notify("FanCurve: atencao, PS4 a %d C.", temp_c);
    } else if (g_warned_hot && temp_c <= WARN_CLEAR) {
        g_warned_hot = 0;
        log_write("INFO", "temperatura voltou a %d C; aviso de calor liberado", temp_c);
    }
}

/* Salva o perfil de fabrica no stock.txt, com duas linhas legiveis por
 * maquina (T0_FABRICA= e PERFIL10=) para a proxima carga poder reusar
 * o valor mesmo que o console tenha reiniciado quente. */
static void stock_save(const uint8_t p10[PROFILE_BYTES], int t0_deg)
{
    FILE *sf = fopen(STOCK_FILE, "w");
    if (!sf) {
        log_write("ERRO", "nao consegui escrever %s", STOCK_FILE);
        return;
    }
    time_t now = time(NULL);
    struct tm *t = gmtime(&now);
    fprintf(sf, "FanCurve Payload %s - threshold de fabrica capturado na carga\n",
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
    fprintf(sf, "\nPara voltar ao padrao de fabrica: crie o arquivo %s\n"
                "ou mate o processo (PID em %s), ou desligue a fonte da tomada.\n",
            STOP_FILE, PID_FILE);
    fclose(sf);
}

/* Le o perfil de fabrica salvo no stock.txt (formato v1.01+).
 * Retorna 0 ok (preenche out10 e *t0), -1 se nao houver ou invalido.
 * O stock.txt da 1.00 nao tem as linhas T0_FABRICA=/PERFIL10= e e
 * tratado como ausente (a captura usa o perfil atual e salva no
 * formato novo). */
static int stock_load_saved(uint8_t out10[PROFILE_BYTES], int *t0)
{
    FILE *f = fopen(STOCK_FILE, "r");
    if (!f)
        return -1;
    char line[256];
    int have_t0 = 0, have_perfil = 0;
    int saved_t0 = -1;
    uint8_t saved10[PROFILE_BYTES];
    memset(saved10, 0, sizeof(saved10));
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
        }
    }
    fclose(f);
    if (!have_t0 || !have_perfil)
        return -1;
    if (saved_t0 < 40 || saved_t0 > 100)
        return -1;
    if (saved10[TEMP_BYTE] != (uint8_t)saved_t0)
        return -1; /* inconsistente: byte 5 nao bate com o T0 salvo */
    memcpy(out10, saved10, PROFILE_BYTES);
    *t0 = saved_t0;
    return 0;
}

/* ------------------------------------------------------------------ */
/* Captura do threshold de fabrica (T0)                               */
/* ------------------------------------------------------------------ */
static int capture_stock(void)
{
    uint8_t p10[PROFILE_BYTES];
    if (fan_get_profile10(p10) != 0) {
        log_write("ERRO", "nao consegui ler o perfil atual do console");
        return -1;
    }
    log_hex("INFO", "perfil 10B capturado", p10, PROFILE_BYTES);

    int live_t0 = p10[TEMP_BYTE];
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
    int saved_t0 = -1;
    if (stock_load_saved(saved10, &saved_t0) == 0) {
        if (saved_t0 >= live_t0) {
            memcpy(g_stock_profile10, saved10, PROFILE_BYTES);
            g_t0_deg = saved_t0;
            log_write("INFO", "T0 de fabrica do stock.txt: %d C (atual lido: %d C)",
                      saved_t0, live_t0);
            stock_save(g_stock_profile10, g_t0_deg);
            return 0;
        }
        log_write("AVISO", "stock.txt salvo (%d C) abaixo do atual (%d C); usando o atual",
                  saved_t0, live_t0);
    }

    memcpy(g_stock_profile10, p10, PROFILE_BYTES);
    g_t0_deg = live_t0;
    if (g_t0_deg < FAN_MIN_THRESHOLD) {
        log_write("AVISO", "T0 lido (%d C) abaixo do piso; usando piso %d C como base",
                  g_t0_deg, FAN_MIN_THRESHOLD);
        g_t0_deg = FAN_MIN_THRESHOLD;
    }
    log_write("INFO", "T0=%d C (threshold de fabrica, zona 0)", g_t0_deg);
    stock_save(g_stock_profile10, g_t0_deg);
    return 0;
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
    g_log = fopen(LOG_FILE, "a");
    log_write("INFO", "FanCurve Payload %s iniciando", PAYLOAD_VERSION);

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
        notify("FanCurve: nao consegui abrir /dev/icc_fan.");
        if (g_log) fclose(g_log);
        return 1;
    }
    log_write("INFO", "%s aberto (fd %d)", ICC_DEV, g_icc_fd);

    if (capture_stock() != 0) {
        notify("FanCurve: nao consegui ler o threshold atual.");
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
    int band = have_temp ? curve_band_hyst(temp_c) : 0;
    int target = have_temp ? curve_target_for_band(band) : g_t0_deg;
    if (have_temp && target != g_t0_deg) {
        if (apply_profile10(target) == 0) {
            g_applied_deg = target;
            log_write("INFO", "temp %d C faixa %s (%s) -> threshold %d C (T0 %d - %d)",
                      temp_c, band_name(band), band_range(band), target,
                      g_t0_deg, curve_delta(band));
        } else {
            log_write("ERRO", "falha ao aplicar threshold inicial %d C", target);
            g_applied_deg = g_t0_deg;
        }
    } else {
        g_applied_deg = g_t0_deg;
        if (have_temp)
            log_write("INFO", "temp %d C faixa %s (%s): threshold segue T0=%d C",
                      temp_c, band_name(band), band_range(band), g_t0_deg);
    }
    notify("FanCurve ativo - T0 %d C.", g_t0_deg);
    log_write("INFO", "loop ativo: ciclo %d s, reaplicacao %d s, pare com %s",
              LOOP_SEC, REAPPLY_SEC, STOP_FILE);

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

        curve_load(); /* rele o config: ajuste sem reiniciar */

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

        check_hot_warning(temp_c);

        band = curve_band_hyst(temp_c);
        target = curve_target_for_band(band);

        int need_apply = (target != g_applied_deg) ||
                         (now - last_apply >= REAPPLY_SEC);
        if (need_apply) {
            if (apply_profile10(target) == 0) {
                if (target != g_applied_deg) {
                    log_write("INFO", "temp %d C faixa %s (%s) -> threshold %d C (T0 %d - %d)",
                              temp_c, band_name(band), band_range(band), target,
                              g_t0_deg, curve_delta(band));
                } else {
                    log_write("INFO", "reaplicacao de seguranca: threshold %d C", target);
                }
                g_applied_deg = target;
                last_apply = now;
            } else {
                log_write("ERRO", "falha ao aplicar threshold %d C; tentando de novo em %d s",
                          target, LOOP_SEC);
            }
        }
    }

stop:
    stop_by_file = (access(STOP_FILE, F_OK) == 0);
    log_write("INFO", "parada pedida (%s); restaurando o threshold de fabrica",
              stop_by_file ? "arquivo stop" : "sinal");
    if (restore_stock() == 0) {
        notify("FanCurve: threshold restaurado p/ %d C.", g_t0_deg);
    } else {
        notify("FanCurve: FALHA ao restaurar - desligue a fonte p/ resetar.");
    }
    if (stop_by_file)
        unlink(STOP_FILE);
    unlink(PID_FILE);
    if (g_icc_fd >= 0)
        close(g_icc_fd);
    log_write("INFO", "FanCurve Payload encerrado");
    if (g_log)
        fclose(g_log);
    return 0;
}
