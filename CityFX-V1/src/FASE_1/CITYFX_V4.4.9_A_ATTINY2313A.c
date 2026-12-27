/*******************************************************************************
 * CityFX V4.4.9_A - MODELO A INDIVIDUAL COM SERVICE MODE (REMOVIDO PULSE)
 * ATtiny2313A @ 8MHz Internal RC
 * 
 * BASEADO EM: V4.4.8_A (removido efeito PULSE)
 * 
 * ⚠️ REMOVIDO: Efeito PULSE (MODE_PULSE)
 *   - Para economizar espaço, efeito PULSE foi removido
 *   - Modos disponíveis: ON-OFF, BLINK
 *   - CV gravado como PULSE será tratado como ON-OFF
 * 
 * OTIMIZAÇÕES V4.4.9:
 *   1. Removido efeito PULSE completamente
 *   2. Removido toggle LED em check_service_mode()
 *   3. Simplificado cfg_def() - loop com array
 *   4. ack_visual() - função inline
 *   5. Simplificada saída Service Mode
 * 
 * CORREÇÕES V4.4.9:
 *   - Revertido is_switch_pressed() para 5 amostras (era 3, insuficiente para PD0/RXD)
 *   - Exige unanimidade (todas as 5 leituras devem ser HIGH)
 *   - Delay aumentado para 40ms entre leituras (melhor filtro de ruído)
 *   - CORREÇÃO CRÍTICA: Processa DCC ANTES de check_service_mode() (não bloqueia recepção)
 * 
 * ⚠️ NOTA: write_cv() não recarrega config automaticamente
 *   - CV gravado precisa de reset ou recarga manual
 * 
 * NOVIDADE: SERVICE MODE VIA SWITCH S1 (PD0)
 *   - Switch conectado a PD0 (pino 2)
 *   - Pull-down externo 10K (S1 solto = LOW, S1 pressionado = HIGH)
 *   - PROTEÇÃO CONTRA RUÍDO: Múltiplas leituras + período de bloqueio
 *   - Long-press 6 segundos = Entra em Service Mode
 *   - Direct Mode CV programming (packet 0x7C)
 *   - ACK visual = 3 piscadas rápidas
 * 
 * FUNCIONAMENTO MAIN TRACK (igual V4.3.5_A - 100% PRESERVADO):
 *   - ACC1 a ACC8 controlam PB0 a PB7 individualmente
 *   - F1 = Liga saída, F2 = Desliga saída
 *   - Modos: ON-OFF, BLINK (PULSE removido)
 * 
 * Boot: 1 piscada longa (400ms) = Model A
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

/* SWITCH S1 em PD0 */
#define SW_DDR      DDRD
#define SW_PORT     PORTD
#define SW_PINR     PIND
#define SW_PIN      PD0

#define LED_ON()    (LED_PORT |= (1<<LED_PIN))
#define LED_OFF()   (LED_PORT &= ~(1<<LED_PIN))
#define LED_TOGGLE() (LED_PORT ^= (1<<LED_PIN))

/*******************************************************************************
 * SERVICE MODE CONFIGURATION
 ******************************************************************************/
#define BOOT_BLOCK_MS       3000    /* 3 segundos ignorando PD0 após boot */
#define LONG_PRESS_MS       6000    /* 6 segundos para entrar em Service Mode */
#define PRESS_CHECK_MS      100     /* Intervalo de verificação durante long-press */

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
 * MODOS DE OPERAÇÃO (REMOVIDO MODE_PULSE)
 ******************************************************************************/
#define MODE_ONOFF  0
#define MODE_BLINK  1

/*******************************************************************************
 * EEPROM LAYOUT - CV513 a CV576
 ******************************************************************************/
#define EE_SIG      2
#define EE_CV       4

#define CV_ADDR_L   0       /* CV513 - Endereço low */
#define CV_ADDR_H   1       /* CV514 - Endereço high */
#define CV_PULSE_T  10      /* CV523 - Velocidade efeitos (x20ms) - mantido para compatibilidade */
#define CV_MODE     38      /* CV551-558 - Modo por saída */
#define CV_STATE    46      /* Estado das saídas */

/*******************************************************************************
 * VARIÁVEIS GLOBAIS
 ******************************************************************************/
static volatile uint16_t dcc_tm;
static volatile uint8_t dcc_pr, dcc_bi, dcc_by, dcc_ln, dcc_st;
static volatile uint8_t pkt[4];
static volatile uint8_t pkt_ok;

static uint16_t base_addr;
static uint8_t outputs_state;
static uint8_t outputs_hw;
static uint8_t out_mode[8];
static uint8_t pulse_time;
static uint8_t blink_tmr;
static volatile uint8_t tick, led_t;

/* Service Mode */
static uint8_t in_service_mode = 0;
static uint8_t boot_complete = 0;   /* Flag: período de bloqueio passou */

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
 * ACK VISUAL - FUNÇÃO INLINE
 ******************************************************************************/
static inline void ack_visual(void) {
    LED_ON(); _delay_ms(80); LED_OFF(); _delay_ms(80);
    LED_ON(); _delay_ms(80); LED_OFF(); _delay_ms(80);
    LED_ON(); _delay_ms(80); LED_OFF(); _delay_ms(80);
}

/*******************************************************************************
 * CONFIGURAÇÃO DEFAULT - MODELO A (SEM PULSE)
 ******************************************************************************/
static void cfg_def(void) {
    eeprom_update_byte((uint8_t*)(uintptr_t)EE_SIG, 'C');
    eeprom_update_byte((uint8_t*)(uintptr_t)(EE_SIG + 1), 'A');
    
    eew(CV_ADDR_L, 1);
    eew(CV_ADDR_H, 0);
    eew(CV_PULSE_T, 25);
    
    /* Loop com array - SEM PULSE */
    uint8_t def_modes[8] = {MODE_ONOFF, MODE_BLINK, MODE_ONOFF, MODE_BLINK, MODE_ONOFF, MODE_BLINK, MODE_ONOFF, MODE_BLINK};
    for(uint8_t i = 0; i < 8; i++) {
        eew(CV_MODE + i, def_modes[i]);
    }
    
    eew(CV_STATE, 0);
}

/*******************************************************************************
 * CARREGA CONFIGURAÇÃO
 ******************************************************************************/
static void cfg_ld(void) {
    if(eeprom_read_byte((uint8_t*)(uintptr_t)EE_SIG) != 'C' || 
       eeprom_read_byte((uint8_t*)(uintptr_t)(EE_SIG + 1)) != 'A') {
        cfg_def();
    }
    
    base_addr = ((eer(CV_ADDR_H) & 0x07) << 8) | eer(CV_ADDR_L);
    if(base_addr < 1 || base_addr > 2040) base_addr = 1;
    
    uint8_t v = eer(CV_PULSE_T);
    pulse_time = (v == 0 || v == 0xFF) ? 25 : v;
    
    for(uint8_t i = 0; i < 8; i++) {
        v = eer(CV_MODE + i);
        /* PULSE (1) e valores > 1 tratados como ONOFF (0) */
        out_mode[i] = (v == MODE_BLINK) ? MODE_BLINK : MODE_ONOFF;
    }
    
    outputs_state = eer(CV_STATE);
    if(outputs_state == 0xFF) outputs_state = 0;
}

/*******************************************************************************
 * LEITURA DE SWITCH COM DEBOUNCE RIGOROSO
 * Retorna 1 se TODAS as leituras forem HIGH (botão pressionado)
 * Retorna 0 se qualquer leitura for LOW
 ******************************************************************************/
static uint8_t is_switch_pressed(void) {
    if(!boot_complete) return 0;
    
    uint8_t count = 0;
    for(uint8_t i = 0; i < 5; i++) {
        if(SW_PINR & (1 << SW_PIN)) {
            count++;
        } else {
            return 0;  /* Se qualquer leitura for LOW, retorna 0 imediatamente */
        }
        _delay_ms(40);  /* Aumentar delay entre leituras para filtrar ruído */
    }
    
    return (count == 5) ? 1 : 0;  /* Exige TODAS as 5 leituras HIGH */
}

/*******************************************************************************
 * PROCESSA CV - WRITE (REMOVIDO cfg_ld())
 ******************************************************************************/
static void write_cv(uint16_t cv_num, uint8_t value) {
    if(cv_num < 513 || cv_num > 576) return;
    eew((uint8_t)(cv_num - 513), value);
    ack_visual();
}

/*******************************************************************************
 * PROCESSA PACOTE SERVICE MODE
 ******************************************************************************/
static void dcc_service(void) {
    if(dcc_ln < 3) return;
    
    uint8_t x = 0;
    for(uint8_t i = 0; i < dcc_ln; i++) x ^= pkt[i];
    if(x) return;
    
    if((pkt[0] & 0xFC) == 0x7C) {
        write_cv((((pkt[0] & 0x03) << 8) | pkt[1]) + 1, pkt[2]);
    }
}

/*******************************************************************************
 * VERIFICA LONG-PRESS E ENTRA EM SERVICE MODE (SEM TOGGLE LED)
 ******************************************************************************/
static void check_service_mode(void) {
    if(!is_switch_pressed()) return;
    
    uint16_t press_time = 0;
    
    while(is_switch_pressed()) {
        wdt_reset();
        _delay_ms(PRESS_CHECK_MS);
        press_time += PRESS_CHECK_MS;
        
        if(press_time >= LONG_PRESS_MS) {
            in_service_mode = 1;
            LED_ON();
            
            while(is_switch_pressed()) {
                wdt_reset();
                _delay_ms(50);
            }
            
            ack_visual();
            return;
        }
    }
    
    LED_OFF();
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
 * PROCESSA SAÍDA INDIVIDUAL (SEM PULSE)
 ******************************************************************************/
static void process_output(uint16_t acc_addr, uint16_t target_addr, uint8_t cmd, uint8_t bit_num) {
    if(acc_addr == target_addr) {
        if(cmd) {
            outputs_state |= (1 << bit_num);
        } else {
            outputs_state &= ~(1 << bit_num);
        }
    }
}

/*******************************************************************************
 * PROCESSAMENTO DE PACOTE DCC - MAIN TRACK (100% PRESERVADO)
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
    
    uint16_t d_addr = ((~d >> 4) & 0x07) << 6 | (a & 0x3F);
    uint8_t pair = (d >> 1) & 0x03;
    uint16_t acc_addr = ((d_addr - 1) * 4) + pair + 1;
    uint8_t cmd = d & 0x01;
    
    /* Feedback visual */
    LED_ON();
    led_t = 3;
    
    /* Processa cada uma das 8 saídas */
    process_output(acc_addr, base_addr + 0, cmd, 0);
    process_output(acc_addr, base_addr + 1, cmd, 1);
    process_output(acc_addr, base_addr + 2, cmd, 2);
    process_output(acc_addr, base_addr + 3, cmd, 3);
    process_output(acc_addr, base_addr + 4, cmd, 4);
    process_output(acc_addr, base_addr + 5, cmd, 5);
    process_output(acc_addr, base_addr + 6, cmd, 6);
    process_output(acc_addr, base_addr + 7, cmd, 7);
    
    save_state();
    
    if(acc_addr >= base_addr && acc_addr < base_addr + 8) {
        led_t = 8;
    }
}

/*******************************************************************************
 * ISR INT0 - RECEPÇÃO DCC (100% PRESERVADO)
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
 * ISR TIMER0 - TICK (~50Hz = 20ms) (100% PRESERVADO)
 ******************************************************************************/
ISR(TIMER0_OVF_vect) {
    static uint8_t dv = 0;
    if(++dv >= 78) {
        dv = 0;
        tick = 1;
    }
}

/*******************************************************************************
 * INICIALIZAÇÃO HARDWARE
 ******************************************************************************/
static void hw_init(void) {
    /* CRÍTICO: Desabilita UART PRIMEIRO! */
    UCSRB = 0;
    UCSRC = 0;
    
    /* Saídas */
    OUT_DDR = OUT_ALL;
    OUT_PORT = 0;
    
    /* LED */
    LED_DDR |= (1 << LED_PIN);
    LED_OFF();
    
    /* DCC input */
    DDRD &= ~(1 << DCC_PIN);
    
    /* Switch S1 em PD0 como entrada */
    SW_DDR &= ~(1 << SW_PIN);
    SW_PORT &= ~(1 << SW_PIN);  /* Sem pull-up interno (tem pull-down externo) */
    
    /* Timer0: tick ~50Hz */
    TCCR0A = (1 << WGM01) | (1 << WGM00);
    TCCR0B = (1 << CS01);
    TIMSK |= (1 << TOIE0);
    
    /* Timer1: timestamp DCC */
    TCCR1A = 0;
    TCCR1B = (1 << CS11);
    
    /* INT0: falling edge para DCC */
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
    in_service_mode = 0;
    boot_complete = 0;
    
    sei();
    
    /***************************************************************************
     * BOOT SEQUENCE
     ***************************************************************************/
    
    /* Boot signature: 1 piscada longa (400ms) = Model A */
    LED_ON();
    _delay_ms(400);
    LED_OFF();
    
    /* PERÍODO DE BLOQUEIO: 3 segundos ignorando PD0 */
    for(uint8_t i = 0; i < 30; i++) {
        wdt_reset();
        _delay_ms(100);
    }
    
    boot_complete = 1;
    
    /* Restaura estado das saídas */
    OUT_PORT = outputs_state;
    outputs_hw = outputs_state;
    
    /***************************************************************************
     * MAIN LOOP
     ***************************************************************************/
    for(;;) {
        wdt_reset();
        
        /* Processa DCC PRIMEIRO (crítico!) */
        if(pkt_ok) {
            if(in_service_mode) {
                dcc_service();
            } else {
                dcc_pkt();
            }
            pkt_ok = 0;
        }
        
        /* Verifica switch DEPOIS (não bloqueia DCC) */
        if(!in_service_mode) {
            check_service_mode();
        }
        
        /* Verifica se sai do Service Mode (simplificado) */
        if(in_service_mode && is_switch_pressed()) {
            uint8_t exit_cnt = 0;
            while(is_switch_pressed() && exit_cnt < 20) {
                wdt_reset();
                _delay_ms(100);
                exit_cnt++;
            }
            
            if(exit_cnt >= 20) {
                in_service_mode = 0;
                LED_OFF();
                while(is_switch_pressed()) {
                    wdt_reset();
                    _delay_ms(50);
                }
            }
        }
        
        /* Processamento de tick (efeitos) - só no modo normal (SEM PULSE) */
        if(!in_service_mode && tick) {
            tick = 0;
            
            if(led_t && --led_t == 0) LED_OFF();
            
            blink_tmr++;
            if(blink_tmr >= pulse_time) blink_tmr = 0;
            
            uint8_t blink_on = (blink_tmr < (pulse_time >> 1));
            
            outputs_hw = 0;
            for(uint8_t i = 0; i < 8; i++) {
                if(outputs_state & (1 << i)) {
                    if(out_mode[i] == MODE_BLINK) {
                        if(blink_on) outputs_hw |= (1 << i);
                    } else {
                        outputs_hw |= (1 << i);
                    }
                }
            }
            
            OUT_PORT = outputs_hw;
        }
    }
}
