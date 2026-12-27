/*******************************************************************************
 * CityFX V4.3.6_A - MODELO A + SERVICE MODE (REVISÃO 2)
 * ATtiny2313A @ 8MHz Internal RC
 * * CORREÇÃO: Filtro de estabilização no PD0 para evitar ativação falsa do Service Mode.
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
#define SW_PIN      PD0     /* Switch S1 (Pull-down externo 10k) */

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
 * EEPROM LAYOUT
 ******************************************************************************/
#define EE_SIG      2
#define EE_CV       4
#define CV_BASE_NUM 513

#define CV_ADDR_L   0
#define CV_ADDR_H   1
#define CV_PULSE_T  10
#define CV_MODE     38
#define CV_STATE    46

/*******************************************************************************
 * VARIÁVEIS GLOBAIS
 ******************************************************************************/
static volatile uint16_t dcc_tm;
static volatile uint8_t dcc_pr, dcc_bi, dcc_by, dcc_ln, dcc_st;
static volatile uint8_t pkt[4];
static volatile uint8_t pkt_ok;

static uint8_t in_service_mode = 0;
static uint16_t base_addr;
static uint8_t outputs_state;
static uint8_t outputs_hw;
static uint8_t out_mode[8];
static uint8_t pulse_time;
static uint8_t pulse_cnt[8];
static uint8_t blink_tmr;
static volatile uint8_t tick, led_t;

/*******************************************************************************
 * FUNÇÕES AUXILIARES
 ******************************************************************************/
static uint8_t eer(uint8_t o) { 
    return eeprom_read_byte((uint8_t*)(uintptr_t)(EE_CV + o)); 
}

static void eew(uint8_t o, uint8_t v) { 
    eeprom_update_byte((uint8_t*)(uintptr_t)(EE_CV + o), v); 
}

static void ack_visual(void) {
    for(uint8_t i = 0; i < 3; i++) {
        LED_OFF(); _delay_ms(80);
        LED_ON();  _delay_ms(80);
    }
    LED_ON();
}

static void cfg_def(void) {
    eeprom_update_byte((uint8_t*)(uintptr_t)EE_SIG, 'C');
    eeprom_update_byte((uint8_t*)(uintptr_t)(EE_SIG + 1), 'A');
    eew(CV_ADDR_L, 1);
    eew(CV_ADDR_H, 0);
    eew(CV_PULSE_T, 25);
    for(uint8_t i=0; i<8; i++) eew(CV_MODE + i, (i % 3));
    eew(CV_STATE, 0);
}

static void cfg_ld(void) {
    if(eeprom_read_byte((uint8_t*)(uintptr_t)EE_SIG) != 'C' || 
       eeprom_read_byte((uint8_t*)(uintptr_t)(EE_SIG + 1)) != 'A') {
        cfg_def();
    }
    base_addr = ((eer(CV_ADDR_H) & 0x07) << 8) | eer(CV_ADDR_L);
    if(base_addr < 1) base_addr = 1;
    pulse_time = eer(CV_PULSE_T);
    if(pulse_time == 0 || pulse_time == 0xFF) pulse_time = 25;
    for(uint8_t i = 0; i < 8; i++) {
        out_mode[i] = eer(CV_MODE + i);
        if(out_mode[i] > 2) out_mode[i] = MODE_ONOFF;
    }
    outputs_state = eer(CV_STATE);
}

static void save_state(void) {
    static uint8_t last_s = 0xFF;
    if(outputs_state != last_s) {
        eew(CV_STATE, outputs_state);
        last_s = outputs_state;
    }
}

/*******************************************************************************
 * LÓGICA DCC SERVICE (DIRECT MODE)
 ******************************************************************************/
static void dcc_service(void) {
    uint8_t x = 0;
    for(uint8_t i = 0; i < dcc_ln; i++) x ^= pkt[i];
    if(x) return;

    if ((pkt[0] & 0xF0) == 0x70) {
        uint8_t cmd = (pkt[0] >> 2) & 0x03;
        uint16_t cv = (((pkt[0] & 0x03) << 8) | pkt[1]) + 1;
        uint8_t data = pkt[2];

        if (cmd == 0x03 && cv >= CV_BASE_NUM) {
            uint16_t offset = cv - CV_BASE_NUM;
            if (offset < 64) {
                eew((uint8_t)offset, data);
                ack_visual();
            }
        }
    }
}

/*******************************************************************************
 * LÓGICA DCC OPERAÇÃO (ACESSÓRIOS)
 ******************************************************************************/
static void process_output(uint16_t acc, uint16_t target, uint8_t cmd, uint8_t bit) {
    if(acc == target) {
        if(cmd) {
            outputs_state |= (1 << bit);
            if(out_mode[bit] == MODE_PULSE) pulse_cnt[bit] = pulse_time;
        } else {
            outputs_state &= ~(1 << bit);
            pulse_cnt[bit] = 0;
        }
    }
}

static void dcc_pkt(void) {
    if(dcc_ln < 3) return;
    uint8_t x = 0;
    for(uint8_t i = 0; i < dcc_ln; i++) x ^= pkt[i];
    if(x) return;
    
    if((pkt[0] & 0xC0) != 0x80 || (pkt[1] & 0x80) != 0x80) return;
    
    uint16_t d_addr = ((~pkt[1] >> 4) & 0x07) << 6 | (pkt[0] & 0x3F);
    uint8_t pair = (pkt[1] >> 1) & 0x03;
    uint16_t acc_addr = ((d_addr - 1) * 4) + pair + 1;
    uint8_t cmd = pkt[1] & 0x01;
    
    LED_ON(); led_t = 3;
    
    for(uint8_t i=0; i<8; i++) process_output(acc_addr, base_addr + i, cmd, i);
    save_state();
    if(acc_addr >= base_addr && acc_addr < base_addr + 8) led_t = 8;
}

/*******************************************************************************
 * INTERRUPÇÕES
 ******************************************************************************/
ISR(INT0_vect) {
    uint16_t n = TCNT1, w;
    w = (n >= dcc_tm) ? (n - dcc_tm) : ((0xFFFF - dcc_tm) + n + 1);
    dcc_tm = n;
    if(w < T_NOISE) return;
    if(w > T_GAP) { dcc_st = ST_PRE; dcc_pr = 0; return; }
    uint8_t b = (w < BIT_THRESHOLD) ? 1 : 0;
    switch(dcc_st) {
        case ST_PRE: if(b==1) dcc_pr++; else { if(dcc_pr >= PRE_MIN) { dcc_st=ST_DATA; dcc_bi=dcc_by=dcc_ln=0; } dcc_pr=0; } break;
        case ST_DATA: dcc_by = (dcc_by << 1) | b; if(++dcc_bi == 8) { if(dcc_ln < 4) pkt[dcc_ln++] = dcc_by; dcc_bi=0; dcc_st=ST_END; } break;
        case ST_END: if(b==1) { if(dcc_ln>=3) pkt_ok=1; dcc_st=ST_PRE; dcc_pr=1; } else { dcc_st=ST_DATA; dcc_bi=0; } break;
    }
}

ISR(TIMER0_OVF_vect) {
    static uint8_t dv = 0;
    if(++dv >= 78) { dv = 0; tick = 1; }
}

/*******************************************************************************
 * INICIALIZAÇÃO E MAIN
 ******************************************************************************/
static void hw_init(void) {
    OUT_DDR = OUT_ALL; OUT_PORT = 0;
    LED_DDR |= (1 << LED_PIN); LED_OFF();
    DDRD &= ~(1 << SW_PIN); PORTD &= ~(1 << SW_PIN);
    DDRD &= ~(1 << DCC_PIN);
    TCCR0A = (1 << WGM01) | (1 << WGM00); TCCR0B = (1 << CS01); TIMSK |= (1 << TOIE0);
    TCCR1A = 0; TCCR1B = (1 << CS11);
    MCUCR |= (1 << ISC01); GIMSK |= (1 << INT0);
}

int main(void) {
    cli();
    hw_init();
    wdt_enable(WDTO_4S);
    cfg_ld();
    
    dcc_st = ST_PRE;
    pkt_ok = 0;
    in_service_mode = 0;
    for(uint8_t i=0; i<8; i++) pulse_cnt[i] = 0;
    
    sei();
    
    /* Boot Feedback Visual: 3 piscadas rápidas confirmam Modo Operação */
    for(uint8_t i=0; i<3; i++) {
        LED_ON(); _delay_ms(50); LED_OFF(); _delay_ms(50);
    }
    
    OUT_PORT = outputs_state;
    
    for(;;) {
        wdt_reset();
        
        /* Switch Debounce */
        if (PIND & (1 << SW_PIN)) {
            _delay_ms(100);
            if (PIND & (1 << SW_PIN)) {
                in_service_mode = !in_service_mode;
                if (in_service_mode) { LED_ON(); }
                else { LED_OFF(); cfg_ld(); OUT_PORT = outputs_state; }
                while(PIND & (1 << SW_PIN)) wdt_reset();
            }
        }
        
        if(pkt_ok) {
            if (in_service_mode) dcc_service(); else dcc_pkt();
            pkt_ok = 0;
        }
        
        if(tick) {
            tick = 0;
            if (!in_service_mode) {
                if(led_t && --led_t == 0) LED_OFF();
                
                blink_tmr++;
                if(blink_tmr >= pulse_time) blink_tmr = 0;
                uint8_t blink_on = (blink_tmr < (pulse_time >> 1));
                
                outputs_hw = 0;
                for(uint8_t i = 0; i < 8; i++) {
                    if(outputs_state & (1 << i)) {
                        if(out_mode[i] == MODE_BLINK) { if(blink_on) outputs_hw |= (1 << i); }
                        else { outputs_hw |= (1 << i); }
                    }
                    if(out_mode[i] == MODE_PULSE && pulse_cnt[i] > 0) {
                        if(--pulse_cnt[i] == 0) { outputs_state &= ~(1 << i); save_state(); }
                    }
                }
                OUT_PORT = outputs_hw;
            }
        }
    }
}