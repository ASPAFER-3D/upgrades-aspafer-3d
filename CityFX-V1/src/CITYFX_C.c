/*******************************************************************************
 * CITYFX_C - MODELO C (RUA: Sódio + Solda) - OTIMIZADO
 * ATtiny2313A @ 8MHz Internal RC
 * 
 * CONFIGURAÇÃO - MODIFICAR AQUI!
 ******************************************************************************/

#define DEFAULT_ADDR_LOW      1    /* 1-255 */
#define DEFAULT_ADDR_HIGH     0    /* 0-7 */
#define DEFAULT_RAMP_TIME     15   /* Tempo rampa sódio (x20ms) */
#define DEFAULT_WELD_RATE     150  /* Taxa solda (0-255) */

/* EFEITOS: 0=SODIO, 1=SOLDA */
#define DEFAULT_EFFECT_PB0    0
#define DEFAULT_EFFECT_PB1    0
#define DEFAULT_EFFECT_PB2    0
#define DEFAULT_EFFECT_PB3    0
#define DEFAULT_EFFECT_PB4    0
#define DEFAULT_EFFECT_PB5    0
#define DEFAULT_EFFECT_PB6    1
#define DEFAULT_EFFECT_PB7    1

/******************************************************************************/

#define F_CPU 8000000UL
#include <avr/io.h>
#include <avr/interrupt.h>
#include <avr/eeprom.h>
#include <avr/wdt.h>
#include <util/delay.h>

#define LED_ON()    (PORTD |= (1<<PD1))
#define LED_OFF()   (PORTD &= ~(1<<PD1))

#define EE_SIG      2
#define EE_CV       4

static volatile uint16_t dcc_tm;
static volatile uint8_t dcc_pr, dcc_bi, dcc_by, dcc_ln, dcc_st;
static volatile uint8_t pkt[4];
static volatile uint8_t pkt_ok;

static uint16_t my_addr;
static uint8_t outputs_on;
static uint8_t out_fx[8];
static uint8_t out_ph[8];
static uint8_t out_tm[8];
static uint8_t out_pw[8];
static uint8_t cfg_ramp, cfg_weld;
static uint8_t pwm_cnt, rnd_s;
static volatile uint8_t tick, led_t;

static uint8_t eer(uint8_t o) { 
    return eeprom_read_byte((uint8_t*)(uintptr_t)(EE_CV + o)); 
}

static void eew(uint8_t o, uint8_t v) { 
    eeprom_update_byte((uint8_t*)(uintptr_t)(EE_CV + o), v); 
}

static uint8_t rnd(void) {
    rnd_s ^= (rnd_s << 3);
    rnd_s ^= (rnd_s >> 5);
    rnd_s ^= (rnd_s << 4);
    return rnd_s;
}

static void cfg_def(void) {
    eeprom_update_byte((uint8_t*)(uintptr_t)EE_SIG, 'C');
    eeprom_update_byte((uint8_t*)(uintptr_t)(EE_SIG + 1), 'C');
    eew(0, DEFAULT_ADDR_LOW);
    eew(1, DEFAULT_ADDR_HIGH);
    eew(10, DEFAULT_RAMP_TIME);
    eew(11, DEFAULT_WELD_RATE);
    eew(18, DEFAULT_EFFECT_PB0);
    eew(19, DEFAULT_EFFECT_PB1);
    eew(20, DEFAULT_EFFECT_PB2);
    eew(21, DEFAULT_EFFECT_PB3);
    eew(22, DEFAULT_EFFECT_PB4);
    eew(23, DEFAULT_EFFECT_PB5);
    eew(24, DEFAULT_EFFECT_PB6);
    eew(25, DEFAULT_EFFECT_PB7);
    eew(46, 0);
}

static void cfg_ld(void) {
    if(eeprom_read_byte((uint8_t*)(uintptr_t)EE_SIG) != 'C' || 
       eeprom_read_byte((uint8_t*)(uintptr_t)(EE_SIG + 1)) != 'C') {
        cfg_def();
    }
    my_addr = ((eer(1) & 0x07) << 8) | eer(0);
    if(my_addr < 1 || my_addr > 2044) my_addr = 1;
    uint8_t v = eer(10);
    cfg_ramp = (v == 0 || v == 0xFF) ? DEFAULT_RAMP_TIME : v;
    v = eer(11);
    cfg_weld = (v == 0xFF) ? DEFAULT_WELD_RATE : v;
    for(uint8_t i = 0; i < 8; i++) {
        v = eer(18 + i);
        out_fx[i] = (v > 1) ? 0 : v;
    }
    outputs_on = eer(46);
    if(outputs_on == 0xFF) outputs_on = 0;
}

static void start_fx(uint8_t ch) {
    out_tm[ch] = 0;
    if(out_fx[ch] == 0) {
        out_ph[ch] = 0;
        out_pw[ch] = 1;
        out_tm[ch] = cfg_ramp;
    } else {
        out_ph[ch] = 0;
        out_pw[ch] = 0;
        out_tm[ch] = rnd() & 0x1F;
    }
}

static void proc_fx(void) {
    for(uint8_t i = 0; i < 8; i++) {
        if(!(outputs_on & (1 << i))) {
            out_pw[i] = 0;
            continue;
        }
        if(out_fx[i] == 0) {
            /* SODIO */
            if(out_ph[i] < 3) {
                if(out_tm[i] > 0) {
                    out_tm[i]--;
                } else {
                    out_ph[i]++;
                    out_pw[i] = out_ph[i] + 1;
                    if(out_ph[i] < 3) out_tm[i] = cfg_ramp;
                }
            } else {
                out_pw[i] = 3;
            }
        } else {
            /* SOLDA */
            if(out_ph[i] == 0) {
                if(out_tm[i] > 0) {
                    out_tm[i]--;
                    out_pw[i] = 0;
                } else {
                    if(rnd() < cfg_weld) {
                        out_ph[i] = 1;
                        out_tm[i] = (rnd() & 0x1F) + 10;
                    } else {
                        out_tm[i] = (rnd() & 0x0F) + 5;
                    }
                }
            } else {
                if(out_tm[i] > 0) {
                    out_tm[i]--;
                    uint8_t r = rnd();
                    out_pw[i] = (r < 100) ? 3 : (r < 180) ? 2 : (r < 230) ? 1 : 0;
                } else {
                    out_ph[i] = 0;
                    out_tm[i] = (rnd() & 0x3F) + 20;
                    out_pw[i] = 0;
                }
            }
        }
    }
}

static void upd_out(void) {
    uint8_t out = 0;
    for(uint8_t i = 0; i < 8; i++) {
        if(out_pw[i] == 3) {
            out |= (1 << i);
        } else if(out_pw[i] == 2 && pwm_cnt < 2) {
            out |= (1 << i);
        } else if(out_pw[i] == 1 && pwm_cnt < 1) {
            out |= (1 << i);
        }
    }
    PORTB = out;
}

static void dcc_pkt(void) {
    if(dcc_ln < 3) return;
    uint8_t a = pkt[0], d = pkt[1];
    uint8_t x = 0;
    for(uint8_t i = 0; i < dcc_ln; i++) x ^= pkt[i];
    if(x) return;
    if((a & 0xC0) != 0x80) return;
    if((d & 0x80) != 0x80) return;
    uint16_t da = ((~d >> 4) & 0x07) << 6 | (a & 0x3F);
    uint8_t pr = (d >> 1) & 0x03;
    uint16_t acc = ((da - 1) * 4) + pr + 1;
    if(acc != my_addr) return;
    LED_ON();
    led_t = 8;
    if(d & 0x01) {
        outputs_on = 0xFF;
        for(uint8_t i = 0; i < 8; i++) start_fx(i);
    } else {
        outputs_on = 0;
        for(uint8_t i = 0; i < 8; i++) out_pw[i] = 0;
    }
    PORTB = outputs_on ? 0xFF : 0;
    eew(46, outputs_on);
}

ISR(INT0_vect) {
    uint16_t n = TCNT1, w;
    w = (n >= dcc_tm) ? (n - dcc_tm) : ((0xFFFF - dcc_tm) + n + 1);
    dcc_tm = n;
    if(w < 50) return;
    if(w > 500) { dcc_st = 0; dcc_pr = 0; return; }
    uint8_t b = (w < 150) ? 1 : 0;
    switch(dcc_st) {
    case 0:
        if(b) { dcc_pr++; }
        else {
            if(dcc_pr >= 10) { dcc_st = 1; dcc_bi = 0; dcc_by = 0; dcc_ln = 0; }
            dcc_pr = 0;
        }
        break;
    case 1:
        dcc_by = (dcc_by << 1) | b;
        if(++dcc_bi == 8) {
            if(dcc_ln < 4) pkt[dcc_ln++] = dcc_by;
            dcc_bi = 0; dcc_by = 0; dcc_st = 2;
        }
        break;
    case 2:
        if(b) {
            if(dcc_ln >= 3) pkt_ok = 1;
            dcc_st = 0; dcc_pr = 1;
        } else {
            dcc_st = 1; dcc_bi = 0; dcc_by = 0;
        }
        break;
    }
}

ISR(TIMER0_OVF_vect) {
    static uint8_t dv = 0;
    if(++dv >= 78) { dv = 0; tick = 1; }
}

int main(void) {
    cli();
    DDRB = 0xFF; PORTB = 0;
    DDRD |= (1 << PD1); LED_OFF();
    DDRD &= ~(1 << PD2);
    TCCR0A = (1 << WGM01) | (1 << WGM00);
    TCCR0B = (1 << CS01);
    TIMSK |= (1 << TOIE0);
    TCCR1A = 0; TCCR1B = (1 << CS11);
    MCUCR |= (1 << ISC01); MCUCR &= ~(1 << ISC00);
    GIMSK |= (1 << INT0);
    wdt_enable(WDTO_4S);
    cfg_ld();
    dcc_st = 0; pkt_ok = 0; pwm_cnt = 0; rnd_s = 0xAB;
    for(uint8_t i = 0; i < 8; i++) { out_ph[i] = 0; out_tm[i] = 0; out_pw[i] = 0; }
    sei();
    LED_ON(); _delay_ms(150); LED_OFF(); _delay_ms(100);
    LED_ON(); _delay_ms(150); LED_OFF(); _delay_ms(100);
    LED_ON(); _delay_ms(150); LED_OFF();
    if(outputs_on) { for(uint8_t i = 0; i < 8; i++) start_fx(i); }
    for(;;) {
        wdt_reset();
        if(pkt_ok) { dcc_pkt(); pkt_ok = 0; }
        if(tick) {
            tick = 0;
            if(led_t && --led_t == 0) LED_OFF();
            if(++pwm_cnt >= 3) pwm_cnt = 0;
            if(outputs_on) proc_fx();
            upd_out();
            rnd_s ^= (uint8_t)TCNT1;
        }
    }
}
