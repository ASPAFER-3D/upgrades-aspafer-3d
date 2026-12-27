/*******************************************************************************
 * CityFX V4.6.0_B_POM_TEST - TESTE DETECÇÃO POM
 * ATtiny2313A @ 8MHz Internal RC
 * 
 * BASEADO EM: V4.5.6_B_BASE (testado e funcionando)
 * 
 * PROPÓSITO: Testar se detecta pacotes POM da central MRC
 *   - Main Track funcionando normal (efeitos)
 *   - S1 por 6 segundos = entra modo programação
 *   - Detecta pacote POM e indica visualmente
 *   - S1 novamente = sai do modo programação
 *   - NÃO GRAVA NADA ainda - só detecta!
 * 
 * INDICAÇÕES VISUAIS:
 *   - Boot: 2 longas + 2 curtas = V4.6.0_B
 *   - Modo Normal: LED pisca quando recebe ACC
 *   - Entrou Modo Prog: LED ACESO FIXO
 *   - Detectou POM: LED pisca 3x rápido + PB0 ACENDE
 *   - Saiu Modo Prog: LED apaga, PB0 apaga
 * 
 * TESTE:
 *   1. Coloca no Main, testa ACC1 F1/F2 (deve funcionar com efeitos)
 *   2. Aperta S1 por 6 segundos (LED acende fixo)
 *   3. Na MRC, envia POM CV513=5 (ou qualquer CV)
 *   4. Se detectou: LED pisca 3x, PB0 acende
 *   5. Aperta S1 (LED apaga, PB0 apaga)
 *   6. Testa ACC1 F1/F2 novamente (deve funcionar)
 ******************************************************************************/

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
#define OUT_ALL     0xFF
#define LED_PORT    PORTD
#define LED_DDR     DDRD
#define LED_PIN     PD1
#define DCC_PIN     PD2
#define SW_PIN      PD0
#define SW_PINR     PIND

#define LED_ON()    (LED_PORT |= (1<<LED_PIN))
#define LED_OFF()   (LED_PORT &= ~(1<<LED_PIN))

/*******************************************************************************
 * DCC TIMING
 ******************************************************************************/
#define BIT_THRESHOLD   150
#define T_NOISE         50
#define T_GAP           500
#define PRE_MIN         10

#define ST_PRE      0
#define ST_DATA     1
#define ST_END      2

/*******************************************************************************
 * EFEITOS
 ******************************************************************************/
#define FX_SODIO    0
#define FX_FLUOR    1
#define FX_SOLDA    2
#define FX_RANDOM   3

/*******************************************************************************
 * TIMING SWITCH
 ******************************************************************************/
#define LONG_PRESS_MS   6000

/*******************************************************************************
 * EEPROM LAYOUT
 ******************************************************************************/
#define EE_SIG      2
#define EE_CV       4
#define CV_ADDR_L   0
#define CV_ADDR_H   1
#define CV_SPEED    10
#define CV_INTENS   11
#define CV_FLICKER  12
#define CV_EFFECT   18
#define CV_STATE    46

/*******************************************************************************
 * VARIÁVEIS GLOBAIS
 ******************************************************************************/
static volatile uint16_t dcc_tm;
static volatile uint8_t dcc_pr, dcc_bi, dcc_by, dcc_ln, dcc_st;
static volatile uint8_t pkt[6];  /* Aumentado para 6 bytes (POM tem 5-6) */
static volatile uint8_t pkt_ok;

static uint16_t my_addr;
static uint8_t outputs_on;
static uint8_t out_effect[8];
static uint8_t out_phase[8];
static uint8_t out_timer[8];
static uint8_t out_pwm[8];

static uint8_t cfg_speed;
static uint8_t cfg_intens;
static uint8_t cfg_flicker;

static uint8_t pwm_cnt;
static uint8_t rnd_seed;
static volatile uint8_t tick, led_t;

/* Novas variáveis para modo programação */
static uint8_t in_prog_mode = 0;
static uint8_t pom_detected = 0;
static uint8_t boot_done = 0;

/*******************************************************************************
 * FUNÇÕES EEPROM
 ******************************************************************************/
static uint8_t eer(uint8_t o) { 
    return eeprom_read_byte((uint8_t*)(uintptr_t)(EE_CV + o)); 
}

static void eew(uint8_t o, uint8_t v) { 
    eeprom_update_byte((uint8_t*)(uintptr_t)(EE_CV + o), v); 
}

/*******************************************************************************
 * RANDOM SIMPLES (LFSR 8-bit)
 ******************************************************************************/
static uint8_t rnd(void) {
    rnd_seed ^= (rnd_seed << 3);
    rnd_seed ^= (rnd_seed >> 5);
    rnd_seed ^= (rnd_seed << 4);
    return rnd_seed;
}

/*******************************************************************************
 * CONFIGURAÇÃO DEFAULT - MODELO B
 ******************************************************************************/
static void cfg_def(void) {
    eeprom_update_byte((uint8_t*)(uintptr_t)EE_SIG, 'C');
    eeprom_update_byte((uint8_t*)(uintptr_t)(EE_SIG + 1), 'G');
    
    eew(CV_ADDR_L, 1);
    eew(CV_ADDR_H, 0);
    eew(CV_SPEED, 25);
    eew(CV_INTENS, 200);
    eew(CV_FLICKER, 50);
    
    eew(CV_EFFECT + 0, FX_SODIO);
    eew(CV_EFFECT + 1, FX_FLUOR);
    eew(CV_EFFECT + 2, FX_SOLDA);
    eew(CV_EFFECT + 3, FX_RANDOM);
    eew(CV_EFFECT + 4, FX_SODIO);
    eew(CV_EFFECT + 5, FX_FLUOR);
    eew(CV_EFFECT + 6, FX_SOLDA);
    eew(CV_EFFECT + 7, FX_RANDOM);
    
    eew(CV_STATE, 0);
}

/*******************************************************************************
 * CARREGA CONFIGURAÇÃO
 ******************************************************************************/
static void cfg_ld(void) {
    if(eeprom_read_byte((uint8_t*)(uintptr_t)EE_SIG) != 'C' || 
       eeprom_read_byte((uint8_t*)(uintptr_t)(EE_SIG + 1)) != 'G') {
        cfg_def();
    }
    
    my_addr = ((eer(CV_ADDR_H) & 0x07) << 8) | eer(CV_ADDR_L);
    if(my_addr < 1 || my_addr > 2044) my_addr = 1;
    
    uint8_t v;
    v = eer(CV_SPEED);
    cfg_speed = (v == 0 || v == 0xFF) ? 25 : v;
    
    v = eer(CV_INTENS);
    cfg_intens = (v == 0xFF) ? 200 : v;
    
    v = eer(CV_FLICKER);
    cfg_flicker = (v == 0 || v == 0xFF) ? 50 : v;
    
    for(uint8_t i = 0; i < 8; i++) {
        v = eer(CV_EFFECT + i);
        out_effect[i] = (v > 3) ? FX_SODIO : v;
    }
    
    outputs_on = eer(CV_STATE);
    if(outputs_on == 0xFF) outputs_on = 0;
}

/*******************************************************************************
 * SALVA ESTADO
 ******************************************************************************/
static void save_state(void) {
    static uint8_t last_saved = 0xFF;
    if(outputs_on != last_saved) {
        eew(CV_STATE, outputs_on);
        last_saved = outputs_on;
    }
}

/*******************************************************************************
 * VERIFICA SE SWITCH ESTÁ PRESSIONADO (com debounce)
 ******************************************************************************/
static uint8_t is_switch_pressed(void) {
    if(!boot_done) return 0;
    
    for(uint8_t i = 0; i < 5; i++) {
        if(!(SW_PINR & (1 << SW_PIN))) return 0;
        _delay_ms(20);
    }
    return 1;
}

/*******************************************************************************
 * ACK VISUAL - 3 piscadas rápidas
 ******************************************************************************/
static void ack_visual(void) {
    for(uint8_t i = 0; i < 3; i++) {
        LED_ON();
        _delay_ms(80);
        LED_OFF();
        _delay_ms(80);
    }
}

/*******************************************************************************
 * VERIFICA LONG-PRESS PARA ENTRAR/SAIR MODO PROGRAMAÇÃO
 ******************************************************************************/
static void check_prog_mode(void) {
    if(!is_switch_pressed()) return;
    
    uint16_t press_time = 0;
    
    while(is_switch_pressed()) {
        wdt_reset();
        _delay_ms(100);
        press_time += 100;
        
        if((press_time % 500) < 250) {
            LED_ON();
        } else {
            LED_OFF();
        }
        
        if(press_time >= LONG_PRESS_MS) {
            while(is_switch_pressed()) {
                wdt_reset();
                _delay_ms(50);
            }
            
            if(in_prog_mode) {
                in_prog_mode = 0;
                pom_detected = 0;
                LED_OFF();
                OUT_PORT &= ~0x01;
                
                _delay_ms(200);
                LED_ON();
                _delay_ms(500);
                LED_OFF();
            } else {
                in_prog_mode = 1;
                pom_detected = 0;
                OUT_PORT &= ~0x01;
                
                ack_visual();
                LED_ON();
            }
            return;
        }
    }
    
    LED_OFF();
}

/*******************************************************************************
 * VERIFICA SE É PACOTE POM
 ******************************************************************************/
static uint8_t is_pom_packet(void) {
    if(dcc_ln < 5) return 0;
    if((pkt[0] & 0xC0) != 0x80) return 0;
    if((pkt[1] & 0x89) != 0x88) return 0;
    if((pkt[2] & 0xF0) != 0xE0) return 0;
    
    uint8_t xor = 0;
    for(uint8_t i = 0; i < dcc_ln; i++) xor ^= pkt[i];
    if(xor != 0) return 0;
    
    return 1;
}

/*******************************************************************************
 * INICIA EFEITO
 ******************************************************************************/
static void start_effect(uint8_t ch) {
    out_phase[ch] = 0;
    out_timer[ch] = 0;
    out_pwm[ch] = 0;
    
    if(out_effect[ch] == FX_FLUOR) {
        out_phase[ch] = 1;
        out_timer[ch] = 3;
    } else if(out_effect[ch] == FX_RANDOM) {
        out_timer[ch] = (rnd() & 0x7F) + 20;
    }
}

/*******************************************************************************
 * PROCESSA EFEITOS
 ******************************************************************************/
static void process_effects(void) {
    for(uint8_t i = 0; i < 8; i++) {
        if(!(outputs_on & (1 << i))) {
            out_pwm[i] = 0;
            continue;
        }
        
        switch(out_effect[i]) {
        case FX_SODIO:
            if(out_pwm[i] < 3) {
                out_timer[i]++;
                if(out_timer[i] >= cfg_speed) {
                    out_timer[i] = 0;
                    out_pwm[i]++;
                }
            } else {
                out_pwm[i] = 3;
            }
            break;
            
        case FX_FLUOR:
            if(out_phase[i] == 1) {
                out_timer[i]--;
                if(out_timer[i] == 0) {
                    out_phase[i] = 2;
                    out_pwm[i] = 3;
                } else {
                    out_pwm[i] = (out_timer[i] & 0x01) ? 3 : 0;
                }
            } else {
                if(rnd() < 5) {
                    out_pwm[i] = (rnd() & 0x01) ? 2 : 3;
                } else {
                    out_pwm[i] = 3;
                }
            }
            break;
            
        case FX_SOLDA:
            if(rnd() < cfg_flicker) {
                out_pwm[i] = (rnd() & 0x01) ? 3 : 0;
            } else {
                out_pwm[i] = (rnd() < 128) ? 2 : 0;
            }
            break;
            
        case FX_RANDOM:
            if(out_timer[i] > 0) {
                out_timer[i]--;
            } else {
                out_phase[i] ^= 1;
                out_timer[i] = (rnd() & 0x7F) + 20;
            }
            out_pwm[i] = out_phase[i] ? 3 : 0;
            break;
        }
    }
}

/*******************************************************************************
 * ATUALIZA SAÍDAS COM PWM
 ******************************************************************************/
static void update_outputs(void) {
    uint8_t out = 0;
    
    for(uint8_t i = 0; i < 8; i++) {
        if(out_pwm[i] == 3) {
            out |= (1 << i);
        } else if(out_pwm[i] == 2 && pwm_cnt < 2) {
            out |= (1 << i);
        } else if(out_pwm[i] == 1 && pwm_cnt < 1) {
            out |= (1 << i);
        }
    }
    
    OUT_PORT = out;
}

/*******************************************************************************
 * PROCESSAMENTO DE PACOTE DCC
 ******************************************************************************/
static void dcc_pkt(void) {
    if(dcc_ln < 3) return;
    
    uint8_t a = pkt[0], d = pkt[1];
    
    uint8_t x = 0;
    for(uint8_t i = 0; i < dcc_ln; i++) x ^= pkt[i];
    if(x) return;
    
    if((a & 0xC0) != 0x80) return;
    if((d & 0x80) != 0x80) return;
    
    uint16_t d_addr = ((~d >> 4) & 0x07) << 6 | (a & 0x3F);
    uint8_t pair = (d >> 1) & 0x03;
    uint16_t acc_addr = ((d_addr - 1) * 4) + pair + 1;
    uint8_t cmd = d & 0x01;
    
    if(acc_addr != my_addr) return;
    
    LED_ON();
    led_t = 8;
    
    if(cmd) {
        outputs_on = OUT_ALL;
        for(uint8_t i = 0; i < 8; i++) {
            start_effect(i);
        }
    } else {
        outputs_on = 0;
        for(uint8_t i = 0; i < 8; i++) {
            out_pwm[i] = 0;
        }
    }
    
    OUT_PORT = outputs_on ? 0xFF : 0;
    save_state();
}

/*******************************************************************************
 * ISR INT0 - RECEPÇÃO DCC
 ******************************************************************************/
ISR(INT0_vect) {
    uint16_t n = TCNT1, w;
    
    w = (n >= dcc_tm) ? (n - dcc_tm) : ((0xFFFF - dcc_tm) + n + 1);
    dcc_tm = n;
    
    if(w < T_NOISE) return;
    if(w > T_GAP) {
        dcc_st = ST_PRE;
        dcc_pr = 0;
        return;
    }
    
    uint8_t b = (w < BIT_THRESHOLD) ? 1 : 0;
    
    switch(dcc_st) {
    case ST_PRE:
        if(b == 1) {
            dcc_pr++;
        } else {
            if(dcc_pr >= PRE_MIN) {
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
        if(dcc_bi == 8) {
            if(dcc_ln < 6) pkt[dcc_ln++] = dcc_by;
            dcc_bi = 0;
            dcc_by = 0;
            dcc_st = ST_END;
        }
        break;
        
    case ST_END:
        if(b == 1) {
            if(dcc_ln >= 3) pkt_ok = 1;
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
 * ISR TIMER0 - TICK (~50Hz = 20ms)
 ******************************************************************************/
ISR(TIMER0_OVF_vect) {
    static uint8_t dv = 0;
    if(++dv >= 78) {
        dv = 0;
        tick = 1;
    }
}

/*******************************************************************************
 * INICIALIZAÇÃO
 ******************************************************************************/
static void hw_init(void) {
    UCSRB = 0;
    UCSRC = 0;
    
    OUT_DDR = OUT_ALL;
    OUT_PORT = 0;
    
    LED_DDR |= (1 << LED_PIN);
    LED_OFF();
    
    DDRD &= ~(1 << SW_PIN);
    PORTD &= ~(1 << SW_PIN);
    
    DDRD &= ~(1 << DCC_PIN);
    
    TCCR0A = (1 << WGM01) | (1 << WGM00);
    TCCR0B = (1 << CS01);
    TIMSK |= (1 << TOIE0);
    
    TCCR1A = 0;
    TCCR1B = (1 << CS11);
    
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
    
    dcc_st = ST_PRE;
    pkt_ok = 0;
    pwm_cnt = 0;
    rnd_seed = 0xAB;
    in_prog_mode = 0;
    pom_detected = 0;
    
    for(uint8_t i = 0; i < 8; i++) {
        out_phase[i] = 0;
        out_timer[i] = 0;
        out_pwm[i] = 0;
    }
    
    sei();
    
    /* Boot: 2 longas + 2 curtas = V4.6.0_B_POM_TEST */
    LED_ON(); _delay_ms(400); LED_OFF(); _delay_ms(200);
    LED_ON(); _delay_ms(400); LED_OFF(); _delay_ms(200);
    LED_ON(); _delay_ms(100); LED_OFF(); _delay_ms(100);
    LED_ON(); _delay_ms(100); LED_OFF();
    
    _delay_ms(500);
    boot_done = 1;
    
    if(outputs_on) {
        for(uint8_t i = 0; i < 8; i++) {
            start_effect(i);
        }
    }
    
    for(;;) {
        wdt_reset();
        
        check_prog_mode();
        
        if(pkt_ok) {
            if(in_prog_mode) {
                if(is_pom_packet()) {
                    pom_detected = 1;
                    
                    LED_OFF();
                    ack_visual();
                    LED_ON();
                    
                    OUT_PORT |= 0x01;
                }
            } else {
                dcc_pkt();
            }
            pkt_ok = 0;
        }
        
        if(tick) {
            tick = 0;
            
            if(!in_prog_mode && led_t && --led_t == 0) LED_OFF();
            
            if(!in_prog_mode) {
                pwm_cnt++;
                if(pwm_cnt >= 3) pwm_cnt = 0;
                
                if(outputs_on) {
                    process_effects();
                }
                
                update_outputs();
                
                rnd_seed ^= (uint8_t)TCNT1;
            }
        }
    }
}
