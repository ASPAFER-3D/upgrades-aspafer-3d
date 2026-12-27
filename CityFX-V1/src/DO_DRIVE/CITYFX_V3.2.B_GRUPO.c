/*******************************************************************************
 * CityFX v3.2.B - MODELO B GRUPO
 * ATtiny2313A @ 8MHz Internal RC
 * 
 * CORREÇÃO v3.2: SERVICE MODE COMPLETO
 * 
 * Implementa AMBOS os modos de programação:
 * 1. Physical Register Mode (3 bytes): 0111CRRR DDDDDDDD EEEEEEEE
 *    - Register 1 (RRR=000) = CV513 (endereço)
 *    - C=0 Verify, C=1 Write
 * 
 * 2. Direct Mode (4 bytes): 0111CCAA AAAAAAAA DDDDDDDD EEEEEEEE
 *    - CC=01 Verify, CC=11 Write
 *    - CV = (AA << 8 | AAAAAAAA) + 1
 * 
 * NMRA S-9.2.3:
 * - Preâmbulo mínimo: 20 bits (vs 10 normal)
 * - Entry: Reset packet (0x00 0x00) precede Service Mode packet
 * - Exit: 20ms sem pacote válido OU pacote non-service mode
 * - ACK: 60mA por 6ms ±1ms
 * 
 * Boot: 3 piscadas = v3.2.B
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
#define PRE_MIN         10      /* Normal mode */
#define PRE_MIN_SVC     18      /* Service mode (NMRA spec: 20, margem: 18) */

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

/* Offsets dos CVs (CV513 = offset 0) */
#define CV_ADDR_L   0       /* CV513 */
#define CV_ADDR_H   1       /* CV514 */
#define CV_SPEED    10      /* CV523 */
#define CV_INTENS   11      /* CV524 */
#define CV_FX_BASE  18      /* CV531-538 */

/*******************************************************************************
 * VARIÁVEIS GLOBAIS
 ******************************************************************************/
static volatile uint16_t dcc_tm;
static volatile uint8_t dcc_pr, dcc_bi, dcc_by, dcc_ln, dcc_st;
static volatile uint8_t pkt[6];
static volatile uint8_t pkt_ok;
static volatile uint8_t svc_mode;       /* Flag de Service Mode */
static volatile uint16_t svc_timeout;   /* Timeout para sair do Service Mode */

static uint16_t my_addr;
static uint8_t fx_tp[8], fx_spd, intens;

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
    
    eew(CV_FX_BASE + 0, FX_WELD);
    for(uint8_t i = 1; i < 8; i++) {
        eew(CV_FX_BASE + i, FX_RANDOM);
    }
    
    eew(CV_SPEED, 128);
    eew(CV_INTENS, 255);
}

/*******************************************************************************
 * CARREGA CONFIGURAÇÃO
 ******************************************************************************/
static void cfg_ld(void) {
    if(eeprom_read_byte((uint8_t*)(uintptr_t)EE_SIG) != 'C' || 
       eeprom_read_byte((uint8_t*)(uintptr_t)(EE_SIG + 1)) != 'G') {
        cfg_def();
    }
    
    my_addr = ((eer(CV_ADDR_H) & 0x07) << 8) | eer(CV_ADDR_L);
    if(my_addr < 1 || my_addr > 2044) my_addr = 1;
    
    for(uint8_t i = 0; i < 8; i++) {
        uint8_t v = eer(CV_FX_BASE + i);
        fx_tp[i] = (v > 3) ? FX_RANDOM : v;
    }
    
    uint8_t v = eer(CV_SPEED);
    fx_spd = (v == 0 || v == 0xFF) ? 128 : v;
    
    v = eer(CV_INTENS);
    intens = (v == 0 || v == 0xFF) ? 255 : v;
}

/*******************************************************************************
 * SERVICE MODE ACK - NMRA S-9.2.3 Seção D
 * "60 mA for 6 ms +/-1 ms"
 ******************************************************************************/
static void dcc_ack(void) {
    cli();
    LED_ON();
    OUT_PORT = OUT_ALL;     /* Liga todas as saídas para gerar carga */
    _delay_ms(6);           /* 6ms de pulso de corrente */
    OUT_PORT = 0;
    LED_OFF();
    sei();
}

/*******************************************************************************
 * SERVICE MODE - PHYSICAL REGISTER (3 bytes)
 * Formato: 0111CRRR DDDDDDDD EEEEEEEE
 * 
 * Para Accessory Decoders (NMRA S-9.2.3):
 * Register 1 (RRR=000) = CV513 (Lower Address)
 * Register 7 (RRR=110) = CV7 (Version)
 * Register 8 (RRR=111) = CV520 (Manufacturer ID)
 ******************************************************************************/
static void svc_physical_register(void) {
    uint8_t cmd = pkt[0];
    uint8_t data = pkt[1];
    
    uint8_t c_bit = (cmd >> 3) & 0x01;   /* C: 0=Verify, 1=Write */
    uint8_t rrr = cmd & 0x07;            /* Register number */
    
    /* Mapeamento de registros para CVs (Accessory Decoder) */
    uint8_t cv_offset;
    switch(rrr) {
        case 0: cv_offset = 0;  break;  /* Register 1 → CV513 */
        case 1: cv_offset = 1;  break;  /* Register 2 → CV514 */
        case 2: cv_offset = 2;  break;  /* Register 3 → CV515 */
        case 3: cv_offset = 3;  break;  /* Register 4 → CV516 */
        case 6: cv_offset = 7;  break;  /* Register 7 → CV7 (version) - mapeia para CV520 */
        case 7: cv_offset = 8;  break;  /* Register 8 → CV520 (mfg ID) */
        default: return;                 /* Registros 5,6 não suportados */
    }
    
    if(c_bit) {
        /* WRITE */
        eew(cv_offset, data);
        dcc_ack();
        cfg_ld();
        
        /* Feedback visual: 2 piscadas */
        _delay_ms(50);
        LED_ON(); _delay_ms(30); LED_OFF(); _delay_ms(30);
        LED_ON(); _delay_ms(30); LED_OFF();
    } else {
        /* VERIFY */
        if(eer(cv_offset) == data) {
            dcc_ack();
        }
    }
}

/*******************************************************************************
 * SERVICE MODE - DIRECT MODE (4 bytes)
 * Formato: 0111CCAA AAAAAAAA DDDDDDDD EEEEEEEE
 * 
 * CC: 01=Verify Byte, 11=Write Byte, 10=Bit Manipulation
 * CV = (AA << 8 | AAAAAAAA) + 1
 ******************************************************************************/
static void svc_direct_mode(void) {
    uint8_t cmd = pkt[0];
    uint8_t addr_low = pkt[1];
    uint8_t data = pkt[2];
    
    uint8_t cc = (cmd >> 2) & 0x03;
    uint16_t cv_addr = ((cmd & 0x03) << 8) | addr_low;
    uint16_t cv = cv_addr + 1;  /* CV number = address + 1 */
    
    /* Aceita CV1-512 (mapeia para CV513-1024) OU CV513-558 diretamente */
    uint8_t cv_offset;
    if(cv >= 1 && cv <= 46) {
        /* CV1-46 → trata como CV513-558 para compatibilidade */
        cv_offset = cv - 1;
    } else if(cv >= 513 && cv <= 558) {
        /* CV513-558 → offset 0-45 */
        cv_offset = cv - 513;
    } else {
        return;  /* CV fora do range */
    }
    
    if(cc == 0x03) {
        /* Write Byte */
        eew(cv_offset, data);
        dcc_ack();
        cfg_ld();
        
        /* Feedback visual */
        _delay_ms(50);
        LED_ON(); _delay_ms(30); LED_OFF(); _delay_ms(30);
        LED_ON(); _delay_ms(30); LED_OFF();
    }
    else if(cc == 0x01) {
        /* Verify Byte */
        if(eer(cv_offset) == data) {
            dcc_ack();
        }
    }
    /* CC=10 (Bit Manipulation) não implementado */
}

/*******************************************************************************
 * PROCESSAMENTO SERVICE MODE
 ******************************************************************************/
static void process_service_mode(void) {
    /* Verifica checksum */
    uint8_t x = 0;
    for(uint8_t i = 0; i < dcc_ln; i++) x ^= pkt[i];
    if(x != 0) return;
    
    uint8_t cmd = pkt[0];
    
    /* Service Mode packets começam com 0111xxxx */
    if((cmd & 0xF0) != 0x70) return;
    
    /* Determina modo pelo tamanho do pacote */
    if(dcc_ln == 3) {
        /* Physical Register Mode */
        svc_physical_register();
    }
    else if(dcc_ln == 4) {
        /* Direct Mode */
        svc_direct_mode();
    }
    
    /* Reset timeout */
    svc_timeout = 1000;  /* ~20ms em ticks */
}

/*******************************************************************************
 * PROCESSAMENTO DE PACOTE DCC
 ******************************************************************************/
static void dcc_pkt(void) {
    if(dcc_ln < 3) return;
    
    uint8_t a = pkt[0], d = pkt[1];
    
    /* Verifica checksum */
    uint8_t x = 0;
    for(uint8_t i = 0; i < dcc_ln; i++) x ^= pkt[i];
    if(x) return;
    
    /* RESET PACKET (0x00 0x00 0x00) - Entrada no Service Mode */
    if(a == 0x00 && d == 0x00) {
        svc_mode = 1;
        svc_timeout = 1000;
        LED_ON();
        led_t = 5;
        return;
    }
    
    /* Se em Service Mode */
    if(svc_mode) {
        /* Pacote Service Mode (0x7x) */
        if((a & 0xF0) == 0x70) {
            process_service_mode();
            return;
        }
        
        /* Qualquer outro pacote válido → sai do Service Mode */
        svc_mode = 0;
    }
    
    /* Pacote Accessory (operação normal) */
    if((a & 0xC0) != 0x80) return;
    if((d & 0x80) != 0x80) return;
    
    LED_ON();
    led_t = 3;
    
    uint16_t al = a & 0x3F;
    uint16_t ah = ((~d) >> 4) & 0x07;
    uint16_t d_addr = (ah << 6) | al;
    
    uint8_t pair = (d >> 1) & 0x03;
    uint8_t cmd_r = d & 0x01;
    
    uint16_t acc_addr = ((d_addr - 1) * 4) + pair + 1;
    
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
static void fx_upd(uint8_t c) {
    if(!all_on) {
        pwm[c] = 0;
        return;
    }
    
    fx_c[c]++;
    uint8_t sp;
    
    switch(fx_tp[c]) {
    case FX_SODIUM:
        sp = (256 - fx_spd) >> 2;
        if(sp < 1) sp = 1;
        if((fx_c[c] % sp) == 0 && fx_s[c] < intens) {
            fx_s[c] += 2;
            if(fx_s[c] > intens) fx_s[c] = intens;
        }
        pwm[c] = fx_s[c];
        break;
        
    case FX_FLUOR:
        pwm[c] = (fx_c[c] < 20) ? ((rnd8() & 1) ? intens : 0) : intens;
        break;
        
    case FX_WELD:
        sp = (256 - fx_spd) >> 3;
        if(sp < 2) sp = 2;
        if((fx_c[c] % sp) == 0) {
            uint8_t r = rnd8();
            pwm[c] = (r > 80) ? intens : (r > 40) ? (intens >> 1) : 0;
        }
        break;
        
    case FX_RANDOM:
        sp = (256 - fx_spd) >> 2;
        if(sp < 5) sp = 5;
        if((fx_c[c] % sp) == 0 && rnd8() < 30) {
            fx_s[c] = fx_s[c] ? 0 : intens;
        }
        pwm[c] = fx_s[c];
        break;
        
    default:
        pwm[c] = intens;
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
            /* Para Service Mode, preâmbulo mínimo é maior */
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
 * ISR TIMER0 - PWM
 ******************************************************************************/
ISR(TIMER0_OVF_vect) {
    uint8_t p = 0, c = ++pwm_c;
    
    if(c < pwm[0]) p |= 0x01;
    if(c < pwm[1]) p |= 0x02;
    if(c < pwm[2]) p |= 0x04;
    if(c < pwm[3]) p |= 0x08;
    if(c < pwm[4]) p |= 0x10;
    if(c < pwm[5]) p |= 0x20;
    if(c < pwm[6]) p |= 0x40;
    if(c < pwm[7]) p |= 0x80;
    
    OUT_PORT = p;
    
    static uint8_t dv = 0;
    if(++dv >= 78) {
        dv = 0;
        tick = 1;
        
        /* Service Mode timeout */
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
    
    rnd = 42;
    dcc_st = ST_PRE;
    pkt_ok = 0;
    svc_mode = 0;
    svc_timeout = 0;
    all_on = 0;
    
    for(uint8_t i = 0; i < 8; i++) {
        pwm[i] = 0;
        fx_c[i] = 0;
        fx_s[i] = 0;
    }
    
    sei();
    
    /* Boot: 3 piscadas */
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
            
            for(uint8_t i = 0; i < 8; i++) {
                fx_upd(i);
            }
        }
    }
}
