/*******************************************************************************
 * CityFX V2 – DEMO APA102 SEM DCC. PB0-PB6 = mesmo dado (paralelo); travou a partir de PB3. CLK = problema; buffer na ADPTA V4.
 * ATtiny4313 @ 8MHz interno (LOW=0xE4, HIGH=0xDF)
 *
 * - PB0–PB6 = SDI (mesmo dado em todas as colunas)
 * - PB7     = CLK comum
 * - LED PD1 = pisca a cada ciclo
 *
 * Comportamento: cores “aleatórias” (LFSR) + sequências + vários brilhos.
 * Sem DCC – só para validar hardware APA102. Use 5V no jumper, não DCC.
 *
 * NÃO SOBRESCREVER. Nome fixo: CityFXV2_APA102_DEMO_SEM_DCC.c
 ******************************************************************************/

#define F_CPU 8000000UL
#include <avr/io.h>
#include <util/delay.h>

#define CLK_PIN    PB7
#define LED_PIN    PD1

/* ATENÇÃO: mesmo dado em todos (paralelo). Travou a partir de PB3. Use ETAPA1 para 7 SDI independentes + CLK bufferizado (ADPTA V4). */
#define SDI_MASK   ((1<<PB0)|(1<<PB1)|(1<<PB2)|(1<<PB3)|(1<<PB4)|(1<<PB5)|(1<<PB6))

#define SBI(port, bit)   ((port) |=  (1 << (bit)))
#define CBI(port, bit)   ((port) &= ~(1 << (bit)))

#define LED_ON()    (PORTD |= (1<<LED_PIN))
#define LED_OFF()   (PORTD &= ~(1<<LED_PIN))

#define NUM_LEDS    10

/* LFSR 8-bit para cores/brilhos “aleatórios” (sem rand()) */
static uint8_t lfsr = 0x53;
static uint8_t rnd8(void) {
    lfsr ^= (lfsr << 3);
    lfsr ^= (lfsr >> 5);
    lfsr ^= (lfsr << 4);
    return lfsr;
}

static void apa_clk_pulse(void) {
    SBI(PORTB, CLK_PIN);
    _delay_us(2);
    CBI(PORTB, CLK_PIN);
    _delay_us(2);
}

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

static void apa_start_frame(void) {
    for (uint8_t i = 0; i < 4; i++) apa_send_byte(0x00);
}

static void apa_end_frame(uint8_t num_leds) {
    uint8_t n = (num_leds / 2) + 1;
    for (uint8_t i = 0; i < n; i++) apa_send_byte(0xFF);
}

static void apa_send_led(uint8_t bright, uint8_t r, uint8_t g, uint8_t b) {
    uint8_t hdr = 0xE0 | (bright & 0x1F);
    apa_send_byte(hdr);
    apa_send_byte(b);
    apa_send_byte(g);
    apa_send_byte(r);
}

/* Envia uma cor sólida com brilho (0–31) */
static void apa_fill(uint8_t r, uint8_t g, uint8_t b, uint8_t bright) {
    apa_start_frame();
    for (uint8_t i = 0; i < NUM_LEDS; i++) {
        apa_send_led(bright & 0x1F, r, g, b);
    }
    apa_end_frame(NUM_LEDS);
}

/* Cores puras por índice 0..5 (R,G,B,C,M,Y) + branco 6 */
static void apa_fill_color(uint8_t idx, uint8_t bright) {
    uint8_t r = 0, g = 0, b = 0;
    switch (idx % 7) {
        case 0: r = 255; break;
        case 1: g = 255; break;
        case 2: b = 255; break;
        case 3: g = 255; b = 255; break;
        case 4: r = 255; b = 255; break;
        case 5: r = 255; g = 255; break;
        default: r = g = b = 255; break;
    }
    apa_fill(r, g, b, bright);
}

int main(void) {
    DDRB  = 0xFF;
    PORTB = 0;

    DDRD  |= (1 << LED_PIN);
    PORTD &= ~(1 << LED_PIN);

    /* Boot: 2 piscadas */
    for (uint8_t i = 0; i < 2; i++) {
        LED_ON();
        _delay_ms(200);
        LED_OFF();
        _delay_ms(200);
    }

    for (;;) {
        LED_ON();
        _delay_ms(100);
        LED_OFF();
        _delay_ms(100);

        /* Cor “aleatória” (0–6) e brilho (8–31) */
        uint8_t color = rnd8() % 7;
        uint8_t bright = 8 + (rnd8() % 24);
        apa_fill_color(color, bright);
        _delay_ms(250);

        /* Pequena sequência: 3 passos com cores/brilhos diferentes */
        for (uint8_t s = 0; s < 3; s++) {
            color = rnd8() % 7;
            bright = 8 + (rnd8() % 24);
            apa_fill_color(color, bright);
            _delay_ms(180);
        }
    }
}
