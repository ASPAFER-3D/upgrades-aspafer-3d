/*******************************************************************************
 * CITYFX - DECODER DCC UNIFICADO
 * ATtiny2313A @ 8MHz Internal RC
 * 
 * BASEADO EM: V4.5_A_BASE + V4.5_B_BASE (testado e funcionando)
 * 
 * ═══════════════════════════════════════════════════════════════════════════
 * CONFIGURAÇÃO - MODIFICAR AQUI!
 * ═══════════════════════════════════════════════════════════════════════════
 ******************************************************************************/

/* MODO DE OPERAÇÃO:
 *   0 = UNITÁRIO: ACC1-ACC8 controlam PB0-PB7 separadamente (Modo A)
 *   1 = TODAS JUNTAS: ACC único controla todas as 8 saídas juntas (Modo B)
 */
#define DEFAULT_OP_MODE       0    /* 0=Unitário, 1=Todas juntas */

/* ENDEREÇO DCC BASE (1-2040) */
#define DEFAULT_ADDR_LOW      1    /* 1-255 */
#define DEFAULT_ADDR_HIGH     0    /* 0-7 */
/* Endereço completo = (HIGH << 8) | LOW = 1 */

/* TEMPOS (1-255, x20ms = duração) */
#define DEFAULT_PULSE_TIME    25   /* Tempo pulso (~500ms) */
#define DEFAULT_BLINK_TIME    25   /* Tempo blink (~500ms) */
#define DEFAULT_SPEED         25   /* Velocidade efeitos (~500ms) */
#define DEFAULT_INTENS        200  /* Intensidade PWM (0-255) */
#define DEFAULT_FLICKER       50   /* Intervalo flicker (0-255) */

/* EFEITOS POR SAÍDA:
 *   0 = ON-OFF: Liga/desliga simples
 *   1 = PULSE: Liga, desliga sozinho após tempo
 *   2 = BLINK: Pisca-pisca contínuo
 *   3 = SOLDA: Flicker intenso constante
 *   4 = RANDOM: Liga/desliga aleatório (prédios)
 *   5 = FLUOR: 3 piscadas início + flicker esporádico
 *   6 = SODIO: Acende gradual (rampa), depois fixo
 *   7 = TV: Flicker rápido irregular (TV ligada)
 */
#define DEFAULT_EFFECT_PB0    0    /* PB0 = ON-OFF */
#define DEFAULT_EFFECT_PB1    1    /* PB1 = PULSE */
#define DEFAULT_EFFECT_PB2    2    /* PB2 = BLINK */
#define DEFAULT_EFFECT_PB3    3    /* PB3 = SOLDA */
#define DEFAULT_EFFECT_PB4    4    /* PB4 = RANDOM */
#define DEFAULT_EFFECT_PB5    5    /* PB5 = FLUOR */
#define DEFAULT_EFFECT_PB6    6    /* PB6 = SODIO */
#define DEFAULT_EFFECT_PB7    7    /* PB7 = TV */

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
#define OUT_ALL     0xFF
#define LED_PORT    PORTD
#define LED_DDR     DDRD
#define LED_PIN     PD1
#define DCC_PIN     PD2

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
 * MODOS/EFEITOS
 ******************************************************************************/
#define FX_ONOFF    0
#define FX_PULSE    1
#define FX_BLINK    2
#define FX_SOLDA    3
#define FX_RANDOM   4
#define FX_FLUOR    5
#define FX_SODIO    6
#define FX_TV       7

/*******************************************************************************
 * EEPROM LAYOUT
 ******************************************************************************/
#define EE_SIG      2
#define EE_CV       4

#define CV_OP_MODE  0       /* Modo operação (0=Unitário, 1=Todas) */
#define CV_ADDR_L   1       /* Endereço low */
#define CV_ADDR_H   2       /* Endereço high */
#define CV_PULSE_T  10      /* Tempo pulso */
#define CV_BLINK_T  11      /* Tempo blink */
#define CV_SPEED    12      /* Velocidade */
#define CV_INTENS   13      /* Intensidade PWM */
#define CV_FLICKER  14      /* Intervalo flicker */
#define CV_EFFECT   18      /* Efeito por saída (offset 18-25) */
#define CV_STATE    46      /* Estado das saídas */

/*******************************************************************************
 * VARIÁVEIS GLOBAIS
 ******************************************************************************/
static volatile uint16_t dcc_tm;
static volatile uint8_t dcc_pr, dcc_bi, dcc_by, dcc_ln, dcc_st;
static volatile uint8_t pkt[4];
static volatile uint8_t pkt_ok;

static uint8_t op_mode;            /* 0=Unitário, 1=Todas juntas */
static uint16_t base_addr;
static uint8_t outputs_state;
static uint8_t outputs_hw;
static uint8_t out_effect[8];
static uint8_t out_mode[8];        /* Para Unitário: ON-OFF, PULSE, BLINK */
static uint8_t pulse_time;
static uint8_t blink_time;
static uint8_t pulse_cnt[8];
static uint8_t blink_tmr;

/* Para efeitos B (Todas juntas) */
static uint8_t out_phase[8];
static uint8_t out_timer[8];
static uint8_t out_pwm[8];
static uint8_t cfg_speed;
static uint8_t cfg_intens;
static uint8_t cfg_flicker;
static uint8_t pwm_cnt;
static uint8_t rnd_seed;
static volatile uint8_t tick, led_t;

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
 * CONFIGURAÇÃO DEFAULT
 ******************************************************************************/
static void cfg_def(void) {
    eeprom_update_byte((uint8_t*)(uintptr_t)EE_SIG, 'C');
    eeprom_update_byte((uint8_t*)(uintptr_t)(EE_SIG + 1), 'X');
    
    eew(CV_OP_MODE, DEFAULT_OP_MODE);
    eew(CV_ADDR_L, DEFAULT_ADDR_LOW);
    eew(CV_ADDR_H, DEFAULT_ADDR_HIGH);
    eew(CV_PULSE_T, DEFAULT_PULSE_TIME);
    eew(CV_BLINK_T, DEFAULT_BLINK_TIME);
    eew(CV_SPEED, DEFAULT_SPEED);
    eew(CV_INTENS, DEFAULT_INTENS);
    eew(CV_FLICKER, DEFAULT_FLICKER);
    
    eew(CV_EFFECT + 0, DEFAULT_EFFECT_PB0);
    eew(CV_EFFECT + 1, DEFAULT_EFFECT_PB1);
    eew(CV_EFFECT + 2, DEFAULT_EFFECT_PB2);
    eew(CV_EFFECT + 3, DEFAULT_EFFECT_PB3);
    eew(CV_EFFECT + 4, DEFAULT_EFFECT_PB4);
    eew(CV_EFFECT + 5, DEFAULT_EFFECT_PB5);
    eew(CV_EFFECT + 6, DEFAULT_EFFECT_PB6);
    eew(CV_EFFECT + 7, DEFAULT_EFFECT_PB7);
    
    eew(CV_STATE, 0);
}

/*******************************************************************************
 * CARREGA CONFIGURAÇÃO
 ******************************************************************************/
static void cfg_ld(void) {
    if(eeprom_read_byte((uint8_t*)(uintptr_t)EE_SIG) != 'C' || 
       eeprom_read_byte((uint8_t*)(uintptr_t)(EE_SIG + 1)) != 'X') {
        cfg_def();
    }
    
    op_mode = eer(CV_OP_MODE);
    if(op_mode > 1) op_mode = 0;
    
    base_addr = ((eer(CV_ADDR_H) & 0x07) << 8) | eer(CV_ADDR_L);
    if(base_addr < 1 || base_addr > 2040) base_addr = 1;
    
    uint8_t v;
    v = eer(CV_PULSE_T);
    pulse_time = (v == 0 || v == 0xFF) ? 25 : v;
    
    v = eer(CV_BLINK_T);
    blink_time = (v == 0 || v == 0xFF) ? 25 : v;
    
    v = eer(CV_SPEED);
    cfg_speed = (v == 0 || v == 0xFF) ? 25 : v;
    
    v = eer(CV_INTENS);
    cfg_intens = (v == 0xFF) ? 200 : v;
    
    v = eer(CV_FLICKER);
    cfg_flicker = (v == 0 || v == 0xFF) ? 50 : v;
    
    for(uint8_t i = 0; i < 8; i++) {
        v = eer(CV_EFFECT + i);
        if(v > 7) v = 0;
        out_effect[i] = v;
        
        /* Para modo Unitário: converte efeitos > 2 para ON-OFF/PULSE/BLINK */
        if(op_mode == 0) {
            if(v == FX_ONOFF || v == FX_SOLDA || v == FX_RANDOM) {
                out_mode[i] = 0;  /* ON-OFF */
            } else if(v == FX_PULSE || v == FX_FLUOR || v == FX_SODIO) {
                out_mode[i] = 1;  /* PULSE */
            } else {
                out_mode[i] = 2;  /* BLINK */
            }
        }
    }
    
    outputs_state = eer(CV_STATE);
    if(outputs_state == 0xFF) outputs_state = 0;
}

/*******************************************************************************
 * SALVA ESTADO NA EEPROM
 ******************************************************************************/
static void save_state(void) {
    static uint8_t last_saved = 0xFF;
    if(outputs_state != last_saved) {
        eew(CV_STATE, outputs_state);
        last_saved = outputs_state;
    }
}

/*******************************************************************************
 * PROCESSA SAÍDA UNITÁRIA (Modo A)
 ******************************************************************************/
static void process_output_unit(uint16_t acc_addr, uint16_t target_addr, uint8_t cmd, uint8_t bit_num) {
    if(acc_addr == target_addr) {
        if(cmd) {
            outputs_state |= (1 << bit_num);
            if(out_mode[bit_num] == 1) {  /* PULSE */
                pulse_cnt[bit_num] = pulse_time;
            }
        } else {
            outputs_state &= ~(1 << bit_num);
            pulse_cnt[bit_num] = 0;
        }
    }
}

/*******************************************************************************
 * INICIA EFEITO (Modo B - Todas juntas)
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
    } else if(out_effect[ch] == FX_TV) {
        out_timer[ch] = (rnd() & 0x0F) + 2;
    }
}

/*******************************************************************************
 * PROCESSA EFEITOS (Modo B - Todas juntas)
 ******************************************************************************/
static void process_effects(void) {
    for(uint8_t i = 0; i < 8; i++) {
        if(!(outputs_state & (1 << i))) {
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
                    out_pwm[i] = (out_pwm[i] == 0) ? 2 : 0;
                }
            } else {
                out_pwm[i] = 3;
                if(rnd() < (255 - cfg_flicker)) {
                    if(rnd() < 10) out_pwm[i] = 1;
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
            
        case FX_TV:
            /* Efeito TV: flicker rápido e irregular */
            if(out_timer[i] > 0) {
                out_timer[i]--;
            } else {
                /* Alterna entre estados: ON (3), médio (2), baixo (1), OFF (0) */
                uint8_t r = rnd() & 0x03;
                if(r == 0) {
                    out_pwm[i] = 3;  /* 50% das vezes: ligado */
                } else if(r == 1) {
                    out_pwm[i] = 2;  /* 25%: médio */
                } else if(r == 2) {
                    out_pwm[i] = 1;  /* 25%: baixo */
                } else {
                    out_pwm[i] = 0;  /* OFF raro */
                }
                out_timer[i] = (rnd() & 0x07) + 1;  /* 1-8 ticks */
            }
            break;
            
        default:
            out_pwm[i] = 3;
            break;
        }
    }
}

/*******************************************************************************
 * ATUALIZA SAÍDAS COM PWM (Modo B)
 ******************************************************************************/
static void update_outputs_pwm(void) {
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
    
    LED_ON();
    led_t = 3;
    
    if(op_mode == 0) {
        /* MODO UNITÁRIO: ACC1-8 controlam PB0-7 separadamente */
        process_output_unit(acc_addr, base_addr + 0, cmd, 0);
        process_output_unit(acc_addr, base_addr + 1, cmd, 1);
        process_output_unit(acc_addr, base_addr + 2, cmd, 2);
        process_output_unit(acc_addr, base_addr + 3, cmd, 3);
        process_output_unit(acc_addr, base_addr + 4, cmd, 4);
        process_output_unit(acc_addr, base_addr + 5, cmd, 5);
        process_output_unit(acc_addr, base_addr + 6, cmd, 6);
        process_output_unit(acc_addr, base_addr + 7, cmd, 7);
        save_state();
        
        if(acc_addr >= base_addr && acc_addr < base_addr + 8) {
            led_t = 8;
        }
    } else {
        /* MODO TODAS JUNTAS: ACC único controla todas */
        if(acc_addr == base_addr) {
            if(cmd) {
                outputs_state = OUT_ALL;
                for(uint8_t i = 0; i < 8; i++) {
                    start_effect(i);
                }
            } else {
                outputs_state = 0;
                for(uint8_t i = 0; i < 8; i++) {
                    out_pwm[i] = 0;
                }
            }
            save_state();
            led_t = 8;
        }
    }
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
            if(dcc_ln < 4) pkt[dcc_ln++] = dcc_by;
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
    OUT_DDR = OUT_ALL;
    OUT_PORT = 0;
    
    LED_DDR |= (1 << LED_PIN);
    LED_OFF();
    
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
    blink_tmr = 0;
    pwm_cnt = 0;
    rnd_seed = 0xAB;
    
    for(uint8_t i = 0; i < 8; i++) {
        pulse_cnt[i] = 0;
        out_phase[i] = 0;
        out_timer[i] = 0;
        out_pwm[i] = 0;
    }
    
    sei();
    
    /* Boot: 1 piscada */
    LED_ON(); _delay_ms(200); LED_OFF();
    
    OUT_PORT = outputs_state;
    outputs_hw = outputs_state;
    
    if(op_mode == 1 && outputs_state) {
        for(uint8_t i = 0; i < 8; i++) {
            start_effect(i);
        }
    }
    
    for(;;) {
        wdt_reset();
        
        if(pkt_ok) {
            dcc_pkt();
            pkt_ok = 0;
        }
        
        if(tick) {
            tick = 0;
            
            if(led_t && --led_t == 0) LED_OFF();
            
            if(op_mode == 0) {
                /* MODO UNITÁRIO */
                blink_tmr++;
                if(blink_tmr >= blink_time) blink_tmr = 0;
                
                uint8_t blink_on = (blink_tmr < (blink_time >> 1));
                
                outputs_hw = 0;
                for(uint8_t i = 0; i < 8; i++) {
                    if(outputs_state & (1 << i)) {
                        if(out_mode[i] == 2) {  /* BLINK */
                            if(blink_on) outputs_hw |= (1 << i);
                        } else {
                            outputs_hw |= (1 << i);
                        }
                    }
                    
                    if(out_mode[i] == 1 && pulse_cnt[i] > 0) {  /* PULSE */
                        pulse_cnt[i]--;
                        if(pulse_cnt[i] == 0) {
                            outputs_state &= ~(1 << i);
                            save_state();
                        }
                    }
                }
                
                OUT_PORT = outputs_hw;
            } else {
                /* MODO TODAS JUNTAS */
                pwm_cnt++;
                if(pwm_cnt >= 3) pwm_cnt = 0;
                
                if(outputs_state) {
                    process_effects();
                }
                
                update_outputs_pwm();
                
                rnd_seed ^= (uint8_t)TCNT1;
            }
        }
    }
}
