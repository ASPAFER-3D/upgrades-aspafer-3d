/*******************************************************************************
 * CityFX V2 – ETAPA 1: ATtiny + APA102 (7 canais independentes)
 * ATtiny4313 @ 8MHz interno (LOW=0xE4, HIGH=0xDF)
 *
 * PLANO DEFINITIVO – ETAPA 1.2: 7 fitas acendem cada uma na sua cor
 *
 * HARDWARE:
 *   PB0–PB6 = 7 SDI INDEPENDENTES (um por fita). NUNCA "paralelo" (mesmo dado).
 *   PB7     = CLK. NÃO ligar as fitas direto no PB7: sobrecarga/trava. O CLK
 *             tem que ser DIVIDIDO/BUFFERIZADO depois de sair do PB7 (ex.: 74HCT125
 *             ou 74HCT244 na ADPTA V4) e só então distribuir às fitas.
 *   PD1     = LED diagnóstico (pisca)
 *
 * Estratégia: LOCKSTEP – a cada pulso de CLK enviamos 1 bit em cada um dos
 * 7 SDI (PB0..PB6). Na bancada sem buffer de CLK pode travar; ADPTA V4 resolve.
 *
 * Sem DCC. Alimentação 5V.
 ******************************************************************************/

#define F_CPU 8000000UL
#include <avr/io.h>
#include <util/delay.h>

#define CLK_PIN    PB7
#define LED_PIN    PD1

#define NUM_CANAIS  7
#define NUM_LEDS    2   /* LEDs por fita (aumente se tiver mais) */

/* Bytes por canal: start(4) + LEDs*4 + end((N/2)+1) */
#define BYTES_PER_CHAN  (4 + (NUM_LEDS * 4) + ((NUM_LEDS/2) + 1))
#define BITS_TOTAL     (BYTES_PER_CHAN * 8)

#ifndef sbi
#define sbi(port, bit)   ((port) |=  _BV(bit))
#endif
#ifndef cbi
#define cbi(port, bit)   ((port) &= ~_BV(bit))
#endif

#define LED_ON()    sbi(PORTD, LED_PIN)
#define LED_OFF()   cbi(PORTD, LED_PIN)

/* Timing conservador (5 µs) – evita travamento com vários canais */
static void apa_clk_pulse(void) {
    sbi(PORTB, CLK_PIN);
    _delay_us(5);
    cbi(PORTB, CLK_PIN);
    _delay_us(5);
}

/* Buffer por canal: 7 canais × BYTES_PER_CHAN (MSB first por byte) */
static uint8_t buf[NUM_CANAIS][BYTES_PER_CHAN];

/* Preenche o buffer de um canal: start + N LEDs (header,B,G,R) + end. */
static void fill_canal(uint8_t canal, uint8_t bright, uint8_t r, uint8_t g, uint8_t b) {
    uint8_t *p = buf[canal];
    uint8_t idx = 0;
    for (uint8_t i = 0; i < 4; i++)
        p[idx++] = 0x00;
    for (uint8_t i = 0; i < NUM_LEDS; i++) {
        p[idx++] = 0xE0 | (bright & 0x1F);
        p[idx++] = b;
        p[idx++] = g;
        p[idx++] = r;
    }
    uint8_t end_bytes = (NUM_LEDS / 2) + 1;
    for (uint8_t i = 0; i < end_bytes; i++)
        p[idx++] = 0xFF;
}

/* Cores fixas por canal: 0=R, 1=G, 2=B, 3=C, 4=M, 5=Y, 6=Branco */
static const uint8_t cores[7][3] = {
    {255,   0,   0}, /* 0 vermelho */
    {  0, 255,   0}, /* 1 verde */
    {  0,   0, 255}, /* 2 azul */
    {  0, 255, 255}, /* 3 ciano */
    {255,   0, 255}, /* 4 magenta */
    {255, 255,   0}, /* 5 amarelo */
    {255, 255, 255}  /* 6 branco */
};

/* Envia os 7 buffers em lockstep: 1 bit por canal por pulso de CLK. */
static void send_lockstep(void) {
    for (uint16_t bit_pos = 0; bit_pos < BITS_TOTAL; bit_pos++) {
        uint8_t byte_idx = (uint8_t)(bit_pos / 8);
        uint8_t bit_idx  = (uint8_t)(7 - (bit_pos % 8));
        uint8_t out = 0;
        for (uint8_t c = 0; c < NUM_CANAIS; c++) {
            if ((buf[c][byte_idx] >> bit_idx) & 1)
                out |= _BV(c);
        }
        PORTB = out;   /* PB0..PB6 = dados; CLK ainda baixo */
        apa_clk_pulse();
    }
}

/* Atualiza os 7 canais (cada fita na sua cor) e envia em lockstep. */
static void update_todas_fitas(uint8_t bright) {
    for (uint8_t c = 0; c < NUM_CANAIS; c++) {
        uint8_t r = cores[c][0], g = cores[c][1], b = cores[c][2];
        fill_canal(c, bright, r, g, b);
    }
    send_lockstep();
}

/* Apaga as 7 fitas (todas preto) e envia em lockstep. */
static void apaga_todas(void) {
    for (uint8_t c = 0; c < NUM_CANAIS; c++)
        fill_canal(c, 0, 0, 0, 0);
    send_lockstep();
}

int main(void) {
    DDRB  = 0xFF;
    PORTB = 0;

    DDRD  |= _BV(LED_PIN);
    PORTD &= ~_BV(LED_PIN);

    /* Boot: 2 piscadas */
    for (uint8_t i = 0; i < 2; i++) {
        LED_ON();
        _delay_ms(200);
        LED_OFF();
        _delay_ms(200);
    }

    uint8_t bright = 24;  /* brilho moderado (0–31) */

    for (;;) {
        /* ETAPA 1.2: 7 fitas cada uma na sua cor */
        LED_ON();
        update_todas_fitas(bright);
        LED_OFF();
        _delay_ms(800);

        /* ETAPA 1.3: ciclo apaga/acende */
        apaga_todas();
        _delay_ms(500);
        update_todas_fitas(bright);
        _delay_ms(500);
    }
}
