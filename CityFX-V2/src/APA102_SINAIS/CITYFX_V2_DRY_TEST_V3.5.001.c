/*
 * CityFX_V2_DRY_TEST_V3.5.001.c
 * MCU: ATtiny4313 @ 8MHz internal RC
 * Objetivo: DCC Operate + Service Mode basico + ROA + APA102/SK9822
 * Regra: nunca sobrescrever versoes antigas.
 */

#define F_CPU 8000000UL
#include <avr/io.h>
#include <avr/interrupt.h>
#include <avr/eeprom.h>
#include <avr/wdt.h>
#include <avr/pgmspace.h>
#include <util/delay.h>
#include <string.h>

#ifndef sbi
#define sbi(port, bit)   ((port) |=  _BV(bit))
#endif
#ifndef cbi
#define cbi(port, bit)   ((port) &= ~_BV(bit))
#endif

/* Hardware */
#define OUTPUT_PORT     PORTB
#define OUTPUT_DDR      DDRB
#define DCC_PIN         PD2
#define LED_PIN         PD1

#define LED_ON()        (PORTD |= (1 << LED_PIN))
#define LED_OFF()       (PORTD &= ~(1 << LED_PIN))

/* DCC timing */
#define BIT_THRESHOLD   150     /* <150us = 1, >=150us = 0 */
#define T_NOISE         50
#define T_GAP           500
#define PRE_MIN         10
#define PRE_MIN_SM      20

#define ST_PRE      0
#define ST_DATA     1
#define ST_END      2

/* EEPROM layout (ATtiny4313) */
#define EE_MAGIC        0x08
#define EE_CV_BASE      0x10

/* CVs basicos */
#define CV513           513     /* Endereco DCC (1-255) */
#define CV545           545     /* Companhia (0=FEPASA, 0xFF=saidas simples) */
#define CV546           546     /* Modo LED (0=APA102, 1=SK9822) */
#define CV547           547     /* Brilho (0-255) */
#define CV550           550     /* Tipo layout (0-5) */

#define EE_CV513        (EE_CV_BASE + 0)
#define EE_CV545        (EE_CV_BASE + 1)
#define EE_CV546        (EE_CV_BASE + 2)
#define EE_CV547        (EE_CV_BASE + 3)
#define EE_CV550        (EE_CV_BASE + 6)

/* Companhia */
#define COMP_FEPASA         0
#define COMP_SAIDAS_SIMPLES 0xFF

/* Aspectos FEPASA */
#define A0_PARADA          0
#define A1_RESTRITO        1
#define A2_LIMITADO        2
#define A3_LIM_LIM         3
#define A4_LIVRE           4
#define A5_LIM_LIVRE       5
#define A6_LIVRE_LIM       6
#define A7_RESERVADO       7
#define A8_MANOBRA         8
#define A9_MANUTENCAO      9
#define A10_ANAO_AVISO     10
#define A11_ANAO_REDUCAO   11
#define A12_PATIO_ABERTO   12
#define A13_PATIO_FECHADO  13

typedef struct {
    uint8_t r, g, b;
    uint8_t blink;
} cor_led_t;

static const cor_led_t aspectos_fepasa[14] PROGMEM = {
    {255,   0,   0, 0},
    {255, 128,   0, 0},
    {255, 180,   0, 0},
    {255, 180,   0, 0},
    {  0, 255,   0, 0},
    {128, 255,   0, 0},
    {  0, 255, 128, 0},
    {  0,   0,   0, 0},
    {255, 180,   0, 1},
    {148,   0, 211, 1},
    {255, 180,   0, 0},
    {255, 180,   0, 1},
    {255,   0,   0, 0},
    {255,   0,   0, 1}
};

/* DCC globals */
static volatile uint16_t dcc_tm;
static volatile uint8_t dcc_pr, dcc_bi, dcc_by, dcc_ln, dcc_st;
static volatile uint8_t pkt[6];
static volatile uint8_t pkt_ok;
static volatile uint8_t dcc_preamble_count;

/* Config */
static uint8_t decoder_addr;   /* CV513 (1-255) */
static uint8_t companhia;      /* CV545 */
static uint8_t modo_led;       /* CV546 */
static uint8_t brilho;         /* CV547 */
static uint8_t tipo_layout;    /* CV550 */

/* Estado */
static uint8_t outputs_state;
static uint8_t blink_state;
static uint8_t aspecto_atual[7];
static uint8_t spi_dirty;
static uint16_t canal_xyz[7];

/* Timer */
static volatile uint8_t tick_20ms;
static volatile uint8_t tick_1hz;

/* EEPROM helpers */
static uint8_t ee_read(uint8_t addr) {
    return eeprom_read_byte((uint8_t*)(uintptr_t)addr);
}
static void ee_write(uint8_t addr, uint8_t val) {
    if (ee_read(addr) == val) return;
    eeprom_update_byte((uint8_t*)(uintptr_t)addr, val);
}

/* APA102/SK9822 bit-bang */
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
    uint8_t end_bytes = (num_leds / 2) + 1;
    for (uint8_t i = 0; i < end_bytes; i++) spi_tx(porta, 0xFF, tipo);
}

static void led_px(uint8_t porta, uint8_t brightness,
                   uint8_t r, uint8_t g, uint8_t b, uint8_t tipo) {
    uint8_t header = 0xE0 | (brightness & 0x1F);
    spi_tx(porta, header, tipo);
    spi_tx(porta, b, tipo);
    spi_tx(porta, g, tipo);
    spi_tx(porta, r, tipo);
}

static void ex_aspec_simp(uint8_t porta, uint8_t aspecto, uint8_t total_leds) {
    if (total_leds == 0) return;

    cor_led_t cor;
    memcpy_P(&cor, &aspectos_fepasa[aspecto], sizeof(cor_led_t));

    uint8_t exibir = 1;
    if (cor.blink && !blink_state) exibir = 0;

    uint8_t tipo = modo_led;
    uint8_t bright = (brilho >> 3);

    led_sf(porta, tipo);
    for (uint8_t i = 0; i < total_leds; i++) {
        if (exibir) {
            led_px(porta, bright, cor.r, cor.g, cor.b, tipo);
        } else {
            led_px(porta, 0, 0, 0, 0, tipo);
        }
    }
    led_ef(porta, total_leds, tipo);
}

static void ex_aspec_a12(uint8_t porta, uint16_t xyz) {
    uint16_t x = (xyz / 100) % 10;
    uint16_t y = (xyz / 10) % 10;
    uint16_t z = xyz % 10;

    uint8_t total = x + y + z;
    if (total == 0) return;

    uint8_t tipo = modo_led;
    uint8_t bright = (brilho >> 3);

    led_sf(porta, tipo);
    for (uint8_t i = 0; i < x; i++) led_px(porta, bright, 255, 0, 0, tipo);
    for (uint8_t i = 0; i < y; i++) led_px(porta, 0, 0, 0, 0, tipo);
    for (uint8_t i = 0; i < z; i++) led_px(porta, bright, 255, 180, 0, tipo);
    led_ef(porta, total, tipo);
}

/* ROA lookup (base V3.5.1) */
static uint8_t lookup_roa(uint8_t tipo, uint16_t xyz, uint8_t activate) {
    if (tipo == 0) {
        if (xyz >= 300) return activate ? A5_LIM_LIVRE : A4_LIVRE;
        if (xyz >= 200) return A6_LIVRE_LIM;
        if (xyz >= 100) return activate ? A8_MANOBRA : A10_ANAO_AVISO;
    } else if (tipo == 1) {
        if (xyz >= 300) return activate ? A4_LIVRE : A2_LIMITADO;
        if (xyz >= 100) return activate ? A8_MANOBRA : A0_PARADA;
    } else if (tipo == 2) {
        if (xyz >= 300) return activate ? A4_LIVRE : A5_LIM_LIVRE;
        if (xyz >= 200) return A6_LIVRE_LIM;
    } else if (tipo == 3) {
        if (xyz == 201) return activate ? A12_PATIO_ABERTO : A13_PATIO_FECHADO;
        if (xyz >= 300) return activate ? A1_RESTRITO : A0_PARADA;
        if (xyz >= 100) return activate ? A8_MANOBRA : A0_PARADA;
    } else if (tipo == 4) {
        if (xyz >= 300) return activate ? A2_LIMITADO : A0_PARADA;
        if (xyz >= 100) return activate ? A8_MANOBRA : A0_PARADA;
    }
    return A0_PARADA;
}

/* CV read/write (basico) */
static uint8_t read_cv(uint16_t cv_num) {
    if (cv_num == CV513) return decoder_addr;
    if (cv_num == CV545) return companhia;
    if (cv_num == CV546) return modo_led;
    if (cv_num == CV547) return brilho;
    if (cv_num == CV550) return tipo_layout;
    return 0;
}

static void write_cv(uint16_t cv_num, uint8_t val) {
    if (cv_num == CV513) {
        if (val == 0 || val == 0xFF) return;
        decoder_addr = val;
        ee_write(EE_CV513, val);
    } else if (cv_num == CV545) {
        companhia = val;
        ee_write(EE_CV545, val);
    } else if (cv_num == CV546) {
        if (val <= 1) { modo_led = val; ee_write(EE_CV546, val); }
    } else if (cv_num == CV547) {
        brilho = val;
        ee_write(EE_CV547, val);
    } else if (cv_num == CV550) {
        tipo_layout = val;
        ee_write(EE_CV550, val);
    }
}

static void config_default(void) {
    ee_write(EE_MAGIC, 0xA5);
    ee_write(EE_CV513, 1);
    ee_write(EE_CV545, COMP_FEPASA);
    ee_write(EE_CV546, 0);
    ee_write(EE_CV547, 200);
    ee_write(EE_CV550, 0);
}

static void config_load(void) {
    if (ee_read(EE_MAGIC) != 0xA5) config_default();

    decoder_addr = ee_read(EE_CV513);
    if (decoder_addr == 0 || decoder_addr > 255) decoder_addr = 1;

    companhia = ee_read(EE_CV545);
    if (companhia > 4 && companhia != 0xFF) companhia = COMP_FEPASA;

    modo_led = ee_read(EE_CV546);
    if (modo_led > 1) modo_led = 0;

    brilho = ee_read(EE_CV547);
    tipo_layout = ee_read(EE_CV550);

    for (uint8_t i = 0; i < 7; i++) {
        canal_xyz[i] = 300;  /* 3 LEDs topo por canal */
    }
}

/* Service Mode (basico: read/write byte) */
#define SM_TIMEOUT_MS    5000

static void sm_ack(void) {
    OUTPUT_PORT = 0xFF;
    _delay_ms(6);
    OUTPUT_PORT = outputs_state;
}

static void sm_proc(void) {
    if (dcc_ln < 4) return;

    uint8_t inst = pkt[0];
    if ((inst & 0xF0) != 0x70) return;

    uint8_t op = (inst >> 2) & 0x03;
    uint16_t cv = ((uint16_t)(inst & 0x03) << 8) | (uint16_t)pkt[1];
    cv++;
    uint8_t data = pkt[2];

    if (op == 0x02) {
        if (read_cv(cv) == data) sm_ack();
    } else if (op == 0x03) {
        write_cv(cv, data);
        sm_ack();
    }
}

/* DCC packet processing */
static void dcc_process_packet(void) {
    if (dcc_ln < 3) return;

    uint8_t xor_check = 0;
    for (uint8_t i = 0; i < dcc_ln - 1; i++) xor_check ^= pkt[i];
    if (xor_check != pkt[dcc_ln - 1]) return;

    if (dcc_preamble_count >= PRE_MIN_SM) {
        sm_proc();
        return;
    }

    if ((pkt[0] & 0xC0) == 0x80) {
        uint8_t addr_lo = pkt[0] & 0x3F;
        uint8_t addr_hi = (~pkt[1] >> 4) & 0x07;
        uint8_t addr = ((addr_hi << 6) | addr_lo) + 1;

        if (addr != decoder_addr) return;

        uint8_t activate = (pkt[1] >> 3) & 0x01;
        uint8_t output_pair = (pkt[1] >> 1) & 0x03;
        uint8_t output_sel = pkt[1] & 0x01;
        uint8_t output_num = (output_pair << 1) | output_sel;

        if (companhia == COMP_SAIDAS_SIMPLES) {
            if (activate) outputs_state |= (1 << output_num);
            else outputs_state &= ~(1 << output_num);
            OUTPUT_PORT = outputs_state;
        } else {
            for (uint8_t canal = 0; canal < 7; canal++) {
                uint16_t xyz = canal_xyz[canal];
                uint8_t total = ((xyz/100)%10) + ((xyz/10)%10) + (xyz%10);
                if (total == 0) continue;

                uint8_t aspecto = lookup_roa(tipo_layout, xyz, activate);
                if (aspecto != aspecto_atual[canal]) {
                    aspecto_atual[canal] = aspecto;
                    spi_dirty |= (1 << canal);
                }
            }
        }
    }
}

/* ISR INT0 - DCC */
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

/* ISR TIMER0 - 20ms tick */
ISR(TIMER0_COMPA_vect) {
    tick_20ms = 1;

    static uint8_t cnt_1hz = 0;
    if (++cnt_1hz >= 50) {
        cnt_1hz = 0;
        tick_1hz = 1;
        blink_state = !blink_state;
    }
}

int main(void) {
    cli();

    OUTPUT_DDR = 0xFF;
    OUTPUT_PORT = 0;

    DDRD &= ~(1 << DCC_PIN);
    DDRD |= (1 << PD1);
    PORTD &= ~(1 << PD1);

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
    outputs_state = 0;
    tick_20ms = 0;
    tick_1hz = 0;
    blink_state = 0;
    spi_dirty = 0;
    for (uint8_t i = 0; i < 7; i++) aspecto_atual[i] = 0xFF;

    sei();

    for (;;) {
        wdt_reset();

        if (pkt_ok) {
            dcc_process_packet();
            pkt_ok = 0;
        }

        if (spi_dirty) {
            for (uint8_t canal = 0; canal < 7; canal++) {
                if (!(spi_dirty & (1 << canal))) continue;
                uint16_t xyz = canal_xyz[canal];
                uint8_t total = ((xyz/100)%10) + ((xyz/10)%10) + (xyz%10);
                if (total == 0) continue;
                uint8_t asp = aspecto_atual[canal];
                if (asp == A12_PATIO_ABERTO) ex_aspec_a12(canal, xyz);
                else ex_aspec_simp(canal, asp, total);
            }
            spi_dirty = 0;
        }
    }
}
