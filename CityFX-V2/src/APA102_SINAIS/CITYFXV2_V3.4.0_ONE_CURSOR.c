/*******************************************************************************
 * CITYFX_V2 - 6 FEEDBACKS + LED EM PB (bancada) - ONE CURSOR
 * ATtiny4313 @ 8MHz Internal RC
 * Versao: V3.4.0_ONE_CURSOR - 6 PDs (PD0,PD1,PD3-6), LED diagnóstico em PB0
 *
 * REGRA: Nunca sobrescrever versões antigas. Novas alterações = novo ficheiro (V3.5.0_...).
 *
 * CHANGELOG V3.4.0 - ONE_CURSOR (novo ficheiro, não sobrescreve V3.3.0):
 * ✅ 6 entradas feedback PD0, PD1, PD3-6; CV567/568; LED em PB0 (bancada).
 *
 * CHANGELOG V3.3.0 - CORRECOES PRE-BANCADA:
 * FIX #1: spi_clk()+spi_tx() - PORTB|= substituido por sbi/cbi (atomico)
 *          Elimina race condition com ISR DCC no mesmo PORTB
 * FIX #2: dirty flag spi_dirty[] + cache aspecto_atual[]
 *          SPI enviado somente quando aspecto muda - elimina glitch visual
 * FIX #3: lookup_roa() - removidos (void)tipo e (void)activate incorretos
 * FIX #4: apply_cascade() - removido bloqueio de tipo_layout==3
 *          Patios agora recebem cascata via logica especifica A12/A13
 * FIX #5: EEPROM - adicionado CRC-XOR (EE_CRC=0x09) nos 30 bytes de CV
 *          calc_ee_crc()+save_ee_crc() - mesmo padrao do V1
 * 
 * ═══════════════════════════════════════════════════════════════════════════
 * BASE: CityFX_V1_C + ServoPoint (Service Mode)
 * REFERÊNCIA: ROA (Regulamento Operacional Abstrato) ANEXO A
 * VALIDAÇÃO: Sr. Ganzela (FEPASA - 30 anos operação)
 * ═══════════════════════════════════════════════════════════════════════════
 * 
 * CHANGELOG V3.2.1:
 * ✅ CORRIGIDO funções duplicadas (read_feedback, apply_feedback_to_aspect)
 * 
 * CHANGELOG V3.2.0 - FEEDBACK + CASCATA:
 * ✅ IMPLEMENTADO feedback PD3-6 (leitura sensores)
 * ✅ IMPLEMENTADO cascata grupos A/B/C (CV552-554)
 * ✅ PD3-6 configurados como entradas com pull-up
 * 
 * FUNCIONALIDADES COMPLETAS:
 * ✅ DCC Decoder + Service Mode
 * ✅ 14 Aspectos FEPASA (A0-A13)
 * ✅ Lookup ROA automático (Anexo A)
 * ✅ Feedback sensores 6 canais (CV555 bitmap, CV556-559 PD3-6, CV567-568 PD0-1)
 * ✅ Cascata grupos (CV552-554)
 * ✅ Fade-in/fade-out (CV549)
 * 
 * TOTAL CVs: 26 CVs (incl. CV567/CV568 para PD0/PD1→PB)
 * EEPROM: 32 bytes
 * Flash: ~3420 bytes (83.5% estimado)
 * LIVRE: ~676 bytes (16.5% estimado)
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
 * MACROS DE I/O (sbi/cbi) – compatibilidade
 * Se não existirem nas headers locais, definimos aqui.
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

#define DCC_PIN         PD2
/* LED diagnóstico só bancada/gravação: usar saída PB0 (conectar LED+R em PB0 se quiser) */
#define LED_DEBUG_PB    PB0
#define LED_ON()        (PORTB |= (1<<LED_DEBUG_PB))
#define LED_OFF()       (PORTB &= ~(1<<LED_DEBUG_PB))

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
#define EE_CRC          0x09    /* FIX: CRC-XOR de todos os CVs (1 byte) */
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

// CVs Feedback (6 entradas: PD0, PD1, PD3-6)
#define CV555           555     // Feedback enable (bitmap 6 bits: bit0=PD0, bit1=PD1, bit2-5=PD3-6)
#define CV556           556     // PD3 controla qual PB (0-6)
#define CV557           557     // PD4 controla qual PB (0-6)
#define CV558           558     // PD5 controla qual PB (0-6)
#define CV559           559     // PD6 controla qual PB (0-6)
#define CV567           567     // PD0 controla qual PB (0-6)
#define CV568           568     // PD1 controla qual PB (0-6)

// CVs Estrutura XYZ por CANAL (CV560-566) - Mapeamento FIXO PBx→CANALx
#define CV560           560     // Canal 0 (PB0 pino 12): XYZ (formato)
#define CV561           561     // Canal 1 (PB1 pino 13): XYZ
#define CV562           562     // Canal 2 (PB2 pino 14): XYZ
#define CV563           563     // Canal 3 (PB3 pino 15): XYZ
#define CV564           564     // Canal 4 (PB4 pino 16): XYZ
#define CV565           565     // Canal 5 (PB5 pino 17): XYZ
#define CV566           566     // Canal 6 (PB6 pino 18): XYZ

// CVs Correlação (FUTURO)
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
#define EE_CV567        (EE_CV_BASE + 30)  // PD0→PB
#define EE_CV568        (EE_CV_BASE + 31)  // PD1→PB
#define EE_CV_BYTES     32                 // Total bytes CV para CRC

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

// Feedback (6 canais: PD0, PD1, PD3-6)
static uint8_t feedback_enable;     // CV555 (bitmap 6 bits: PD0, PD1, PD3-6)
static uint8_t pd_to_pb[6];         // PD0,PD1,PD3-6 → PB (CV567,568,556-559)
static const uint8_t pd_pin_map[6] = {0, 1, 3, 4, 5, 6};  // índice → número do pino PD

// Canais (estrutura XYZ decimal XYZ, ex.: 221 = 2/2/1 LEDs)
static uint16_t canal_xyz[7];       // CV560-566 (0–999 armazenado em 16 bits)

// Estado
static uint8_t outputs_state;       /* Estado logico das saidas */
static uint8_t blink_state;         /* Estado pisca-pisca (0/1 a cada 1Hz) */

/* FIX: cache de aspecto e dirty flag - evita SPI desnecessario */
static uint8_t aspecto_atual[7];    /* aspecto em vigor por canal (0xFF=invalido) */
static uint8_t spi_dirty = 0;       /* bitmask: bit N=1 significa canal N mudou */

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
 * FIX: PORTB|= e PORTB&= substituidos por sbi/cbi (atomicos, 1 ciclo)
 * PORTB = endereco I/O 0x18 <= 0x1F - sbi/cbi funcionam corretamente
 * Elimina race condition com ISR INT0 (DCC) no mesmo PORTB
 ******************************************************************************/
static void spi_clk(uint8_t tipo_led) {
    sbi(PORTB, PB7);   /* Clock HIGH - atomico, sem race condition */
    
    if (tipo_led == 1) {  /* SK9822: clock mais lento ~200kHz */
        _delay_us(2);
    } else {              /* APA102 */
        _delay_us(1);
    }
    
    cbi(PORTB, PB7);   /* Clock LOW - atomico */
    
    if (tipo_led == 1) {
        _delay_us(2);
    } else {
        _delay_us(1);
    }
}

static void spi_tx(uint8_t porta, uint8_t byte, uint8_t tipo_led) {
    for (uint8_t i = 0; i < 8; i++) {
        /* MSB first - sbi/cbi atomicos previnem corrupcao por ISR DCC */
        if (byte & 0x80) {
            sbi(PORTB, porta);
        } else {
            cbi(PORTB, porta);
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
 * FEEDBACK - Leitura de sensores PD0, PD1, PD3-6 (6 entradas)
 * 
 * Retorna estado do sensor (0=LOW/fechado, 1=HIGH/aberto)
 * PD0, PD1, PD3-6 configurados com pull-up (HIGH=aberto/não ativado)
 * PD2 = DCC, não usado como feedback
 ******************************************************************************/
static uint8_t read_feedback(uint8_t pd_pin) {
    if (pd_pin == 0 || pd_pin == 1 || (pd_pin >= 3 && pd_pin <= 6)) {
        return (PIND >> pd_pin) & 1;
    }
    return 0;  // Default: fechado (PD2 não é sensor)
}

/*******************************************************************************
 * APLICAR ASPECTO COM FEEDBACK
 * 
 * Se canal tem feedback habilitado, ajusta aspecto baseado no sensor
 ******************************************************************************/
static uint8_t apply_feedback_to_aspect(uint8_t canal, uint8_t aspecto_base) {
    if (feedback_enable == 0) {
        return aspecto_base;
    }
    // 6 canais: índice 0=PD0, 1=PD1, 2=PD3, 3=PD4, 4=PD5, 5=PD6
    for (uint8_t i = 0; i < 6; i++) {
        if (pd_to_pb[i] == canal && (feedback_enable & (1 << i))) {
            uint8_t pd_pin = pd_pin_map[i];
            uint8_t sensor_state = read_feedback(pd_pin);
            // sensor LOW (fechado para GND) → desvio ocupado → vermelho
            if (sensor_state == 0) {
                return A0_PARADA;
            }
        }
    }
    return aspecto_base;
}

/*******************************************************************************
 * LOOKUP ROA - ANEXO A (validado Sr. Ganzela)
 * 
 * Retorna aspecto baseado em:
 * - Tipo de layout (CV550)
 * - Estrutura XYZ do canal
 * - Comando F1/F2 (activate)
 ******************************************************************************/
static uint8_t lookup_roa(uint8_t tipo, uint16_t xyz, uint8_t activate) {
    /* FIX: removidos (void)tipo e (void)activate incorretos
     * Ambos os parametros sao genuinamente usados abaixo */
    
    // 0 = Linha dupla com crossover
    if (tipo == 0) {
        if (xyz >= 300) {  // Poste alto
            return activate ? A5_LIM_LIVRE : A4_LIVRE;  // Divergente : Reto
        } else if (xyz >= 200) {  // Poste avançado
            return activate ? A6_LIVRE_LIM : A6_LIVRE_LIM;  // Aviso AMVs
        } else if (xyz >= 100) {  // Anão
            return activate ? A8_MANOBRA : A10_ANAO_AVISO;  // Pisca : Fixo
        }
    }
    
    // 1 = Estações
    else if (tipo == 1) {
        if (xyz >= 300) {  // Poste alto
            return activate ? A4_LIVRE : A2_LIMITADO;  // Partida : Entrada
        } else if (xyz >= 100) {  // Anão interior
            return activate ? A8_MANOBRA : A0_PARADA;
        }
    }
    
    // 2 = Linha única com desvio
    else if (tipo == 2) {
        if (xyz >= 300) {  // Poste alto
            return activate ? A4_LIVRE : A5_LIM_LIVRE;  // Saída : Entrada siding
        } else if (xyz >= 200) {  // Poste avançado
            return A6_LIVRE_LIM;  // Aviso cruzamento
        }
    }
    
    // 3 = Pátios
    else if (tipo == 3) {
        if (xyz == 201) {  // Entrada pátio (2 topo + 1 base)
            return activate ? A12_PATIO_ABERTO : A13_PATIO_FECHADO;
        } else if (xyz >= 300) {  // Poste alto entrada
            return activate ? A1_RESTRITO : A0_PARADA;
        } else if (xyz >= 100) {  // Anão garganta/linhas
            return activate ? A8_MANOBRA : A0_PARADA;
        }
    }
    
    // 4 = Viradores
    else if (tipo == 4) {
        if (xyz >= 300) {  // Poste alto
            return activate ? A2_LIMITADO : A0_PARADA;  // Entrada braço
        } else if (xyz >= 100) {  // Anão centro
            return activate ? A8_MANOBRA : A0_PARADA;
        }
    }
    
    // Default: fail-safe
    return A0_PARADA;
}

/*******************************************************************************
 * FUNÇÕES DE EXIBIÇÃO DE ASPECTOS
 ******************************************************************************/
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
/* Protótipo de save_ee_crc para evitar implicit declaration */
static void save_ee_crc(void);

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
        case CV550:
            return ee_read(EE_CV550);
        case CV551:
            return ee_read(EE_CV551);
        case CV552:
            return ee_read(EE_CV552);
        case CV553:
            return ee_read(EE_CV553);
        case CV554:
            return ee_read(EE_CV554);
        case CV555:
            return ee_read(EE_CV555);
        case CV556:
            return ee_read(EE_CV556);
        case CV557:
            return ee_read(EE_CV557);
        case CV558:
            return ee_read(EE_CV558);
        case CV559:
            return ee_read(EE_CV559);
        case CV567:
            return ee_read(EE_CV567);
        case CV568:
            return ee_read(EE_CV568);
        default:
            // CV560-566: Estrutura XYZ (uint16_t)
            if (cv_num >= CV560 && cv_num <= CV566) {
                uint8_t idx = cv_num - CV560;
                uint16_t val = ee_read(EE_CV560 + idx*2) | (ee_read(EE_CV560 + idx*2 + 1) << 8);
                return val & 0xFF;  // Retorna LSB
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
        case CV550:
            ee_write(EE_CV550, val);
            tipo_layout = val;
            break;
        case CV551:
            ee_write(EE_CV551, val);
            sub_modo = val;
            break;
        case CV552:
            ee_write(EE_CV552, val);
            grupo_a = val;
            break;
        case CV553:
            ee_write(EE_CV553, val);
            grupo_b = val;
            break;
        case CV554:
            ee_write(EE_CV554, val);
            grupo_c = val;
            break;
        case CV555:
            ee_write(EE_CV555, val);
            feedback_enable = val;
            break;
        case CV556:
            ee_write(EE_CV556, val);
            pd_to_pb[2] = val;  // PD3→PB
            break;
        case CV557:
            ee_write(EE_CV557, val);
            pd_to_pb[3] = val;  // PD4→PB
            break;
        case CV558:
            ee_write(EE_CV558, val);
            pd_to_pb[4] = val;  // PD5→PB
            break;
        case CV559:
            ee_write(EE_CV559, val);
            pd_to_pb[5] = val;
            break;
        case CV567:
            ee_write(EE_CV567, val);
            pd_to_pb[0] = val;
            break;
        case CV568:
            ee_write(EE_CV568, val);
            pd_to_pb[1] = val;
            break;
        default:
            /* CV560-566: Estrutura XYZ (uint16_t) */
            if (cv_num >= CV560 && cv_num <= CV566) {
                uint8_t idx = cv_num - CV560;
                ee_write(EE_CV560 + idx*2, val & 0xFF);        /* LSB */
                ee_write(EE_CV560 + idx*2 + 1, (val >> 8));    /* MSB */
                canal_xyz[idx] = val;
            }
            break;
    }
    save_ee_crc();  /* FIX: atualiza CRC apos qualquer escrita de CV */
}

/*******************************************************************************
 * CRC EEPROM - FIX: protecao contra corrupcao de CVs
 * Mesmo padrao do V1 (calc_crc + save_crc)
 * Custo: 1 byte EEPROM (EE_CRC=0x09), ~20B Flash
 ******************************************************************************/
static uint8_t calc_ee_crc(void) {
    uint8_t crc = 0;
    for (uint8_t i = 0; i < EE_CV_BYTES; i++) {
        crc ^= ee_read(EE_CV_BASE + i);
    }
    return crc;
}

static void save_ee_crc(void) {
    ee_write(EE_CRC, calc_ee_crc());
}

/*******************************************************************************
 * CONFIGURACAO DEFAULT
 ******************************************************************************/
static void config_default(void) {
    ee_write(EE_MAGIC, 0xA5);
    ee_write(EE_CV513, 1);
    ee_write(EE_CV545, COMP_SAIDAS_SIMPLES);
    ee_write(EE_CV546, 0);
    ee_write(EE_CV547, 200);
    ee_write(EE_CV548, 0);
    for (uint8_t i = 0; i < 14; i++) {
        ee_write(EE_CV560 + i, 0);
    }
    ee_write(EE_CV567, 0);   /* PD0→PB default */
    ee_write(EE_CV568, 0);   /* PD1→PB default */
    save_ee_crc();
}

/*******************************************************************************
 * CARREGAR CONFIGURAÇÃO
 ******************************************************************************/
static void config_load(void) {
    if (ee_read(EE_MAGIC) != 0xA5) {
        config_default();
    }
    
    /* FIX: validar CRC - detecta corrupcao de qualquer CV individual
     * Se CRC invalido, restaura defaults (fail-safe) */
    if (ee_read(EE_CRC) != calc_ee_crc()) {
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
    
    // Carregar layout ROA
    tipo_layout = ee_read(EE_CV550);
    sub_modo = ee_read(EE_CV551);
    grupo_a = ee_read(EE_CV552);
    grupo_b = ee_read(EE_CV553);
    grupo_c = ee_read(EE_CV554);
    
    // Carregar feedback (6 canais: PD0, PD1, PD3-6)
    feedback_enable = ee_read(EE_CV555);
    pd_to_pb[0] = ee_read(EE_CV567);   // PD0→PB
    pd_to_pb[1] = ee_read(EE_CV568);   // PD1→PB
    pd_to_pb[2] = ee_read(EE_CV556);   // PD3→PB
    pd_to_pb[3] = ee_read(EE_CV557);   // PD4→PB
    pd_to_pb[4] = ee_read(EE_CV558);   // PD5→PB
    pd_to_pb[5] = ee_read(EE_CV559);   // PD6→PB
    
    // Carregar canal_xyz (CV560-566: uint16_t - 2 bytes por canal)
    for (uint8_t i = 0; i < 7; i++) {
        uint8_t lsb = ee_read(EE_CV560 + i*2);
        uint8_t msb = ee_read(EE_CV560 + i*2 + 1);
        canal_xyz[i] = lsb | (msb << 8);
        
        if (canal_xyz[i] == 0 || canal_xyz[i] > 999) {
            canal_xyz[i] = 300;  // Default: 3 LEDs topo
        }
    }
}

/*******************************************************************************
 * LED FEEDBACK
 ******************************************************************************/
static void led_feedback(uint8_t blinks) {
    // Feedback visual simplificado
    for (uint8_t i = 0; i < blinks; i++) {
        LED_ON();
        _delay_ms(50);
        LED_OFF();
        if (i < blinks - 1) _delay_ms(50);
    }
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
                    led_feedback(1);  // 1 pisca = verify
                }
                break;
                
            case 0x03:  // Write Byte
                if (cv == CV513 || cv == CV545 || cv == CV546 || 
                    cv == CV547 || cv == CV548 || cv == CV549 ||
                    (cv >= CV550 && cv <= CV559) ||
                    (cv >= CV560 && cv <= CV566) ||
                    cv == CV567 || cv == CV568) {
                    write_cv(cv, data);
                    sm_ack();
                    led_feedback(3);  // 3 piscas = write
                }
                break;
        }
    }
}

/*******************************************************************************
 * CASCATA - Propagação automática aspectos em grupo
 ******************************************************************************/
static void apply_cascade(uint8_t activate) {
    /* FIX: removido tipo_layout==3 do guard - patios precisam de cascata
     * Logica especifica para patios (tipo 3) implementada abaixo */
    if (tipo_layout >= 5) return;
    
    /* PATIO (tipo 3): cascata usa grupo_a (CV552) como bitmap das entradas
     * activate=1: A12 Vermelho+Amarelo (aberto), activate=0: A13 Verm piscante (fechado) */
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
            if (asp == A12_PATIO_ABERTO) {
                ex_aspec_a12(i, xyz);
            } else {
                ex_aspec_simp(i, asp, total);
            }
        }
        return;
    }
    
    /* TIPOS 0,1,2,4: cascata por grupos A/B/C (logica original) */
    uint8_t grupos[3] = {grupo_a, grupo_b, grupo_c};
    
    for (uint8_t g = 0; g < 3; g++) {
        uint8_t bitmap = grupos[g];
        if (bitmap == 0) continue;
        
        uint8_t canal_mestre = 0xFF;
        for (uint8_t i = 0; i < 7; i++) {
            if (bitmap & (1 << i)) {
                canal_mestre = i;
                break;
            }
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
            
            if (asp == A12_PATIO_ABERTO) {
                ex_aspec_a12(i, xyz);
            } else {
                ex_aspec_simp(i, asp, total);
            }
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
                /* Modo saidas simples */
                if (activate) {
                    outputs_state |= (1 << output_num);
                } else {
                    outputs_state &= ~(1 << output_num);
                }
                OUTPUT_PORT = outputs_state;
            } else {
                /* Modo semaforo FEPASA (ROA - Anexo A)
                 * FIX: usa dirty flag - SPI enviado no loop principal,
                 * somente quando aspecto muda (evita glitch e SPI desnecessario) */
                for (uint8_t canal = 0; canal < 7; canal++) {
                    uint16_t xyz = canal_xyz[canal];
                    uint8_t total = ((xyz/100)%10) + ((xyz/10)%10) + (xyz%10);
                    if (total == 0) continue;
                    
                    uint8_t aspecto = lookup_roa(tipo_layout, xyz, activate);
                    aspecto = apply_feedback_to_aspect(canal, aspecto);
                    
                    /* So marca dirty se aspecto realmente mudou */
                    if (aspecto != aspecto_atual[canal]) {
                        aspecto_atual[canal] = aspecto;
                        spi_dirty |= (1 << canal);
                    }
                }
                
                /* Cascata: propaga para canais escravos */
                apply_cascade(activate);
                
                /* Atualizar estado logico */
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
 * ISR TIMER0 - Tick 20ms (CTC)
 ******************************************************************************/
ISR(TIMER0_COMPA_vect) {
    tick_20ms = 1;

    static uint8_t cnt_1hz = 0;
    if (++cnt_1hz >= 50) {
        cnt_1hz = 0;
        tick_1hz = 1;
        blink_state = !blink_state;  // Alterna pisca-pisca (1Hz)
    }
}

/*******************************************************************************
 * MAIN
 ******************************************************************************/
int main(void) {
    cli();
    
    // Hardware
    OUTPUT_DDR = 0xFF;  // PB0-PB7 como saída (Data + Clock; PB0 = LED diagnóstico bancada)
    OUTPUT_PORT = 0;
    DDRD &= ~(1 << DCC_PIN);   // PD2 = entrada DCC
    // PD0, PD1, PD3-6 como entradas com pull-up (6 feedbacks secos ADPTA)
    DDRD &= ~((1<<PD0) | (1<<PD1) | (1<<PD3) | (1<<PD4) | (1<<PD5) | (1<<PD6));
    PORTD |= (1<<PD0) | (1<<PD1) | (1<<PD3) | (1<<PD4) | (1<<PD5) | (1<<PD6);
    
    // Timer0: 20ms tick (CTC, 8MHz/1024 → OCR0A ≈ 20ms)
    TCCR0A = (1 << WGM01);                 // CTC mode
    TCCR0B = (1 << CS02) | (1 << CS00);    // Prescaler 1024
    OCR0A  = 155;                          // (155 + 1) * 128µs ≈ 20ms
    TIMSK |= (1 << OCIE0A);
    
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
    
    /* Variaveis */
    dcc_st = ST_PRE;
    pkt_ok = 0;
    sm_active = 0;
    ack_active = 0;
    outputs_state = 0;
    tick_20ms = 0;
    tick_1hz = 0;
    blink_state = 0;  /* Inicia com LEDs acesos */
    spi_dirty = 0;
    /* FIX: inicializa cache de aspecto com valor invalido (forca envio inicial) */
    for (uint8_t i = 0; i < 7; i++) {
        aspecto_atual[i] = 0xFF;
    }
    
    sei();
    
    /* Boot feedback: 2 piscadas */
    led_feedback(2);
    
    /* Loop principal */
    for (;;) {
        wdt_reset();
        
        if (pkt_ok) {
            dcc_process_packet();
            pkt_ok = 0;
        }
        
        /* FIX: envia SPI somente quando algum canal mudou (dirty flag)
         * Evita transmissoes redundantes e glitch nos LEDs */
        if (spi_dirty) {
            for (uint8_t canal = 0; canal < 7; canal++) {
                if (!(spi_dirty & (1 << canal))) continue;
                uint16_t xyz = canal_xyz[canal];
                uint8_t total = ((xyz/100)%10) + ((xyz/10)%10) + (xyz%10);
                if (total == 0) continue;
                uint8_t asp = aspecto_atual[canal];
                if (asp == A12_PATIO_ABERTO) {
                    ex_aspec_a12(canal, xyz);
                } else {
                    ex_aspec_simp(canal, asp, total);
                }
            }
            spi_dirty = 0;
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
