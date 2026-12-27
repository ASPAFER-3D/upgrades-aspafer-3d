/*******************************************************************************
 * CITYFX_V2_4313_APA102_TEST
 * ATtiny4313 @ 8MHz Internal RC (LOW=0xE4, HIGH=0xDF)
 *
 * - DCC acessório baseado no CITYFX_B (testado no 2313)
 * - PB0–PB6 = 7 SDI INDEPENDENTES (um por fita). NUNCA "em paralelo" (mesmo dado).
 * - PB7     = CLK. NÃO pode alimentar as fitas direto: overload/trava. Tem que ser
 *             bufferizado após sair do PB7 (ex.: 74HCT125 na ADPTA V4).
 * - F1 (comando ON)  -> todos canais = VERDE (2 LEDs por saída)
 * - F2 (comando OFF) -> todos canais = VERMELHO
 *
 * OBJETIVO: testar DCC + APA102 na bancada, sem ROA/CVs complexos.
 ******************************************************************************/

/*** CONFIGURAÇÃO BÁSICA *******************************************************/

/* ENDEREÇO DCC ÚNICO (1-2044)
 * Endereço completo = (HIGH << 8) | LOW
 * Mesmo esquema do CITYFX_B: um único endereço de acessório.
 */
#define DEFAULT_ADDR_LOW      1    /* 1-255 */
#define DEFAULT_ADDR_HIGH     0    /* 0-7   */

/******************************************************************************/
/*                    NÃO MODIFICAR ABAIXO DESTA LINHA                        */
/******************************************************************************/

#define F_CPU 8000000UL
#include <avr/io.h>
#include <avr/interrupt.h>
#include <avr/eeprom.h>
#include <avr/wdt.h>
#include <util/delay.h>

/*******************************************************************************
 * HARDWARE
 ******************************************************************************/
#define OUT_PORT    PORTB
#define OUT_DDR     DDRB
#define LED_PORT    PORTD
#define LED_DDR     DDRD
#define LED_PIN     PD1
#define DCC_PIN     PD2

#define LED_ON()    (LED_PORT |= (1<<LED_PIN))
#define LED_OFF()   (LED_PORT &= ~(1<<LED_PIN))

/*******************************************************************************
 * DCC TIMING (igual CITYFX_B)
 ******************************************************************************/
#define BIT_THRESHOLD   150
#define T_NOISE         50
#define T_GAP           500
#define PRE_MIN         10

#define ST_PRE      0
#define ST_DATA     1
#define ST_END      2

/*******************************************************************************
 * EEPROM LAYOUT (reutiliza esquema simples)
 ******************************************************************************/
#define EE_SIG      2          /* Assinatura 'CT' */
#define EE_CV       4          /* Base dos CVs    */

#define CV_ADDR_L   0          /* CV1: Endereço low  */
#define CV_ADDR_H   1          /* CV9: Endereço high */
#define CV_STATE    46         /* CV46: Estado (0=vermelho,1=verde) */

/*******************************************************************************
 * DCC / CONFIG / ESTADO
 ******************************************************************************/
static volatile uint16_t dcc_tm;
static volatile uint8_t dcc_pr, dcc_bi, dcc_by, dcc_ln, dcc_st;
static volatile uint8_t pkt[4];
static volatile uint8_t pkt_ok;

static uint16_t my_addr;          /* endereço do acessório */
static uint8_t color_state;       /* 0 = vermelho, 1 = verde */
static volatile uint8_t color_dirty;

static volatile uint8_t tick;
static volatile uint8_t led_t;

/*******************************************************************************
 * EEPROM helpers
 ******************************************************************************/
static uint8_t eer(uint8_t o) {
    return eeprom_read_byte((uint8_t*)(uintptr_t)(EE_CV + o));
}

static void eew(uint8_t o, uint8_t v) {
    eeprom_update_byte((uint8_t*)(uintptr_t)(EE_CV + o), v);
}

/*******************************************************************************
 * CONFIGURAÇÃO DEFAULT
 ******************************************************************************/
static void cfg_def(void) {
    eeprom_update_byte((uint8_t*)(uintptr_t)EE_SIG, 'C');
    eeprom_update_byte((uint8_t*)(uintptr_t)(EE_SIG + 1), 'T');  /* TEST */

    eew(CV_ADDR_L, DEFAULT_ADDR_LOW);
    eew(CV_ADDR_H, DEFAULT_ADDR_HIGH);
    eew(CV_STATE, 0);  /* vermelho */
}

/*******************************************************************************
 * CARREGA CONFIGURAÇÃO
 ******************************************************************************/
static void cfg_ld(void) {
    if (eeprom_read_byte((uint8_t*)(uintptr_t)EE_SIG) != 'C' ||
        eeprom_read_byte((uint8_t*)(uintptr_t)(EE_SIG + 1)) != 'T') {
        cfg_def();
    }

    my_addr = ((eer(CV_ADDR_H) & 0x07) << 8) | eer(CV_ADDR_L);
    if (my_addr < 1 || my_addr > 2044) my_addr = 1;

    uint8_t v = eer(CV_STATE);
    if (v > 1) v = 0;
    color_state = v;
    color_dirty = 1;
}

/*******************************************************************************
 * SALVA ESTADO (cor atual)
 ******************************************************************************/
static void save_state(void) {
    static uint8_t last = 0xFF;
    if (color_state != last) {
        eew(CV_STATE, color_state);
        last = color_state;
    }
}

/*******************************************************************************
 * MACROS sbi/cbi para APA102
 ******************************************************************************/
#ifndef sbi
#define sbi(port,bit)   ((port) |=  _BV(bit))
#endif

#ifndef cbi
#define cbi(port,bit)   ((port) &= ~_BV(bit))
#endif

/*******************************************************************************
 * APA102 – CÓDIGO ANTIGO: envia o MESMO byte em PB0–PB6 (SDI_MASK).
 * Na bancada só funcionou até PB2; ao adicionar PB3 TRAVOU (CLK sobrecarregado).
 * Hardware correto: 7 SDI independentes (PB0–PB6, um por fita) + CLK (PB7) só
 * após BUFFER (74HCT125/74HCT244 na ADPTA V4). Ver CityFXV2_ETAPA1_7_CANAIS_APA102.c
 ******************************************************************************/
#define CLK_PIN    PB7
#define SDI_MASK  ((1<<PB0)|(1<<PB1)|(1<<PB2)|(1<<PB3)|(1<<PB4)|(1<<PB5)|(1<<PB6))
#define NUM_LEDS   10   /* nº de LEDs em série por coluna (ajuste livre) */

/* Clock pulse comum */
static void apa_clk_pulse(void) {
    sbi(PORTB, CLK_PIN);
    _delay_us(2);
    cbi(PORTB, CLK_PIN);
    _delay_us(2);
}

/* Envia 1 byte em TODAS as linhas SDI (PB0–PB6) ao mesmo tempo */
static void apa_send_byte(uint8_t b) {
    for (uint8_t i = 0; i < 8; i++) {
        if (b & 0x80) {
            PORTB |= SDI_MASK;
        } else {
            PORTB &= ~SDI_MASK;
        }
        b <<= 1;
        apa_clk_pulse();
    }
}

/* Start / End frame (todas as colunas em paralelo) */
static void apa_start(void) {
    for (uint8_t i = 0; i < 4; i++) {
        apa_send_byte(0x00);
    }
}

static void apa_end(void) {
    uint8_t end_bytes = (NUM_LEDS / 2) + 1;
    for (uint8_t i = 0; i < end_bytes; i++) {
        apa_send_byte(0xFF);
    }
}

/* Um LED em TODAS as colunas: header + B, G, R */
static void apa_send_led(uint8_t bright, uint8_t r, uint8_t g, uint8_t b) {
    uint8_t hdr = 0xE0 | (bright & 0x1F);
    apa_send_byte(hdr);
    apa_send_byte(b);
    apa_send_byte(g);
    apa_send_byte(r);
}

/* Atualiza TODAS as colunas (PB0–PB6) com a cor atual */
static void update_all_channels(void) {
    uint8_t bright = 31;                 /* brilho máximo para teste */
    uint8_t r = color_state ? 0   : 255; /* verde -> r=0, vermelho -> r=255 */
    uint8_t g = color_state ? 255 : 0;

    apa_start();
    for (uint8_t i = 0; i < NUM_LEDS; i++) {
        apa_send_led(bright, r, g, 0);
    }
    apa_end();
}

/*******************************************************************************
 * PROCESSAMENTO DE PACOTE DCC (base CITYFX_B, simplificado)
 ******************************************************************************/
static void dcc_pkt(void) {
    if (dcc_ln < 3) return;

    uint8_t a = pkt[0], d = pkt[1];

    uint8_t x = 0;
    for (uint8_t i = 0; i < dcc_ln; i++) x ^= pkt[i];
    if (x) return;

    if ((a & 0xC0) != 0x80) return;
    if ((d & 0x80) != 0x80) return;

    uint16_t d_addr = ((~d >> 4) & 0x07) << 6 | (a & 0x3F);
    uint8_t pair    = (d >> 1) & 0x03;
    uint16_t acc_addr = ((d_addr - 1) * 4) + pair + 1;
    uint8_t cmd     = d & 0x01;   /* 1=ON (F1), 0=OFF (F2) */

    if (acc_addr != my_addr) return;

    LED_ON();
    led_t = 8;  /* ~8 ticks de LED aceso */

    if (cmd) {
        /* F1 → VERDE */
        color_state = 1;
    } else {
        /* F2 → VERMELHO */
        color_state = 0;
    }
    color_dirty = 1;
    save_state();
}

/*******************************************************************************
 * ISR INT0 - RECEPÇÃO DCC (igual CITYFX_B)
 ******************************************************************************/
ISR(INT0_vect) {
    uint16_t n = TCNT1, w;

    w = (n >= dcc_tm) ? (n - dcc_tm) : ((0xFFFF - dcc_tm) + n + 1);
    dcc_tm = n;

    if (w < T_NOISE) return;
    if (w > T_GAP) {
        dcc_st = ST_PRE;
        dcc_pr = 0;
        return;
    }

    uint8_t b = (w < BIT_THRESHOLD) ? 1 : 0;

    switch (dcc_st) {
    case ST_PRE:
        if (b == 1) {
            dcc_pr++;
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
        dcc_bi++;
        if (dcc_bi == 8) {
            if (dcc_ln < 4) pkt[dcc_ln++] = dcc_by;
            dcc_bi = 0;
            dcc_by = 0;
            dcc_st = ST_END;
        }
        break;

    case ST_END:
        if (b == 1) {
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
 * ISR TIMER0 - TICK (~20ms)
 ******************************************************************************/
ISR(TIMER0_OVF_vect) {
    static uint8_t dv = 0;
    if (++dv >= 78) {   /* ~20ms com prescaler /8 (como CITYFX_B) */
        dv = 0;
        tick = 1;
    }
}

/*******************************************************************************
 * INICIALIZAÇÃO DE HARDWARE (base CITYFX_B)
 ******************************************************************************/
static void hw_init(void) {
    OUT_DDR = 0xFF;     /* PB0–PB7 como saída */
    OUT_PORT = 0;

    LED_DDR |= (1 << LED_PIN);
    LED_OFF();

    DDRD &= ~(1 << DCC_PIN);

    /* Timer0 para tick ~20ms */
    TCCR0A = (1 << WGM01) | (1 << WGM00);
    TCCR0B = (1 << CS01);
    TIMSK |= (1 << TOIE0);

    /* Timer1 para medir DCC */
    TCCR1A = 0;
    TCCR1B = (1 << CS11);

    /* INT0: borda de descida no DCC */
    MCUCR |= (1 << ISC01);
    MCUCR &= ~(1 << ISC00);
    GIMSK |= (1 << INT0);
}

/*******************************************************************************
 * MAIN
 ******************************************************************************/
int main(void) {
    cli();

    hw_init();
    wdt_enable(WDTO_4S);
    cfg_ld();

    dcc_st   = ST_PRE;
    pkt_ok   = 0;
    tick     = 0;
    led_t    = 0;

    sei();

    /* Boot: 2 piscadas rápidas para identificar o firmware de teste */
    LED_ON(); _delay_ms(200); LED_OFF(); _delay_ms(100);
    LED_ON(); _delay_ms(200); LED_OFF();

    /* Desenha a cor inicial (vermelho ou verde, conforme CV_STATE) */
    update_all_channels();
    color_dirty = 0;

    for (;;) {
        wdt_reset();

        if (pkt_ok) {
            dcc_pkt();
            pkt_ok = 0;
        }

        if (tick) {
            tick = 0;

            if (led_t && --led_t == 0) {
                LED_OFF();
            }

            /* Sempre reenvia frames APA102 para manter LEDs estáveis */
            update_all_channels();
            color_dirty = 0;
        }
    }
}

