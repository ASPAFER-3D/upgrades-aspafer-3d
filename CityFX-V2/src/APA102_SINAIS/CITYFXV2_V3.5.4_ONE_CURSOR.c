/*******************************************************************************
 * CITYFX_V2 - 6 FEEDBACKS + LED EM PB (bancada) - ONE CURSOR
 * ATtiny4313 @ 8MHz Internal RC
 * Versao: V3.5.4_ONE_CURSOR - 11/03/2026
 *
 * REGRA: Nunca sobrescrever versoes antigas. Novas alteracoes = novo ficheiro.
 *
 * CHANGELOG V3.5.4:
 * CORRECAO overflow +68 bytes (~89 bytes liberados, margem ~21 bytes):
 *   FIX #1: tick_1hz removido (ISR setava, loop nunca consumia): ~8 bytes
 *   FIX #2: clock_timing removido (CV548 OK p/ EEPROM, sem uso runtime): ~6 bytes
 *   FIX #3: fade_speed var removida (slot EEPROM mantido para futuro): ~6 bytes
 *   FIX #4: sm_timeout + ack_timeout uint8_t (eram uint16_t): ~8 bytes
 *   FIX #5: Fade logic em ex_aspec_simp() removida: ~16 bytes
 *   FIX #6: apply_cascade bloqueia tipo==3 (patios sem cascata, como V3.2.1): ~25 bytes
 *   FIX #7: apply_cascade usa spi_dirty em vez de SPI direto (E4 corrigido): ~8 bytes
 *   FIX #8: led_feedback() simplificada: ~4 bytes
 *   FIX #9: ee_write outer read check removido (eeprom_update_byte ja faz): ~8 bytes
 * CORRECAO E5: config_default inicializa EE_CV551 (evita 0xFF na 1a gravacao)
 * CORRECAO E6: CV551 excluido da janela write Service Mode (ACK falso corrigido)
 * CORRECAO LED_ON/LED_OFF: usa sbi/cbi (consistencia com SPI)
 *
 * ERROS PENDENTES PARA AVALIACAO NA BANCADA:
 * [!] E1: LED_DEBUG_PB=PB0 conflita com SPI Canal 0
 *         boot led_feedback(2) envia pulsos no DATA do canal 0 APA102
 *         SOLUCAO: desconectar canal 0 durante boot, ou mover LED para PD1
 *
 * CHANGELOG V3.5.3: TIMSK/MCUCR/GIMSK (ATtiny4313 herda nomes ATtiny2313)
 * CHANGELOG V3.5.2: CRC EEPROM removido (~80 bytes flash)
 * CHANGELOG V3.5.1: spi_dirty/aspecto_atual + 6 feedbacks + CV567/568
 * CHANGELOG V3.3.0: sbi/cbi atomico + dirty flag + cascata patios
 *
 * BASE: CityFX_V1_C + ServoPoint (Service Mode)
 * REFERENCIA: ROA (Regulamento Operacional Abstrato) ANEXO A
 * VALIDACAO: Sr. Ganzela (FEPASA - 30 anos operacao)
 *
 * TOTAL CVs: 18 ativos | EEPROM: 32 bytes | Flash: ~4007 bytes estimado
 ******************************************************************************/

#define F_CPU 8000000UL
#include <avr/io.h>
#include <avr/interrupt.h>
#include <avr/eeprom.h>
#include <avr/wdt.h>
#include <avr/pgmspace.h>
#include <util/delay.h>
#include <string.h>

/*******************************************************************************
 * MACROS DE I/O (sbi/cbi - operacoes atomicas, 1 instrucao AVR)
 ******************************************************************************/
#ifndef sbi
#define sbi(port, bit)   ((port) |=  _BV(bit))
#endif
#ifndef cbi
#define cbi(port, bit)   ((port) &= ~_BV(bit))
#endif

/*******************************************************************************
 * HARDWARE
 ******************************************************************************/
#define OUTPUT_PORT     PORTB
#define OUTPUT_DDR      DDRB
#define DCC_PIN         PD2
#define LED_DEBUG_PB    PB0             /* [!] E1: conflita com SPI canal 0 */
#define LED_ON()        sbi(PORTB, LED_DEBUG_PB)
#define LED_OFF()       cbi(PORTB, LED_DEBUG_PB)

/*******************************************************************************
 * DCC TIMING
 ******************************************************************************/
#define BIT_THRESHOLD   150
#define T_NOISE         50
#define T_GAP           500
#define PRE_MIN         10
#define PRE_MIN_SM      20

#define ST_PRE      0
#define ST_DATA     1
#define ST_END      2

/*******************************************************************************
 * EEPROM LAYOUT
 ******************************************************************************/
#define EE_MAGIC        0x08
#define EE_CV_BASE      0x10

/*******************************************************************************
 * CVs
 ******************************************************************************/
#define CV513           513     /* Endereco DCC (1-255) */
#define CV545           545     /* Companhia (0=FEPASA..4=SPSF, 0xFF=simples) */
#define CV546           546     /* Modo LED (0=APA102, 1=SK9822) */
#define CV547           547     /* Brilho (0-255) */
#define CV548           548     /* Clock/Timing reservado (sem efeito runtime) */
#define CV549           549     /* Fade speed reservado (sem efeito runtime) */
#define CV550           550     /* Tipo layout ROA (0-4) */
#define CV552           552     /* Grupo cascata A (bitmap canal 0-6) */
#define CV553           553     /* Grupo cascata B (bitmap canal 0-6) */
#define CV554           554     /* Grupo cascata C (bitmap canal 0-6) */
#define CV555           555     /* Feedback enable (bit0=PD0..bit5=PD6) */
#define CV556           556     /* PD3 -> canal PB (0-6) */
#define CV557           557     /* PD4 -> canal PB (0-6) */
#define CV558           558     /* PD5 -> canal PB (0-6) */
#define CV559           559     /* PD6 -> canal PB (0-6) */
#define CV567           567     /* PD0 -> canal PB (0-6) */
#define CV568           568     /* PD1 -> canal PB (0-6) */

#define EE_CV513        (EE_CV_BASE + 0)
#define EE_CV545        (EE_CV_BASE + 1)
#define EE_CV546        (EE_CV_BASE + 2)
#define EE_CV547        (EE_CV_BASE + 3)
#define EE_CV548        (EE_CV_BASE + 4)
#define EE_CV549        (EE_CV_BASE + 5)
#define EE_CV550        (EE_CV_BASE + 6)
#define EE_CV551        (EE_CV_BASE + 7)   /* reservado – inicializado para evitar 0xFF */
#define EE_CV552        (EE_CV_BASE + 8)
#define EE_CV553        (EE_CV_BASE + 9)
#define EE_CV554        (EE_CV_BASE + 10)
#define EE_CV555        (EE_CV_BASE + 11)
#define EE_CV556        (EE_CV_BASE + 12)
#define EE_CV557        (EE_CV_BASE + 13)
#define EE_CV558        (EE_CV_BASE + 14)
#define EE_CV559        (EE_CV_BASE + 15)
/* 0x10+16..29: reservado para futura CV560-566 (XYZ configuravel por canal) */
#define EE_CV567        (EE_CV_BASE + 30)
#define EE_CV568        (EE_CV_BASE + 31)
#define EE_CV_BYTES     32

/*******************************************************************************
 * TABELA DE CORES ASPECTOS FEPASA / SPSF (PROGMEM)
 * FEPASA (COMP=0) e SPSF (COMP=4) usam os mesmos aspectos ROA Anexo A.
 * A diferenca entre companhias esta na pintura do material rodante,
 * nao na simbologia de sinalizacao.
 ******************************************************************************/
typedef struct { uint8_t r, g, b, blink; } cor_led_t;

const cor_led_t aspectos_fepasa[14] PROGMEM = {
    {255,   0,   0, 0},  /* A0:  Vermelho fixo        (Parada)          */
    {255, 128,   0, 0},  /* A1:  Vermelho+Amarelo fixo (Restrito)        */
    {255, 180,   0, 0},  /* A2:  Amarelo fixo         (Limitado)         */
    {255, 180,   0, 0},  /* A3:  Amarelo+Amarelo fixo (Lim-Lim)          */
    {  0, 255,   0, 0},  /* A4:  Verde fixo           (Livre)            */
    {128, 255,   0, 0},  /* A5:  Verde+Amarelo fixo   (Lim-Livre)        */
    {  0, 255, 128, 0},  /* A6:  Verde+Verde fixo     (Livre-Lim)        */
    {  0,   0,   0, 0},  /* A7:  RESERVADO                               */
    {255, 180,   0, 1},  /* A8:  Amarelo PISCANTE     (Manobra / anao)   */
    {148,   0, 211, 1},  /* A9:  Violeta PISCANTE     (Patio manutencao) */
    {255, 180,   0, 0},  /* A10: Amarelo FIXO         (Anao distante)    */
    {255, 180,   0, 1},  /* A11: Amarelo PISCANTE     (Anao reducao)     */
    {255,   0,   0, 0},  /* A12: COMPOSTO Sup:Vm+Inf:Am (Patio aberto)   */
    {255,   0,   0, 1},  /* A13: Vermelho PISCANTE    (Patio fechado)    */
};

/*******************************************************************************
 * COMPANHIAS
 ******************************************************************************/
#define COMP_FEPASA         0
#define COMP_RUMO           1
#define COMP_MRS            2
#define COMP_CPEFS          3
#define COMP_SPSF           4
#define COMP_SAIDAS_SIMPLES 0xFF

/*******************************************************************************
 * ASPECTOS FEPASA (A0-A13)
 ******************************************************************************/
#define A0_PARADA           0
#define A1_RESTRITO         1
#define A2_LIMITADO         2
#define A3_LIM_LIM          3
#define A4_LIVRE            4
#define A5_LIM_LIVRE        5
#define A6_LIVRE_LIM        6
#define A7_RESERVADO        7
#define A8_MANOBRA          8
#define A9_MANUTENCAO       9
#define A10_ANAO_AVISO     10
#define A11_ANAO_REDUCAO   11
#define A12_PATIO_ABERTO   12
#define A13_PATIO_FECHADO  13

/*******************************************************************************
 * VARIAVEIS GLOBAIS
 ******************************************************************************/
/* DCC Decoder */
static volatile uint16_t dcc_tm;
static volatile uint8_t  dcc_pr, dcc_bi, dcc_by, dcc_ln, dcc_st;
static volatile uint8_t  pkt[6];
static volatile uint8_t  pkt_ok;
static volatile uint8_t  dcc_preamble_count;

/* Configuracao */
static uint8_t decoder_addr;
static uint8_t companhia;
static uint8_t modo_led;
static uint8_t brilho;
/* clock_timing REMOVIDO: CV548 grava EEPROM, sem variavel runtime */
/* fade_speed   REMOVIDO: CV549 grava EEPROM, sem variavel runtime */

/* Layout ROA */
static uint8_t tipo_layout;
static uint8_t grupo_a, grupo_b, grupo_c;

/* Feedback: pd_pin_map[i] = pino PD fisico para pd_to_pb[i] */
static uint8_t feedback_enable;
static uint8_t pd_to_pb[6];
static const uint8_t pd_pin_map[6] = {0, 1, 3, 4, 5, 6}; /* PD0,PD1,PD3-6 */

/* Canais (XYZ fixo no firmware – futuro: CV560-566 via Service Mode) */
static uint16_t canal_xyz[7];

/* Estado */
static uint8_t  outputs_state;
static uint8_t  blink_state;
static uint8_t  aspecto_atual[7];
static uint8_t  spi_dirty = 0;

/* Service Mode */
static uint8_t  sm_active;
static uint8_t  sm_timeout;   /* uint8_t: SM_TIMEOUT_MS/20=250 <= 255 OK */
static uint8_t  ack_active;
static uint8_t  ack_timeout;  /* uint8_t: valor fixo 1 tick */

/* Timer */
static volatile uint8_t tick_20ms;
/* tick_1hz REMOVIDO: ISR setava, loop nunca consumia */

/*******************************************************************************
 * FUNCOES EEPROM
 ******************************************************************************/
static uint8_t ee_read(uint8_t addr) {
    return eeprom_read_byte((uint8_t*)(uintptr_t)addr);
}

static void ee_write(uint8_t addr, uint8_t val) {
    /* eeprom_update_byte ja faz read-before-write internamente */
    eeprom_update_byte((uint8_t*)(uintptr_t)addr, val);
}

/*******************************************************************************
 * PROTOCOLO APA102 / SK9822 (SPI bit-banging, sbi/cbi atomicos)
 ******************************************************************************/
static void spi_clk(uint8_t tipo_led) {
    sbi(PORTB, PB7);
    if (tipo_led == 1) { _delay_us(2); } else { _delay_us(1); }
    cbi(PORTB, PB7);
    if (tipo_led == 1) { _delay_us(2); } else { _delay_us(1); }
}

static void spi_tx(uint8_t porta, uint8_t byte, uint8_t tipo_led) {
    for (uint8_t i = 0; i < 8; i++) {
        if (byte & 0x80) { sbi(PORTB, porta); } else { cbi(PORTB, porta); }
        byte <<= 1;
        spi_clk(tipo_led);
    }
}

static void led_sf(uint8_t porta, uint8_t tipo) {
    for (uint8_t i = 0; i < 4; i++) spi_tx(porta, 0x00, tipo);
}

static void led_ef(uint8_t porta, uint8_t num_leds, uint8_t tipo) {
    uint8_t n = (num_leds / 2) + 1;
    for (uint8_t i = 0; i < n; i++) spi_tx(porta, 0xFF, tipo);
}

static void led_px(uint8_t porta, uint8_t brightness,
                   uint8_t r, uint8_t g, uint8_t b, uint8_t tipo) {
    spi_tx(porta, 0xE0 | (brightness & 0x1F), tipo);
    spi_tx(porta, b, tipo);
    spi_tx(porta, g, tipo);
    spi_tx(porta, r, tipo);
}

/*******************************************************************************
 * FEEDBACK - PD0, PD1, PD3-6 (PD2=DCC ignorado)
 ******************************************************************************/
static uint8_t read_feedback(uint8_t pd_pin) {
    if (pd_pin == 0 || pd_pin == 1 || (pd_pin >= 3 && pd_pin <= 6))
        return (PIND >> pd_pin) & 1;
    return 0;
}

static uint8_t apply_feedback_to_aspect(uint8_t canal, uint8_t aspecto_base) {
    if (feedback_enable == 0) return aspecto_base;
    for (uint8_t i = 0; i < 6; i++) {
        if (pd_to_pb[i] == canal && (feedback_enable & (1 << i))) {
            if (read_feedback(pd_pin_map[i]) == 0) return A0_PARADA;
        }
    }
    return aspecto_base;
}

/*******************************************************************************
 * LOOKUP ROA - ANEXO A (validado Sr. Ganzela)
 ******************************************************************************/
static uint8_t lookup_roa(uint8_t tipo, uint16_t xyz, uint8_t activate) {
    if (tipo == 0) {          /* Linha dupla com crossover */
        if (xyz >= 300) return activate ? A5_LIM_LIVRE : A4_LIVRE;
        if (xyz >= 200) return A6_LIVRE_LIM;
        if (xyz >= 100) return activate ? A8_MANOBRA : A10_ANAO_AVISO;
    } else if (tipo == 1) {   /* Estacoes */
        if (xyz >= 300) return activate ? A4_LIVRE : A2_LIMITADO;
        if (xyz >= 100) return activate ? A8_MANOBRA : A0_PARADA;
    } else if (tipo == 2) {   /* Linha unica com desvio */
        if (xyz >= 300) return activate ? A4_LIVRE : A5_LIM_LIVRE;
        if (xyz >= 200) return A6_LIVRE_LIM;
    } else if (tipo == 3) {   /* Patios */
        if (xyz == 201) return activate ? A12_PATIO_ABERTO : A13_PATIO_FECHADO;
        if (xyz >= 300) return activate ? A1_RESTRITO : A0_PARADA;
        if (xyz >= 100) return activate ? A8_MANOBRA : A0_PARADA;
    } else if (tipo == 4) {   /* Viradores */
        if (xyz >= 300) return activate ? A2_LIMITADO : A0_PARADA;
        if (xyz >= 100) return activate ? A8_MANOBRA : A0_PARADA;
    }
    return A0_PARADA;
}

/*******************************************************************************
 * EXIBICAO DE ASPECTOS
 ******************************************************************************/
static void ex_aspec_simp(uint8_t porta, uint8_t aspecto, uint8_t total_leds) {
    if (total_leds == 0) return;
    cor_led_t cor;
    memcpy_P(&cor, &aspectos_fepasa[aspecto], sizeof(cor_led_t));
    uint8_t exibir = !(cor.blink && !blink_state);
    uint8_t tipo   = modo_led;
    uint8_t bright = (brilho >> 3);
    /* fade removido para economizar flash – CV549 ainda armazenavel via SM */
    led_sf(porta, tipo);
    for (uint8_t i = 0; i < total_leds; i++) {
        if (exibir) led_px(porta, bright, cor.r, cor.g, cor.b, tipo);
        else        led_px(porta, 0, 0, 0, 0, tipo);
    }
    led_ef(porta, total_leds, tipo);
}

static void ex_aspec_a12(uint8_t porta, uint16_t xyz) {
    uint8_t x = (uint8_t)((xyz / 100) % 10);
    uint8_t y = (uint8_t)((xyz / 10)  % 10);
    uint8_t z = (uint8_t)(xyz % 10);
    uint8_t total = x + y + z;
    if (total == 0) return;
    uint8_t tipo  = modo_led;
    uint8_t bright = (brilho >> 3);
    led_sf(porta, tipo);
    for (uint8_t i = 0; i < x; i++) led_px(porta, bright, 255,   0,   0, tipo);
    for (uint8_t i = 0; i < y; i++) led_px(porta, 0,      0,     0,   0, tipo);
    for (uint8_t i = 0; i < z; i++) led_px(porta, bright, 255, 180,   0, tipo);
    led_ef(porta, total, tipo);
}

/*******************************************************************************
 * FUNCOES CV
 ******************************************************************************/
static uint8_t read_cv(uint16_t cv_num) {
    switch (cv_num) {
        case CV513: return ee_read(EE_CV513);
        case CV545: return ee_read(EE_CV545);
        case CV546: return ee_read(EE_CV546);
        case CV547: return ee_read(EE_CV547);
        case CV548: return ee_read(EE_CV548);
        case CV549: return ee_read(EE_CV549);
        case CV550: return ee_read(EE_CV550);
        case CV552: return ee_read(EE_CV552);
        case CV553: return ee_read(EE_CV553);
        case CV554: return ee_read(EE_CV554);
        case CV555: return ee_read(EE_CV555);
        case CV556: return ee_read(EE_CV556);
        case CV557: return ee_read(EE_CV557);
        case CV558: return ee_read(EE_CV558);
        case CV559: return ee_read(EE_CV559);
        case CV567: return ee_read(EE_CV567);
        case CV568: return ee_read(EE_CV568);
        default:    return 0;
    }
}

static void write_cv(uint16_t cv_num, uint8_t val) {
    switch (cv_num) {
        case CV513:
            if (val >= 1 && val <= 255) { ee_write(EE_CV513, val); decoder_addr = val; }
            break;
        case CV545:
            if (val <= 4 || val == 0xFF) { ee_write(EE_CV545, val); companhia = val; }
            break;
        case CV546:
            if (val <= 2) { ee_write(EE_CV546, val); modo_led = val; }
            break;
        case CV547: ee_write(EE_CV547, val); brilho      = val; break;
        case CV548: ee_write(EE_CV548, val);                    break; /* sem var runtime */
        case CV549: ee_write(EE_CV549, val);                    break; /* sem var runtime */
        case CV550: ee_write(EE_CV550, val); tipo_layout = val; break;
        case CV552: ee_write(EE_CV552, val); grupo_a     = val; break;
        case CV553: ee_write(EE_CV553, val); grupo_b     = val; break;
        case CV554: ee_write(EE_CV554, val); grupo_c     = val; break;
        case CV555: ee_write(EE_CV555, val); feedback_enable = val; break;
        case CV556: ee_write(EE_CV556, val); pd_to_pb[2] = val; break;
        case CV557: ee_write(EE_CV557, val); pd_to_pb[3] = val; break;
        case CV558: ee_write(EE_CV558, val); pd_to_pb[4] = val; break;
        case CV559: ee_write(EE_CV559, val); pd_to_pb[5] = val; break;
        case CV567: ee_write(EE_CV567, val); pd_to_pb[0] = val; break;
        case CV568: ee_write(EE_CV568, val); pd_to_pb[1] = val; break;
        default: break;
    }
}

/*******************************************************************************
 * CONFIGURACAO DEFAULT
 ******************************************************************************/
static void config_default(void) {
    ee_write(EE_MAGIC,  0xA5);
    ee_write(EE_CV513,  1);
    ee_write(EE_CV545,  COMP_FEPASA);
    ee_write(EE_CV546,  0);
    ee_write(EE_CV547,  200);
    ee_write(EE_CV548,  0);
    ee_write(EE_CV549,  0);
    ee_write(EE_CV550,  3);   /* Default: Patios */
    ee_write(EE_CV551,  0);   /* reservado – inicializado para evitar 0xFF */
    ee_write(EE_CV552,  0);
    ee_write(EE_CV553,  0);
    ee_write(EE_CV554,  0);
    ee_write(EE_CV555,  0);   /* Feedback desabilitado */
    ee_write(EE_CV556,  0);
    ee_write(EE_CV557,  0);
    ee_write(EE_CV558,  0);
    ee_write(EE_CV559,  0);
    ee_write(EE_CV567,  0);
    ee_write(EE_CV568,  0);
}

/*******************************************************************************
 * CARREGAR CONFIGURACAO
 ******************************************************************************/
static void config_load(void) {
    if (ee_read(EE_MAGIC) != 0xA5) config_default();

    decoder_addr = ee_read(EE_CV513);
    if (decoder_addr == 0 || decoder_addr == 0xFF) decoder_addr = 1;

    companhia = ee_read(EE_CV545);
    if (companhia > 4 && companhia != 0xFF) companhia = COMP_SAIDAS_SIMPLES;

    modo_led = ee_read(EE_CV546);
    if (modo_led > 2) modo_led = 0;

    brilho      = ee_read(EE_CV547);
    /* CV548 e CV549: sem var runtime – lidos apenas por read_cv() via SM */
    tipo_layout = ee_read(EE_CV550);
    grupo_a     = ee_read(EE_CV552);
    grupo_b     = ee_read(EE_CV553);
    grupo_c     = ee_read(EE_CV554);

    feedback_enable = ee_read(EE_CV555);
    pd_to_pb[0] = ee_read(EE_CV567);   /* PD0 */
    pd_to_pb[1] = ee_read(EE_CV568);   /* PD1 */
    pd_to_pb[2] = ee_read(EE_CV556);   /* PD3 */
    pd_to_pb[3] = ee_read(EE_CV557);   /* PD4 */
    pd_to_pb[4] = ee_read(EE_CV558);   /* PD5 */
    pd_to_pb[5] = ee_read(EE_CV559);   /* PD6 */

    /* Estrutura XYZ fixa – Default layout tipo 3 (Patios) */
    canal_xyz[0] = 201;   /* 2 topo + 0 meio + 1 base = entrada patio */
    canal_xyz[6] = 201;
    for (uint8_t i = 1; i <= 5; i++) canal_xyz[i] = 100;  /* anao simples */
}

/*******************************************************************************
 * LED FEEDBACK (diagnostico via PB0)
 * [!] E1: PB0 = DATA SPI canal 0 – pisca corrompe canal 0 APA102 no boot
 ******************************************************************************/
static void led_feedback(uint8_t blinks) {
    for (uint8_t i = 0; i < blinks; i++) {
        LED_ON();  _delay_ms(50);
        LED_OFF(); _delay_ms(50);
    }
}

/*******************************************************************************
 * SERVICE MODE
 ******************************************************************************/
#define SM_TIMEOUT_MS   5000
#define ACK_PULSE_MS    6

static void sm_ack(void) {
    OUTPUT_PORT = 0xFF;
    ack_active  = 1;
    ack_timeout = 1;  /* 1 tick=20ms >= 6ms minimo NMRA (era 6/20=0 bug!) */
}

static void sm_proc(void) {
    if (dcc_ln < 4) return;
    uint8_t inst = pkt[0];
    sm_active  = 1;
    sm_timeout = SM_TIMEOUT_MS / 20;  /* 250, cabe em uint8_t */
    LED_ON();
    if ((inst & 0xF0) == 0x70) {
        uint8_t  op   = (inst >> 2) & 0x03;
        uint16_t cv   = ((uint16_t)(inst & 0x03) << 8) | (uint16_t)pkt[1];
        cv++;
        uint8_t data = pkt[2];
        switch (op) {
            case 0x02:  /* Verify Byte */
                if (read_cv(cv) == data) { sm_ack(); led_feedback(1); }
                break;
            case 0x03:  /* Write Byte */
                /* E6: CV551 excluido – era ACK falso sem efeito runtime */
                if (cv == CV513 || cv == CV545 || cv == CV546 ||
                    cv == CV547 || cv == CV548 || cv == CV549 ||
                    cv == CV550 || (cv >= CV552 && cv <= CV559) ||
                    cv == CV567 || cv == CV568) {
                    write_cv(cv, data);
                    sm_ack();
                    led_feedback(3);
                }
                break;
        }
    }
}

/*******************************************************************************
 * CASCATA (E4 corrigido: usa spi_dirty em vez de SPI direto)
 * NOTA: tipo==3 (Patios) bloqueado como V3.2.1 – margem flash insuficiente
 *       para cascata patio. Reativar quando CV560-566 forem reintroduzidos.
 ******************************************************************************/
static void apply_cascade(uint8_t activate) {
    /* Bloqueia tipo==3 (Patios) e tipos invalidos – identico a V3.2.1 */
    if (tipo_layout == 3 || tipo_layout >= 5) return;

    uint8_t grupos[3] = {grupo_a, grupo_b, grupo_c};
    for (uint8_t g = 0; g < 3; g++) {
        uint8_t bitmap = grupos[g];
        if (bitmap == 0) continue;

        uint8_t canal_mestre = 0xFF;
        for (uint8_t i = 0; i < 7; i++) {
            if (bitmap & (1 << i)) { canal_mestre = i; break; }
        }
        if (canal_mestre == 0xFF) continue;

        uint8_t asp_m = lookup_roa(tipo_layout, canal_xyz[canal_mestre], activate);

        for (uint8_t i = 0; i < 7; i++) {
            if (i == canal_mestre || !(bitmap & (1 << i))) continue;
            uint16_t xyz   = canal_xyz[i];
            uint8_t  total = ((xyz/100)%10) + ((xyz/10)%10) + (xyz%10);
            if (total == 0) continue;

            uint8_t asp = (xyz < 200)
                ? ((asp_m == A4_LIVRE || asp_m == A5_LIM_LIVRE) ? A10_ANAO_AVISO : A8_MANOBRA)
                : A2_LIMITADO;
            asp = apply_feedback_to_aspect(i, asp);

            /* E4 corrigido: atualiza cache e dirty flag, SPI pelo loop principal */
            if (aspecto_atual[i] != asp) {
                aspecto_atual[i] = asp;
                spi_dirty |= (1 << i);
            }
        }
    }
}

/*******************************************************************************
 * PROCESSAR PACOTE DCC
 ******************************************************************************/
static void dcc_process_packet(void) {
    if (dcc_ln < 3) return;
    uint8_t xor_check = 0;
    for (uint8_t i = 0; i < dcc_ln - 1; i++) xor_check ^= pkt[i];
    if (xor_check != pkt[dcc_ln - 1]) return;

    if (dcc_preamble_count >= PRE_MIN_SM) { sm_proc(); return; }

    if ((pkt[0] & 0xC0) == 0x80) {
        uint8_t  addr_lo   = pkt[0] & 0x3F;
        uint8_t  addr_hi   = (~pkt[1] >> 4) & 0x07;
        uint16_t addr      = ((uint16_t)addr_hi << 6) | addr_lo;
        addr++;
        if (addr == (uint16_t)decoder_addr) {
            uint8_t activate   = (pkt[1] >> 3) & 0x01;
            uint8_t output_num = (((pkt[1] >> 1) & 0x03) << 1) | (pkt[1] & 0x01);

            if (companhia == COMP_SAIDAS_SIMPLES) {
                if (activate) outputs_state |=  (1 << output_num);
                else          outputs_state &= ~(1 << output_num);
                OUTPUT_PORT = outputs_state;
            } else {
                /* Modo semaforo FEPASA/SPSF (ROA Anexo A) */
                for (uint8_t canal = 0; canal < 7; canal++) {
                    uint16_t xyz   = canal_xyz[canal];
                    uint8_t  total = ((xyz/100)%10) + ((xyz/10)%10) + (xyz%10);
                    if (total == 0) continue;
                    uint8_t aspecto = lookup_roa(tipo_layout, xyz, activate);
                    aspecto = apply_feedback_to_aspect(canal, aspecto);
                    if (aspecto != aspecto_atual[canal]) {
                        aspecto_atual[canal] = aspecto;
                        spi_dirty |= (1 << canal);
                    }
                }
                apply_cascade(activate);
                if (activate) outputs_state |=  (1 << output_num);
                else          outputs_state &= ~(1 << output_num);
            }
        }
    }
}

/*******************************************************************************
 * ISR INT0 - DCC Decoder (CityFX_V1 base)
 ******************************************************************************/
ISR(INT0_vect) {
    uint16_t n = TCNT1;
    uint16_t w = (n >= dcc_tm) ? (n - dcc_tm) : ((0xFFFF - dcc_tm) + n + 1);
    dcc_tm = n;
    if (w < T_NOISE) return;
    if (w > T_GAP)   { dcc_st = ST_PRE; dcc_pr = 0; dcc_preamble_count = 0; return; }
    uint8_t b = (w < BIT_THRESHOLD) ? 1 : 0;
    switch (dcc_st) {
        case ST_PRE:
            if (b) { dcc_pr++; dcc_preamble_count++; }
            else {
                if (dcc_pr >= PRE_MIN) { dcc_st = ST_DATA; dcc_bi = 0; dcc_by = 0; dcc_ln = 0; }
                dcc_pr = 0;
            }
            break;
        case ST_DATA:
            dcc_by = (dcc_by << 1) | b;
            if (++dcc_bi == 8) {
                if (dcc_ln < 6) pkt[dcc_ln++] = dcc_by;
                dcc_bi = 0; dcc_by = 0; dcc_st = ST_END;
            }
            break;
        case ST_END:
            if (b) { if (dcc_ln >= 3) pkt_ok = 1; dcc_st = ST_PRE; dcc_pr = 1; }
            else   { dcc_st = ST_DATA; dcc_bi = 0; dcc_by = 0; }
            break;
    }
}

/*******************************************************************************
 * ISR TIMER0 - Tick 20ms (CTC)
 ******************************************************************************/
ISR(TIMER0_COMPA_vect) {
    tick_20ms = 1;
    static uint8_t cnt_1hz = 0;
    if (++cnt_1hz >= 50) {
        cnt_1hz     = 0;
        /* tick_1hz REMOVIDO – nunca foi consumido no loop principal */
        blink_state = !blink_state;
    }
}

/*******************************************************************************
 * MAIN
 ******************************************************************************/
int main(void) {
    cli();

    OUTPUT_DDR  = 0xFF;   /* PB0-PB7 saidas (DATA + CLK SPI) */
    OUTPUT_PORT = 0;
    DDRD  &= ~(1 << DCC_PIN);
    /* PD0, PD1, PD3-6 como entradas com pull-up (6 canais feedback) */
    DDRD  &= ~((1<<PD0)|(1<<PD1)|(1<<PD3)|(1<<PD4)|(1<<PD5)|(1<<PD6));
    PORTD |=   (1<<PD0)|(1<<PD1)|(1<<PD3)|(1<<PD4)|(1<<PD5)|(1<<PD6);

    /* Timer0: CTC 20ms (8MHz / 1024 / 156 = 50Hz) */
    TCCR0A = (1 << WGM01);
    TCCR0B = (1 << CS02) | (1 << CS00);
    OCR0A  = 155;
    TIMSK |= (1 << OCIE0A);   /* ATtiny4313: herda TIMSK do ATtiny2313 */

    /* Timer1: livre-corrente para medicao DCC (1us/tick @ 8MHz/8) */
    TCCR1A = 0;
    TCCR1B = (1 << CS11);

    /* INT0: borda de descida DCC (ATtiny4313: ISC em MCUCR, enable em GIMSK) */
    MCUCR |=  (1 << ISC01);
    MCUCR &= ~(1 << ISC00);
    GIMSK |=  (1 << INT0);

    wdt_enable(WDTO_4S);
    config_load();

    dcc_st        = ST_PRE;
    pkt_ok        = 0;
    sm_active     = 0;
    ack_active    = 0;
    outputs_state = 0;
    tick_20ms     = 0;
    blink_state   = 0;
    spi_dirty     = 0;
    for (uint8_t i = 0; i < 7; i++) aspecto_atual[i] = 0xFF;

    sei();
    led_feedback(2);  /* Boot: 2 piscadas [!] E1: corrompe canal 0 APA102 */

    for (;;) {
        wdt_reset();

        if (pkt_ok) {
            dcc_process_packet();
            pkt_ok = 0;
        }

        /* Renderiza apenas canais marcados como sujos (spi_dirty) */
        if (spi_dirty) {
            for (uint8_t canal = 0; canal < 7; canal++) {
                if (!(spi_dirty & (1 << canal))) continue;
                uint16_t xyz   = canal_xyz[canal];
                uint8_t  total = ((xyz/100)%10) + ((xyz/10)%10) + (xyz%10);
                if (total == 0) continue;
                uint8_t asp = aspecto_atual[canal];
                if (asp == A12_PATIO_ABERTO) ex_aspec_a12(canal, xyz);
                else                          ex_aspec_simp(canal, asp, total);
            }
            spi_dirty = 0;
        }

        if (tick_20ms) {
            tick_20ms = 0;
            if (sm_active && sm_timeout > 0) {
                if (--sm_timeout == 0) { sm_active = 0; LED_OFF(); }
            }
            if (ack_active && ack_timeout > 0) {
                if (--ack_timeout == 0) { OUTPUT_PORT = outputs_state; ack_active = 0; }
            }
        }
    }
}
