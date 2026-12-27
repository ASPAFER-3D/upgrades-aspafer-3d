/*******************************************************************************
 * CityFX V4.4.9_A_TESTE - MODELO A SEM SERVICE MODE (TESTE)
 * ATtiny2313A @ 8MHz Internal RC
 * 
 * ⚠️ VERSÃO DE TESTE: Service Mode DESABILITADO
 *   - Para testar se Main Track funciona sem Service Mode
 *   - Se funcionar, o problema é a lógica do Service Mode
 * 
 * BASEADO EM: V4.4.9_A (corrigido is_switch_pressed)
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
 * EEPROM LAYOUT
 ******************************************************************************/
#define EE_SIG      2
#define EE_CV       4

#define CV_ADDR_L   0       /* CV513 - Endereço low */
#define CV_ADDR_H   1       /* CV514 - Endereço high */
#define CV_SPEED    10      /* CV523 - Velocidade */
#define CV_MODE     40      /* CV551-558 - Modo por saída */
#define CV_STATE    46      /* Estado das saídas */

/*******************************************************************************
 * VARIÁVEIS GLOBAIS
 ******************************************************************************/
static uint8_t dcc_ln, dcc_cnt;
static uint8_t pkt[6];
static volatile uint8_t dcc_st, pkt_ok;

static uint16_t base_addr;
static uint8_t outputs_state, outputs_hw;
static uint8_t out_mode[8];
static uint8_t pulse_time;
static uint16_t blink_tmr;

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
 * CONFIGURAÇÃO DEFAULT
 ******************************************************************************/
static void cfg_def(void) {
    eeprom_update_byte((uint8_t*)(uintptr_t)EE_SIG, 'C');
    eeprom_update_byte((uint8_t*)(uintptr_t)(EE_SIG + 1), 'A');
    
    eew(CV_ADDR_L, 1);
    eew(CV_ADDR_H, 0);
    eew(CV_SPEED, 25);
    
    uint8_t def_modes[8] = {0, 1, 2, 0, 1, 2, 0, 1};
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
    
    uint8_t v = eer(CV_SPEED);
    pulse_time = (v == 0 || v == 0xFF) ? 25 : v;
    
    for(uint8_t i = 0; i < 8; i++) {
        v = eer(CV_MODE + i);
        out_mode[i] = (v > 2) ? 0 : v;
    }
    
    outputs_state = eer(CV_STATE);
    if(outputs_state == 0xFF) outputs_state = 0;
}

/*******************************************************************************
 * SALVA ESTADO
 ******************************************************************************/
static void save_state(void) {
    static uint8_t last_saved = 0xFF;
    if(outputs_state != last_saved) {
        eew(CV_STATE, outputs_state);
        last_saved = outputs_state;
    }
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
    
    LED_ON();
    led_t = 3;
    
    uint16_t al = a & 0x3F;
    uint16_t ah = ((~d) >> 4) & 0x07;
    uint16_t d_addr = (ah << 6) | al;
    
    uint8_t pair = (d >> 1) & 0x03;
    uint8_t bit_idx = pair * 2 + ((d & 0x01) ? 1 : 0);
    
    if(d_addr == base_addr + bit_idx) {
        uint8_t output_idx = bit_idx;
        
        if(d & 0x08) {
            outputs_state |= (1 << output_idx);
        } else {
            outputs_state &= ~(1 << output_idx);
        }
        
        save_state();
    }
}

/*******************************************************************************
 * INTERRUPT DCC RECEPTION (INT0)
 ******************************************************************************/
ISR(INT0_vect) {
    uint16_t t = TCNT1;
    TCNT1 = 0;
    
    if(dcc_st == ST_PRE) {
        if(t > PRE_MIN) {
            dcc_st = ST_DATA;
            dcc_ln = 0;
            dcc_cnt = 0;
        }
    } else if(dcc_st == ST_DATA) {
        if(t < BIT_THRESHOLD) {
            dcc_cnt++;
        } else {
            uint8_t bit = (dcc_cnt > 5);
            if(dcc_ln < 6) {
                pkt[dcc_ln] = (pkt[dcc_ln] << 1) | bit;
            }
            dcc_cnt = 1;
            if(++dcc_ln >= 6 || (dcc_ln >= 3 && (pkt[dcc_ln-1] & 0x80))) {
                dcc_st = ST_END;
            }
        }
    } else {
        if(t > T_GAP) {
            if(dcc_ln >= 3) pkt_ok = 1;
            dcc_st = ST_PRE;
        }
    }
}

/*******************************************************************************
 * INTERRUPT TIMER0 (TICK)
 ******************************************************************************/
ISR(TIMER0_OVF_vect) {
    tick = 1;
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
    PORTD &= ~(1 << DCC_PIN);
    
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
    
    sei();
    
    /* Boot signature: 1 piscada longa (400ms) = Model A */
    LED_ON();
    _delay_ms(400);
    LED_OFF();
    
    OUT_PORT = outputs_state;
    outputs_hw = outputs_state;
    
    /***************************************************************************
     * MAIN LOOP - SEM SERVICE MODE (TESTE)
     ***************************************************************************/
    for(;;) {
        wdt_reset();
        
        /* ⚠️ TESTE: Service Mode DESABILITADO */
        /*
        if(!in_service_mode) {
            check_service_mode();
        }
        */
        
        if(pkt_ok) {
            /* ⚠️ TESTE: SEMPRE processa Main Track */
            dcc_pkt();
            pkt_ok = 0;
        }
        
        /* ⚠️ TESTE: Service Mode DESABILITADO */
        /*
        if(in_service_mode && is_switch_pressed()) {
            // ... código de saída ...
        }
        */
        
        /* Processamento de tick (efeitos) */
        if(tick) {
            tick = 0;
            
            if(led_t && --led_t == 0) LED_OFF();
            
            blink_tmr++;
            if(blink_tmr >= pulse_time) blink_tmr = 0;
            
            uint8_t blink_on = (blink_tmr < (pulse_time >> 1));
            
            outputs_hw = 0;
            for(uint8_t i = 0; i < 8; i++) {
                if(outputs_state & (1 << i)) {
                    if(out_mode[i] == 2) {  /* MODE_BLINK */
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
