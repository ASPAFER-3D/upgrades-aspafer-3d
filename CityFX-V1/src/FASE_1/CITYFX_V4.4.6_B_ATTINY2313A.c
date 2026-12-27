/*******************************************************************************
 * CityFX V4.4.6_B - MODELO B GRUPO COM SERVICE MODE (OTIMIZADO)
 * ATtiny2313A @ 8MHz Internal RC
 * 
 * BASEADO EM: V4.4.1_B (com otimizações aprovadas)
 * 
 * OTIMIZAÇÕES V4.4.6:
 *   - SUGESTÃO 1: dcc_service() - Otimizado (já estava diferente, mas melhorado)
 *   - SUGESTÃO 3: check_switch() - Otimizado similar ao modelo A
 *   - Redução estimada: 8-12 bytes
 * 
 * FUNCIONAMENTO MODELO B:
 *   - CV513 define ENDEREÇO ÚNICO
 *   - CV513=1: ACC1 aciona TODAS as 8 saídas juntas
 *   - CV513=2: ACC2 aciona TODAS as 8 saídas juntas
 *   - CV513=99: ACC99 aciona TODAS as 8 saídas juntas
 *   - Cada saída tem seu próprio efeito (CV531-538)
 * 
 * SERVICE MODE (via Switch S1 no PD0):
 *   - Apertar S1 por 6 segundos: LED pisca, depois fica ACESO FIXO
 *   - No Service Mode: só processa Direct Mode (gravação CVs)
 *   - A cada CV gravada: LED pisca 3x (ACK visual)
 *   - Apertar S1 por 6 segundos novamente: sai do Service Mode
 * 
 * EFEITOS (CV531-538):
 *   - 0 = SODIO: Acende gradual (rampa), depois fixo
 *   - 1 = FLUOR: 3 piscadas início + flicker esporádico
 *   - 2 = SOLDA: Flicker intenso constante
 *   - 3 = RANDOM: Liga/desliga aleatório (prédios)
 * 
 * CVs IMPLEMENTADOS:
 *   - CV513: Endereço único (1-2044)
 *   - CV514: Endereço high
 *   - CV523: Velocidade geral
 *   - CV524: Intensidade PWM
 *   - CV525: Intervalo flicker
 *   - CV531-538: Efeito por saída
 * 
 * DEFAULTS:
 *   - CV513 = 1 (ACC1)
 *   - CV523 = 25, CV524 = 200, CV525 = 50
 *   - CV531-538 = 0,1,2,3,0,1,2,3
 * 
 * Boot: 2 piscadas longas (400ms cada) = Modelo B
 ******************************************************************************/

#define F_CPU 8000000UL
#include <avr/io.h>
#include <avr/interrupt.h>
#include <avr/eeprom.h>
#include <avr/wdt.h>
#include <util/delay.h>

/*******************************************************************************
 * HARDWARE DEFINITIONS
 ******************************************************************************/
#define OUT_PORT    PORTB
#define OUT_DDR     DDRB
#define OUT_ALL     0xFF

#define LED_PORT    PORTD
#define LED_DDR     DDRD
#define LED_PIN     PD1

#define SW_PIN      PD0

#define DCC_PIN     PD2

#define LED_ON()    (LED_PORT |= (1<<LED_PIN))
#define LED_OFF()   (LED_PORT &= ~(1<<LED_PIN))
#define LED_TOGGLE() (LED_PORT ^= (1<<LED_PIN))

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
#define CV_EFFECT   18      /* CV531-538 - Efeito por saída */
#define CV_STATE    46      /* Estado das saídas */

#define CV_BASE_NUM 513

/*******************************************************************************
 * VARIÁVEIS GLOBAIS
 ******************************************************************************/
/* DCC Receiver */
static volatile uint16_t dcc_tm;
static volatile uint8_t dcc_pr, dcc_bi, dcc_by, dcc_ln, dcc_st;
static volatile uint8_t pkt[4];
static volatile uint8_t pkt_ok;

/* Configuração */
static uint16_t my_addr;        /* Endereço único do decoder */
static uint8_t outputs_on;      /* Estado lógico (F1/F2) */
static uint8_t out_effect[8];   /* Efeito por saída */
static uint8_t out_phase[8];    /* Fase do efeito */
static uint8_t out_timer[8];    /* Timer por saída */
static uint8_t out_pwm[8];      /* Nível PWM (0-3) */

static uint8_t cfg_speed;       /* CV523 */
static uint8_t cfg_intens;      /* CV524 */
static uint8_t cfg_flicker;     /* CV525 */

static uint8_t pwm_cnt;         /* Contador PWM global */
static uint8_t rnd_seed;        /* Semente random */

/* Service Mode */
static uint8_t in_service_mode;

/* Timers */
static volatile uint8_t tick;
static uint8_t led_t;

/*******************************************************************************
 * FUNÇÕES EEPROM
 ******************************************************************************/
static uint8_t eer(uint8_t offset) { 
    return eeprom_read_byte((uint8_t*)(uintptr_t)(EE_CV + offset)); 
}

static void eew(uint8_t offset, uint8_t value) { 
    eeprom_update_byte((uint8_t*)(uintptr_t)(EE_CV + offset), value); 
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
        LED_OFF(); _delay_ms(60);
        LED_ON();  _delay_ms(60);
    }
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
    
    /* MODELO B: my_addr = valor direto do CV513 */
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
 * INICIA EFEITO
 ******************************************************************************/
static void start_effect(uint8_t ch) {
    out_phase[ch] = 0;
    out_timer[ch] = 0;
    out_pwm[ch] = 0;
    
    if(out_effect[ch] == FX_FLUOR) {
        out_phase[ch] = 1;
        out_timer[ch] = 3;
    }
    else if(out_effect[ch] == FX_RANDOM) {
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
        }
    }
}

/*******************************************************************************
 * ATUALIZA SAÍDAS COM PWM SIMPLIFICADO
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
 * PROCESSAMENTO DCC - MODO OPERAÇÃO
 ******************************************************************************/
static void dcc_pkt(void) {
    if(dcc_ln < 3) return;
    
    uint8_t x = 0;
    for(uint8_t i = 0; i < dcc_ln; i++) x ^= pkt[i];
    if(x) return;
    
    uint8_t a = pkt[0], d = pkt[1];
    
    if((a & 0xC0) != 0x80) return;
    if((d & 0x80) != 0x80) return;
    
    uint16_t d_addr = ((~d >> 4) & 0x07) << 6 | (a & 0x3F);
    uint8_t pair = (d >> 1) & 0x03;
    uint16_t acc_addr = ((d_addr - 1) * 4) + pair + 1;
    
    uint8_t cmd = d & 0x01;
    
    /* MODELO B: verifica endereço único */
    if(acc_addr != my_addr) return;
    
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
 * PROCESSAMENTO SERVICE MODE (OTIMIZADO)
 ******************************************************************************/
static void dcc_service(void) {
    if(dcc_ln < 3) return;
    
    uint8_t x = 0;
    for(uint8_t i = 0; i < dcc_ln; i++) x ^= pkt[i];
    if(x) return;
    
    if((pkt[0] & 0xF0) != 0x70) return;
    
    uint8_t cmd = (pkt[0] >> 2) & 0x03;
    if(cmd != 0x03) return;
    
    uint16_t cv_num = (((uint16_t)(pkt[0] & 0x03) << 8) | pkt[1]) + 1;
    uint8_t cv_data = pkt[2];
    
    if(cv_num < CV_BASE_NUM) return;
    
    uint16_t offset = cv_num - CV_BASE_NUM;
    if(offset >= 64) return;
    
    eew((uint8_t)offset, cv_data);
    ack_visual();
}

/*******************************************************************************
 * ISR INT0 - RECEPÇÃO DCC
 ******************************************************************************/
ISR(INT0_vect) {
    uint16_t now = TCNT1;
    uint16_t width;
    
    if(now >= dcc_tm) {
        width = now - dcc_tm;
    } else {
        width = (0xFFFF - dcc_tm) + now + 1;
    }
    dcc_tm = now;
    
    if(width < T_NOISE) return;
    if(width > T_GAP) {
        dcc_st = ST_PRE;
        dcc_pr = 0;
        return;
    }
    
    uint8_t bit = (width < BIT_THRESHOLD) ? 1 : 0;
    
    switch(dcc_st) {
    case ST_PRE:
        if(bit == 1) {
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
        dcc_by = (dcc_by << 1) | bit;
        dcc_bi++;
        if(dcc_bi == 8) {
            if(dcc_ln < 4) pkt[dcc_ln++] = dcc_by;
            dcc_bi = 0;
            dcc_by = 0;
            dcc_st = ST_END;
        }
        break;
        
    case ST_END:
        if(bit == 1) {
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
 * ISR TIMER0
 ******************************************************************************/
ISR(TIMER0_OVF_vect) {
    static uint8_t div = 0;
    if(++div >= 78) {
        div = 0;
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
    
    DDRD &= ~((1 << SW_PIN) | (1 << DCC_PIN));
    PORTD &= ~((1 << SW_PIN) | (1 << DCC_PIN));
    
    /* Desativa UART */
    UCSRB = 0;
    UCSRC = 0;
    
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
 * VERIFICA SWITCH S1 - APERTO LONGO DE 6 SEGUNDOS (OTIMIZADO - SUGESTÃO 3)
 * PD0 com pull-down externo: HIGH = pressionado, LOW = solto
 ******************************************************************************/
static void check_switch(void) {
    /* Verifica se S1 está pressionado (PD0 = HIGH) */
    if(!(PIND & (1 << SW_PIN))) return;
    
    /* Debounce inicial */
    _delay_ms(50);
    if(!(PIND & (1 << SW_PIN))) return;
    
    /* Segunda confirmação */
    _delay_ms(50);
    if(!(PIND & (1 << SW_PIN))) return;
    
    /* OK, S1 está definitivamente pressionado */
    uint16_t press_time = 0;
    
    while(PIND & (1 << SW_PIN)) {
        _delay_ms(100);
        wdt_reset();
        
        press_time += 100;
        
        /* Toggle LED a cada ~500ms para feedback */
        if((press_time % 500) == 0) {
            LED_TOGGLE();
        }
        
        if(press_time >= 6000) break;  /* 6 segundos */
    }
    
    if(press_time >= 6000) {
        in_service_mode = !in_service_mode;
        
        if(in_service_mode) {
            LED_ON();
        } else {
            LED_OFF();
            cfg_ld();
            if(outputs_on) {
                for(uint8_t i = 0; i < 8; i++) {
                    start_effect(i);
                }
            }
        }
        
        while(PIND & (1 << SW_PIN)) {
            wdt_reset();
            _delay_ms(10);
        }
        _delay_ms(100);
        
    } else {
        if(in_service_mode) {
            LED_ON();
        } else {
            LED_OFF();
        }
    }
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
    in_service_mode = 0;
    
    for(uint8_t i = 0; i < 8; i++) {
        out_phase[i] = 0;
        out_timer[i] = 0;
        out_pwm[i] = 0;
    }
    
    sei();
    
    /* Boot: 2 piscadas longas = Modelo B V4.4.6 */
    LED_ON(); _delay_ms(400); LED_OFF(); _delay_ms(200);
    LED_ON(); _delay_ms(400); LED_OFF();
    
    /***************************************************************************
     * BLOQUEIO DE BOOT - IGNORA PD0 POR 2 SEGUNDOS
     * Isso evita que ruído ou flutuação no pino ative Service Mode sozinho
     ***************************************************************************/
    for(uint8_t i = 0; i < 20; i++) {
        _delay_ms(100);
        wdt_reset();
    }
    
    /* Reinicia efeitos se estava ligado */
    if(outputs_on) {
        for(uint8_t i = 0; i < 8; i++) {
            start_effect(i);
        }
    }
    
    for(;;) {
        wdt_reset();
        
        check_switch();
        
        if(pkt_ok) {
            if(in_service_mode) {
                dcc_service();
            } else {
                dcc_pkt();
            }
            pkt_ok = 0;
        }
        
        if(tick) {
            tick = 0;
            
            if(!in_service_mode) {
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
}
