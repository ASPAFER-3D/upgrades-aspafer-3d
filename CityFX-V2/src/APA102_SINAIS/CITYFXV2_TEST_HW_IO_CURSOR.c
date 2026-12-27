
#define F_CPU 8000000UL
#include <avr/io.h>
#include <util/delay.h>
#define DATA_PIN   PB0    // SDI das fitas
#define CLK_PIN    PB7    // CLK comum das fitas
#define LED_PIN    PD1    // LED da placa (original CityFX V2)
// Macros simples
#define SBI(port, bit)   ((port) |=  (1 << (bit)))
#define CBI(port, bit)   ((port) &= ~(1 << (bit)))
// Pulso de clock APA102
static void apa_clk_pulse(void) {
    SBI(PORTB, CLK_PIN);
    _delay_us(2);
    CBI(PORTB, CLK_PIN);
    _delay_us(2);
}
// Envia 1 byte (MSB primeiro) na linha DATA_PIN
static void apa_send_byte(uint8_t b) {
    for (uint8_t i = 0; i < 8; i++) {
        if (b & 0x80) {
            SBI(PORTB, DATA_PIN);
        } else {
            CBI(PORTB, DATA_PIN);
        }
        b <<= 1;
        apa_clk_pulse();
    }
}
// Start frame (4 bytes 0x00)
static void apa_start_frame(void) {
    for (uint8_t i = 0; i < 4; i++) {
        apa_send_byte(0x00);
    }
}
// End frame: num_leds/2 + 1 bytes 0xFF
static void apa_end_frame(uint8_t num_leds) {
    uint8_t end_bytes = (num_leds / 2) + 1;
    for (uint8_t i = 0; i < end_bytes; i++) {
        apa_send_byte(0xFF);
    }
}
// 1 LED: header + B, G, R
static void apa_send_led(uint8_t bright, uint8_t r, uint8_t g, uint8_t b) {
    uint8_t header = 0xE0 | (bright & 0x1F);  // 111BBBBB
    apa_send_byte(header);
    apa_send_byte(b);   // Blue
    apa_send_byte(g);   // Green
    apa_send_byte(r);   // Red
}
// Envia um padrão fixo para N LEDs em série
static void apa_send_pattern(uint8_t num_leds, uint8_t mode) {
    uint8_t bright = 8;   // brilho baixo/moderado
    apa_start_frame();
    for (uint8_t i = 0; i < num_leds; i++) {
        if (mode == 0) {
            // Todos VERMELHOS
            apa_send_led(bright, 255, 0, 0);
        } else if (mode == 1) {
            // Todos VERDES
            apa_send_led(bright, 0, 255, 0);
        } else {
            // Todos AZUIS
            apa_send_led(bright, 0, 0, 255);
        }
    }
    apa_end_frame(num_leds);
}
int main(void) {
    // PB0 e PB7 como saída (DATA e CLK)
    DDRB |= (1 << DATA_PIN) | (1 << CLK_PIN);
    PORTB &= ~((1 << DATA_PIN) | (1 << CLK_PIN));
    // LED em PD1 como saída
    DDRD |= (1 << LED_PIN);
    PORTD &= ~(1 << LED_PIN);
    // Número aproximado de LEDs em série (todas as tiras juntas)
    // Se não sabe, use um valor maior (por exemplo 10–15) – o padrão vai “entrar” na cadeia.
    const uint8_t NUM_LEDS = 10;
    uint8_t mode = 0;
    while (1) {
        // Pisca o LED da placa: prova de vida do ATtiny
        PORTD |= (1 << LED_PIN);
        _delay_ms(200);
        PORTD &= ~(1 << LED_PIN);
        _delay_ms(200);
        // Envia padrão para as fitas
        apa_send_pattern(NUM_LEDS, mode);
        // Muda cor a cada segundo
        mode++;
        if (mode > 2) mode = 0;
    }
}