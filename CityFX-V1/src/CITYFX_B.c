/*******************************************************************************
 * CITYFX_B - MODELO B (INTERNO: Efeitos para casas, prédios, comércios)
 * ATtiny2313A @ 8MHz Internal RC
 * Versão: 1.0 FINAL
 * 
 * EFEITOS DISPONÍVEIS:
 *   FLUOR  - Lâmpada fluorescente (piscadas iniciais + flicker esporádico)
 *   RANDOM - Ocupação aleatória de prédios (liga/desliga com delay)
 *   TV     - Televisão ligada (flicker rápido irregular)
 * 
 * ═══════════════════════════════════════════════════════════════════════════
 * CONFIGURAÇÃO - MODIFICAR AQUI ANTES DE GRAVAR!
 * ═══════════════════════════════════════════════════════════════════════════
 ******************************************************************************/

/* ENDEREÇO DCC ÚNICO (1-2044)
 * Endereço completo = (HIGH << 8) | LOW
 * F1 = Liga todas as 8 saídas, F2 = Desliga todas
 */
#define DEFAULT_ADDR_LOW      1    /* 1-255 */
#define DEFAULT_ADDR_HIGH     0    /* 0-7 */

/* PARÂMETROS DE EFEITO (1-255, cada unidade = 20ms)
 * SPEED: Controla velocidade geral dos efeitos
 * FLICKER: Intensidade do flicker (maior = mais flicker)
 */
#define DEFAULT_SPEED         25   /* Velocidade geral (~500ms) */
#define DEFAULT_FLICKER       100  /* Intensidade flicker (0-255) */

/* EFEITOS POR SAÍDA:
 *   0 = FLUOR:  Lâmpada fluorescente (3 piscadas + flicker ocasional)
 *   1 = RANDOM: Ocupação aleatória (janelas acendem/apagam)
 *   2 = TV:     Televisão (flicker rápido e irregular)
 */
#define DEFAULT_EFFECT_PB0    0    /* PB0 = FLUOR */
#define DEFAULT_EFFECT_PB1    0    /* PB1 = FLUOR */
#define DEFAULT_EFFECT_PB2    1    /* PB2 = RANDOM */
#define DEFAULT_EFFECT_PB3    1    /* PB3 = RANDOM */
#define DEFAULT_EFFECT_PB4    1    /* PB4 = RANDOM */
#define DEFAULT_EFFECT_PB5    2    /* PB5 = TV */
#define DEFAULT_EFFECT_PB6    2    /* PB6 = TV */
#define DEFAULT_EFFECT_PB7    0    /* PB7 = FLUOR */

/******************************************************************************/
/*                    NÃO MODIFICAR ABAIXO DESTA LINHA                        */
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
 * EFEITOS
 ******************************************************************************/
#define FX_FLUOR    0
#define FX_RANDOM   1
#define FX_TV       2

/*******************************************************************************
 * EEPROM LAYOUT
 ******************************************************************************/
#define EE_SIG      2
#define EE_CV       4

#define CV_ADDR_L   0
#define CV_ADDR_H   1
#define CV_SPEED    10
#define CV_FLICKER  11
#define CV_EFFECT   18
#define CV_STATE    46

/*******************************************************************************
 * VARIÁVEIS GLOBAIS
 ******************************************************************************/
static volatile uint16_t dcc_tm;
static volatile uint8_t dcc_pr, dcc_bi, dcc_by, dcc_ln, dcc_st;
static volatile uint8_t pkt[4];
static volatile uint8_t pkt_ok;

static uint16_t my_addr;
static uint8_t outputs_on;
static uint8_t out_effect[8];
static uint8_t out_phase[8];
static uint8_t out_timer[8];
static uint8_t out_pwm[8];

static uint8_t cfg_speed;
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
    eeprom_update_byte((uint8_t*)(uintptr_t)(EE_SIG + 1), 'B');
    
    eew(CV_ADDR_L, DEFAULT_ADDR_LOW);
    eew(CV_ADDR_H, DEFAULT_ADDR_HIGH);
    eew(CV_SPEED, DEFAULT_SPEED);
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
       eeprom_read_byte((uint8_t*)(uintptr_t)(EE_SIG + 1)) != 'B') {
        cfg_def();
    }
    
    my_addr = ((eer(CV_ADDR_H) & 0x07) << 8) | eer(CV_ADDR_L);
    if(my_addr < 1 || my_addr > 2044) my_addr = 1;
    
    uint8_t v;
    v = eer(CV_SPEED);
    cfg_speed = (v == 0 || v == 0xFF) ? DEFAULT_SPEED : v;
    
    v = eer(CV_FLICKER);
    cfg_flicker = (v == 0 || v == 0xFF) ? DEFAULT_FLICKER : v;
    
    for(uint8_t i = 0; i < 8; i++) {
        v = eer(CV_EFFECT + i);
        out_effect[i] = (v > 2) ? FX_FLUOR : v;
    }
    
    outputs_on = eer(CV_STATE);
    if(outputs_on == 0xFF) outputs_on = 0;
}

/*******************************************************************************
 * INICIA EFEITO (quando F1 é pressionado)
 ******************************************************************************/
static void start_effect(uint8_t ch) {
    out_phase[ch] = 0;
    out_timer[ch] = 0;
    out_pwm[ch] = 0;
    
    switch(out_effect[ch]) {
    case FX_FLUOR:
        out_phase[ch] = 1;      /* Fase de piscadas iniciais */
        out_timer[ch] = 6;      /* 6 piscadas (3 ciclos ON-OFF) */
        break;
        
    case FX_RANDOM:
        /* Começa apagado, timer para ligar */
        out_phase[ch] = 0;
        out_timer[ch] = (rnd() & 0x7F) + 20;  /* 20-147 ticks */
        break;
        
    case FX_TV:
        out_timer[ch] = (rnd() & 0x0F) + 2;
        out_pwm[ch] = 3;        /* Começa aceso */
        break;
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
            
        case FX_FLUOR:
            if(out_phase[i] == 1) {
                /* Fase inicial: piscadas rápidas */
                if(--out_timer[i] == 0) {
                    out_phase[i] = 2;  /* Vai para estável */
                    out_pwm[i] = 3;
                } else {
                    out_pwm[i] = (out_timer[i] & 1) ? 2 : 0;
                }
            } else {
                /* Fase estável: flicker esporádico */
                if(rnd() < 8) {  /* ~3% de chance */
                    out_pwm[i] = (rnd() < 128) ? 2 : 1;
                } else {
                    out_pwm[i] = 3;
                }
            }
            break;
            
        case FX_RANDOM:
            if(out_timer[i] > 0) {
                out_timer[i]--;
            } else {
                out_phase[i] ^= 1;  /* Toggle estado */
                out_timer[i] = (rnd() & 0x7F) + 20;  /* Novo delay */
            }
            out_pwm[i] = out_phase[i] ? 3 : 0;
            break;
            
        case FX_TV:
            if(out_timer[i] > 0) {
                out_timer[i]--;
            } else {
                /* Flicker aleatório */
                uint8_t r = rnd() & 0x03;
                out_pwm[i] = (r == 0) ? 3 : (r == 1) ? 2 : (r == 2) ? 1 : 0;
                out_timer[i] = (rnd() & 0x07) + 1;  /* 1-8 ticks */
            }
            break;
        }
    }
}

/*******************************************************************************
 * ATUALIZA SAÍDAS COM PWM SIMPLIFICADO (4 níveis)
 ******************************************************************************/
static void update_outputs(void) {
    uint8_t out = 0;
    
    for(uint8_t i = 0; i < 8; i++) {
        if(out_pwm[i] == 3) {
            out |= (1 << i);           /* 100% */
        } else if(out_pwm[i] == 2 && pwm_cnt < 2) {
            out |= (1 << i);           /* ~66% */
        } else if(out_pwm[i] == 1 && pwm_cnt < 1) {
            out |= (1 << i);           /* ~33% */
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
        /* F1: Liga todas */
        outputs_on = OUT_ALL;
        for(uint8_t i = 0; i < 8; i++) {
            start_effect(i);
        }
    } else {
        /* F2: Desliga todas */
        outputs_on = 0;
        for(uint8_t i = 0; i < 8; i++) {
            out_pwm[i] = 0;
        }
    }
    
    OUT_PORT = outputs_on ? 0xFF : 0;
    eew(CV_STATE, outputs_on);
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
    rnd_seed = 0xAB;
    
    for(uint8_t i = 0; i < 8; i++) {
        out_phase[i] = 0;
        out_timer[i] = 0;
        out_pwm[i] = 0;
    }
    
    sei();
    
    /* Boot: 2 piscadas iguais = Modelo B */
    LED_ON(); _delay_ms(400); LED_OFF(); _delay_ms(200);
    LED_ON(); _delay_ms(400); LED_OFF();
    
    /* Restaura efeitos se estava ligado */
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
