/*
 * CityFX_APA102_BC547_TEST_V1.0.0.c
 * MCU: ATtiny4313 @ 8MHz internal RC
 * OBJETIVO: Teste APA102/SK9822 com CLK invertido (BC547) + LED PD1
 * REGRA: nunca sobrescrever versoes antigas.
 */

#define F_CPU 8000000UL
#include <avr/io.h>
#include <util/delay.h>

#define LED_PIN     PD1
#define LED_ON()    (PORTD |= (1 << LED_PIN))
#define LED_OFF()   (PORTD &= ~(1 << LED_PIN))

#define CLK_PIN     PB7

/* CLK invertido pelo BC547:
 * PB7 LOW  -> BC547 corta  -> CLK fitas HIGH
 * PB7 HIGH -> BC547 conduz -> CLK fitas LOW
 */
#define CLK_HIGH()  (PORTB &= ~(1 << CLK_PIN))
#define CLK_LOW()   (PORTB |=  (1 << CLK_PIN))

static void clk_pulse(void) {
    CLK_HIGH();
    _delay_us(5);
    CLK_LOW();
    _delay_us(5);
}

static void tx_byte(uint8_t data_pin, uint8_t byte) {
    for (uint8_t i = 0; i < 8; i++) {
        if (byte & 0x80) {
            PORTB |= (1 << data_pin);
        } else {
            PORTB &= ~(1 << data_pin);
        }
        byte <<= 1;
        clk_pulse();
    }
}

static void start_frame(uint8_t data_pin) {
    for (uint8_t i = 0; i < 4; i++) {
        tx_byte(data_pin, 0x00);
    }
}

static void end_frame(uint8_t data_pin, uint8_t num_leds) {
    uint8_t end_bytes = (num_leds / 2) + 1;
    for (uint8_t i = 0; i < end_bytes; i++) {
        tx_byte(data_pin, 0xFF);
    }
}

static void led_frame(uint8_t data_pin, uint8_t r, uint8_t g, uint8_t b, uint8_t bright) {
    uint8_t header = 0xE0 | (bright & 0x1F);
    tx_byte(data_pin, header);
    tx_byte(data_pin, b);
    tx_byte(data_pin, g);
    tx_byte(data_pin, r);
}

static void strip_fill(uint8_t data_pin, uint8_t num_leds,
                       uint8_t r, uint8_t g, uint8_t b, uint8_t bright) {
    start_frame(data_pin);
    for (uint8_t i = 0; i < num_leds; i++) {
        led_frame(data_pin, r, g, b, bright);
    }
    end_frame(data_pin, num_leds);
}

int main(void) {
    /* PORTB: PB0-7 como saida (PB7 = CLK, PB0-6 = SDI) */
    DDRB = 0xFF;
    PORTB = 0x00;

    /* LED PD1 */
    DDRD |= (1 << LED_PIN);
    LED_OFF();

    /* Boot blink */
    for (uint8_t i = 0; i < 2; i++) {
        LED_ON();
        _delay_ms(150);
        LED_OFF();
        _delay_ms(150);
    }

    /* Cores por fita (PB0..PB6) */
    const uint8_t leds[7]  = {5, 3, 3, 3, 3, 3, 5};
    const uint8_t data[7]  = {PB0, PB1, PB2, PB3, PB4, PB5, PB6};
    const uint8_t r[7]     = {255, 0,   0,   255, 0,   255, 255};
    const uint8_t g[7]     = {0,   255, 0,   255, 255, 0,   255};
    const uint8_t b[7]     = {0,   0,   255, 0,   255, 255, 255};
    const uint8_t bright   = 16; /* 0-31 */

    while (1) {
        /* Apaga tudo */
        for (uint8_t i = 0; i < 7; i++) {
            strip_fill(data[i], leds[i], 0, 0, 0, 0);
        }
        _delay_ms(300);

        /* Acende cada fita individualmente */
        for (uint8_t i = 0; i < 7; i++) {
            strip_fill(data[i], leds[i], r[i], g[i], b[i], bright);
            _delay_ms(500);
            strip_fill(data[i], leds[i], 0, 0, 0, 0);
            _delay_ms(200);
        }

        /* Todas juntas */
        for (uint8_t i = 0; i < 7; i++) {
            strip_fill(data[i], leds[i], r[i], g[i], b[i], bright);
        }
        _delay_ms(1000);
    }
}
