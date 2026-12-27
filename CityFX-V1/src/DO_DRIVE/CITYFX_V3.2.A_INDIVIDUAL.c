/*******************************************************************************
 * CityFX v3.2.A - MODELO A INDIVIDUAL
 * ATtiny2313A @ 8MHz Internal RC
 * 
 * CORREÇÃO v3.2: SERVICE MODE COMPLETO
 * 
 * Implementa AMBOS os modos de programação:
 * 1. Physical Register Mode (3 bytes)
 * 2. Direct Mode (4 bytes)
 * 
 * Boot: 4 piscadas = v3.2.A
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
#define PRE_MIN_SVC     18

#define ST_PRE      0
#define ST_DATA     1
#define ST_END      2

/*******************************************************************************
 * EEPROM LAYOUT
 ******************************************************************************/
#define EE_SIG      2
#define EE_CV       4

#define CV_ADDR_L   0
#define CV_ADDR_H   1
#define CV_STATE    46

/*******************************************************************************
 * VARIÁVEIS GLOBAIS
 ******************************************************************************/
static volatile uint16_t dcc_tm;
static volatile uint8_t dcc_pr, dcc_bi, dcc_by, dcc_ln, dcc_st;
static volatile uint8_t pkt[6];
static volatile uint8_t pkt_ok;
static volatile uint8_t svc_mode;
static volatile uint16_t svc_timeout;

static uint16_t base_addr;
static uint8_t outputs_state;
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
    
    outputs_state = eer(CV_STATE);
    if(outputs_state == 0xFF) outputs_state = 0;
}

static void save_state(void) {
    static uint8_t last_saved = 0xFF;
    if(outputs_state != last_saved) {
        eew(CV_STATE, outputs_state);
        last_saved = outputs_state;
    }
}

/*******************************************************************************
 * SERVICE MODE ACK
 ******************************************************************************/
static void dcc_ack(void) {
    cli();
    LED_ON();
    OUT_PORT = OUT_ALL;
    _delay_ms(6);
    OUT_PORT = outputs_state;
    LED_OFF();
    sei();
}

/*******************************************************************************
 * SERVICE MODE - PHYSICAL REGISTER (3 bytes)
 ******************************************************************************/
static void svc_physical_register(void) {
    uint8_t cmd = pkt[0];
    uint8_t data = pkt[1];
    
    uint8_t c_bit = (cmd >> 3) & 0x01;
    uint8_t rrr = cmd & 0x07;
    
    uint8_t cv_offset;
    switch(rrr) {
        case 0: cv_offset = 0;  break;  /* Register 1 → CV513 */
        case 1: cv_offset = 1;  break;  /* Register 2 → CV514 */
        case 2: cv_offset = 2;  break;
        case 3: cv_offset = 3;  break;
        case 6: cv_offset = 7;  break;  /* Register 7 → CV7 */
        case 7: cv_offset = 8;  break;  /* Register 8 → CV520 */
        default: return;
    }
    
    if(c_bit) {
        eew(cv_offset, data);
        dcc_ack();
        cfg_ld();
        _delay_ms(50);
        LED_ON(); _delay_ms(30); LED_OFF(); _delay_ms(30);
        LED_ON(); _delay_ms(30); LED_OFF();
    } else {
        if(eer(cv_offset) == data) {
            dcc_ack();
        }
    }
}

/*******************************************************************************
 * SERVICE MODE - DIRECT MODE (4 bytes)
 ******************************************************************************/
static void svc_direct_mode(void) {
    uint8_t cmd = pkt[0];
    uint8_t addr_low = pkt[1];
    uint8_t data = pkt[2];
    
    uint8_t cc = (cmd >> 2) & 0x03;
    uint16_t cv_addr = ((cmd & 0x03) << 8) | addr_low;
    uint16_t cv = cv_addr + 1;
    
    uint8_t cv_offset;
    if(cv >= 1 && cv <= 46) {
        cv_offset = cv - 1;
    } else if(cv >= 513 && cv <= 558) {
        cv_offset = cv - 513;
    } else {
        return;
    }
    
    if(cc == 0x03) {
        eew(cv_offset, data);
        dcc_ack();
        cfg_ld();
        _delay_ms(50);
        LED_ON(); _delay_ms(30); LED_OFF(); _delay_ms(30);
        LED_ON(); _delay_ms(30); LED_OFF();
    }
    else if(cc == 0x01) {
        if(eer(cv_offset) == data) {
            dcc_ack();
        }
    }
}

/*******************************************************************************
 * PROCESSAMENTO SERVICE MODE
 ******************************************************************************/
static void process_service_mode(void) {
    uint8_t x = 0;
    for(uint8_t i = 0; i < dcc_ln; i++) x ^= pkt[i];
    if(x != 0) return;
    
    uint8_t cmd = pkt[0];
    if((cmd & 0xF0) != 0x70) return;
    
    if(dcc_ln == 3) {
        svc_physical_register();
    }
    else if(dcc_ln == 4) {
        svc_direct_mode();
    }
    
    svc_timeout = 1000;
}

/*******************************************************************************
 * PROCESSA SAÍDA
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
 * PROCESSAMENTO DE PACOTE DCC
 ******************************************************************************/
static void dcc_pkt(void) {
    if(dcc_ln < 3) return;
    
    uint8_t a = pkt[0], d = pkt[1];
    
    uint8_t x = 0;
    for(uint8_t i = 0; i < dcc_ln; i++) x ^= pkt[i];
    if(x) return;
    
    /* RESET PACKET */
    if(a == 0x00 && d == 0x00) {
        svc_mode = 1;
        svc_timeout = 1000;
        LED_ON();
        led_t = 5;
        return;
    }
    
    if(svc_mode) {
        if((a & 0xF0) == 0x70) {
            process_service_mode();
            return;
        }
        svc_mode = 0;
    }
    
    /* Pacote Accessory */
    if((a & 0xC0) != 0x80) return;
    if((d & 0x80) != 0x80) return;
    
    uint16_t d_addr = ((~d >> 4) & 0x07) << 6 | (a & 0x3F);
    uint8_t pair = (d >> 1) & 0x03;
    uint16_t acc_addr = ((d_addr - 1) * 4) + pair + 1;
    uint8_t cmd = d & 0x01;
    
    LED_ON();
    led_t = 3;
    
    process_output(acc_addr, base_addr + 0, cmd, 0);
    process_output(acc_addr, base_addr + 1, cmd, 1);
    process_output(acc_addr, base_addr + 2, cmd, 2);
    process_output(acc_addr, base_addr + 3, cmd, 3);
    process_output(acc_addr, base_addr + 4, cmd, 4);
    process_output(acc_addr, base_addr + 5, cmd, 5);
    process_output(acc_addr, base_addr + 6, cmd, 6);
    process_output(acc_addr, base_addr + 7, cmd, 7);
    
    OUT_PORT = outputs_state;
    save_state();
    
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
            uint8_t min_pre = svc_mode ? PRE_MIN_SVC : PRE_MIN;
            if(dcc_pr >= min_pre) {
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
            if(dcc_ln < 6) pkt[dcc_ln++] = dcc_by;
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
 * ISR TIMER0 - TICK
 ******************************************************************************/
ISR(TIMER0_OVF_vect) {
    static uint8_t dv = 0;
    if(++dv >= 78) {
        dv = 0;
        tick = 1;
        
        if(svc_mode && svc_timeout > 0) {
            svc_timeout--;
            if(svc_timeout == 0) svc_mode = 0;
        }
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
    svc_mode = 0;
    svc_timeout = 0;
    
    sei();
    
    /* Boot: 4 piscadas */
    LED_ON(); _delay_ms(80); LED_OFF(); _delay_ms(80);
    LED_ON(); _delay_ms(80); LED_OFF(); _delay_ms(80);
    LED_ON(); _delay_ms(80); LED_OFF(); _delay_ms(80);
    LED_ON(); _delay_ms(80); LED_OFF();
    
    OUT_PORT = outputs_state;
    
    for(;;) {
        wdt_reset();
        
        if(pkt_ok) {
            dcc_pkt();
            pkt_ok = 0;
        }
        
        if(tick) {
            tick = 0;
            if(led_t && --led_t == 0) LED_OFF();
        }
    }
}
