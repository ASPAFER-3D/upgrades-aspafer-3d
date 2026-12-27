/*******************************************************************************
 * CITYFX_V2 - V3.2.1 - SPSF KODACRHOME (FEEDBACK + CASCATA)
 * ATtiny4313 @ 8MHz Internal RC
 * Versao: V3.3.0_SPSF - 28/02/2026
 *
 * CHANGELOG V3.3.0 (28/02/2026):
 * FIX #1: spi_clk()+spi_tx() - PORTB|=/&= substituidos por sbi/cbi (atomicos)
 * FIX #2: dirty flag spi_dirty[] + cache aspecto_atual[] - SPI so quando muda
 * FIX #3: lookup_roa() - removidos (void)tipo e (void)activate incorretos
 * FIX #4: apply_cascade() - removido bloqueio de tipo_layout==3 (patios)
 * FIX #5: EEPROM CRC-XOR (EE_CRC=0x09) - detecta corrupcao de CVs
 * FIX #6: ex_aspec_a12() -> ex_aspec_composto() - suporta A5 (R+G) e A12 (R+Y)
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
 * HARDWARE
 ******************************************************************************/
// Saídas controláveis via ULN2803 ou APA102/SK9822
#define OUT1            PB0
#define OUT2            PB1
#define OUT3            PB2
#define OUT4            PB3
#define OUT5            PB4
#define OUT6            PB5
#define OUT7            PB6
// PB7 é clock compartilhado das plaquinhas APA102/SK9822

#define OUTPUT_PORT     PORTB
#define OUTPUT_DDR      DDRB

#define LED_PIN         PD1
#define DCC_PIN         PD2

#define LED_ON()        (PORTD |= (1<<LED_PIN))
#define LED_OFF()       (PORTD &= ~(1<<LED_PIN))

/*******************************************************************************
 * DCC TIMING (baseado em CityFX_V1 testado)
 ******************************************************************************/
#define BIT_THRESHOLD   150     // <150µs = bit 1, >=150µs = bit 0
#define T_NOISE         50      // Ignora pulsos < 50µs
#define T_GAP           500     // Gap > 500µs = reset
#define PRE_MIN         10      // Mínimo preâmbulo Operations Mode
#define PRE_MIN_SM      20      // Mínimo preâmbulo Service Mode

#define ST_PRE      0
#define ST_DATA     1
#define ST_END      2

/*******************************************************************************
 * EEPROM LAYOUT (offset 8+ para ATtiny4313)
 ******************************************************************************/
#define EE_MAGIC        0x08    /* Assinatura */
#define EE_CRC          0x09    /* FIX #5: CRC-XOR de todos os CVs */
#define EE_CV_BASE      0x10    /* Base dos CVs (offset 16) */

/*******************************************************************************
 * CVs - TODOS 5XX! (NUNCA CV1-255 OU CV50-99!)
 ******************************************************************************/
// CVs Base
#define CV513           513     // Endereço DCC (1-255)
#define CV545           545     // Companhia (0-4, 0xFF=saídas simples)
#define CV546           546     // Modo LED (0=APA, 1=SK9822)
#define CV547           547     // Brilho (0-255)
#define CV548           548     // Taxa pisca (10ms unidade)
#define CV549           549     // Velocidade fade (0=sem fade, 1-255=velocidade)

// CVs Layout ROA
#define CV550           550     // Tipo layout (0-5)
#define CV551           551     // Sub-modo (depende layout)
#define CV552           552     // Grupo cascata A (bitmap)
#define CV553           553     // Grupo cascata B (bitmap)
#define CV554           554     // Grupo cascata C (bitmap) - reservado

// CVs Feedback
#define CV555           555     // Feedback enable (bitmap PD3-6)
#define CV556           556     // PD3 controla qual PB (0-6)
#define CV557           557     // PD4 controla qual PB (0-6)
#define CV558           558     // PD5 controla qual PB (0-6)
#define CV559           559     // PD6 controla qual PB (0-6)

// CVs Estrutura XYZ por CANAL (CV560-566) - Mapeamento FIXO PBx→CANALx
#define CV560           560     // Canal 0 (PB0 pino 12): XYZ (formato)
#define CV561           561     // Canal 1 (PB1 pino 13): XYZ
#define CV562           562     // Canal 2 (PB2 pino 14): XYZ
#define CV563           563     // Canal 3 (PB3 pino 15): XYZ
#define CV564           564     // Canal 4 (PB4 pino 16): XYZ
#define CV565           565     // Canal 5 (PB5 pino 17): XYZ
#define CV566           566     // Canal 6 (PB6 pino 18): XYZ

// CVs Correlação (FUTURO)
#define CV567           567     // Correlação avançada (futuro)
#define CV568           568     // Correlação avançada (futuro)
#define CV569           569     // Correlação avançada (futuro)

// EEPROM Offsets
#define EE_CV513        (EE_CV_BASE + 0)
#define EE_CV545        (EE_CV_BASE + 1)
#define EE_CV546        (EE_CV_BASE + 2)
#define EE_CV547        (EE_CV_BASE + 3)
#define EE_CV548        (EE_CV_BASE + 4)
#define EE_CV549        (EE_CV_BASE + 5)
#define EE_CV550        (EE_CV_BASE + 6)   // Tipo layout
#define EE_CV551        (EE_CV_BASE + 7)   // Sub-modo
#define EE_CV552        (EE_CV_BASE + 8)   // Grupo A
#define EE_CV553        (EE_CV_BASE + 9)   // Grupo B
#define EE_CV554        (EE_CV_BASE + 10)  // Grupo C
#define EE_CV555        (EE_CV_BASE + 11)  // Feedback enable
#define EE_CV556        (EE_CV_BASE + 12)  // PD3→PB
#define EE_CV557        (EE_CV_BASE + 13)  // PD4→PB
#define EE_CV558        (EE_CV_BASE + 14)  // PD5→PB
#define EE_CV559        (EE_CV_BASE + 15)  // PD6→PB
#define EE_CV560        (EE_CV_BASE + 16)  // Base estrutura XYZ (16-29: 7 canais x 2 bytes)

/*******************************************************************************
 * TABELA DE CORES ASPECTOS SPSF KODACRHOME / GCOR (PROGMEM)
 ******************************************************************************/
typedef struct {
    uint8_t r, g, b;
    uint8_t blink;  // 0=fixo, 1=pisca 1Hz
} cor_led_t;

const cor_led_t aspectos_spsf[14] PROGMEM = {
    {255,   0,   0, 0},  // A0:  Stop (Absolute)
    {255, 128,   0, 0},  // A1:  Restricting
    {255, 180,   0, 0},  // A2:  Approach (Railway Yellow)
    {255, 180,   0, 0},  // A3:  Advance Approach
    {  0, 255,   0, 0},  // A4:  Clear
    {128, 255,   0, 0},  // A5:  Diverging Clear / Approach Diverging
    {  0, 255, 128, 0},  // A6:  Distant Approach
    {  0,   0,   0, 0},  // A7:  RESERVADO
    {255, 180,   0, 1},  // A8:  Dwarf / Restricting (blink)
    {148,   0, 211, 1},  // A9:  Pátio manutenção (violeta blink)
    {255, 180,   0, 0},  // A10: Distant Signal Approach (fixo)
    {255, 180,   0, 1},  // A11: Anão redução (blink)
    {255,   0,   0, 0},  // A12: Entrada pátio (Vermelho + Amarelo)
    {255,   0,   0, 1},  // A13: Pátio fechado (Stop blink)
};

/*******************************************************************************
 * COMPANHIAS (default = SPSF Kodachrome)
 ******************************************************************************/
#define COMP_LEGACY     0       // Outras/legado (0 = compatibilidade CV)
#define COMP_RUMO       1
#define COMP_MRS        2
#define COMP_CPEFS      3
#define COMP_SPSF       4       // SPSF Kodachrome (era 1983–1989) — PADRÃO
#define COMP_SAIDAS_SIMPLES 0xFF

/*******************************************************************************
 * ESTADOS OPERACIONAIS (ROA SPSF-Kodachrome / GCOR)
 ******************************************************************************/
#define S0_SEM_ROTA         0   // → A0 Stop
#define S1_ROTA_DIVERGENTE  1   // → A5 Diverging Clear
#define S2_ROTA_DIRETA      2   // → A4 Clear
#define S3_PREPARAR_PARADA  3   // → A2 Approach
#define S4_CADEIA_RESTRIT   4   // → A3 Advance Approach
#define S5_APROX_AMVS       5   // → A6 Distant Approach
#define S6_MANOBRA          6   // → A8 Dwarf/Restricting
#define S7_PROTECAO         7   // → A1 Restricting
#define S8_FALHA            8   // → A0 Stop (fail-safe)
#define S9_ANAO_AVISO       9   // → A10 Distant Signal Approach
#define S10_ANAO_REDUCAO   10   // → A11 Anão redução
#define S11_PATIO_ABERTO   11   // → A12 Entrada pátio
#define S12_PATIO_FECHADO  12   // → A13 Pátio fechado

/*******************************************************************************
 * ASPECTOS SPSF/GCOR (A0-A13)
 ******************************************************************************/
#define A0_PARADA           0   // Stop (red)
#define A1_RESTRITO         1   // Restricting
#define A2_LIMITADO         2   // Approach (yellow)
#define A3_LIM_LIM          3   // Advance Approach
#define A4_LIVRE            4   // Clear (green)
#define A5_LIM_LIVRE        5   // Diverging Clear / Approach Diverging
#define A6_LIVRE_LIM        6   // Distant Approach
#define A7_RESERVADO        7   // RESERVADO
#define A8_MANOBRA          8   // Dwarf / Restricting (blink)
#define A9_MANUTENCAO       9   // Pátio manutenção (violeta)
#define A10_ANAO_AVISO     10   // Distant Signal Approach
#define A11_ANAO_REDUCAO   11   // Anão redução (blink)
#define A12_PATIO_ABERTO   12   // Entrada pátio (red+yellow)
#define A13_PATIO_FECHADO  13   // Pátio fechado (red blink)

/*******************************************************************************
 * VARIÁVEIS GLOBAIS
 ******************************************************************************/
// DCC Decoder
static volatile uint16_t dcc_tm;
static volatile uint8_t dcc_pr, dcc_bi, dcc_by, dcc_ln, dcc_st;
static volatile uint8_t pkt[6];
static volatile uint8_t pkt_ok;
static volatile uint8_t dcc_preamble_count;

// Configuração
static uint8_t decoder_addr;        // CV513 (1-255)
static uint8_t companhia;           // CV545
static uint8_t modo_led;            // CV546 (0=APA, 1=SK9822)
static uint8_t brilho;              // CV547 (0-255)
static uint8_t clock_timing;        // CV548 (blink, fade, flash)
static uint8_t fade_speed;          // CV549 (0=sem fade, 1-255=velocidade)

// Layout ROA
static uint8_t tipo_layout;         // CV550 (0-5)
static uint8_t sub_modo;            // CV551
static uint8_t grupo_a;             // CV552 (bitmap cascata)
static uint8_t grupo_b;             // CV553 (bitmap cascata)
static uint8_t grupo_c;             // CV554 (bitmap cascata)

// Feedback
static uint8_t feedback_enable;     // CV555 (bitmap PD3-6)
static uint8_t pd_to_pb[4];         // CV556-559 (mapeamento PD→PB)

// Canais (estrutura XYZ decimal XYZ, ex.: 221 = 2/2/1 LEDs)
static uint16_t canal_xyz[7];       // CV560-566 (0–999 armazenado em 16 bits)

/* Estado */
static uint8_t outputs_state;       /* Estado logico das saidas */
static uint8_t blink_state;         /* Estado pisca-pisca (0/1 a cada 1Hz) */

/* FIX #2: cache de aspecto e dirty flag */
static uint8_t aspecto_atual[7];    /* aspecto vigente por canal (0xFF=invalido) */
static uint8_t spi_dirty = 0;       /* bitmask: bit N=1 canal N mudou */

// Service Mode
static uint8_t sm_active;
static uint16_t sm_timeout;
static uint8_t ack_active;
static uint16_t ack_timeout;

// Timer
static volatile uint8_t tick_20ms;
static volatile uint8_t tick_1hz;

/*******************************************************************************
 * FUNÇÕES EEPROM
 ******************************************************************************/
static uint8_t ee_read(uint8_t addr) {
    return eeprom_read_byte((uint8_t*)(uintptr_t)addr);
}

static void ee_write(uint8_t addr, uint8_t val) {
    // Read-before-write para wear leveling
    if (ee_read(addr) == val) return;
    eeprom_update_byte((uint8_t*)(uintptr_t)addr, val);
}

/*******************************************************************************
 * PROTOCOLO APA102 / SK9822 (SPI bit-banging)
 * FIX #1: PORTB|= e PORTB&= substituidos por sbi/cbi (atomicos)
 ******************************************************************************/
static void spi_clk(uint8_t tipo_led) {
    sbi(PORTB, PB7);
    if (tipo_led == 1) _delay_us(2); else _delay_us(1);
    cbi(PORTB, PB7);
    if (tipo_led == 1) _delay_us(2); else _delay_us(1);
}

static void spi_tx(uint8_t porta, uint8_t byte, uint8_t tipo_led) {
    for (uint8_t i = 0; i < 8; i++) {
        if (byte & 0x80) sbi(PORTB, porta);
        else             cbi(PORTB, porta);
        byte <<= 1;
        spi_clk(tipo_led);
    }
}

static void led_sf(uint8_t porta, uint8_t tipo) {
    // 4 bytes 0x00
    for (uint8_t i = 0; i < 4; i++) {
        spi_tx(porta, 0x00, tipo);
    }
}

static void led_ef(uint8_t porta, uint8_t num_leds, uint8_t tipo) {
    // (num_leds/2 + 1) bytes 0xFF
    uint8_t end_bytes = (num_leds / 2) + 1;
    for (uint8_t i = 0; i < end_bytes; i++) {
        spi_tx(porta, 0xFF, tipo);
    }
}

static void led_px(uint8_t porta, uint8_t brightness, 
                   uint8_t r, uint8_t g, uint8_t b, uint8_t tipo) {
    // Frame: 111BBBBB BBBBBBBB GGGGGGGG RRRRRRRR
    uint8_t header = 0xE0 | (brightness & 0x1F);
    
    spi_tx(porta, header, tipo);
    spi_tx(porta, b, tipo);  // Blue
    spi_tx(porta, g, tipo);  // Green
    spi_tx(porta, r, tipo);  // Red
}

/*******************************************************************************
 * FEEDBACK - Leitura de sensores PD3-6
 ******************************************************************************/
static uint8_t read_feedback(uint8_t pd_pin) {
    if (pd_pin >= 3 && pd_pin <= 6) {
        return (PIND >> pd_pin) & 1;
    }
    return 0;
}

/*******************************************************************************
 * APLICAR ASPECTO COM FEEDBACK
 ******************************************************************************/
static uint8_t apply_feedback_to_aspect(uint8_t canal, uint8_t aspecto_base) {
    if (feedback_enable == 0) return aspecto_base;
    
    for (uint8_t i = 0; i < 4; i++) {
        if (pd_to_pb[i] == canal) {
            uint8_t pd_pin = 3 + i;
            if (feedback_enable & (1 << i)) {
                uint8_t sensor_state = read_feedback(pd_pin);
                if (sensor_state == 0) return A0_PARADA;
            }
        }
    }
    return aspecto_base;
}

/*******************************************************************************
 * LOOKUP ROA SPSF-KODACRHOME - ANEXO A
 ******************************************************************************/
static uint8_t lookup_roa(uint8_t tipo, uint16_t xyz, uint8_t activate) {
    /* FIX #3: removidos (void)tipo e (void)activate - ambos usados abaixo */
    if (tipo == 0) {
        if (xyz >= 300) return activate ? A5_LIM_LIVRE : A4_LIVRE;
        else if (xyz >= 200) return activate ? A6_LIVRE_LIM : A6_LIVRE_LIM;
        else if (xyz >= 100) return activate ? A8_MANOBRA : A10_ANAO_AVISO;
    }
    else if (tipo == 1) {
        if (xyz >= 300) return activate ? A4_LIVRE : A2_LIMITADO;
        else if (xyz >= 100) return activate ? A8_MANOBRA : A0_PARADA;
    }
    else if (tipo == 2) {
        if (xyz >= 300) return activate ? A4_LIVRE : A5_LIM_LIVRE;
        else if (xyz >= 200) return A6_LIVRE_LIM;
    }
    else if (tipo == 3) {
        if (xyz == 201) return activate ? A12_PATIO_ABERTO : A13_PATIO_FECHADO;
        else if (xyz >= 300) return activate ? A1_RESTRITO : A0_PARADA;
        else if (xyz >= 100) return activate ? A8_MANOBRA : A0_PARADA;
    }
    else if (tipo == 4) {
        if (xyz >= 300) return activate ? A2_LIMITADO : A0_PARADA;
        else if (xyz >= 100) return activate ? A8_MANOBRA : A0_PARADA;
    }
    return A0_PARADA;
}

/*******************************************************************************
 * FUNÇÕES DE EXIBIÇÃO DE ASPECTOS
 ******************************************************************************/
static void ex_aspec_simp(uint8_t porta, uint8_t aspecto, uint8_t total_leds) {
    if (total_leds == 0) return;
    
    cor_led_t cor;
    memcpy_P(&cor, &aspectos_spsf[aspecto], sizeof(cor_led_t));
    
    uint8_t exibir = 1;
    if (cor.blink && !blink_state) exibir = 0;
    
    uint8_t tipo = modo_led;
    uint8_t bright = (brilho >> 3);
    
    if (fade_speed > 0 && exibir) {
        bright = (bright * fade_speed) >> 8;
        if (bright == 0 && fade_speed > 10) bright = 1;
    }
    
    led_sf(porta, tipo);
    for (uint8_t i = 0; i < total_leds; i++) {
        if (exibir) led_px(porta, bright, cor.r, cor.g, cor.b, tipo);
        else led_px(porta, 0, 0, 0, 0, tipo);
    }
    led_ef(porta, total_leds, tipo);
}

/* FIX #6: ex_aspec_a12() renomeada e expandida para ex_aspec_composto()
 * Suporta dois aspectos compostos SPSF:
 *   A5_LIM_LIVRE (Diverging Clear)  - Rule 283: Topo Vermelho + Base Verde
 *   A12_PATIO_ABERTO (Div.Approach) - Rule 288: Topo Vermelho + Base Amarelo */
static void ex_aspec_composto(uint8_t porta, uint16_t xyz, uint8_t aspecto) {
    uint16_t x = (xyz / 100) % 10;  /* LEDs topo */
    uint16_t y = (xyz / 10) % 10;   /* LEDs meio */
    uint16_t z = xyz % 10;          /* LEDs base */
    uint8_t total = x + y + z;
    if (total == 0) return;

    uint8_t tipo  = modo_led;
    uint8_t bright = brilho >> 3;

    /* Cor da base depende do aspecto */
    uint8_t br, bg, bb;
    if (aspecto == A5_LIM_LIVRE) {
        br = 0; bg = 255; bb = 0;       /* Verde  - Rule 283 Div.Clear */
    } else {
        br = 255; bg = 180; bb = 0;     /* Amarelo - Rule 288 Div.Approach */
    }

    led_sf(porta, tipo);
    for (uint8_t i = 0; i < x; i++) led_px(porta, bright, 255, 0, 0, tipo);  /* Topo: Vermelho */
    for (uint8_t i = 0; i < y; i++) led_px(porta, 0, 0, 0, 0, tipo);          /* Meio: Apagado */
    for (uint8_t i = 0; i < z; i++) led_px(porta, bright, br, bg, bb, tipo);  /* Base: Verde/Amarelo */
    led_ef(porta, total, tipo);
}

/*******************************************************************************
 * FUNÇÕES CV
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
        case CV551: return ee_read(EE_CV551);
        case CV552: return ee_read(EE_CV552);
        case CV553: return ee_read(EE_CV553);
        case CV554: return ee_read(EE_CV554);
        case CV555: return ee_read(EE_CV555);
        case CV556: return ee_read(EE_CV556);
        case CV557: return ee_read(EE_CV557);
        case CV558: return ee_read(EE_CV558);
        case CV559: return ee_read(EE_CV559);
        default:
            if (cv_num >= CV560 && cv_num <= CV566) {
                uint8_t idx = cv_num - CV560;
                uint16_t val = ee_read(EE_CV560 + idx*2) | (ee_read(EE_CV560 + idx*2 + 1) << 8);
                return val & 0xFF;
            }
            return 0;
    }
}

static void write_cv(uint16_t cv_num, uint8_t val) {
    switch (cv_num) {
        case CV513: if (val >= 1 && val <= 255) { ee_write(EE_CV513, val); decoder_addr = val; } break;
        case CV545: if (val <= 4 || val == 0xFF) { ee_write(EE_CV545, val); companhia = val; } break;
        case CV546: if (val <= 2) { ee_write(EE_CV546, val); modo_led = val; } break;
        case CV547: ee_write(EE_CV547, val); brilho = val; break;
        case CV548: ee_write(EE_CV548, val); clock_timing = val; break;
        case CV549: ee_write(EE_CV549, val); fade_speed = val; break;
        case CV550: ee_write(EE_CV550, val); tipo_layout = val; break;
        case CV551: ee_write(EE_CV551, val); sub_modo = val; break;
        case CV552: ee_write(EE_CV552, val); grupo_a = val; break;
        case CV553: ee_write(EE_CV553, val); grupo_b = val; break;
        case CV554: ee_write(EE_CV554, val); grupo_c = val; break;
        case CV555: ee_write(EE_CV555, val); feedback_enable = val; break;
        case CV556: ee_write(EE_CV556, val); pd_to_pb[0] = val; break;
        case CV557: ee_write(EE_CV557, val); pd_to_pb[1] = val; break;
        case CV558: ee_write(EE_CV558, val); pd_to_pb[2] = val; break;
        case CV559: ee_write(EE_CV559, val); pd_to_pb[3] = val; break;
        default:
            if (cv_num >= CV560 && cv_num <= CV566) {
                uint8_t idx = cv_num - CV560;
                ee_write(EE_CV560 + idx*2, val & 0xFF);
                ee_write(EE_CV560 + idx*2 + 1, (val >> 8));
                canal_xyz[idx] = val;
            }
            break;
    }
    save_ee_crc();  /* FIX #5 */
}

/*******************************************************************************
 * CRC EEPROM - FIX #5
 ******************************************************************************/
static uint8_t calc_ee_crc(void) {
    uint8_t crc = 0;
    for (uint8_t i = 0; i < 30; i++) crc ^= ee_read(EE_CV_BASE + i);
    return crc;
}
static void save_ee_crc(void) { ee_write(EE_CRC, calc_ee_crc()); }

static void config_default(void) {
    ee_write(EE_MAGIC, 0xA5);
    ee_write(EE_CV513, 1);
    ee_write(EE_CV545, COMP_SPSF);  /* Default: SPSF Kodachrome */
    ee_write(EE_CV546, 0);
    ee_write(EE_CV547, 200);
    ee_write(EE_CV548, 0);
    for (uint8_t i = 0; i < 14; i++) ee_write(EE_CV560 + i, 0);
    save_ee_crc();  /* FIX #5 */
}

static void config_load(void) {
    if (ee_read(EE_MAGIC) != 0xA5) config_default();
    /* FIX #5: valida CRC */
    if (ee_read(EE_CRC) != calc_ee_crc()) config_default();
    
    decoder_addr = ee_read(EE_CV513);
    if (decoder_addr == 0 || decoder_addr == 0xFF) decoder_addr = 1;
    
    companhia = ee_read(EE_CV545);
    if (companhia > 4 && companhia != 0xFF) companhia = COMP_SAIDAS_SIMPLES;
    
    modo_led = ee_read(EE_CV546);
    if (modo_led > 2) modo_led = 0;
    brilho = ee_read(EE_CV547);
    clock_timing = ee_read(EE_CV548);
    fade_speed = ee_read(EE_CV549);
    tipo_layout = ee_read(EE_CV550);
    sub_modo = ee_read(EE_CV551);
    grupo_a = ee_read(EE_CV552);
    grupo_b = ee_read(EE_CV553);
    grupo_c = ee_read(EE_CV554);
    feedback_enable = ee_read(EE_CV555);
    pd_to_pb[0] = ee_read(EE_CV556);
    pd_to_pb[1] = ee_read(EE_CV557);
    pd_to_pb[2] = ee_read(EE_CV558);
    pd_to_pb[3] = ee_read(EE_CV559);
    
    for (uint8_t i = 0; i < 7; i++) {
        uint8_t lsb = ee_read(EE_CV560 + i*2);
        uint8_t msb = ee_read(EE_CV560 + i*2 + 1);
        canal_xyz[i] = lsb | (msb << 8);
        if (canal_xyz[i] == 0 || canal_xyz[i] > 999) canal_xyz[i] = 300;
    }
}

static void led_feedback(uint8_t blinks) {
    for (uint8_t i = 0; i < blinks; i++) {
        LED_ON(); _delay_ms(50); LED_OFF();
        if (i < blinks - 1) _delay_ms(50);
    }
}

#define SM_TIMEOUT_MS    5000
#define ACK_PULSE_MS     6

static void sm_ack(void) {
    OUTPUT_PORT = 0xFF;
    ack_active = 1;
    ack_timeout = ACK_PULSE_MS / 20;
}

static void sm_proc(void) {
    if (dcc_ln < 4) return;
    uint8_t inst = pkt[0];
    sm_active = 1;
    sm_timeout = SM_TIMEOUT_MS / 20;
    LED_ON();
    
    if ((inst & 0xF0) == 0x70) {
        uint8_t op = (inst >> 2) & 0x03;
        uint16_t cv = ((uint16_t)(inst & 0x03) << 8) | (uint16_t)pkt[1];
        cv++;
        uint8_t data = pkt[2];
        
        switch (op) {
            case 0x02:
                if (read_cv(cv) == data) { sm_ack(); led_feedback(1); }
                break;
            case 0x03:
                if (cv == CV513 || cv == CV545 || cv == CV546 || cv == CV547 || cv == CV548 || cv == CV549 ||
                    (cv >= CV550 && cv <= CV559) || (cv >= CV560 && cv <= CV566)) {
                    write_cv(cv, data);
                    sm_ack();
                    led_feedback(3);
                }
                break;
        }
    }
}

static void apply_cascade(uint8_t activate) {
    /* FIX #4: removido tipo_layout==3 do guard */
    if (tipo_layout >= 5) return;

    /* Patio (tipo 3): A12=Div.Approach / A13=Stop blink */
    if (tipo_layout == 3) {
        uint8_t bitmap = grupo_a;
        if (bitmap == 0) return;
        for (uint8_t i = 0; i < 7; i++) {
            if (!(bitmap & (1 << i))) continue;
            uint16_t xyz = canal_xyz[i];
            uint8_t total = ((xyz/100)%10) + ((xyz/10)%10) + (xyz%10);
            if (total == 0) continue;
            uint8_t asp = activate ? A12_PATIO_ABERTO : A13_PATIO_FECHADO;
            asp = apply_feedback_to_aspect(i, asp);
            if (asp == A12_PATIO_ABERTO || asp == A5_LIM_LIVRE)
                ex_aspec_composto(i, xyz, asp);
            else
                ex_aspec_simp(i, asp, total);
        }
        return;
    }

    uint8_t grupos[3] = {grupo_a, grupo_b, grupo_c};
    
    for (uint8_t g = 0; g < 3; g++) {
        uint8_t bitmap = grupos[g];
        if (bitmap == 0) continue;
        uint8_t canal_mestre = 0xFF;
        for (uint8_t i = 0; i < 7; i++) {
            if (bitmap & (1 << i)) { canal_mestre = i; break; }
        }
        if (canal_mestre == 0xFF) continue;
        
        uint16_t xyz_m = canal_xyz[canal_mestre];
        uint8_t asp_m = lookup_roa(tipo_layout, xyz_m, activate);
        
        for (uint8_t i = 0; i < 7; i++) {
            if (i == canal_mestre || !(bitmap & (1 << i))) continue;
            uint16_t xyz = canal_xyz[i];
            uint8_t total = ((xyz/100)%10) + ((xyz/10)%10) + (xyz%10);
            if (total == 0) continue;
            
            uint8_t asp = (xyz < 200)
                ? ((asp_m == A4_LIVRE || asp_m == A5_LIM_LIVRE) ? A10_ANAO_AVISO : A8_MANOBRA)
                : A2_LIMITADO;
            asp = apply_feedback_to_aspect(i, asp);
            if (asp == A12_PATIO_ABERTO || asp == A5_LIM_LIVRE)
                ex_aspec_composto(i, xyz, asp);
            else
                ex_aspec_simp(i, asp, total);
        }
    }
}

static void dcc_process_packet(void) {
    if (dcc_ln < 3) return;
    uint8_t xor_check = 0;
    for (uint8_t i = 0; i < dcc_ln - 1; i++) xor_check ^= pkt[i];
    if (xor_check != pkt[dcc_ln - 1]) return;
    
    if (dcc_preamble_count >= PRE_MIN_SM) { sm_proc(); return; }
    
    if ((pkt[0] & 0xC0) == 0x80) {
        uint8_t addr_lo = pkt[0] & 0x3F;
        uint8_t addr_hi = (~pkt[1] >> 4) & 0x07;
        uint16_t addr = ((uint16_t)addr_hi << 6) | addr_lo;
        addr++;
        
        if (addr == (uint16_t)decoder_addr) {
            uint8_t activate = (pkt[1] >> 3) & 0x01;
            uint8_t output_pair = (pkt[1] >> 1) & 0x03;
            uint8_t output_sel = pkt[1] & 0x01;
            uint8_t output_num = (output_pair << 1) | output_sel;
            
            if (companhia == COMP_SAIDAS_SIMPLES) {
                if (activate) outputs_state |= (1 << output_num);
                else outputs_state &= ~(1 << output_num);
                OUTPUT_PORT = outputs_state;
            } else {
                /* Modo semaforo SPSF/GCOR
                 * FIX #2: dirty flag - SPI so no loop principal quando aspecto muda */
                for (uint8_t canal = 0; canal < 7; canal++) {
                    uint16_t xyz = canal_xyz[canal];
                    uint8_t total = ((xyz/100)%10) + ((xyz/10)%10) + (xyz%10);
                    if (total == 0) continue;
                    uint8_t aspecto = lookup_roa(tipo_layout, xyz, activate);
                    aspecto = apply_feedback_to_aspect(canal, aspecto);
                    if (aspecto != aspecto_atual[canal]) {
                        aspecto_atual[canal] = aspecto;
                        spi_dirty |= (1 << canal);
                    }
                }
                apply_cascade(activate);
                if (activate) outputs_state |= (1 << output_num);
                else          outputs_state &= ~(1 << output_num);
            }
        }
    }
}

ISR(INT0_vect) {
    uint16_t n = TCNT1, w;
    w = (n >= dcc_tm) ? (n - dcc_tm) : ((0xFFFF - dcc_tm) + n + 1);
    dcc_tm = n;
    if (w < T_NOISE) return;
    if (w > T_GAP) { dcc_st = ST_PRE; dcc_pr = 0; dcc_preamble_count = 0; return; }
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
            else { dcc_st = ST_DATA; dcc_bi = 0; dcc_by = 0; }
            break;
    }
}

ISR(TIMER0_COMPA_vect) {
    tick_20ms = 1;
    static uint8_t cnt_1hz = 0;
    if (++cnt_1hz >= 50) { cnt_1hz = 0; tick_1hz = 1; blink_state = !blink_state; }
}

int main(void) {
    cli();
    OUTPUT_DDR = 0xFF;
    OUTPUT_PORT = 0;
    DDRD |= (1 << LED_PIN);
    LED_OFF();
    DDRD &= ~(1 << DCC_PIN);
    DDRD &= ~((1 << PD3) | (1 << PD4) | (1 << PD5) | (1 << PD6));
    PORTD |= ((1 << PD3) | (1 << PD4) | (1 << PD5) | (1 << PD6));
    TCCR0A = (1 << WGM01);
    TCCR0B = (1 << CS02) | (1 << CS00);
    OCR0A  = 155;
    TIMSK |= (1 << OCIE0A);
    TCCR1A = 0;
    TCCR1B = (1 << CS11);
    MCUCR |= (1 << ISC01);
    MCUCR &= ~(1 << ISC00);
    GIMSK |= (1 << INT0);
    wdt_enable(WDTO_4S);
    config_load();
    dcc_st = ST_PRE;
    pkt_ok = 0;
    sm_active = 0;
    ack_active = 0;
    outputs_state = 0;
    tick_20ms = 0;
    tick_1hz = 0;
    blink_state = 0;
    spi_dirty = 0;
    for (uint8_t i = 0; i < 7; i++) aspecto_atual[i] = 0xFF;  /* FIX #2 */
    sei();
    led_feedback(2);
    
    for (;;) {
        wdt_reset();
        if (pkt_ok) { dcc_process_packet(); pkt_ok = 0; }

        /* FIX #2: envia SPI somente quando canal mudou */
        if (spi_dirty) {
            for (uint8_t canal = 0; canal < 7; canal++) {
                if (!(spi_dirty & (1 << canal))) continue;
                uint16_t xyz = canal_xyz[canal];
                uint8_t total = ((xyz/100)%10) + ((xyz/10)%10) + (xyz%10);
                if (total == 0) continue;
                uint8_t asp = aspecto_atual[canal];
                if (asp == A12_PATIO_ABERTO || asp == A5_LIM_LIVRE)
                    ex_aspec_composto(canal, xyz, asp);
                else
                    ex_aspec_simp(canal, asp, total);
            }
            spi_dirty = 0;
        }

        if (tick_20ms) {
            tick_20ms = 0;
            if (sm_active && sm_timeout > 0) {
                sm_timeout--;
                if (sm_timeout == 0) { sm_active = 0; LED_OFF(); }
            }
            if (ack_active && ack_timeout > 0) {
                ack_timeout--;
                if (ack_timeout == 0) { OUTPUT_PORT = outputs_state; ack_active = 0; }
            }
        }
    }
}
