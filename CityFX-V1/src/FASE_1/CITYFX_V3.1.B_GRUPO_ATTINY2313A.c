/*******************************************************************************
 * CityFX v3.1.B - MODELO B GRUPO - SERVICE MODE CORRIGIDO
 * ATtiny2313A @ 8MHz Internal RC
 * 
 * ESTRUTURA DE CVs (conforme especificação):
 * - CV513 = Endereço único (ex: 99 = ACC99 aciona todas)
 * - CV515-522 = Mapeamento ACC para PB7-PB0
 * - CV523 = Velocidade dos efeitos
 * - CV524 = Intensidade PWM
 * - CV531-538 = Efeito por saída (0=SODIO, 1=FLUOR, 2=SOLDA, 3=RANDOM)
 * 
 * FUNCIONAMENTO MODELO B (GRUPO):
 * - CV513 define endereço único
 * - F1 = Liga TODAS as saídas (com seus efeitos)
 * - F2 = Desliga TODAS as saídas
 * 
 * Boot: 3 piscadas = v3.1.B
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
 * EFEITOS
 ******************************************************************************/
#define FX_SODIUM   0
#define FX_FLUOR    1
#define FX_WELD     2
#define FX_RANDOM   3

/*******************************************************************************
 * EEPROM LAYOUT
 ******************************************************************************/
#define EE_SIG      2
#define EE_CV       4

#define CV_ADDR_L       0       /* CV513 */
#define CV_ADDR_H       1       /* CV514 */
#define CV_ACC_BASE     2       /* CV515-522 (offsets 2-9) */
#define CV_SPEED        10      /* CV523 */
#define CV_INTENS       11      /* CV524 */
#define CV_FX_BASE      18      /* CV531-538 (offsets 18-25) */
#define CV_MODE_BASE    38      /* CV551-558 (offsets 38-45) */

#define CV_COUNT        46

/*******************************************************************************
 * SERVICE MODE
 ******************************************************************************/
#define SVC_TIMEOUT_MS      20
#define SVC_RESET_COUNT     3
#define SVC_CMD_REPEAT      2

/*******************************************************************************
 * VARIÁVEIS GLOBAIS
 ******************************************************************************/
static volatile uint16_t dcc_tm;
static volatile uint8_t dcc_pr, dcc_bi, dcc_by, dcc_ln, dcc_st;
static volatile uint8_t pkt[6];
static volatile uint8_t pkt_ok;

static volatile uint8_t svc;
static volatile uint8_t svc_reset_cnt;
static volatile uint16_t svc_timer;
static uint8_t page_reg;
static uint8_t last_cmd[4];
static uint8_t last_cmd_cnt;

static uint16_t my_addr;
static uint8_t fx_tp[8];
static uint8_t fx_spd;
static uint8_t intens;

static uint8_t pwm[8], all_on;
static uint8_t fx_c[8], fx_s[8], rnd;
static volatile uint8_t pwm_c, tick, led_t;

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
    eeprom_update_byte((uint8_t*)(uintptr_t)(EE_SIG + 1), 'G');
    
    eew(CV_ADDR_L, 1);
    eew(CV_ADDR_H, 0);
    
    for(uint8_t i = 0; i < 8; i++) {
        eew(CV_ACC_BASE + i, 1);
    }
    
    eew(CV_SPEED, 128);
    eew(CV_INTENS, 255);
    
    eew(CV_FX_BASE + 0, FX_SODIUM);
    eew(CV_FX_BASE + 1, FX_FLUOR);
    eew(CV_FX_BASE + 2, FX_WELD);
    eew(CV_FX_BASE + 3, FX_RANDOM);
    eew(CV_FX_BASE + 4, FX_RANDOM);
    eew(CV_FX_BASE + 5, FX_RANDOM);
    eew(CV_FX_BASE + 6, FX_RANDOM);
    eew(CV_FX_BASE + 7, FX_FLUOR);
    
    for(uint8_t i = 0; i < 8; i++) {
        eew(CV_MODE_BASE + i, 0);
    }
}

/*******************************************************************************
 * CARREGA CONFIGURAÇÃO
 ******************************************************************************/
static void cfg_ld(void) {
    if(eeprom_read_byte((uint8_t*)(uintptr_t)EE_SIG) != 'C' || 
       eeprom_read_byte((uint8_t*)(uintptr_t)(EE_SIG + 1)) != 'G') {
        cfg_def();
    }
    
    my_addr = eer(CV_ADDR_L);
    if(my_addr < 1 || my_addr > 255) my_addr = 1;
    
    uint8_t v = eer(CV_SPEED);
    fx_spd = (v == 0 || v == 0xFF) ? 128 : v;
    
    v = eer(CV_INTENS);
    intens = (v == 0 || v == 0xFF) ? 255 : v;
    
    for(uint8_t i = 0; i < 8; i++) {
        v = eer(CV_FX_BASE + i);
        fx_tp[i] = (v > 3) ? FX_RANDOM : v;
    }
    
    page_reg = 1;
}

/*******************************************************************************
 * SERVICE MODE ACK
 ******************************************************************************/
static void dcc_ack(void) {
    uint8_t sreg_save = SREG;
    cli();
    
    LED_ON();
    OUT_PORT = OUT_ALL;
    _delay_ms(8);
    OUT_PORT = 0;
    LED_OFF();
    
    SREG = sreg_save;
}

/*******************************************************************************
 * CONVERTE CV PARA OFFSET
 ******************************************************************************/
static uint8_t cv_to_offset(uint16_t cv) {
    if(cv >= 1 && cv <= CV_COUNT) {
        return cv - 1;
    }
    if(cv >= 513 && cv <= (512 + CV_COUNT)) {
        return cv - 513;
    }
    return 0xFF;
}

/*******************************************************************************
 * SERVICE MODE - DIRECT MODE
 ******************************************************************************/
static void svc_direct_mode(void) {
    uint8_t cmd = pkt[0];
    uint8_t cc = (cmd >> 2) & 0x03;
    uint16_t cv_addr = ((cmd & 0x03) << 8) | pkt[1];
    uint16_t cv = cv_addr + 1;
    uint8_t dat = pkt[2];
    
    uint8_t xor_check = pkt[0] ^ pkt[1] ^ pkt[2] ^ pkt[3];
    if(xor_check != 0) return;
    
    uint8_t offset = cv_to_offset(cv);
    if(offset == 0xFF) return;
    
    switch(cc) {
        case 0x01:
            if(eer(offset) == dat) dcc_ack();
            break;
        case 0x03:
            eew(offset, dat);
            dcc_ack();
            cfg_ld();
            break;
        case 0x02:
            {
                uint8_t bbb = dat & 0x07;
                uint8_t d_bit = (dat >> 3) & 0x01;
                uint8_t k = (dat >> 4) & 0x01;
                uint8_t cv_val = eer(offset);
                uint8_t bit_val = (cv_val >> bbb) & 0x01;
                
                if(k == 0) {
                    if(bit_val == d_bit) dcc_ack();
                } else {
                    if(d_bit) cv_val |= (1 << bbb);
                    else cv_val &= ~(1 << bbb);
                    eew(offset, cv_val);
                    dcc_ack();
                    cfg_ld();
                }
            }
            break;
    }
}

/*******************************************************************************
 * SERVICE MODE - REGISTER MODE
 ******************************************************************************/
static void svc_register_mode(void) {
    uint8_t cmd = pkt[0];
    uint8_t c = (cmd >> 3) & 0x01;
    uint8_t rrr = cmd & 0x07;
    uint8_t dat = pkt[1];
    
    uint8_t xor_check = pkt[0] ^ pkt[1] ^ pkt[2];
    if(xor_check != 0) return;
    
    if(rrr == 5) {
        if(c == 0) {
            if(page_reg == dat) dcc_ack();
        } else {
            page_reg = dat;
            if(page_reg == 0) page_reg = 1;
            dcc_ack();
        }
        return;
    }
    
    uint16_t cv;
    if(rrr <= 3) {
        cv = ((page_reg - 1) * 4) + rrr + 1;
    } else if(rrr == 4) {
        return;
    } else if(rrr == 6) {
        cv = 7;
    } else if(rrr == 7) {
        cv = 8;
    } else {
        return;
    }
    
    uint8_t offset = cv_to_offset(cv);
    if(offset == 0xFF) return;
    
    if(c == 0) {
        if(eer(offset) == dat) dcc_ack();
    } else {
        eew(offset, dat);
        dcc_ack();
        cfg_ld();
    }
}

/*******************************************************************************
 * SERVICE MODE - PROCESSA
 ******************************************************************************/
static void dcc_svc(void) {
    if(dcc_ln < 3) return;
    
    uint8_t cmd = pkt[0];
    if((cmd & 0xF0) != 0x70) {
        svc = 0;
        return;
    }
    
    uint8_t same = 1;
    for(uint8_t i = 0; i < dcc_ln && i < 4; i++) {
        if(pkt[i] != last_cmd[i]) { same = 0; break; }
    }
    
    if(same) {
        last_cmd_cnt++;
    } else {
        for(uint8_t i = 0; i < dcc_ln && i < 4; i++) last_cmd[i] = pkt[i];
        last_cmd_cnt = 1;
    }
    
    if(last_cmd_cnt < SVC_CMD_REPEAT) {
        svc_timer = SVC_TIMEOUT_MS;
        return;
    }
    
    svc_timer = SVC_TIMEOUT_MS;
    last_cmd_cnt = 0;
    LED_ON();
    led_t = 10;
    
    if(dcc_ln == 4) svc_direct_mode();
    else if(dcc_ln == 3) svc_register_mode();
}

/*******************************************************************************
 * PROCESSAMENTO DCC
 ******************************************************************************/
static void dcc_pkt(void) {
    if(dcc_ln < 3) return;
    
    uint8_t a = pkt[0], d = pkt[1];
    
    uint8_t x = 0;
    for(uint8_t i = 0; i < dcc_ln; i++) x ^= pkt[i];
    if(x) return;
    
    if(a == 0 && d == 0 && dcc_ln == 3) {
        svc_reset_cnt++;
        if(svc_reset_cnt >= SVC_RESET_COUNT && svc) svc_timer = SVC_TIMEOUT_MS;
        LED_ON();
        led_t = 2;
        return;
    }
    
    if(svc_reset_cnt >= SVC_RESET_COUNT && (a & 0xF0) == 0x70) {
        if(!svc) {
            svc = 1;
            svc_timer = SVC_TIMEOUT_MS;
            page_reg = 1;
            last_cmd_cnt = 0;
            LED_ON();
            led_t = 20;
        }
    }
    
    if(svc) {
        dcc_svc();
        svc_reset_cnt = 0;
        return;
    }
    
    svc_reset_cnt = 0;
    
    if((a & 0xC0) != 0x80) return;
    if((d & 0x80) != 0x80) return;
    
    LED_ON();
    led_t = 3;
    
    uint16_t al = a & 0x3F;
    uint16_t ah = ((~d) >> 4) & 0x07;
    uint16_t d_addr = (ah << 6) | al;
    
    uint8_t pair = (d >> 1) & 0x03;
    uint8_t activate = (d >> 3) & 0x01;
    uint8_t cmd_r = d & 0x01;
    
    uint16_t acc_addr = ((d_addr - 1) * 4) + pair + 1;
    
    if(!activate) return;
    if(acc_addr != my_addr) return;
    
    led_t = 10;
    all_on = cmd_r;
    
    for(uint8_t i = 0; i < 8; i++) {
        fx_c[i] = 0;
        fx_s[i] = 0;
        if(!all_on) pwm[i] = 0;
    }
}

/*******************************************************************************
 * GERADOR PSEUDO-ALEATÓRIO
 ******************************************************************************/
static uint8_t rnd8(void) {
    rnd ^= (rnd << 7);
    rnd ^= (rnd >> 5);
    rnd ^= (rnd << 3);
    return rnd;
}

/*******************************************************************************
 * ATUALIZAÇÃO DOS EFEITOS
 ******************************************************************************/
static void fx_upd(uint8_t idx) {
    if(!all_on) {
        pwm[idx] = 0;
        return;
    }
    
    fx_c[idx]++;
    uint8_t sp;
    
    switch(fx_tp[idx]) {
    case FX_SODIUM:
        sp = (256 - fx_spd) >> 2;
        if(sp < 1) sp = 1;
        if((fx_c[idx] % sp) == 0 && fx_s[idx] < intens) {
            fx_s[idx] += 2;
            if(fx_s[idx] > intens) fx_s[idx] = intens;
        }
        pwm[idx] = fx_s[idx];
        break;
        
    case FX_FLUOR:
        pwm[idx] = (fx_c[idx] < 20) ? ((rnd8() & 1) ? intens : 0) : intens;
        break;
        
    case FX_WELD:
        sp = (256 - fx_spd) >> 3;
        if(sp < 2) sp = 2;
        if((fx_c[idx] % sp) == 0) {
            uint8_t r = rnd8();
            pwm[idx] = (r > 80) ? intens : (r > 40) ? (intens >> 1) : 0;
        }
        break;
        
    case FX_RANDOM:
        sp = (256 - fx_spd) >> 2;
        if(sp < 5) sp = 5;
        if((fx_c[idx] % sp) == 0 && rnd8() < 30) {
            fx_s[idx] = fx_s[idx] ? 0 : intens;
        }
        pwm[idx] = fx_s[idx];
        break;
        
    default:
        pwm[idx] = intens;
        break;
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
 * ISR TIMER0 - PWM + TIMEOUT
 ******************************************************************************/
ISR(TIMER0_OVF_vect) {
    static uint8_t ms_cnt = 0;
    
    /* PWM por software (só se não em Service Mode) */
    if(!svc) {
        uint8_t p = 0, c = ++pwm_c;
        
        /* idx 0→bit7(PB7), idx 1→bit6(PB6), ..., idx 7→bit0(PB0) */
        if(c < pwm[0]) p |= 0x80;
        if(c < pwm[1]) p |= 0x40;
        if(c < pwm[2]) p |= 0x20;
        if(c < pwm[3]) p |= 0x10;
        if(c < pwm[4]) p |= 0x08;
        if(c < pwm[5]) p |= 0x04;
        if(c < pwm[6]) p |= 0x02;
        if(c < pwm[7]) p |= 0x01;
        
        OUT_PORT = p;
    }
    
    ms_cnt++;
    if(ms_cnt >= 31) {
        ms_cnt = 0;
        if(svc && svc_timer > 0) {
            svc_timer--;
            if(svc_timer == 0) {
                svc = 0;
                page_reg = 1;
                LED_OFF();
            }
        }
    }
    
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
    
    rnd = 42;
    dcc_st = ST_PRE;
    dcc_pr = 0;
    pkt_ok = 0;
    svc = 0;
    svc_reset_cnt = 0;
    svc_timer = 0;
    page_reg = 1;
    last_cmd_cnt = 0;
    all_on = 0;
    
    for(uint8_t i = 0; i < 8; i++) {
        pwm[i] = 0;
        fx_c[i] = 0;
        fx_s[i] = 0;
    }
    
    for(uint8_t i = 0; i < 4; i++) {
        last_cmd[i] = 0;
    }
    
    sei();
    
    /* Boot: 3 piscadas = v3.1.B */
    LED_ON(); _delay_ms(80); LED_OFF(); _delay_ms(80);
    LED_ON(); _delay_ms(80); LED_OFF(); _delay_ms(80);
    LED_ON(); _delay_ms(80); LED_OFF();
    
    for(;;) {
        wdt_reset();
        
        if(pkt_ok) {
            dcc_pkt();
            pkt_ok = 0;
        }
        
        if(tick) {
            tick = 0;
            
            if(led_t && --led_t == 0) LED_OFF();
            
            if(!svc) {
                for(uint8_t i = 0; i < 8; i++) {
                    fx_upd(i);
                }
            }
        }
    }
}
