/*
 * CITYFX_V2_CODEX_TEST - DCC Operate + Service Mode (teste bancada)
 * MCU: ATtiny4313 @ 8MHz Internal RC
 * LED de status: PD1 (conforme esquema V2)
 * Layout fixo: tipo 0 (linha dupla com crossover)
 *
 * REGRA: Nunca sobrescrever versoes antigas. Novas alteracoes = novo ficheiro.
 *
 * OBJETIVO:
 * - Validar F1/F2 no DCC Operate
 * - Validar Service Mode basico (CV513 - endereco)
 * - Acender APA102 conforme ROA com parametros fixos (sem CVs avancados)
 */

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
/* LED de status em PD1 (conforme esquema V2) */
#define LED_PIN         PD1
#define LED_ON()        (PORTD |= (1 << LED_PIN))
#define LED_OFF()       (PORTD &= ~(1 << LED_PIN))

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
#define CV550           550     // Tipo layout (0-5) – define estrutura fixa
// CV551           551        // DESATIVADO – V3.5.0 usa só CV550
#define CV552           552     // Grupo cascata A (bitmap)
#define CV553           553     // Grupo cascata B (bitmap)
#define CV554           554     // Grupo cascata C (bitmap) - reservado

// CVs Feedback (6 entradas: PD0, PD3-6; PD1 e LED)
#define CV555           555     // Feedback enable (bitmap 5 bits: PD0, PD3-6)
#define CV556           556     // PD3 controla qual PB (0-6)
#define CV557           557     // PD4 controla qual PB (0-6)
#define CV558           558     // PD5 controla qual PB (0-6)
#define CV559           559     // PD6 controla qual PB (0-6)
#define CV567           567     // PD0 controla qual PB (0-6)
#define CV568           568     // PD1 controla qual PB (0-6) (nao usado no teste)

// CV560–CV566: reservados (estrutura XYZ fixa em firmware na V3.5.0)
// CV569: reservado (correlação futura)

// EEPROM Offsets (mantém layout anterior; 32 bytes de CVs, incluindo 567/568)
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
#define EE_CV560        (EE_CV_BASE + 16)  // Reservado (antes estrutura XYZ)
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
static uint8_t grupo_a;             // CV552 (bitmap cascata)
static uint8_t grupo_b;             // CV553 (bitmap cascata)
static uint8_t grupo_c;             // CV554 (bitmap cascata)

// Feedback (6 canais: PD0, PD3-6; PD1 e LED)
static uint8_t feedback_enable;     // CV555 (bitmap 5 bits: PD0, PD3-6)
static uint8_t pd_to_pb[6];         // PD0,PD1,PD3-6 → PB (CV567,568,556-559)
static const uint8_t pd_pin_map[6] = {0, 1, 3, 4, 5, 6};  // índice → número do pino PD

// Canais (estrutura XYZ decimal XYZ, ex.: 221 = 2/2/1 LEDs)
static uint16_t canal_xyz[7];       // Estrutura XYZ fixa por layout (V3.5.0)

// Estado
static uint8_t outputs_state;       /* Estado logico das saidas */
static uint8_t blink_state;         /* Estado pisca-pisca (0/1 a cada 1Hz) */

/* FIX: cache de aspecto e dirty flag - evita SPI desnecessario */
static uint8_t aspecto_atual[7];    /* aspecto em vigor por canal (0xFF=invalido) */
static uint8_t spi_dirty = 0;       /* bitmask: bit N=1 significa canal N mudou */

// Service Mode
static uint8_t sm_active;
static uint16_t sm_timeout;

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
 * FEEDBACK - Leitura de sensores PD0, PD3-6 (PD1 e LED)
 * 
 * Retorna estado do sensor (0=LOW/fechado, 1=HIGH/aberto)
 * PD0, PD3-6 configurados com pull-up (HIGH=aberto/nao ativado)
 * PD2 = DCC, não usado como feedback
 ******************************************************************************/
static uint8_t read_feedback(uint8_t pd_pin) {
    if (pd_pin == 0 || (pd_pin >= 3 && pd_pin <= 6)) {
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
    // 6 canais: indice 0=PD0, 1=PD1 (nao usado), 2=PD3, 3=PD4, 4=PD5, 5=PD6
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
static uint8_t read_cv(uint16_t cv_num) {
    if (cv_num == CV513) {
        return decoder_addr;
    }
    return 0;
}

static void write_cv(uint16_t cv_num, uint8_t val) {
    if (cv_num == CV513) {
        if (val == 0 || val == 0xFF) return;
        decoder_addr = val;
        ee_write(EE_CV513, val);
    }
}

/*******************************************************************************
 * CONFIGURACAO DEFAULT
 ******************************************************************************/
static void config_default(void) {
    ee_write(EE_MAGIC, 0xA5);
    ee_write(EE_CV513, 1);
}


/*******************************************************************************
 * CARREGAR CONFIGURACAO
 ******************************************************************************/
static void config_load(void) {
    if (ee_read(EE_MAGIC) != 0xA5) {
        config_default();
    }

    decoder_addr = ee_read(EE_CV513);
    if (decoder_addr == 0 || decoder_addr == 0xFF) decoder_addr = 1;

    // Parametros fixos para teste (sem CVs avancados)
    companhia = COMP_FEPASA;
    modo_led = 0;      // 0=APA102
    brilho = 255;
    clock_timing = 0;
    fade_speed = 0;

    tipo_layout = 0;   // 0 = linha dupla com crossover
    grupo_a = 0;
    grupo_b = 0;
    grupo_c = 0;

    feedback_enable = 0;
    for (uint8_t i = 0; i < 6; i++) {
        pd_to_pb[i] = 0;
    }

    // Estrutura XYZ fixa (3 LEDs no topo em todos os canais)
    for (uint8_t i = 0; i < 7; i++) {
        canal_xyz[i] = 300;
    }
}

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
    _delay_ms(6);
    OUTPUT_PORT = outputs_state;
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
                if (cv == CV513) {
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

    uint8_t is_service = (dcc_preamble_count >= PRE_MIN_SM);
    dcc_preamble_count = 0;

    // Service Mode? (preamble longo)
    if (is_service) {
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
            } else {
                if (dcc_pr >= PRE_MIN) {
                    dcc_preamble_count = dcc_pr;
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
    OUTPUT_DDR = 0xFF;  // PB0-PB7 como saida (Data + Clock)
    OUTPUT_PORT = 0;
    DDRD &= ~(1 << DCC_PIN);   // PD2 = entrada DCC
    // LED em PD1 (saida)
    DDRD |= (1 << PD1);
    PORTD &= ~(1 << PD1);
    // PD0 e PD3-6 como entradas com pull-up (feedbacks)
    DDRD &= ~((1<<PD0) | (1<<PD3) | (1<<PD4) | (1<<PD5) | (1<<PD6));
    PORTD |= (1<<PD0) | (1<<PD3) | (1<<PD4) | (1<<PD5) | (1<<PD6);
    
    // Timer0: 20ms tick (CTC, 8MHz/1024 → OCR0A ≈ 20ms)
    TCCR0A = (1 << WGM01);                 // CTC mode
    TCCR0B = (1 << CS02) | (1 << CS00);    // Prescaler 1024
    OCR0A  = 155;                          // (155 + 1) * 128µs ≈ 20ms
    TIMSK |= (1 << OCIE0A);   /* ATtiny4313: TIMSK */
    
    // Timer1: Medição DCC
    TCCR1A = 0;
    TCCR1B = (1 << CS11);
    
    // INT0: DCC Input (ATtiny4313: ISC em MCUCR, enable em GIMSK)
    MCUCR |= (1 << ISC01);    /* falling edge → dispara INT0 */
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
        }
    }
}


















































