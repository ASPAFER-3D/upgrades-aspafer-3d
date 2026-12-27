/*******************************************************************************
 * CityFX V4.7.1_A_POM - MODELO A COM POM (OTIMIZADO)
 * ATtiny2313A @ 8MHz Internal RC
 * 
 * POM funcional para CVs 1-80
 * Boot: 1 longa + 4 curtas = V4.7.1_A
 * 
 * CVs:
 *   CV1: Endereço (default 1)
 *   CV9: Endereço high (default 0)  
 *   CV11: Velocidade (default 25)
 *   CV39-46: Modo PB0-PB7 (0=ON-OFF, 1=PULSE, 2=BLINK)
 ******************************************************************************/

#define F_CPU 8000000UL
#include <avr/io.h>
#include <avr/interrupt.h>
#include <avr/eeprom.h>
#include <avr/wdt.h>
#include <util/delay.h>

/* Hardware */
#define LED_ON()    (PORTD |= (1<<PD1))
#define LED_OFF()   (PORTD &= ~(1<<PD1))

/* DCC */
#define BIT_TH      150
#define T_NOISE     50
#define T_GAP       500
#define PRE_MIN     10

/* EEPROM: CV1 = offset 4, etc */
#define EE_SIG      2
#define EE_CV(cv)   (3 + (cv))

/* Variáveis globais */
static volatile uint16_t dcc_tm;
static volatile uint8_t dcc_pr, dcc_bi, dcc_by, dcc_ln, dcc_st;
static volatile uint8_t pkt[6];
static volatile uint8_t pkt_ok;

static uint16_t base_addr;
static uint8_t out_state, out_hw;
static uint8_t out_mode[8];
static uint8_t pulse_t, pulse_cnt[8];
static uint8_t blink_tmr;
static volatile uint8_t tick, led_t;

/* POM */
static uint8_t pom_cv, pom_val, pom_cnt;

/*******************************************************************************
 * EEPROM
 ******************************************************************************/
static uint8_t ee_rd(uint8_t cv) {
    return eeprom_read_byte((uint8_t*)(uintptr_t)(EE_CV(cv)));
}

static void ee_wr(uint8_t cv, uint8_t v) {
    eeprom_update_byte((uint8_t*)(uintptr_t)(EE_CV(cv)), v);
}

/*******************************************************************************
 * CONFIG
 ******************************************************************************/
static void cfg_def(void) {
    eeprom_update_byte((uint8_t*)EE_SIG, 'C');
    eeprom_update_byte((uint8_t*)(EE_SIG+1), 'A');
    ee_wr(1, 1); ee_wr(9, 0); ee_wr(11, 25);
    for(uint8_t i = 0; i < 8; i++) ee_wr(39+i, i % 3);
    ee_wr(47, 0);
}

static void cfg_ld(void) {
    if(eeprom_read_byte((uint8_t*)EE_SIG) != 'C' ||
       eeprom_read_byte((uint8_t*)(EE_SIG+1)) != 'A') cfg_def();
    
    base_addr = ((ee_rd(9) & 0x07) << 8) | ee_rd(1);
    if(base_addr < 1 || base_addr > 2040) base_addr = 1;
    
    uint8_t v = ee_rd(11);
    pulse_t = (v == 0 || v == 0xFF) ? 25 : v;
    
    for(uint8_t i = 0; i < 8; i++) {
        v = ee_rd(39+i);
        out_mode[i] = (v > 2) ? 0 : v;
    }
    
    out_state = ee_rd(47);
    if(out_state == 0xFF) out_state = 0;
}

static void apply_cv(uint8_t cv) {
    if(cv == 1 || cv == 9) {
        base_addr = ((ee_rd(9) & 0x07) << 8) | ee_rd(1);
        if(base_addr < 1 || base_addr > 2040) base_addr = 1;
    } else if(cv == 11) {
        uint8_t v = ee_rd(11);
        pulse_t = (v == 0 || v == 0xFF) ? 25 : v;
    } else if(cv >= 39 && cv <= 46) {
        uint8_t v = ee_rd(cv);
        out_mode[cv-39] = (v > 2) ? 0 : v;
    }
}

/*******************************************************************************
 * ACK VISUAL
 ******************************************************************************/
static void ack_led(void) {
    for(uint8_t i = 0; i < 3; i++) {
        LED_ON(); _delay_ms(50); LED_OFF(); _delay_ms(50);
    }
}

/*******************************************************************************
 * PROCESSA POM
 ******************************************************************************/
static void proc_pom(void) {
    if(dcc_ln < 5 || (pkt[0] & 0xC0) != 0x80) return;
    
    uint8_t x = 0;
    for(uint8_t i = 0; i < dcc_ln; i++) x ^= pkt[i];
    if(x) return;
    
    uint8_t cv = 0, val = 0;
    
    if((pkt[1] & 0x80) == 0) {
        /* Legado: 0AAA11VV VVVVVVVV DDDDDDDD */
        if((pkt[1] & 0x0C) != 0x0C) return;
        cv = (((pkt[1] & 0x03) << 8) | pkt[2]) + 1;
        val = pkt[3];
    } else {
        /* Novo: 1xxx1xx0 1110GGVV VVVVVVVV DDDDDDDD */
        if(dcc_ln < 6) return;
        if((pkt[1] & 0x09) != 0x08) return;
        if((pkt[2] & 0xFC) != 0xEC) return;  /* 1110 11xx = write */
        cv = (((pkt[2] & 0x03) << 8) | pkt[3]) + 1;
        val = pkt[4];
    }
    
    if(cv < 1 || cv > 80) return;
    
    if(cv == pom_cv && val == pom_val) pom_cnt++;
    else { pom_cv = cv; pom_val = val; pom_cnt = 1; }
    
    if(pom_cnt >= 2) {
        ee_wr(cv, val);
        apply_cv(cv);
        ack_led();
        pom_cnt = 0;
    }
}

/*******************************************************************************
 * PROCESSA ACC
 ******************************************************************************/
static void proc_acc(void) {
    uint8_t a = pkt[0], d = pkt[1];
    if((d & 0x80) != 0x80) return;
    
    uint16_t da = ((~d >> 4) & 0x07) << 6 | (a & 0x3F);
    uint8_t pair = (d >> 1) & 0x03;
    uint16_t acc = ((da - 1) * 4) + pair + 1;
    uint8_t cmd = d & 0x01;
    
    LED_ON(); led_t = 3;
    
    for(uint8_t i = 0; i < 8; i++) {
        if(acc == base_addr + i) {
            if(cmd) {
                out_state |= (1 << i);
                if(out_mode[i] == 1) pulse_cnt[i] = pulse_t;
            } else {
                out_state &= ~(1 << i);
                pulse_cnt[i] = 0;
            }
            led_t = 8;
        }
    }
    
    static uint8_t last_sv = 0xFF;
    if(out_state != last_sv) {
        ee_wr(47, out_state);
        last_sv = out_state;
    }
}

/*******************************************************************************
 * DCC PACKET
 ******************************************************************************/
static void dcc_pkt(void) {
    if(dcc_ln < 3) return;
    
    uint8_t x = 0;
    for(uint8_t i = 0; i < dcc_ln; i++) x ^= pkt[i];
    if(x || (pkt[0] & 0xC0) != 0x80) return;
    
    if(dcc_ln >= 5) proc_pom();
    else proc_acc();
}

/*******************************************************************************
 * ISR INT0
 ******************************************************************************/
ISR(INT0_vect) {
    uint16_t n = TCNT1, w;
    w = (n >= dcc_tm) ? (n - dcc_tm) : ((0xFFFF - dcc_tm) + n + 1);
    dcc_tm = n;
    
    if(w < T_NOISE) return;
    if(w > T_GAP) { dcc_st = 0; dcc_pr = 0; return; }
    
    uint8_t b = (w < BIT_TH) ? 1 : 0;
    
    if(dcc_st == 0) {
        if(b) dcc_pr++; 
        else { if(dcc_pr >= PRE_MIN) { dcc_st = 1; dcc_bi = dcc_by = dcc_ln = 0; } dcc_pr = 0; }
    } else if(dcc_st == 1) {
        dcc_by = (dcc_by << 1) | b;
        if(++dcc_bi == 8) { if(dcc_ln < 6) pkt[dcc_ln++] = dcc_by; dcc_bi = dcc_by = 0; dcc_st = 2; }
    } else {
        if(b) { if(dcc_ln >= 3) pkt_ok = 1; dcc_st = 0; dcc_pr = 1; }
        else { dcc_st = 1; dcc_bi = dcc_by = 0; }
    }
}

/*******************************************************************************
 * ISR TIMER0
 ******************************************************************************/
ISR(TIMER0_OVF_vect) {
    static uint8_t dv = 0;
    if(++dv >= 78) { dv = 0; tick = 1; }
}

/*******************************************************************************
 * MAIN
 ******************************************************************************/
int main(void) {
    cli();
    
    DDRB = 0xFF; PORTB = 0;
    DDRD |= (1<<PD1); LED_OFF();
    DDRD &= ~(1<<PD2);
    
    TCCR0A = 0x03; TCCR0B = 0x02;
    TIMSK |= (1<<TOIE0);
    TCCR1B = (1<<CS11);
    MCUCR = (MCUCR | (1<<ISC01)) & ~(1<<ISC00);
    GIMSK |= (1<<INT0);
    
    wdt_enable(WDTO_4S);
    cfg_ld();
    
    dcc_st = pkt_ok = blink_tmr = pom_cnt = 0;
    for(uint8_t i = 0; i < 8; i++) pulse_cnt[i] = 0;
    
    sei();
    
    /* Boot: 1 longa + 4 curtas */
    LED_ON(); _delay_ms(400); LED_OFF(); _delay_ms(100);
    for(uint8_t i = 0; i < 4; i++) { LED_ON(); _delay_ms(100); LED_OFF(); _delay_ms(100); }
    
    PORTB = out_state; out_hw = out_state;
    
    for(;;) {
        wdt_reset();
        
        if(pkt_ok) { dcc_pkt(); pkt_ok = 0; }
        
        if(tick) {
            tick = 0;
            if(led_t && --led_t == 0) LED_OFF();
            
            if(++blink_tmr >= pulse_t) blink_tmr = 0;
            uint8_t bl_on = (blink_tmr < (pulse_t >> 1));
            
            out_hw = 0;
            for(uint8_t i = 0; i < 8; i++) {
                if(out_state & (1<<i)) {
                    if(out_mode[i] == 2) { if(bl_on) out_hw |= (1<<i); }
                    else out_hw |= (1<<i);
                }
                if(out_mode[i] == 1 && pulse_cnt[i] > 0) {
                    if(--pulse_cnt[i] == 0) {
                        out_state &= ~(1<<i);
                        ee_wr(47, out_state);
                    }
                }
            }
            PORTB = out_hw;
        }
    }
}
