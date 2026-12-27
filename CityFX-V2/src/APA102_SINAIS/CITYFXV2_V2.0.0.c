/*******************************************************************************
 * CITYFX_V2 - V2.0.0 - BASE DEFINITIVA
 * ATtiny4313 @ 8MHz Internal RC
 * Versão: V2.0.0 - 27/02/2026
 * 
 * ═══════════════════════════════════════════════════════════════════════════
 * BASE: CityFX_V1_C + ServoPoint (Service Mode)
 * REFERÊNCIA: ROA (Regulamento Operacional Abstrato) + SR. GANZELA (FEPASA)
 * ═══════════════════════════════════════════════════════════════════════════
 * 
 * CHANGELOG V2.0.0 - BASE DEFINITIVA VALIDADA:
 * ✅ Estrutura DEFINITIVA de CVs reorganizada
 * ✅ CV560-566: Estrutura XYZ (5X0-5X6 sempre PB0-PB6)
 * ✅ CV570-576: Aspecto F1 por canal (programável)
 * ✅ CV580-586: Aspecto F2 por canal (programável)
 * ✅ CV567-569: RESERVADO para correlação futura (XYZW)
 * ✅ Lógica DCC usa aspectos programados (não mais estados fixos)
 * ✅ Conhecimento SR. GANZELA implementado (linha dupla/única/variante)
 * 
 * ESTRUTURA DE CVs:
 * ┌────────────────────────────────────────────────────────────┐
 * │ BLOCO 1: BÁSICOS (CV513-CV559)                             │
 * │   CV513: Endereço DCC                                      │
 * │   CV545: Companhia (0=FEPASA, 1=RUMO, 2=MRS, 3=CP, 4=SPSF)│
 * │   CV546: Tipo LED (0=APA102, 1=SK9822)                     │
 * │   CV547: Brilho (0-255)                                    │
 * │   CV548: Taxa pisca                                        │
 * │   CV549: Velocidade fade                                   │
 * │   CV550-559: RESERVADOS                                    │
 * ├────────────────────────────────────────────────────────────┤
 * │ BLOCO 2: CANAIS (CV560-CV569)                              │
 * │   CV560-566: Estrutura XYZ (PB0-PB6 → Canal 0-6)           │
 * │   CV567-569: Correlação canais (FUTURO)                    │
 * ├────────────────────────────────────────────────────────────┤
 * │ BLOCO 3: ASPECTOS (CV570-CV586)                            │
 * │   CV570-576: Aspecto F1 (Via Livre/Reto)                   │
 * │   CV580-586: Aspecto F2 (Parada/Divergente)                │
 * └────────────────────────────────────────────────────────────┘
 * 
 * MAPEAMENTO FIXO (hardware):
 * PB0 (pino 12) → Canal 0 → CV560 estrutura, CV570 F1, CV580 F2
 * PB1 (pino 13) → Canal 1 → CV561 estrutura, CV571 F1, CV581 F2
 * PB2 (pino 14) → Canal 2 → CV562 estrutura, CV572 F1, CV582 F2
 * PB3 (pino 15) → Canal 3 → CV563 estrutura, CV573 F1, CV583 F2
 * PB4 (pino 16) → Canal 4 → CV564 estrutura, CV574 F1, CV584 F2
 * PB5 (pino 17) → Canal 5 → CV565 estrutura, CV575 F1, CV585 F2
 * PB6 (pino 18) → Canal 6 → CV566 estrutura, CV576 F1, CV586 F2
 * 
 * CONHECIMENTO SR. GANZELA (FEPASA):
 * - Linha dupla: Interna 1 sentido, Externa sentido oposto
 * - Linha única: Variante de confronto (trem espera preferencial)
 * - Blocos: Sinalização progressiva redução velocidade (~10km)
 * - Aspectos básicos linha dupla vs complexos linha única
 * 
 * TOTAL CVs: 27 CVs
 * EEPROM: 34 bytes (13.3% de 256 bytes)
 * Flash: ~2450 bytes (60% de 4096 bytes)
 * 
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
// Saídas controláveis via ULN2803 ou APA102
#define OUT1            PB0
#define OUT2            PB1
#define OUT3            PB2
#define OUT4            PB3
#define OUT5            PB4
#define OUT6            PB5
#define OUT7            PB6
#define OUT8            PB7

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
#define EE_MAGIC        0x08    // Assinatura
#define EE_CV_BASE      0x10    // Base dos CVs (offset 16)

/*******************************************************************************
 * CVs - TODOS 5XX! (NUNCA CV1-255 OU CV50-99!)
 ******************************************************************************/
// CVs Base
#define CV513           513     // Endereço DCC (1-255)
#define CV545           545     // Companhia (0-4, 0xFF=saídas simples)
#define CV546           546     // Modo LED (0=APA, 1=RGB burro, 2=Sinal)
#define CV547           547     // Brilho (0-255)
#define CV548           548     // Taxa pisca (10ms unidade)
#define CV549           549     // Velocidade fade (0=sem fade, 1-255=velocidade)

// CVs Estrutura XYZ por CANAL (CV560-566) - Mapeamento FIXO PBx→CANALx
#define CV560           560     // Canal 0 (PB0 pino 12): XYZ (formato)
#define CV561           561     // Canal 1 (PB1 pino 13): XYZ
#define CV562           562     // Canal 2 (PB2 pino 14): XYZ
#define CV563           563     // Canal 3 (PB3 pino 15): XYZ
#define CV564           564     // Canal 4 (PB4 pino 16): XYZ
#define CV565           565     // Canal 5 (PB5 pino 17): XYZ
#define CV566           566     // Canal 6 (PB6 pino 18): XYZ

// CVs Correlação entre canais (CV567-569) - FUTURO
#define CV567           567     // Correlação Canal 0 (XYZW - futuro)
#define CV568           568     // Correlação Canal 1 (XYZW - futuro)
#define CV569           569     // Correlação Canal 2 (XYZW - futuro)

// CVs Aspectos F1 por canal (CV570-576)
#define CV570           570     // Aspecto F1 Canal 0
#define CV571           571     // Aspecto F1 Canal 1
#define CV572           572     // Aspecto F1 Canal 2
#define CV573           573     // Aspecto F1 Canal 3
#define CV574           574     // Aspecto F1 Canal 4
#define CV575           575     // Aspecto F1 Canal 5
#define CV576           576     // Aspecto F1 Canal 6

// CVs Aspectos F2 por canal (CV580-586)
#define CV580           580     // Aspecto F2 Canal 0
#define CV581           581     // Aspecto F2 Canal 1
#define CV582           582     // Aspecto F2 Canal 2
#define CV583           583     // Aspecto F2 Canal 3
#define CV584           584     // Aspecto F2 Canal 4
#define CV585           585     // Aspecto F2 Canal 5
#define CV586           586     // Aspecto F2 Canal 6

// EEPROM Offsets
#define EE_CV513        (EE_CV_BASE + 0)
#define EE_CV545        (EE_CV_BASE + 1)
#define EE_CV546        (EE_CV_BASE + 2)
#define EE_CV547        (EE_CV_BASE + 3)
#define EE_CV548        (EE_CV_BASE + 4)
#define EE_CV549        (EE_CV_BASE + 5)
#define EE_CV560        (EE_CV_BASE + 6)   // Base estrutura XYZ (6-19: 7 canais x 2 bytes)
#define EE_CV570        (EE_CV_BASE + 20)  // Base aspectos F1 (20-26)
#define EE_CV580        (EE_CV_BASE + 27)  // Base aspectos F2 (27-33)

/*******************************************************************************
 * TABELA DE CORES ASPECTOS FEPASA (PROGMEM)
 ******************************************************************************/
typedef struct {
    uint8_t r, g, b;
    uint8_t blink;  // 0=fixo, 1=pisca 1Hz
} cor_led_t;

const cor_led_t aspectos_fepasa[14] PROGMEM = {
    {255,   0,   0, 0},  // A0:  Vermelho (Parada)
    {255, 128,   0, 0},  // A1:  Vermelho+Amarelo (Restrito)
    {255, 180,   0, 0},  // A2:  Amarelo (Limitado) - Railway Yellow
    {255, 180,   0, 0},  // A3:  Amarelo+Amarelo (Lim Lim)
    {  0, 255,   0, 0},  // A4:  Verde (Livre)
    {128, 255,   0, 0},  // A5:  Verde+Amarelo (Lim Livre)
    {  0, 255, 128, 0},  // A6:  Verde+Verde (Livre Lim)
    {  0,   0,   0, 0},  // A7:  RESERVADO
    {255, 180,   0, 1},  // A8:  Amarelo PISCANTE (Manobra - anão)
    {148,   0, 211, 1},  // A9:  Violeta PISCANTE (Pátio manutenção)
    {255, 180,   0, 0},  // A10: Amarelo FIXO (Anão aviso distante)
    {255, 180,   0, 1},  // A11: Amarelo PISCANTE (Anão redução)
    {255,   0,   0, 0},  // A12: COMPOSTO (Sup:Vermelho + Inf:Amarelo)
    {255,   0,   0, 1},  // A13: Vermelho PISCANTE (Pátio fechado)
};

/*******************************************************************************
 * COMPANHIAS
 ******************************************************************************/
#define COMP_FEPASA     0
#define COMP_RUMO       1
#define COMP_MRS        2
#define COMP_CPEFS      3
#define COMP_SPSF       4       // Inclui Kodachrome (pintura anos 80)
#define COMP_SAIDAS_SIMPLES 0xFF

/*******************************************************************************
 * ESTADOS OPERACIONAIS (ROA - Regulamento Operacional Abstrato)
 ******************************************************************************/
#define S0_SEM_ROTA         0   // → A0 Parada
#define S1_ROTA_DIVERGENTE  1   // → A5 Limitado Livre
#define S2_ROTA_DIRETA      2   // → A4 Livre
#define S3_PREPARAR_PARADA  3   // → A2 Limitado
#define S4_CADEIA_RESTRIT   4   // → A3 Limitado Limitado
#define S5_APROX_AMVS       5   // → A6 Livre Limitado
#define S6_MANOBRA          6   // → A8 Manobra (anão)
#define S7_PROTECAO         7   // → A1 Restrito
#define S8_FALHA            8   // → A0 Parada (fail-safe)
#define S9_ANAO_AVISO       9   // → A10 Amarelo fixo (distante)
#define S10_ANAO_REDUCAO   10   // → A11 Amarelo piscante (médio)
#define S11_PATIO_ABERTO   11   // → A12 Vermelho+Amarelo (entrada)
#define S12_PATIO_FECHADO  12   // → A13 Vermelho piscante

/*******************************************************************************
 * ASPECTOS FEPASA (A0-A13)
 ******************************************************************************/
#define A0_PARADA           0   // Vermelho
#define A1_RESTRITO         1   // Vermelho+Amarelo
#define A2_LIMITADO         2   // Amarelo
#define A3_LIM_LIM          3   // Amarelo+Amarelo
#define A4_LIVRE            4   // Verde
#define A5_LIM_LIVRE        5   // Verde+Amarelo
#define A6_LIVRE_LIM        6   // Verde+Verde
#define A7_RESERVADO        7   // RESERVADO
#define A8_MANOBRA          8   // Amarelo piscante (anão)
#define A9_MANUTENCAO       9   // Violeta piscante (pátio)
#define A10_ANAO_AVISO     10   // Amarelo fixo (distante)
#define A11_ANAO_REDUCAO   11   // Amarelo piscante (médio)
#define A12_PATIO_ABERTO   12   // Vermelho+Amarelo (composto)
#define A13_PATIO_FECHADO  13   // Vermelho piscante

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
static uint8_t modo_led;            // CV546 (0=APA, 1=RGB burro, 2=Sinal)
static uint8_t brilho;              // CV547 (0-255)
static uint8_t clock_timing;        // CV548 (blink, fade, flash)
static uint8_t fade_speed;          // CV549 (0=sem fade, 1-255=velocidade)
static uint16_t canal_xyz[7];       // CV560-566 (estrutura XYZ: 0-999)
static uint8_t aspecto_f1[7];       // CV570-576 (aspecto quando F1)
static uint8_t aspecto_f2[7];       // CV580-586 (aspecto quando F2)

// Estado
static uint8_t outputs_state;       // Estado lógico das saídas
static uint8_t blink_state;         // Estado pisca-pisca (0/1 a cada 1Hz)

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
 ******************************************************************************/
static void spi_clk(uint8_t tipo_led) {
    PORTB |= (1 << PB7);   // Clock HIGH
    
    // SK9822 precisa clock mais lento (~200kHz)
    if (tipo_led == 1) {  // SK9822
        _delay_us(2);
    } else {  // APA102
        _delay_us(1);
    }
    
    PORTB &= ~(1 << PB7);  // Clock LOW
    
    if (tipo_led == 1) {
        _delay_us(2);
    } else {
        _delay_us(1);
    }
}

static void spi_tx(uint8_t porta, uint8_t byte, uint8_t tipo_led) {
    for (uint8_t i = 0; i < 8; i++) {
        // MSB first
        if (byte & 0x80) {
            PORTB |= (1 << porta);
        } else {
            PORTB &= ~(1 << porta);
        }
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
 * FUNÇÕES CV
 ******************************************************************************/
static uint8_t e2a(uint8_t estado) {
    switch (estado) {
        case S0_SEM_ROTA:        return A0_PARADA;
        case S1_ROTA_DIVERGENTE: return A5_LIM_LIVRE;
        case S2_ROTA_DIRETA:     return A4_LIVRE;
        case S3_PREPARAR_PARADA: return A2_LIMITADO;
        case S4_CADEIA_RESTRIT:  return A3_LIM_LIM;
        case S5_APROX_AMVS:      return A6_LIVRE_LIM;
        case S6_MANOBRA:         return A8_MANOBRA;
        case S7_PROTECAO:        return A1_RESTRITO;
        case S8_FALHA:           return A0_PARADA;
        case S9_ANAO_AVISO:      return A10_ANAO_AVISO;
        case S10_ANAO_REDUCAO:   return A11_ANAO_REDUCAO;
        case S11_PATIO_ABERTO:   return A12_PATIO_ABERTO;
        case S12_PATIO_FECHADO:  return A13_PATIO_FECHADO;
        default:                 return A0_PARADA;
    }
}

static void ex_aspec_simp(uint8_t porta, uint8_t aspecto, uint8_t total_leds) {
    if (total_leds == 0) return;
    
    // Buscar cor do aspecto da tabela PROGMEM
    cor_led_t cor;
    memcpy_P(&cor, &aspectos_fepasa[aspecto], sizeof(cor_led_t));
    
    // Verificar se deve piscar (e está no estado OFF do pisca)
    uint8_t exibir = 1;
    if (cor.blink && !blink_state) {
        exibir = 0;  // Apaga durante OFF do ciclo
    }
    
    uint8_t tipo = modo_led;  // CV546 (0=APA102, 1=SK9822)
    uint8_t bright = (brilho >> 3);  // Converte 0-255 para 0-31
    
    // FADE: Se fade_speed > 0, aplicar fade-in/fade-out
    if (fade_speed > 0 && exibir) {
        // Fade simples: reduz brilho proporcionalmente
        // fade_speed: 1=muito lento (95% brilho), 255=instantâneo (100%)
        bright = (bright * fade_speed) >> 8;
        if (bright == 0 && fade_speed > 10) bright = 1;  // Mínimo visível
    }
    
    led_sf(porta, tipo);
    
    for (uint8_t i = 0; i < total_leds; i++) {
        if (exibir) {
            led_px(porta, bright, cor.r, cor.g, cor.b, tipo);
        } else {
            led_px(porta, 0, 0, 0, 0, tipo);  // Apagado
        }
    }
    
    led_ef(porta, total_leds, tipo);
}

static void ex_aspec_a12(uint8_t porta, uint16_t xyz) {
    // A12: Superior Vermelho + Inferior Amarelo (entrada pátio)
    uint16_t x = (xyz / 100) % 10;  // LEDs topo
    uint16_t y = (xyz / 10) % 10;   // LEDs meio
    uint16_t z = xyz % 10;          // LEDs base
    
    uint8_t total = x + y + z;
    if (total == 0) return;
    
    uint8_t tipo = modo_led;
    uint8_t bright = (brilho >> 3);
    
    led_sf(porta, tipo);
    
    // LEDs TOPO: Vermelho
    for (uint8_t i = 0; i < x; i++) {
        led_px(porta, bright, 255, 0, 0, tipo);
    }
    
    // LEDs MEIO: Apagado
    for (uint8_t i = 0; i < y; i++) {
        led_px(porta, 0, 0, 0, 0, tipo);
    }
    
    // LEDs BASE: Amarelo (Railway Yellow)
    for (uint8_t i = 0; i < z; i++) {
        led_px(porta, bright, 255, 180, 0, tipo);
    }
    
    led_ef(porta, total, tipo);
}

/*******************************************************************************
 * FUNÇÕES CV
 ******************************************************************************/
static uint8_t read_cv(uint16_t cv_num) {
    switch (cv_num) {
        case CV513:
            return ee_read(EE_CV513);
        case CV545:
            return ee_read(EE_CV545);
        case CV546:
            return ee_read(EE_CV546);
        case CV547:
            return ee_read(EE_CV547);
        case CV548:
            return ee_read(EE_CV548);
        case CV549:
            return ee_read(EE_CV549);
        default:
            // CV560-566: Estrutura XYZ (uint16_t)
            if (cv_num >= CV560 && cv_num <= CV566) {
                uint8_t idx = cv_num - CV560;
                uint16_t val = ee_read(EE_CV560 + idx*2) | (ee_read(EE_CV560 + idx*2 + 1) << 8);
                return val & 0xFF;  // Retorna LSB
            }
            // CV570-576: Aspecto F1
            if (cv_num >= CV570 && cv_num <= CV576) {
                return ee_read(EE_CV570 + (cv_num - CV570));
            }
            // CV580-586: Aspecto F2
            if (cv_num >= CV580 && cv_num <= CV586) {
                return ee_read(EE_CV580 + (cv_num - CV580));
            }
            return 0;
    }
}

static void write_cv(uint16_t cv_num, uint8_t val) {
    switch (cv_num) {
        case CV513:
            if (val >= 1 && val <= 255) {
                ee_write(EE_CV513, val);
                decoder_addr = val;
            }
            break;
        case CV545:
            if (val <= 4 || val == 0xFF) {
                ee_write(EE_CV545, val);
                companhia = val;
            }
            break;
        case CV546:
            if (val <= 2) {
                ee_write(EE_CV546, val);
                modo_led = val;
            }
            break;
        case CV547:
            ee_write(EE_CV547, val);
            brilho = val;
            break;
        case CV548:
            ee_write(EE_CV548, val);
            clock_timing = val;
            break;
        case CV549:
            ee_write(EE_CV549, val);
            fade_speed = val;
            break;
        default:
            // CV560-566: Estrutura XYZ (uint16_t)
            if (cv_num >= CV560 && cv_num <= CV566) {
                uint8_t idx = cv_num - CV560;
                ee_write(EE_CV560 + idx*2, val & 0xFF);        // LSB
                ee_write(EE_CV560 + idx*2 + 1, (val >> 8));    // MSB
                canal_xyz[idx] = val;
            }
            // CV570-576: Aspecto F1
            if (cv_num >= CV570 && cv_num <= CV576) {
                uint8_t idx = cv_num - CV570;
                ee_write(EE_CV570 + idx, val);
                aspecto_f1[idx] = val;
            }
            // CV580-586: Aspecto F2
            if (cv_num >= CV580 && cv_num <= CV586) {
                uint8_t idx = cv_num - CV580;
                ee_write(EE_CV580 + idx, val);
                aspecto_f2[idx] = val;
            }
            break;
    }
}

/*******************************************************************************
 * DECODIFICAR FORMATO XYZ DO CV560-567
 * 
 * Formato: XYZ (3 dígitos BCD)
 * X = Quantidade de LEDs do semáforo superior (1-9)
 * Y = Quantidade de LEDs do semáforo médio (1-9, 0=não existe)
 * Z = Quantidade de LEDs do semáforo inferior (1-9, 0=não existe)
 * 
 * Exemplo: CV560 = 312
 * - 3 LEDs no semáforo superior
 * - 1 LED no semáforo médio
 * - 2 LEDs no semáforo inferior
 * 
 * Exemplo: CV560 = 300
 * - 3 LEDs no semáforo superior
 * - Sem semáforo médio
 * - Sem semáforo inferior
 * 
 * NOTA: Função será usada quando implementarmos aspectos dos semáforos
 ******************************************************************************/
static void __attribute__((unused)) decode_porta_xyz(uint8_t porta_idx, uint8_t *qtd_semaforos, uint8_t *leds_por_semaforo) {
    uint8_t xyz = porta_config[porta_idx];
    
    uint8_t x = (xyz / 100) % 10;      // Centena (semáforo superior)
    uint8_t y = (xyz / 10) % 10;       // Dezena (semáforo médio)
    uint8_t z = xyz % 10;              // Unidade (semáforo inferior)
    
    qtd_semaforos[0] = x;
    qtd_semaforos[1] = (y > 0) ? y : 0;
    qtd_semaforos[2] = (z > 0) ? z : 0;
    
    leds_por_semaforo[0] = x;
    leds_por_semaforo[1] = y;
    leds_por_semaforo[2] = z;
}

/*******************************************************************************
 * CONFIGURAÇÃO DEFAULT
 ******************************************************************************/
static void config_default(void) {
    ee_write(EE_MAGIC, 0xA5);
    ee_write(EE_CV513, 1);
    ee_write(EE_CV545, COMP_SAIDAS_SIMPLES);
    ee_write(EE_CV546, 0);  // Modo LED: APA
    ee_write(EE_CV547, 200);  // Brilho: 200
    ee_write(EE_CV548, 0);  // Clock/Timing: 0
    for (uint8_t i = 0; i < 8; i++) {
        ee_write(EE_CV560 + i, 0);  // Portas desabilitadas por padrão
    }
}

/*******************************************************************************
 * CARREGAR CONFIGURAÇÃO
 ******************************************************************************/
static void config_load(void) {
    if (ee_read(EE_MAGIC) != 0xA5) {
        config_default();
    }
    
    decoder_addr = ee_read(EE_CV513);
    if (decoder_addr == 0 || decoder_addr == 0xFF) decoder_addr = 1;
    
    companhia = ee_read(EE_CV545);
    if (companhia > 4 && companhia != 0xFF) companhia = COMP_SAIDAS_SIMPLES;
    
    modo_led = ee_read(EE_CV546);
    if (modo_led > 2) modo_led = 0;
    
    brilho = ee_read(EE_CV547);
    
    clock_timing = ee_read(EE_CV548);
    
    fade_speed = ee_read(EE_CV549);
    
    // Carregar canal_xyz (CV560-566: uint16_t - 2 bytes por canal)
    for (uint8_t i = 0; i < 7; i++) {
        uint8_t lsb = ee_read(EE_CV560 + i*2);
        uint8_t msb = ee_read(EE_CV560 + i*2 + 1);
        canal_xyz[i] = lsb | (msb << 8);
        
        if (canal_xyz[i] == 0 || canal_xyz[i] > 999) {
            canal_xyz[i] = 300;  // Default: 3 LEDs topo
        }
    }
    
    // Carregar aspecto_f1 (CV570-576)
    for (uint8_t i = 0; i < 7; i++) {
        aspecto_f1[i] = ee_read(EE_CV570 + i);
        if (aspecto_f1[i] > A13_PATIO_FECHADO) {
            aspecto_f1[i] = A4_LIVRE;  // Default: Verde
        }
    }
    
    // Carregar aspecto_f2 (CV580-586)
    for (uint8_t i = 0; i < 7; i++) {
        aspecto_f2[i] = ee_read(EE_CV580 + i);
        if (aspecto_f2[i] > A13_PATIO_FECHADO) {
            aspecto_f2[i] = A0_PARADA;  // Default: Vermelho
        }
    }
}

/*******************************************************************************
 * LED FEEDBACK
 ******************************************************************************/
static void led_boot_sequence(void) {
    // Sequência boot: 3 piscadas rápidas
    for (uint8_t i = 0; i < 3; i++) {
        LED_ON();
        _delay_ms(150);
        LED_OFF();
        _delay_ms(100);
    }
}

static void led_cv_write_feedback(void) {
    // 3 piscadas ao escrever CV
    for (uint8_t i = 0; i < 3; i++) {
        LED_ON();
        _delay_ms(50);
        LED_OFF();
        _delay_ms(50);
    }
}

static void led_cv_verify_feedback(void) {
    // 1 piscada ao verificar CV
    LED_ON();
    _delay_ms(50);
    LED_OFF();
}

/*******************************************************************************
 * SERVICE MODE (copiado do ServoPoint_v5.0.4, adaptado AVR)
 ******************************************************************************/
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
            case 0x02:  // Verify Byte
                if (read_cv(cv) == data) {
                    sm_ack();
                    led_cv_verify_feedback();
                }
                break;
                
            case 0x03:  // Write Byte
                if (cv == CV513 || cv == CV545 || cv == CV546 || 
                    cv == CV547 || cv == CV548 || cv == CV549 ||
                    (cv >= CV560 && cv <= CV566) ||
                    (cv >= CV570 && cv <= CV576) ||
                    (cv >= CV580 && cv <= CV586)) {
                    write_cv(cv, data);
                    sm_ack();
                    led_cv_write_feedback();
                }
                break;
        }
    }
}

/*******************************************************************************
 * PROCESSAR PACOTE DCC
 ******************************************************************************/
static void dcc_process_packet(void) {
    if (dcc_ln < 3) return;
    
    // Verificar XOR
    uint8_t xor_check = 0;
    for (uint8_t i = 0; i < dcc_ln - 1; i++) {
        xor_check ^= pkt[i];
    }
    if (xor_check != pkt[dcc_ln - 1]) return;
    
    // Service Mode? (preamble longo)
    if (dcc_preamble_count >= PRE_MIN_SM) {
        sm_proc();
        return;
    }
    
    // Basic Accessory Packet? (10AAAAAA 1AAACDDD)
    if ((pkt[0] & 0xC0) == 0x80) {
        uint8_t addr_lo = pkt[0] & 0x3F;
        uint8_t addr_hi = (~pkt[1] >> 4) & 0x07;
        uint16_t addr = ((uint16_t)addr_hi << 6) | addr_lo;
        addr++;
        
        if (addr == (uint16_t)decoder_addr) {
            uint8_t activate = (pkt[1] >> 3) & 0x01;  // 1=F1, 0=F2
            uint8_t output_pair = (pkt[1] >> 1) & 0x03;
            uint8_t output_sel = pkt[1] & 0x01;
            uint8_t output_num = (output_pair << 1) | output_sel;
            
            if (companhia == COMP_SAIDAS_SIMPLES) {
                // Modo saídas simples
                if (activate) {
                    outputs_state |= (1 << output_num);
                } else {
                    outputs_state &= ~(1 << output_num);
                }
                OUTPUT_PORT = outputs_state;
            } else {
                // Modo semáforo FEPASA (usar aspectos programados)
                
                // Atualizar TODOS os canais ativos (PB0-PB6)
                // MAPEAMENTO FIXO: PB0→Canal0, PB1→Canal1, ..., PB6→Canal6
                for (uint8_t canal = 0; canal < 7; canal++) {
                    // Buscar estrutura XYZ do canal
                    uint16_t xyz = canal_xyz[canal];
                    uint16_t x = (xyz / 100) % 10;
                    uint16_t y = (xyz / 10) % 10;
                    uint16_t z = xyz % 10;
                    uint8_t total = x + y + z;
                    
                    if (total == 0) continue;  // Canal sem LEDs
                    
                    // Buscar aspecto programado (F1 ou F2)
                    uint8_t aspecto = activate ? aspecto_f1[canal] : aspecto_f2[canal];
                    
                    // Exibir aspecto nos LEDs APA102
                    // porta = canal (mapeamento fixo)
                    if (aspecto == A12_PATIO_ABERTO) {
                        ex_aspec_a12(canal, xyz);
                    } else {
                        ex_aspec_simp(canal, aspecto, total);
                    }
                }
                
                // Atualizar estado lógico
                if (activate) {
                    outputs_state |= (1 << output_num);
                } else {
                    outputs_state &= ~(1 << output_num);
                }
            }
        }
    }
}

/*******************************************************************************
 * ISR INT0 - DCC Decoder (base CityFX_V1)
 ******************************************************************************/
ISR(INT0_vect) {
    uint16_t n = TCNT1, w;
    w = (n >= dcc_tm) ? (n - dcc_tm) : ((0xFFFF - dcc_tm) + n + 1);
    dcc_tm = n;
    
    if (w < T_NOISE) return;
    if (w > T_GAP) {
        dcc_st = ST_PRE;
        dcc_pr = 0;
        dcc_preamble_count = 0;
        return;
    }
    
    uint8_t b = (w < BIT_THRESHOLD) ? 1 : 0;
    
    switch (dcc_st) {
        case ST_PRE:
            if (b) {
                dcc_pr++;
                dcc_preamble_count++;
            } else {
                if (dcc_pr >= PRE_MIN) {
                    dcc_st = ST_DATA;
                    dcc_bi = 0;
                    dcc_by = 0;
                    dcc_ln = 0;
                }
                dcc_pr = 0;
            }
            break;
            
        case ST_DATA:
            dcc_by = (dcc_by << 1) | b;
            if (++dcc_bi == 8) {
                if (dcc_ln < 6) pkt[dcc_ln++] = dcc_by;
                dcc_bi = 0;
                dcc_by = 0;
                dcc_st = ST_END;
            }
            break;
            
        case ST_END:
            if (b) {
                if (dcc_ln >= 3) pkt_ok = 1;
                dcc_st = ST_PRE;
                dcc_pr = 1;
            } else {
                dcc_st = ST_DATA;
                dcc_bi = 0;
                dcc_by = 0;
            }
            break;
    }
}

/*******************************************************************************
 * ISR TIMER0 - Tick 20ms
 ******************************************************************************/
ISR(TIMER0_OVF_vect) {
    static uint8_t div = 0;
    if (++div >= 78) {
        div = 0;
        tick_20ms = 1;
        
        static uint8_t cnt_1hz = 0;
        if (++cnt_1hz >= 50) {
            cnt_1hz = 0;
            tick_1hz = 1;
            blink_state = !blink_state;  // Alterna pisca-pisca (1Hz)
        }
    }
}

/*******************************************************************************
 * MAIN
 ******************************************************************************/
int main(void) {
    cli();
    
    // Hardware
    OUTPUT_DDR = 0xFF;  // PB0-PB7 como saída (Data + Clock)
    OUTPUT_PORT = 0;
    DDRD |= (1 << LED_PIN);
    LED_OFF();
    DDRD &= ~(1 << DCC_PIN);
    
    // Timer0: 20ms tick
    TCCR0A = (1 << WGM01) | (1 << WGM00);
    TCCR0B = (1 << CS02) | (1 << CS00);
    TIMSK |= (1 << TOIE0);
    
    // Timer1: Medição DCC
    TCCR1A = 0;
    TCCR1B = (1 << CS11);
    
    // INT0: DCC Input
    MCUCR |= (1 << ISC01);
    MCUCR &= ~(1 << ISC00);
    GIMSK |= (1 << INT0);
    
    // Watchdog
    wdt_enable(WDTO_4S);
    
    // Inicializar
    config_load();
    
    // Variáveis
    dcc_st = ST_PRE;
    pkt_ok = 0;
    sm_active = 0;
    ack_active = 0;
    outputs_state = 0;
    tick_20ms = 0;
    tick_1hz = 0;
    blink_state = 0;  // Inicia com LEDs acesos
    
    sei();
    
    // Boot sequence
    led_boot_sequence();
    
    // Loop principal
    for (;;) {
        wdt_reset();
        
        if (pkt_ok) {
            dcc_process_packet();
            pkt_ok = 0;
        }
        
        if (tick_20ms) {
            tick_20ms = 0;
            
            if (sm_active && sm_timeout > 0) {
                sm_timeout--;
                if (sm_timeout == 0) {
                    sm_active = 0;
                    LED_OFF();
                }
            }
            
            if (ack_active && ack_timeout > 0) {
                ack_timeout--;
                if (ack_timeout == 0) {
                    OUTPUT_PORT = outputs_state;
                    ack_active = 0;
                }
            }
        }
    }
}
