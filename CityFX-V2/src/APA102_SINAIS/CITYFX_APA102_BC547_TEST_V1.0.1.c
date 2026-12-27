/*
 * CityFX_APA102_BC547_TEST_V1.0.1.c
 * MCU: ATtiny4313 @ 8MHz internal RC
 * OBJETIVO: Teste APA102/SK9822 com CLK invertido (BC547) e SDI em PB0
 * REGRA: nunca sobrescrever versoes antigas.
 */

#define F_CPU 8000000UL
#include <avr/io.h>
#include <util/delay.h>

#define LED_PIN     PD1
#define LED_ON()    (PORTD |= (1 << LED_PIN))
#define LED_OFF()   (PORTD &= ~(1 << LED_PIN))

#define DATA_PIN    PB0
#define CLK_PIN     PB7

/* BC547 inverte o clock:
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

static void tx_byte(uint8_t byte) {
    for (uint8_t i = 0; i < 8; i++) {
        if (byte & 0x80) {
            PORTB |= (1 << DATA_PIN);
        } else {
            PORTB &= ~(1 << DATA_PIN);
        }
        byte <<= 1;
        clk_pulse();
    }
}

static void start_frame(void) {
    for (uint8_t i = 0; i < 4; i++) tx_byte(0x00);
}

static void end_frame(uint8_t num_leds) {
    uint8_t end_bytes = (num_leds / 2) + 1;
    for (uint8_t i = 0; i < end_bytes; i++) tx_byte(0xFF);
}

static void send_led(uint8_t bright, uint8_t r, uint8_t g, uint8_t b) {
    uint8_t header = 0xE0 | (bright & 0x1F);
    tx_byte(header);
    tx_byte(b);
    tx_byte(g);
    tx_byte(r);
}

static void fill_strip(uint8_t num_leds, uint8_t r, uint8_t g, uint8_t b, uint8_t bright) {
    start_frame();
    for (uint8_t i = 0; i < num_leds; i++) {
        send_led(bright, r, g, b);
    }
    end_frame(num_leds);
}

int main(void) {
    /* PB0 (DATA) e PB7 (CLK) como saida */
    DDRB |= (1 << DATA_PIN) | (1 << CLK_PIN);
    PORTB &= ~(1 << DATA_PIN);
    PORTB |=  (1 << CLK_PIN);   /* idle LOW nas fitas (CLK invertido) */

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

    const uint8_t NUM_LEDS = 10;
    uint8_t mode = 0;

    while (1) {
        if (mode == 0)      fill_strip(NUM_LEDS, 255, 0, 0, 8);
        else if (mode == 1) fill_strip(NUM_LEDS, 0, 255, 0, 8);
        else                fill_strip(NUM_LEDS, 0, 0, 255, 8);

        mode++;
        if (mode > 2) mode = 0;

        _delay_ms(600);
    }
}
