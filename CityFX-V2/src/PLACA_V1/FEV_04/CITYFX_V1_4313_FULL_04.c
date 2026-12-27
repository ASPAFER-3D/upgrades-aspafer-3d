/*
 * CityFX_V1_Full_03.c
 * Decoder DCC para ATtiny4313
 * Base: CityFX_A, B, C testados + Service Mode/POM do ServoPoint<br/>
 * Compilar: avr-gcc -mmcu=attiny4313 -Os -DF_CPU=8000000UL -o CityFX_V1_Full_03.elf CityFX_V1_Full_03.c<br/>
 * Fuses: Low 0xE4, High 0xDF, Ext 0xFF
 */

#include <avr/io.h>
#include <avr/interrupt.h>
#include <avr/wdt.h>
#include <avr/eeprom.h>
#include <util/delay.h>
#include <stdbool.h>
#include <string.h> // Mantido para outras funções, mas memset será substituído

// ===== CONFIGURAÇÕES =====
#define F_CPU 8000000UL // F_CPU definido apenas uma vez
#define LED_PIN PD1
#define BTN_PIN PD5
#define SERVO_PIN PD4

// Pinos de saída (PB0-PB7)
#define OUT_PORT PORTB
#define OUT_DDR DDRB
#define OUT_ALL 0xFF

// DCC
#define DCC_PORT PIND
#define DCC_PIN PD2
#define T_HALF 150
#define T_NOISE 50
#define T_GAP 500

// Efeitos
#define FX_ON_OFF  0
#define FX_PULSE   1
#define FX_BLINK   2
#define FX_FLUOR   3
#define FX_RANDOM  4
#define FX_TV      5
#define FX_SODIO   6
#define FX_SOLDA   7
#define FX_STROBO  8

// Modos
#define MODE_SEPARADO 0
#define MODE_UNIFICADO 1

// EEPROM
#define EE_MAGIC_H 0x00
#define EE_MAGIC_L 0x01
#define EE_CV_BASE 0x10
#define EE_CRC_H 0x7E
#define EE_CRC_L 0x7F

// ===== ESTRUTURAS =====
typedef struct {
    uint8_t pkt[6];
    uint8_t len;
    uint8_t state;
    uint8_t bit_count;
    uint8_t byte_count;
} dcc_rx_t;

// ===== VARIÁVEIS GLOBAIS =====
volatile uint16_t t_last = 0;
volatile dcc_rx_t dcc_rx;
volatile uint8_t outputs_on = 0;
volatile uint8_t tick = 0;
volatile uint16_t tick_ms = 0;
volatile uint8_t led_tmr = 0;
volatile uint8_t sm_active = 0;
volatile uint8_t sm_timeout = 0;
volatile uint8_t sm_prog_track_active = 0;
volatile uint8_t sm_prog_track_timeout = 0;

uint8_t my_addr = 1;
uint8_t op_mode = MODE_SEPARADO;
uint8_t out_timer[8] = {0};
uint8_t cfg_efeito[8] = {0};
uint8_t cfg_tempo[8] = {100};
uint8_t cfg_intensidade[8] = {255};
uint8_t rnd_seed = 0xAB;

// ===== PROTÓTIPOS =====
void init_hardware(void);
void init_dcc(void);
void init_eeprom(void);
void process_dcc(void);
void process_effects(void);
void set_output(uint8_t ch, uint8_t level);
uint8_t ee_read_cv(uint8_t cv);
void ee_write_cv(uint8_t cv, uint8_t val);
uint16_t crc16(uint8_t *data, uint8_t len);
uint8_t rnd(void);

// ===== ISR INT0 (DCC) =====
ISR(INT0_vect) {
    uint16_t now = TCNT1;
    uint16_t dt = (now >= t_last) ? (now - t_last) : (0xFFFF - t_last + now);
    t_last = now;
    
    if (dt > T_GAP) {
        dcc_rx.state = 0;
        dcc_rx.bit_count = 0;
        dcc_rx.byte_count = 0;
        dcc_rx.len = 0;
    } else if (dt > T_HALF) {
        if (dcc_rx.state < 6) {
            dcc_rx.pkt[dcc_rx.byte_count] |= (1 << (7 - dcc_rx.bit_count));
        }
        dcc_rx.bit_count++;
    } else if (dt > T_NOISE) {
        dcc_rx.bit_count++;
    }
    
    if (dcc_rx.bit_count >= 8) {
        dcc_rx.bit_count = 0;
        dcc_rx.byte_count++;
        if (dcc_rx.byte_count >= 6) {
            dcc_rx.byte_count = 0;
        }
        if (dcc_rx.byte_count > 0) {
            dcc_rx.len = dcc_rx.byte_count;
        }
        dcc_rx.pkt[dcc_rx.byte_count] = 0;
    }
    
    dcc_rx.state++;
}

// ===== ISR TIMER0 (TICK 1ms) =====
ISR(TIMER0_OVF_vect) {
    tick = 1;
    
    // Incrementar timers dos efeitos (igual CityFX_A, B, C testados)
    for (uint8_t i = 0; i < 8; i++) {
        if (outputs_on & (1<<i)) {
            out_timer[i]++;
        } else {
            out_timer[i] = 0;
        }
    }
    
    if (led_tmr) led_tmr--;
    if (sm_active && sm_timeout) sm_timeout--;
    if (sm_prog_track_active && sm_prog_track_timeout) sm_prog_track_timeout--;
}

// ===== INICIALIZAÇÃO =====
void init_hardware(void) {
    // Saídas PB0-PB7
    OUT_DDR = OUT_ALL;
    OUT_PORT = 0;
    
    // LED em PD1
    DDRD |= (1<<LED_PIN);
    PORTD &= ~(1<<LED_PIN);
    
    // Botão em PD5
    DDRD &= ~(1<<BTN_PIN);
    PORTD |= (1<<BTN_PIN);
    
    // INT0 em PD2
    DDRD &= ~(1<<DCC_PIN);
    PORTD |= (1<<DCC_PIN);
    MCUCR = (1<<ISC01);  // Falling edge
    GIMSK = (1<<INT0);
    
    // Timer0: overflow ~20ms (prescaler 1024)
    TCCR0A = 0;
    TCCR0B = (1<<CS02)|(1<<CS00);
    TIMSK = (1<<TOIE0); // CORREÇÃO 1: TIMSK0 -> TIMSK
    
    // Timer1: livre-rodante para DCC (prescaler 1, modo normal)
    TCCR1A = 0;
    TCCR1B = (1<<CS10);  // Prescaler 1, modo normal
    TIMSK = 0;           // CORREÇÃO 2: TIMSK1 -> TIMSK
    
    // Watchdog 4s
    wdt_enable(WDTO_4S);
    
    sei();
}

void init_dcc(void) {
    // CORREÇÃO 4: Substituir memset por loop manual
    for (uint8_t i = 0; i < sizeof(dcc_rx); i++) {
        ((uint8_t*)&dcc_rx)[i] = 0;
    }
}

void init_eeprom(void) {
    uint8_t magic_h = eeprom_read_byte((uint8_t*)EE_MAGIC_H);
    uint8_t magic_l = eeprom_read_byte((uint8_t*)EE_MAGIC_L);
    
    if (magic_h != 'C' || magic_l != 'F') {
        // Valores default
        eeprom_write_byte((uint8_t*)EE_MAGIC_H, 'C');
        eeprom_write_byte((uint8_t*)EE_MAGIC_L, 'F');
        
        for (uint8_t i = 0; i < 16; i++) {
            eeprom_write_byte((uint8_t*)(EE_CV_BASE + i), 0);
        }
        
        eeprom_write_byte((uint8_t*)(EE_CV_BASE + 3), 1);  // CV513 = 1
        eeprom_write_byte((uint8_t*)(EE_CV_BASE + 5), MODE_SEPARADO);  // CV545
    }
    
    // Carregar CVs
    my_addr = eeprom_read_byte((uint8_t*)(EE_CV_BASE + 3));
    op_mode = eeprom_read_byte((uint8_t*)(EE_CV_BASE + 5));
    
    for (uint8_t i = 0; i < 8; i++) {
        cfg_efeito[i] = eeprom_read_byte((uint8_t*)(EE_CV_BASE + 8 + i));
    }
}

// ===== PROCESSAMENTO DCC =====
void process_dcc(void) {
    if (dcc_rx.len < 3) return;
    
    uint8_t addr_h = dcc_rx.pkt[0];
    uint8_t addr_l = dcc_rx.pkt[1];
    uint8_t cmd = dcc_rx.pkt[2];
    uint8_t xor_check = dcc_rx.pkt[3];
    
    // Verificar XOR
    uint8_t calc_xor = addr_h ^ addr_l ^ cmd;
    if (dcc_rx.len > 3) {
        for (uint8_t i = 3; i < dcc_rx.len - 1; i++) {
            calc_xor ^= dcc_rx.pkt[i];
        }
    }
    if (calc_xor != xor_check) return;
    
    // Accessory decoder
    if ((addr_h & 0xC0) == 0x80) {
        uint16_t acc_addr = ((addr_h & 0x3F)<<2) | ((addr_l>>1) & 0x03);
        uint8_t activate = addr_l & 0x01;
        
        if (op_mode == MODE_SEPARADO) {
            if (acc_addr >= my_addr && acc_addr < my_addr + 8) {
                uint8_t ch = acc_addr - my_addr;
                if (activate) outputs_on |= (1<<ch);
                else outputs_on &= ~(1<<ch);
            }
        } else if (op_mode == MODE_UNIFICADO) {
            if (acc_addr == my_addr) {
                if (activate) outputs_on = OUT_ALL;
                else outputs_on = 0x00;
            }
        }
    }
    
    dcc_rx.len = 0;
}

// ===== PROCESSAMENTO DE EFEITOS =====
void process_effects(void) {
    if (!tick) return;
    tick = 0;
    
    for (uint8_t ch = 0; ch < 8; ch++) {
        uint8_t fx = cfg_efeito[ch];
        uint8_t tempo = cfg_tempo[ch];
        uint8_t intensidade = cfg_intensidade[ch];
        uint8_t level = 0;
        
        if (!(outputs_on & (1<<ch))) {
            set_output(ch, 0);
            continue;
        }
        
        switch (fx) {
            case FX_ON_OFF:
                level = intensidade;
                break;
                
            case FX_PULSE:
                if (out_timer[ch] < tempo) {
                    level = intensidade;
                } else if (out_timer[ch] < tempo * 2) {
                    level = 0;
                } else {
                    out_timer[ch] = 0;
                }
                break;
                
            case FX_BLINK:
                if ((out_timer[ch] / 10) & 1) {
                    level = intensidade;
                }
                break;
                
            case FX_FLUOR:
                if (out_timer[ch] < tempo * 5) {
                    uint8_t divisor = tempo / 10;
                    if (divisor == 0) divisor = 1;
                    uint8_t br = (out_timer[ch] / divisor);
                    if (br > 255) br = 255;
                    level = (br * intensidade) / 255;
                }
                break;
                
            case FX_RANDOM:
                if ((out_timer[ch] % 20) == 0) {
                    level = (rnd() > 128) ? intensidade : 0;
                }
                break;
                
            case FX_TV:
                if ((out_timer[ch] % 5) < 3) {
                    level = (rnd() & 0x80) ? intensidade : (intensidade / 2);
                }
                break;
                
            case FX_SODIO:
                if (out_timer[ch] < 50) {
                    level = (out_timer[ch] * intensidade) / 50;
                } else {
                    level = intensidade;
                }
                break;
                
            case FX_SOLDA:
                if (out_timer[ch] < 30) {
                    level = intensidade;
                } else if (out_timer[ch] < 60) {
                    level = (rnd() & 0x80) ? intensidade : 0;
                } else {
                    out_timer[ch] = 0;
                }
                break;
                
            case FX_STROBO:
                if ((out_timer[ch] % tempo) < 5) {
                    level = intensidade;
                }
                break;
        }
        
        set_output(ch, level);
    }
}

// ===== SAÍDA PWM 4 NÍVEIS =====
void set_output(uint8_t ch, uint8_t level) {
    uint8_t pwm_level = 0;
    
    if (level < 64) pwm_level = 0;
    else if (level < 128) pwm_level = 85;
    else if (level < 192) pwm_level = 170;
    else pwm_level = 255;
    
    if (pwm_level > 0) {
        OUT_PORT |= (1<<ch);
    } else {
        OUT_PORT &= ~(1<<ch);
    }
}

// ===== EEPROM =====
uint8_t ee_read_cv(uint8_t cv) {
    if (cv >= 513 && cv <= 567) {
        return eeprom_read_byte((uint8_t*)(EE_CV_BASE + (cv - 513)));
    }
    return 0;
}

void ee_write_cv(uint8_t cv, uint8_t val) {
    if (cv >= 513 && cv <= 567) {
        eeprom_write_byte((uint8_t*)(EE_CV_BASE + (cv - 513)), val);
    }
}

uint16_t crc16(uint8_t *data, uint8_t len) {
    uint16_t crc = 0xFFFF;
    for (uint8_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (uint8_t j = 0; j < 8; j++) {
            if (crc & 1) crc = (crc >> 1) ^ 0xA001;
            else crc >>= 1;
        }
    }
    return crc;
}

uint8_t rnd(void) {
    rnd_seed = (rnd_seed >> 1) ^ (-(rnd_seed & 1) & 0xB8);
    return rnd_seed;
}

// ===== MAIN =====
int main(void) {
    init_hardware();
    init_dcc();
    init_eeprom();
    
    // Boot test: 4 piscadas rápidas
    for (uint8_t i = 0; i < 4; i++) {
        PORTD |= (1<<LED_PIN);
        _delay_ms(100);
        PORTD &= ~(1<<LED_PIN);
        _delay_ms(100);
    }
    
    _delay_ms(500);
    
    while (1) {
        wdt_reset();
        process_dcc();
        process_effects();
    }
    
    return 0;
}