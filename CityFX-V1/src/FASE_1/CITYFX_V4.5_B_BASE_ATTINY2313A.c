/*******************************************************************************
 * CityFX V4.5.6_B_BASE - MODELO B GRUPO (BASE SEM SERVICE MODE)
 * ATtiny2313A @ 8MHz Internal RC
 * 
 * BASEADO EM: V4.3.4_B (testado e funcionando)
 * 
 * PROPÓSITO: Versão BASE para validação das rotinas DCC
 *   - SEM Service Mode
 *   - SEM Switch S1
 *   - APENAS Main Track DCC funcionando
 *   - Usar para testar se otimizações não quebraram nada
 * 
 * FUNCIONAMENTO:
 *   - ACC único (CV513) controla todas as 8 saídas
 *   - F1 = Liga todas (cada uma com seu efeito)
 *   - F2 = Desliga todas
 *   - Cada saída tem efeito independente (CV531-538)
 * 
 * EFEITOS (CV531-538):
 *   - 0 = SODIO: Acende gradual (rampa), depois fixo
 *   - 1 = FLUOR: 3 piscadas início + flicker esporádico
 *   - 2 = SOLDA: Flicker intenso constante
 *   - 3 = RANDOM: Liga/desliga aleatório (prédios)
 * 
 * CVs IMPLEMENTADOS:
 *   - CV513: Endereço único (default 1)
 *   - CV523: Velocidade geral 0-255 (default 25)
 *   - CV524: Intensidade PWM 0-255 (default 200)
 *   - CV525: Intervalo flicker 0-255 (default 50)
 *   - CV531-538: Efeito por saída
 * 
 * DEFAULTS: 0,1,2,3,0,1,2,3 (SODIO,FLUOR,SOLDA,RANDOM,...)
 * 
 * Boot: 2 piscadas longas = V4.5.6_B_BASE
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
 * EEPROM LAYOUT
 ******************************************************************************/
#define EE_SIG      2
#define EE_CV       4

#define CV_ADDR_L   0       /* CV513 - Endereço low */
#define CV_ADDR_H   1       /* CV514 - Endereço high */
#define CV_SPEED    10      /* CV523 - Velocidade geral */
#define CV_INTENS   11      /* CV524 - Intensidade PWM */
#define CV_FLICKER  12      /* CV525 - Intervalo flicker */
#define CV_EFFECT   18      /* CV531-538 - Efeito por saída (offset 18-25) */
#define CV_STATE    46      /* Estado das saídas */

/*******************************************************************************
 * VARIÁVEIS GLOBAIS
 ******************************************************************************/
static volatile uint16_t dcc_tm;
static volatile uint8_t dcc_pr, dcc_bi, dcc_by, dcc_ln, dcc_st;
static volatile uint8_t pkt[4];
static volatile uint8_t pkt_ok;

static uint16_t my_addr;
static uint8_t outputs_on;      /* Estado lógico (F1/F2) */
static uint8_t out_effect[8];   /* Efeito por saída */
static uint8_t out_phase[8];    /* Fase do efeito por saída */
static uint8_t out_timer[8];    /* Timer por saída */
static uint8_t out_pwm[8];      /* Nível PWM por saída (0-3) */

static uint8_t cfg_speed;       /* CV523 */
static uint8_t cfg_intens;      /* CV524 */
static uint8_t cfg_flicker;     /* CV525 */

static uint8_t pwm_cnt;         /* Contador PWM global */
static uint8_t rnd_seed;        /* Semente random */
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
 * CONFIGURAÇÃO DEFAULT - MODELO B
 ******************************************************************************/
static void cfg_def(void) {
    eeprom_update_byte((uint8_t*)(uintptr_t)EE_SIG, 'C');
    eeprom_update_byte((uint8_t*)(uintptr_t)(EE_SIG + 1), 'G');
    
    eew(CV_ADDR_L, 1);      /* CV513 = 1 */
    eew(CV_ADDR_H, 0);      /* CV514 = 0 */
    eew(CV_SPEED, 25);      /* CV523 = 25 */
    eew(CV_INTENS, 200);    /* CV524 = 200 */
    eew(CV_FLICKER, 50);    /* CV525 = 50 */
    
    /* CV531-538: Efeito por saída - 0,1,2,3,0,1,2,3 */
    eew(CV_EFFECT + 0, FX_SODIO);   /* CV531 - PB0 */
    eew(CV_EFFECT + 1, FX_FLUOR);   /* CV532 - PB1 */
    eew(CV_EFFECT + 2, FX_SOLDA);   /* CV533 - PB2 */
    eew(CV_EFFECT + 3, FX_RANDOM);  /* CV534 - PB3 */
    eew(CV_EFFECT + 4, FX_SODIO);   /* CV535 - PB4 */
    eew(CV_EFFECT + 5, FX_FLUOR);   /* CV536 - PB5 */
    eew(CV_EFFECT + 6, FX_SOLDA);   /* CV537 - PB6 */
    eew(CV_EFFECT + 7, FX_RANDOM);  /* CV538 - PB7 */
    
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
 * SALVA ESTADO NA EEPROM
 ******************************************************************************/
static void save_state(void) {
    static uint8_t last_saved = 0xFF;
    if(outputs_on != last_saved) {
        eew(CV_STATE, outputs_on);
        last_saved = outputs_on;
    }
}

/*******************************************************************************
 * INICIA EFEITO (quando F1 é pressionado)
 ******************************************************************************/
static void start_effect(uint8_t ch) {
    out_phase[ch] = 0;
    out_timer[ch] = 0;
    out_pwm[ch] = 0;
    
    /* FLUOR: inicia com piscadas */
    if(out_effect[ch] == FX_FLUOR) {
        out_phase[ch] = 1;  /* Fase de piscadas iniciais */
        out_timer[ch] = 3;  /* 3 piscadas */
    }
    /* RANDOM: tempo inicial aleatório */
    else if(out_effect[ch] == FX_RANDOM) {
        out_timer[ch] = (rnd() & 0x7F) + 20;
    }
}

/*******************************************************************************
 * PROCESSA EFEITOS (chamado a cada tick)
 ******************************************************************************/
static void process_effects(void) {
    for(uint8_t i = 0; i < 8; i++) {
        if(!(outputs_on & (1 << i))) {
            out_pwm[i] = 0;
            continue;
        }
        
        switch(out_effect[i]) {
        
        case FX_SODIO:
            /* Rampa de subida em 4 níveis */
            if(out_pwm[i] < 3) {
                out_timer[i]++;
                if(out_timer[i] >= cfg_speed) {
                    out_timer[i] = 0;
                    out_pwm[i]++;
                }
            } else {
                out_pwm[i] = 3;  /* Mantém no máximo */
            }
            break;
            
        case FX_FLUOR:
            if(out_phase[i] == 1) {
                /* Fase 1: Piscadas iniciais */
                out_timer[i]--;
                if(out_timer[i] == 0) {
                    out_phase[i] = 2;  /* Vai para fase estável */
                    out_pwm[i] = 3;
                } else {
                    /* Pisca: alterna entre 0 e 2 */
                    out_pwm[i] = (out_pwm[i] == 0) ? 2 : 0;
                }
            } else {
                /* Fase 2: Estável com flicker esporádico */
                out_pwm[i] = 3;
                if(rnd() < (255 - cfg_flicker)) {
                    if(rnd() < 10) out_pwm[i] = 1;  /* Flicker raro */
                }
            }
            break;
            
        case FX_SOLDA:
            /* Flicker intenso constante */
            if(rnd() < cfg_flicker) {
                out_pwm[i] = (rnd() & 0x01) ? 3 : 0;
            } else {
                out_pwm[i] = (rnd() < 128) ? 2 : 0;
            }
            break;
            
        case FX_RANDOM:
            /* Liga/desliga com tempos aleatórios */
            if(out_timer[i] > 0) {
                out_timer[i]--;
            } else {
                /* Alterna estado */
                out_phase[i] ^= 1;
                out_timer[i] = (rnd() & 0x7F) + 20;
            }
            out_pwm[i] = out_phase[i] ? 3 : 0;
            break;
        }
    }
}

/*******************************************************************************
 * ATUALIZA SAÍDAS COM PWM SIMPLIFICADO (4 níveis)
 ******************************************************************************/
static void update_outputs(void) {
    uint8_t out = 0;
    
    /* PWM de 4 níveis: 0=0%, 1=33%, 2=66%, 3=100% */
    /* pwm_cnt varia de 0 a 2 */
    
    for(uint8_t i = 0; i < 8; i++) {
        if(out_pwm[i] == 3) {
            out |= (1 << i);  /* 100% sempre ON */
        } else if(out_pwm[i] == 2 && pwm_cnt < 2) {
            out |= (1 << i);  /* 66% ON */
        } else if(out_pwm[i] == 1 && pwm_cnt < 1) {
            out |= (1 << i);  /* 33% ON */
        }
        /* out_pwm[i] == 0: sempre OFF */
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
    
    /* Pacote Accessory */
    if((a & 0xC0) != 0x80) return;
    if((d & 0x80) != 0x80) return;
    
    /* CÁLCULO DO ENDEREÇO */
    uint16_t d_addr = ((~d >> 4) & 0x07) << 6 | (a & 0x3F);
    uint8_t pair = (d >> 1) & 0x03;
    uint16_t acc_addr = ((d_addr - 1) * 4) + pair + 1;
    
    /* Comando ON/OFF = Bit R (bit 0) */
    uint8_t cmd = d & 0x01;
    
    /* Verifica se é nosso endereço */
    if(acc_addr != my_addr) return;
    
    /* Feedback visual */
    LED_ON();
    led_t = 8;
    
    /* F1 = Liga todas, F2 = Desliga todas */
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
    pwm_cnt = 0;
    rnd_seed = 0xAB;  /* Semente inicial */
    
    for(uint8_t i = 0; i < 8; i++) {
        out_phase[i] = 0;
        out_timer[i] = 0;
        out_pwm[i] = 0;
    }
    
    sei();
    
    /* Boot: 2 piscadas longas = V4.5.6_B_BASE */
    LED_ON(); _delay_ms(400); LED_OFF(); _delay_ms(200);
    LED_ON(); _delay_ms(400); LED_OFF();
    
    /* Se estava ligado, reinicia efeitos */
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
            
            /* LED timeout */
            if(led_t && --led_t == 0) LED_OFF();
            
            /* Contador PWM (0-2) */
            pwm_cnt++;
            if(pwm_cnt >= 3) pwm_cnt = 0;
            
            /* Processa efeitos */
            if(outputs_on) {
                process_effects();
            }
            
            /* Atualiza saídas com PWM */
            update_outputs();
            
            /* Alimenta random com ruído do timer */
            rnd_seed ^= (uint8_t)TCNT1;
        }
    }
}
