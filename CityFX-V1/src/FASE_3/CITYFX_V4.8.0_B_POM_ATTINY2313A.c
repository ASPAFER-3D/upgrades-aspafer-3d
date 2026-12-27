/*******************************************************************************
 * CityFX V4.8.0_B_POM - MODELO B COM POM OTIMIZADO
 * ATtiny2313A @ 8MHz Internal RC
 * 
 * BASEADO EM: V4.5.6_B_BASE + descobertas do teste POM
 * 
 * NOVIDADE: Suporta Programming on Main (POM) via MRC Prodigy!
 *   - CVs 1-80 programáveis via POM
 *   - Formato NMRA novo (CVs baixos para compatibilidade)
 *   - ACC normal continua funcionando
 *   - LED pisca 3x quando grava CV
 * 
 * MAPEAMENTO CVs (NMRA novo padrão):
 *   - CV1:  Endereço low (default 1)
 *   - CV9:  Endereço high (default 0)
 *   - CV11: Velocidade geral (default 25)
 *   - CV12: Intensidade PWM (default 200)
 *   - CV13: Intervalo flicker (default 50)
 *   - CV29: Config
 *   - CV19-26: Efeito por saída PB0-PB7 (0=SODIO, 1=FLUOR, 2=SOLDA, 3=RANDOM)
 *   - CV47: Estado das saídas (salvo automaticamente)
 * 
 * FUNCIONAMENTO ACC:
 *   - ACC único (CV1) controla todas as 8 saídas
 *   - F1 = Liga todas (cada uma com seu efeito)
 *   - F2 = Desliga todas
 * 
 * EFEITOS POR SAÍDA:
 *   - 0 = SODIO: Acende gradual (rampa), depois fixo
 *   - 1 = FLUOR: 3 piscadas início + flicker esporádico
 *   - 2 = SOLDA: Flicker intenso constante
 *   - 3 = RANDOM: Liga/desliga aleatório (prédios)
 * 
 * DEFAULTS MODELO B:
 *   - CV19 (PB0) = 0 (SODIO)
 *   - CV20 (PB1) = 1 (FLUOR)
 *   - CV21 (PB2) = 2 (SOLDA)
 *   - CV22 (PB3) = 3 (RANDOM)
 *   - CV23 (PB4) = 0 (SODIO)
 *   - CV24 (PB5) = 1 (FLUOR)
 *   - CV25 (PB6) = 2 (SOLDA)
 *   - CV26 (PB7) = 3 (RANDOM)
 * 
 * Boot: 2 longas + 4 curtas = V4.8.0_B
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
 * EEPROM LAYOUT - CVs NMRA NOVOS (1-80)
 ******************************************************************************/
#define EE_SIG          2
#define EE_CV_BASE      4

/* CVs usados */
#define CV_ADDR_L       1       /* CV1 - Endereço low */
#define CV_ADDR_H       9       /* CV9 - Endereço high */
#define CV_SPEED        11      /* CV11 - Velocidade geral */
#define CV_INTENS       12      /* CV12 - Intensidade PWM */
#define CV_FLICKER      13      /* CV13 - Intervalo flicker */
#define CV_EFFECT_BASE  19      /* CV19-26 - Efeito por saída */
#define CV_CONFIG       29      /* CV29 - Configuração */
#define CV_STATE        47      /* CV47 - Estado das saídas */

#define EE_CV(cv)       (EE_CV_BASE + (cv) - 1)

/*******************************************************************************
 * VARIÁVEIS GLOBAIS
 ******************************************************************************/
static volatile uint16_t dcc_tm;
static volatile uint8_t dcc_pr, dcc_bi, dcc_by, dcc_ln, dcc_st;
static volatile uint8_t pkt[6];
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

/* Para POM */
static uint8_t last_pom_cv = 0;
static uint8_t last_pom_val = 0;
static uint8_t pom_count = 0;

/*******************************************************************************
 * FUNÇÕES EEPROM
 ******************************************************************************/
static uint8_t ee_read(uint8_t cv) {
    if(cv < 1 || cv > 80) return 0xFF;
    return eeprom_read_byte((uint8_t*)(uintptr_t)(EE_CV(cv)));
}

static void ee_write(uint8_t cv, uint8_t val) {
    if(cv < 1 || cv > 80) return;
    eeprom_update_byte((uint8_t*)(uintptr_t)(EE_CV(cv)), val);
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
 * ACK VISUAL
 ******************************************************************************/
static void ack_visual(void) {
    for(uint8_t i = 0; i < 3; i++) {
        LED_ON();
        _delay_ms(60);
        LED_OFF();
        _delay_ms(60);
    }
}

/*******************************************************************************
 * CONFIGURAÇÃO DEFAULT - MODELO B
 ******************************************************************************/
static void cfg_def(void) {
    eeprom_update_byte((uint8_t*)(uintptr_t)EE_SIG, 'C');
    eeprom_update_byte((uint8_t*)(uintptr_t)(EE_SIG + 1), 'G');
    
    ee_write(CV_ADDR_L, 1);
    ee_write(CV_ADDR_H, 0);
    ee_write(CV_SPEED, 25);
    ee_write(CV_INTENS, 200);
    ee_write(CV_FLICKER, 50);
    ee_write(CV_CONFIG, 0);
    
    /* CV19-26: Efeito por saída - 0,1,2,3,0,1,2,3 */
    ee_write(CV_EFFECT_BASE + 0, FX_SODIO);
    ee_write(CV_EFFECT_BASE + 1, FX_FLUOR);
    ee_write(CV_EFFECT_BASE + 2, FX_SOLDA);
    ee_write(CV_EFFECT_BASE + 3, FX_RANDOM);
    ee_write(CV_EFFECT_BASE + 4, FX_SODIO);
    ee_write(CV_EFFECT_BASE + 5, FX_FLUOR);
    ee_write(CV_EFFECT_BASE + 6, FX_SOLDA);
    ee_write(CV_EFFECT_BASE + 7, FX_RANDOM);
    
    ee_write(CV_STATE, 0);
}

/*******************************************************************************
 * CARREGA CONFIGURAÇÃO
 ******************************************************************************/
static void cfg_load(void) {
    if(eeprom_read_byte((uint8_t*)(uintptr_t)EE_SIG) != 'C' || 
       eeprom_read_byte((uint8_t*)(uintptr_t)(EE_SIG + 1)) != 'G') {
        cfg_def();
    }
    
    my_addr = ((ee_read(CV_ADDR_H) & 0x07) << 8) | ee_read(CV_ADDR_L);
    if(my_addr < 1 || my_addr > 2044) my_addr = 1;
    
    uint8_t v;
    v = ee_read(CV_SPEED);
    cfg_speed = (v == 0 || v == 0xFF) ? 25 : v;
    
    v = ee_read(CV_INTENS);
    cfg_intens = (v == 0xFF) ? 200 : v;
    
    v = ee_read(CV_FLICKER);
    cfg_flicker = (v == 0 || v == 0xFF) ? 50 : v;
    
    for(uint8_t i = 0; i < 8; i++) {
        v = ee_read(CV_EFFECT_BASE + i);
        out_effect[i] = (v > 3) ? FX_SODIO : v;
    }
    
    outputs_on = ee_read(CV_STATE);
    if(outputs_on == 0xFF) outputs_on = 0;
}

/*******************************************************************************
 * APLICA MUDANÇA DE CV
 ******************************************************************************/
static void apply_cv_change(uint8_t cv) {
    uint8_t v;
    
    switch(cv) {
        case CV_ADDR_L:
        case CV_ADDR_H:
            my_addr = ((ee_read(CV_ADDR_H) & 0x07) << 8) | ee_read(CV_ADDR_L);
            if(my_addr < 1 || my_addr > 2044) my_addr = 1;
            break;
            
        case CV_SPEED:
            v = ee_read(CV_SPEED);
            cfg_speed = (v == 0 || v == 0xFF) ? 25 : v;
            break;
            
        case CV_INTENS:
            v = ee_read(CV_INTENS);
            cfg_intens = (v == 0xFF) ? 200 : v;
            break;
            
        case CV_FLICKER:
            v = ee_read(CV_FLICKER);
            cfg_flicker = (v == 0 || v == 0xFF) ? 50 : v;
            break;
            
        default:
            if(cv >= CV_EFFECT_BASE && cv < CV_EFFECT_BASE + 8) {
                uint8_t idx = cv - CV_EFFECT_BASE;
                v = ee_read(cv);
                out_effect[idx] = (v > 3) ? FX_SODIO : v;
            }
            break;
    }
}

/*******************************************************************************
 * SALVA ESTADO
 ******************************************************************************/
static void save_state(void) {
    static uint8_t last_saved = 0xFF;
    if(outputs_on != last_saved) {
        ee_write(CV_STATE, outputs_on);
        last_saved = outputs_on;
    }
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
 * PROCESSA PACOTE POM
 ******************************************************************************/
static void process_pom(void) {
    if(dcc_ln < 5) return;
    if((pkt[0] & 0xC0) != 0x80) return;
    
    uint8_t x = 0;
    for(uint8_t i = 0; i < dcc_ln; i++) x ^= pkt[i];
    if(x != 0) return;
    
    uint8_t cv = 0;
    uint8_t val = 0;
    
    if((pkt[1] & 0x80) == 0) {
        /* Formato legado */
        if((pkt[1] & 0x0C) != 0x0C) return;
        uint16_t cv_full = ((pkt[1] & 0x03) << 8) | pkt[2];
        cv = (cv_full + 1) & 0xFF;
        val = pkt[3];
    } else {
        /* Formato novo */
        if(dcc_ln < 6) return;
        if((pkt[1] & 0x09) != 0x08) return;
        if((pkt[2] & 0xF0) != 0xE0) return;
        if((pkt[2] & 0x0C) != 0x0C) return;
        uint16_t cv_full = ((pkt[2] & 0x03) << 8) | pkt[3];
        cv = (cv_full + 1) & 0xFF;
        val = pkt[4];
    }
    
    if(cv < 1 || cv > 80) return;
    
    if(cv == last_pom_cv && val == last_pom_val) {
        pom_count++;
    } else {
        last_pom_cv = cv;
        last_pom_val = val;
        pom_count = 1;
    }
    
    if(pom_count >= 2) {
        ee_write(cv, val);
        apply_cv_change(cv);
        ack_visual();
        pom_count = 0;
        last_pom_cv = 0;
    }
}

/*******************************************************************************
 * PROCESSAMENTO DE PACOTE DCC
 ******************************************************************************/
static void dcc_pkt(void) {
    if(dcc_ln < 3) return;
    
    uint8_t x = 0;
    for(uint8_t i = 0; i < dcc_ln; i++) x ^= pkt[i];
    if(x) return;
    
    if((pkt[0] & 0xC0) != 0x80) return;
    
    if(dcc_ln >= 5) {
        process_pom();
        return;
    }
    
    uint8_t a = pkt[0], d = pkt[1];
    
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
    cfg_load();
    
    dcc_st = ST_PRE;
    pkt_ok = 0;
    pwm_cnt = 0;
    rnd_seed = 0xAB;
    pom_count = 0;
    last_pom_cv = 0;
    last_pom_val = 0;
    
    for(uint8_t i = 0; i < 8; i++) {
        out_phase[i] = 0;
        out_timer[i] = 0;
        out_pwm[i] = 0;
    }
    
    sei();
    
    /* Boot: 2 longas + 4 curtas = V4.7.0_B */
    LED_ON(); _delay_ms(400); LED_OFF(); _delay_ms(200);
    LED_ON(); _delay_ms(400); LED_OFF(); _delay_ms(200);
    LED_ON(); _delay_ms(100); LED_OFF(); _delay_ms(100);
    LED_ON(); _delay_ms(100); LED_OFF(); _delay_ms(100);
    LED_ON(); _delay_ms(100); LED_OFF(); _delay_ms(100);
    LED_ON(); _delay_ms(100); LED_OFF();
    
    if(outputs_on) {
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
