/*******************************************************************************
 * CityFX V4.6_A_BASE - MODELO A COM DETECÇÃO POM (TESTE)
 * ATtiny2313A @ 8MHz Internal RC
 * 
 * BASEADO EM: V4.5_A_BASE (testado e funcionando perfeitamente)
 * 
 * PROPÓSITO: Versão de TESTE - Detecção de POM (Programming on Main)
 *   - DETECÇÃO de pacotes POM (não grava ainda)
 *   - Switch S1 (PD0) por 6 segundos = Modo Programação
 *   - LED acende fixo = Modo Programação
 *   - LED pisca 3x = POM detectado
 *   - S1 novamente = Sai do modo programação
 * 
 * FUNCIONAMENTO MAIN TRACK (igual V4.5_A_BASE - 100% PRESERVADO):
 *   - ACC1 a ACC8 controlam PB0 a PB7 individualmente
 *   - F1 = Liga saída, F2 = Desliga saída
 *   - Endereço base em EEPROM CV513 (default 1)
 *   - Estado das saídas salvo em EEPROM
 * 
 * Boot: 1 piscada longa + 2 curtas = V4.6_A_BASE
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
 * MODOS DE OPERAÇÃO
 ******************************************************************************/
#define MODE_ONOFF  0
#define MODE_PULSE  1
#define MODE_BLINK  2

/*******************************************************************************
 * POM / SWITCH
 ******************************************************************************/
#define LONG_PRESS_MS    6000
#define EXIT_PRESS_MS    2000
#define PRESS_CHECK_MS   100
#define SWITCH_CHECK_CNT 100

/*******************************************************************************
 * EEPROM LAYOUT
 * CV513 = offset 0, CV514 = offset 1, etc.
 ******************************************************************************/
#define EE_SIG      2
#define EE_CV       4

#define CV_ADDR_L   0       /* CV513 - Endereço low */
#define CV_ADDR_H   1       /* CV514 - Endereço high */
#define CV_PULSE_T  10      /* CV523 - Velocidade efeitos (x20ms) */
#define CV_MODE     38      /* CV551-558 - Modo por saída (offset 38-45) */
#define CV_STATE    46      /* Estado das saídas */

/*******************************************************************************
 * VARIÁVEIS GLOBAIS
 ******************************************************************************/
static volatile uint16_t dcc_tm;
static volatile uint8_t dcc_pr, dcc_bi, dcc_by, dcc_ln, dcc_st;
static volatile uint8_t pkt[5];  /* Buffer aumentado para POM (5 bytes) */
static volatile uint8_t pkt_ok;

static uint16_t base_addr;
static uint8_t outputs_state;   /* Estado lógico (ligado/desligado) */
static uint8_t outputs_hw;      /* Estado real do hardware (para BLINK) */
static uint8_t out_mode[8];
static uint8_t pulse_time;
static uint8_t pulse_cnt[8];
static uint8_t blink_tmr;       /* Timer global para BLINK */
static volatile uint8_t tick, led_t;
static uint8_t in_program_mode;  /* 0=Normal, 1=Programação */
static uint8_t switch_check_cnt; /* Contador para verificação periódica do switch */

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
 * CONFIGURAÇÃO DEFAULT - MODELO A
 * Defaults: 0, 1, 2, 0, 1, 2, 0, 1
 ******************************************************************************/
static void cfg_def(void) {
    eeprom_update_byte((uint8_t*)(uintptr_t)EE_SIG, 'C');
    eeprom_update_byte((uint8_t*)(uintptr_t)(EE_SIG + 1), 'A');
    
    eew(CV_ADDR_L, 1);      /* CV513 = 1 */
    eew(CV_ADDR_H, 0);      /* CV514 = 0 */
    eew(CV_PULSE_T, 25);    /* CV523 = 25 (velocidade efeitos) */
    
    /* CV551-558: Modo por saída - 0,1,2,0,1,2,0,1 */
    eew(CV_MODE + 0, MODE_ONOFF);   /* CV551 - PB0 = ON-OFF */
    eew(CV_MODE + 1, MODE_PULSE);   /* CV552 - PB1 = PULSE */
    eew(CV_MODE + 2, MODE_BLINK);   /* CV553 - PB2 = BLINK */
    eew(CV_MODE + 3, MODE_ONOFF);   /* CV554 - PB3 = ON-OFF */
    eew(CV_MODE + 4, MODE_PULSE);   /* CV555 - PB4 = PULSE */
    eew(CV_MODE + 5, MODE_BLINK);   /* CV556 - PB5 = BLINK */
    eew(CV_MODE + 6, MODE_ONOFF);   /* CV557 - PB6 = ON-OFF */
    eew(CV_MODE + 7, MODE_PULSE);   /* CV558 - PB7 = PULSE */
    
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
        out_mode[i] = (v > 2) ? MODE_ONOFF : v;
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
 * ACK VISUAL - 3 piscadas rápidas
 ******************************************************************************/
static void ack_visual(void) {
    for(uint8_t i = 0; i < 3; i++) {
        LED_OFF(); _delay_ms(60);
        LED_ON();  _delay_ms(60);
    }
}

/*******************************************************************************
 * PROCESSA SAÍDA INDIVIDUAL
 ******************************************************************************/
static void process_output(uint16_t acc_addr, uint16_t target_addr, uint8_t cmd, uint8_t bit_num) {
    if(acc_addr == target_addr) {
        if(cmd) {
            /* Liga saída */
            outputs_state |= (1 << bit_num);
            
            /* Se modo PULSE, inicia contagem */
            if(out_mode[bit_num] == MODE_PULSE) {
                pulse_cnt[bit_num] = pulse_time;
            }
        } else {
            /* Desliga saída */
            outputs_state &= ~(1 << bit_num);
            pulse_cnt[bit_num] = 0;
        }
    }
}

/*******************************************************************************
 * VERIFICA SE SWITCH ESTÁ PRESSIONADO (COM DEBOUNCE)
 ******************************************************************************/
static uint8_t is_switch_pressed(void) {
    for(uint8_t i = 0; i < 5; i++) {
        if(!(SW_PINR & (1 << SW_PIN))) return 0;
        _delay_ms(40);
    }
    return 1;
}

/*******************************************************************************
 * DETECÇÃO DE PACOTE POM (NMRA S-9.2.1)
 * Formato: 10AAAAAA 0 1ĀĀĀ1AA0 0 1110GGVV 0 VVVVVVVV 0 DDDDDDDD 0 EEEEEEEE 1
 ******************************************************************************/
static uint8_t is_pom_packet(void) {
    if(dcc_ln < 5) return 0;  /* POM tem 5 bytes */
    
    /* Verifica checksum XOR */
    uint8_t x = 0;
    for(uint8_t i = 0; i < 5; i++) x ^= pkt[i];
    if(x) return 0;
    
    /* Byte 1: Accessory (10AAAAAA) */
    if((pkt[0] & 0xC0) != 0x80) return 0;
    
    /* Byte 2: POM flag (1ĀĀĀ1AA0) - bit3=1 indica POM */
    if((pkt[1] & 0x89) != 0x88) return 0;
    
    /* Byte 3: Instrução CV Write (1110GGVV) - GG=11 = Write byte */
    if((pkt[2] & 0xFC) != 0xEC) return 0;
    
    return 1;
}

/*******************************************************************************
 * PROCESSA POM (TESTE - APENAS ACK VISUAL)
 ******************************************************************************/
static void process_pom_test(void) {
    /* ACK visual */
    ack_visual();
}

/*******************************************************************************
 * VERIFICA SWITCH PARA ENTRAR/SAIR DO MODO PROGRAMAÇÃO
 ******************************************************************************/
static void check_switch(void) {
    if(!is_switch_pressed()) return;
    
    uint16_t press_time = 0;
    uint16_t threshold = in_program_mode ? EXIT_PRESS_MS : LONG_PRESS_MS;
    
    while(is_switch_pressed()) {
        wdt_reset();
        _delay_ms(PRESS_CHECK_MS);
        press_time += PRESS_CHECK_MS;
        
        if(press_time >= threshold) {
            if(in_program_mode) {
                /* Sai do modo programação */
                in_program_mode = 0;
                LED_OFF();
            } else {
                /* Entra no modo programação */
                in_program_mode = 1;
                led_t = 0;
                LED_ON();
            }
            
            /* Aguarda soltar o switch */
            while(is_switch_pressed()) {
                wdt_reset();
                _delay_ms(50);
            }
            return;
        }
    }
}

/*******************************************************************************
 * PROCESSAMENTO DE PACOTE DCC (MAIN TRACK)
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
    
    /*
     * CÁLCULO EXATO DO GEMINI v2.1.6 (QUE FUNCIONOU!)
     * SEM FILTRO DE ACTIVATE!
     */
    uint16_t d_addr = ((~d >> 4) & 0x07) << 6 | (a & 0x3F);
    uint8_t pair = (d >> 1) & 0x03;
    uint16_t acc_addr = ((d_addr - 1) * 4) + pair + 1;
    
    /* Comando ON/OFF = Bit R (bit 0) */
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
    
    /* Salva estado */
    save_state();
    
    /* Feedback estendido */
    if(acc_addr >= base_addr && acc_addr < base_addr + 8) {
        led_t = 8;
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
            if(dcc_ln < 5) pkt[dcc_ln++] = dcc_by;  /* Buffer aumentado para POM */
            dcc_bi = 0;
            dcc_by = 0;
            dcc_st = ST_END;
        }
        break;
        
    case ST_END:
        if(b == 1) {
            if(dcc_ln >= 3) pkt_ok = 1;  /* Aceita pacotes de 3 bytes (ACC) ou 5 bytes (POM) */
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
    
    DDRD &= ~((1 << DCC_PIN) | (1 << SW_PIN));
    PORTD &= ~((1 << DCC_PIN) | (1 << SW_PIN));
    
    /* Desabilita UART */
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
    led_t = 0;
    in_program_mode = 0;
    switch_check_cnt = 0;
    
    for(uint8_t i = 0; i < 8; i++) {
        pulse_cnt[i] = 0;
    }
    
    sei();
    
    /* Boot: 1 piscada longa + 2 curtas = V4.6_A_BASE */
    LED_ON(); _delay_ms(400); LED_OFF(); _delay_ms(100);
    LED_ON(); _delay_ms(100); LED_OFF(); _delay_ms(100);
    LED_ON(); _delay_ms(100); LED_OFF();
    
    OUT_PORT = outputs_state;
    outputs_hw = outputs_state;
    
    for(;;) {
        wdt_reset();
        
        /* Processa pacote DCC */
        if(pkt_ok) {
            if(in_program_mode) {
                /* Modo programação: verifica POM */
                if(is_pom_packet()) {
                    process_pom_test();
                }
            } else {
                /* Modo normal: processa DCC */
                dcc_pkt();
            }
            pkt_ok = 0;
        }
        
        /* Verifica switch periodicamente */
        if(++switch_check_cnt >= SWITCH_CHECK_CNT) {
            switch_check_cnt = 0;
            check_switch();
        }
        
        /* Processa tick */
        if(tick) {
            tick = 0;
            
            /* LED timeout (sempre processa, mesmo no modo programação) */
            if(led_t && --led_t == 0) LED_OFF();
            
            if(!in_program_mode) {
                
                /* Timer global para BLINK */
                blink_tmr++;
                if(blink_tmr >= pulse_time) blink_tmr = 0;
                
                /* Estado BLINK: ON na primeira metade, OFF na segunda */
                uint8_t blink_on = (blink_tmr < (pulse_time >> 1));
                
                /* Monta estado do hardware */
                outputs_hw = 0;
                for(uint8_t i = 0; i < 8; i++) {
                    if(outputs_state & (1 << i)) {
                        /* Saída está logicamente ligada */
                        if(out_mode[i] == MODE_BLINK) {
                            /* BLINK: depende do timer */
                            if(blink_on) outputs_hw |= (1 << i);
                        } else {
                            /* ON-OFF ou PULSE: sempre ligado */
                            outputs_hw |= (1 << i);
                        }
                    }
                    
                    /* Processa PULSE */
                    if(out_mode[i] == MODE_PULSE && pulse_cnt[i] > 0) {
                        pulse_cnt[i]--;
                        if(pulse_cnt[i] == 0) {
                            outputs_state &= ~(1 << i);
                            save_state();
                        }
                    }
                }
                
                /* Atualiza hardware */
                OUT_PORT = outputs_hw;
            }
        }
    }
}
