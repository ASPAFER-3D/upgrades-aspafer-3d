/*******************************************************************************
 * CityFX V4.3.7_A - MODELO A INDIVIDUAL (VERSÃO INTEGRAL)
 * ATtiny2313A @ 8MHz Internal RC
 * * CORREÇÃO: Restauração de todos os blocos e lógica NMRA corrigida.
 ******************************************************************************/

#define F_CPU 8000000UL
#include <avr/io.h>
#include <avr/interrupt.h>
#include <avr/eeprom.h>
#include <avr/wdt.h>
#include <util/delay.h>

/*******************************************************************************
 * DEFINIÇÕES DE HARDWARE
 ******************************************************************************/
#define OUT_PORT    PORTB
#define OUT_DDR     DDRB
#define LED_PORT    PORTD
#define LED_DDR     DDRD
#define LED_PIN     PD1
#define SW_PIN      PD0     /* Switch S1 - Service Mode */
#define DCC_PIN     PD2     /* Entrada DCC (INT0) */

#define LED_ON()    (LED_PORT |= (1<<LED_PIN))
#define LED_OFF()   (LED_PORT &= ~(1<<LED_PIN))
#define LED_TOGGLE() (LED_PORT ^= (1<<LED_PIN))

/*******************************************************************************
 * TIMING DCC E MODOS
 ******************************************************************************/
#define BIT_THRESHOLD   150
#define T_NOISE         50
#define T_GAP           500
#define PRE_MIN         10

#define MODE_ONOFF  0
#define MODE_PULSE  1
#define MODE_BLINK  2

#define CV_BASE_NUM 513
#define EE_SIG      2
#define EE_CV       4

/*******************************************************************************
 * VARIÁVEIS GLOBAIS
 ******************************************************************************/
static volatile uint16_t dcc_tm;
static volatile uint8_t dcc_pr, dcc_bi, dcc_by, dcc_ln, dcc_st;
static volatile uint8_t pkt[4];
static volatile uint8_t pkt_ok;

static uint8_t in_service_mode = 0;
static uint16_t base_addr;
static uint8_t outputs_state, outputs_hw, out_mode[8];
static uint8_t pulse_time, pulse_cnt[8], blink_tmr;
static volatile uint8_t tick, led_t;

/*******************************************************************************
 * FUNÇÕES DE EEPROM
 ******************************************************************************/
static uint8_t eer(uint8_t o) { return eeprom_read_byte((uint8_t*)(uintptr_t)(EE_CV + o)); }
static void eew(uint8_t o, uint8_t v) { eeprom_update_byte((uint8_t*)(uintptr_t)(EE_CV + o), v); }

/* Confirmação visual de gravação na Program Track */
static void ack_visual(void) {
    for(uint8_t i = 0; i < 3; i++) {
        LED_OFF(); _delay_ms(80); LED_ON(); _delay_ms(80);
    }
    LED_ON();
}

static void save_state(void) {
    static uint8_t last_s = 0xFF;
    if(outputs_state != last_s) {
        eew(46, outputs_state);
        last_s = outputs_state;
    }
}

static void cfg_ld(void) {
    /* Verifica assinatura para não apagar o que foi gravado no Service Mode */
    if(eeprom_read_byte((uint8_t*)(uintptr_t)EE_SIG) != 'C' || 
       eeprom_read_byte((uint8_t*)(uintptr_t)(EE_SIG + 1)) != 'A') {
        eeprom_update_byte((uint8_t*)(uintptr_t)EE_SIG, 'C');
        eeprom_update_byte((uint8_t*)(uintptr_t)(EE_SIG+1), 'A');
        eew(0, 1); eew(1, 0); eew(10, 25); eew(46, 0);
        for(uint8_t i=0; i<8; i++) eew(38+i, (i%3));
    }
    
    /* Calcula endereço base NMRA: (CV513 - 1) * 8 + 1 */
    uint16_t cv513 = ((eer(1) & 0x07) << 8) | eer(0);
    if(cv513 < 1) cv513 = 1;
    base_addr = ((cv513 - 1) * 8) + 1;

    pulse_time = eer(10); 
    if(pulse_time == 0 || pulse_time == 0xFF) pulse_time = 25;
    
    for(uint8_t i=0; i<8; i++) { 
        out_mode[i] = eer(38+i); 
        if(out_mode[i] > 2) out_mode[i] = MODE_ONOFF; 
    }
    outputs_state = eer(46);
}

/*******************************************************************************
 * PROCESSAMENTO DCC
 ******************************************************************************/

/* Modo Service (Bancada) */
static void dcc_service(void) {
    uint8_t x = 0; 
    for(uint8_t i=0; i<dcc_ln; i++) x ^= pkt[i]; 
    if(x) return;

    if ((pkt[0] & 0xF0) == 0x70) {
        uint8_t cmd = (pkt[0] >> 2) & 0x03;
        uint16_t cv = (((pkt[0] & 0x03) << 8) | pkt[1]) + 1;
        if (cmd == 0x03 && cv >= CV_BASE_NUM) {
            uint16_t offset = cv - CV_BASE_NUM;
            if (offset < 64) { 
                eew((uint8_t)offset, pkt[2]); 
                ack_visual(); 
            }
        }
    }
}

/* Modo Operação (Maquete) */
static void dcc_pkt(void) {
    if(dcc_ln < 3) return;
    uint8_t x = 0; 
    for(uint8_t i=0; i<dcc_ln; i++) x ^= pkt[i]; 
    if(x) return;
    
    if((pkt[0] & 0xC0) != 0x80 || (pkt[1] & 0x80) != 0x80) return;
    
    uint16_t d_addr = ((~pkt[1] >> 4) & 0x07) << 6 | (pkt[0] & 0x3F);
    uint8_t pair = (pkt[1] >> 1) & 0x03;
    uint16_t acc_addr = ((d_addr - 1) * 4) + pair + 1;
    uint8_t cmd = pkt[1] & 0x01;
    
    LED_ON(); led_t = 3;
    
    for(uint8_t i=0; i<8; i++) {
        if(acc_addr == (base_addr + i)) {
            if(cmd) { 
                outputs_state |= (1<<i); 
                if(out_mode[i] == MODE_PULSE) pulse_cnt[i] = pulse_time; 
            } else { 
                outputs_state &= ~(1<<i); 
                pulse_cnt[i] = 0; 
            }
        }
    }
    save_state();
}

/*******************************************************************************
 * ISRs
 ******************************************************************************/
ISR(INT0_vect) {
    uint16_t n = TCNT1, w;
    w = (n >= dcc_tm) ? (n - dcc_tm) : ((0xFFFF - dcc_tm) + n + 1); 
    dcc_tm = n;
    
    if(w < T_NOISE) return; 
    if(w > T_GAP) { dcc_st = 0; dcc_pr = 0; return; }
    
    uint8_t b = (w < BIT_THRESHOLD) ? 1 : 0;
    
    switch(dcc_st) {
        case 0: // Preamble
            if(b==1) dcc_pr++; 
            else { if(dcc_pr >= PRE_MIN) { dcc_st=1; dcc_bi=dcc_by=dcc_ln=0; } dcc_pr=0; } 
            break;
        case 1: // Data
            dcc_by = (dcc_by << 1) | b; 
            if(++dcc_bi == 8) { 
                if(dcc_ln < 4) pkt[dcc_ln++] = dcc_by; 
                dcc_bi=0; dcc_st=2; 
            } 
            break;
        case 2: // End
            if(b==1) { if(dcc_ln>=3) pkt_ok=1; dcc_st=0; dcc_pr=1; } 
            else { dcc_st=1; dcc_bi=0; } 
            break;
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
    OUT_DDR = 0xFF; OUT_PORT = 0;
    LED_DDR |= (1 << LED_PIN); 
    DDRD &= ~((1 << SW_PIN) | (1 << DCC_PIN));
    PORTD &= ~((1 << SW_PIN) | (1 << DCC_PIN));
    
    /* DESATIVA UART PARA LIBERAR PD0 TOTALMENTE */
    UCSRB = 0; UCSRC = 0; 
    
    TCCR0A = 3; TCCR0B = 2; TIMSK |= (1 << TOIE0); 
    TCCR1A = 0; TCCR1B = 2; 
    MCUCR |= (1 << ISC01); GIMSK |= (1 << INT0); 
}

int main(void) {
    cli(); 
    hw_init(); 
    wdt_enable(WDTO_4S); 
    cfg_ld();
    
    dcc_st = 0; pkt_ok = 0; in_service_mode = 0;
    for(uint8_t i=0; i<8; i++) pulse_cnt[i] = 0;
    sei();

    /* Boot: 3 piscadas rápidas */
    for(uint8_t i=0; i<3; i++) { LED_ON(); _delay_ms(50); LED_OFF(); _delay_ms(50); }
    OUT_PORT = outputs_state;

    for(;;) {
        wdt_reset();

        /* LÓGICA LYDO 6 SEGUNDOS */
        if (PIND & (1 << SW_PIN)) {
            uint8_t count = 0;
            while (PIND & (1 << SW_PIN)) {
                _delay_ms(100); 
                wdt_reset();
                if (++count % 5 == 0) { LED_TOGGLE(); } 
                if (count >= 60) break; 
            }
            if (count >= 60) {
                in_service_mode = !in_service_mode;
                if (in_service_mode) { LED_ON(); }
                else { LED_OFF(); cfg_ld(); OUT_PORT = outputs_state; }
                while (PIND & (1 << SW_PIN)) wdt_reset(); 
            } else {
                if (in_service_mode) LED_ON(); else LED_OFF();
            }
        }

        if(pkt_ok) {
            if (in_service_mode) dcc_service(); else dcc_pkt();
            pkt_ok = 0;
        }

        if(tick) {
            tick = 0;
            if (!in_service_mode) {
                /* LED Status timeout */
                if(led_t && --led_t == 0) LED_OFF();
                
                /* Controle de efeitos BLINK */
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
                    /* Processa temporizador PULSE */
                    if(out_mode[i] == MODE_PULSE && pulse_cnt[i] > 0) {
                        if(--pulse_cnt[i] == 0) { 
                            outputs_state &= ~(1 << i); 
                            save_state(); 
                        }
                    }
                }
                OUT_PORT = outputs_hw;
            }
        }
    }
}