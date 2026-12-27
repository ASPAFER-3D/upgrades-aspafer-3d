/*******************************************************************************
 * CityFX V4.7.1_B_POM - MODELO B COM POM (OTIMIZADO)
 * ATtiny2313A @ 8MHz Internal RC
 * 
 * POM funcional para CVs 1-80
 * Boot: 2 longas + 4 curtas = V4.7.1_B
 * 
 * CVs:
 *   CV1: Endereço (default 1)
 *   CV9: Endereço high (default 0)
 *   CV11: Velocidade (default 25)
 *   CV12: Intensidade (default 200)
 *   CV13: Flicker (default 50)
 *   CV19-26: Efeito PB0-PB7 (0=SODIO, 1=FLUOR, 2=SOLDA, 3=RANDOM)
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

/* EEPROM */
#define EE_SIG      2
#define EE_CV(cv)   (3 + (cv))

/* Variáveis */
static volatile uint16_t dcc_tm;
static volatile uint8_t dcc_pr, dcc_bi, dcc_by, dcc_ln, dcc_st;
static volatile uint8_t pkt[6];
static volatile uint8_t pkt_ok;

static uint16_t my_addr;
static uint8_t out_on;
static uint8_t out_fx[8], out_ph[8], out_tm[8], out_pwm[8];
static uint8_t cfg_spd, cfg_flk;
static uint8_t pwm_cnt, rnd_s;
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
 * RANDOM
 ******************************************************************************/
static uint8_t rnd(void) {
    rnd_s ^= (rnd_s << 3);
    rnd_s ^= (rnd_s >> 5);
    rnd_s ^= (rnd_s << 4);
    return rnd_s;
}

/*******************************************************************************
 * CONFIG
 ******************************************************************************/
static void cfg_def(void) {
    eeprom_update_byte((uint8_t*)EE_SIG, 'C');
    eeprom_update_byte((uint8_t*)(EE_SIG+1), 'G');
    ee_wr(1, 1); ee_wr(9, 0); ee_wr(11, 25); ee_wr(12, 200); ee_wr(13, 50);
    for(uint8_t i = 0; i < 8; i++) ee_wr(19+i, i & 3);
    ee_wr(47, 0);
}

static void cfg_ld(void) {
    if(eeprom_read_byte((uint8_t*)EE_SIG) != 'C' ||
       eeprom_read_byte((uint8_t*)(EE_SIG+1)) != 'G') cfg_def();
    
    my_addr = ((ee_rd(9) & 0x07) << 8) | ee_rd(1);
    if(my_addr < 1 || my_addr > 2044) my_addr = 1;
    
    uint8_t v = ee_rd(11);
    cfg_spd = (v == 0 || v == 0xFF) ? 25 : v;
    v = ee_rd(13);
    cfg_flk = (v == 0 || v == 0xFF) ? 50 : v;
    
    for(uint8_t i = 0; i < 8; i++) {
        v = ee_rd(19+i);
        out_fx[i] = (v > 3) ? 0 : v;
    }
    
    out_on = ee_rd(47);
    if(out_on == 0xFF) out_on = 0;
}

static void apply_cv(uint8_t cv) {
    if(cv == 1 || cv == 9) {
        my_addr = ((ee_rd(9) & 0x07) << 8) | ee_rd(1);
        if(my_addr < 1 || my_addr > 2044) my_addr = 1;
    } else if(cv == 11) {
        uint8_t v = ee_rd(11);
        cfg_spd = (v == 0 || v == 0xFF) ? 25 : v;
    } else if(cv == 13) {
        uint8_t v = ee_rd(13);
        cfg_flk = (v == 0 || v == 0xFF) ? 50 : v;
    } else if(cv >= 19 && cv <= 26) {
        uint8_t v = ee_rd(cv);
        out_fx[cv-19] = (v > 3) ? 0 : v;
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
 * INICIA EFEITO
 ******************************************************************************/
static void start_fx(uint8_t ch) {
    out_ph[ch] = out_tm[ch] = out_pwm[ch] = 0;
    if(out_fx[ch] == 1) { out_ph[ch] = 1; out_tm[ch] = 3; }
    else if(out_fx[ch] == 3) out_tm[ch] = (rnd() & 0x7F) + 20;
}

/*******************************************************************************
 * PROCESSA EFEITOS
 ******************************************************************************/
static void proc_fx(void) {
    for(uint8_t i = 0; i < 8; i++) {
        if(!(out_on & (1<<i))) { out_pwm[i] = 0; continue; }
        
        switch(out_fx[i]) {
        case 0: /* SODIO */
            if(out_pwm[i] < 3) {
                if(++out_tm[i] >= cfg_spd) { out_tm[i] = 0; out_pwm[i]++; }
            }
            break;
        case 1: /* FLUOR */
            if(out_ph[i] == 1) {
                if(--out_tm[i] == 0) { out_ph[i] = 2; out_pwm[i] = 3; }
                else out_pwm[i] = (out_tm[i] & 1) ? 3 : 0;
            } else {
                out_pwm[i] = (rnd() < 5) ? ((rnd() & 1) ? 2 : 3) : 3;
            }
            break;
        case 2: /* SOLDA */
            out_pwm[i] = (rnd() < cfg_flk) ? ((rnd() & 1) ? 3 : 0) : ((rnd() < 128) ? 2 : 0);
            break;
        case 3: /* RANDOM */
            if(out_tm[i] > 0) out_tm[i]--;
            else { out_ph[i] ^= 1; out_tm[i] = (rnd() & 0x7F) + 20; }
            out_pwm[i] = out_ph[i] ? 3 : 0;
            break;
        }
    }
}

/*******************************************************************************
 * ATUALIZA SAIDAS
 ******************************************************************************/
static void upd_out(void) {
    uint8_t out = 0;
    for(uint8_t i = 0; i < 8; i++) {
        if(out_pwm[i] == 3) out |= (1<<i);
        else if(out_pwm[i] == 2 && pwm_cnt < 2) out |= (1<<i);
        else if(out_pwm[i] == 1 && pwm_cnt < 1) out |= (1<<i);
    }
    PORTB = out;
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
        if((pkt[1] & 0x0C) != 0x0C) return;
        cv = (((pkt[1] & 0x03) << 8) | pkt[2]) + 1;
        val = pkt[3];
    } else {
        if(dcc_ln < 6) return;
        if((pkt[1] & 0x09) != 0x08) return;
        if((pkt[2] & 0xFC) != 0xEC) return;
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
    
    if(acc != my_addr) return;
    
    LED_ON(); led_t = 8;
    
    if(d & 0x01) {
        out_on = 0xFF;
        for(uint8_t i = 0; i < 8; i++) start_fx(i);
    } else {
        out_on = 0;
        for(uint8_t i = 0; i < 8; i++) out_pwm[i] = 0;
    }
    
    PORTB = out_on ? 0xFF : 0;
    
    static uint8_t last_sv = 0xFF;
    if(out_on != last_sv) { ee_wr(47, out_on); last_sv = out_on; }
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
    
    dcc_st = pkt_ok = pwm_cnt = pom_cnt = 0;
    rnd_s = 0xAB;
    for(uint8_t i = 0; i < 8; i++) { out_ph[i] = out_tm[i] = out_pwm[i] = 0; }
    
    sei();
    
    /* Boot: 2 longas + 4 curtas */
    LED_ON(); _delay_ms(400); LED_OFF(); _delay_ms(200);
    LED_ON(); _delay_ms(400); LED_OFF(); _delay_ms(200);
    for(uint8_t i = 0; i < 4; i++) { LED_ON(); _delay_ms(100); LED_OFF(); _delay_ms(100); }
    
    if(out_on) for(uint8_t i = 0; i < 8; i++) start_fx(i);
    
    for(;;) {
        wdt_reset();
        
        if(pkt_ok) { dcc_pkt(); pkt_ok = 0; }
        
        if(tick) {
            tick = 0;
            if(led_t && --led_t == 0) LED_OFF();
            
            if(++pwm_cnt >= 3) pwm_cnt = 0;
            if(out_on) proc_fx();
            upd_out();
            rnd_s ^= (uint8_t)TCNT1;
        }
    }
}
