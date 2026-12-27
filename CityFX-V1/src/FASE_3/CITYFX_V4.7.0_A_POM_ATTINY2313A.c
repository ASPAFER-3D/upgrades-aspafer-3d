/*******************************************************************************
 * CityFX V4.7.0_A_POM - MODELO A COM POM FUNCIONAL
 * ATtiny2313A @ 8MHz Internal RC
 * 
 * BASEADO EM: V4.5.6_A_BASE + descobertas do teste POM
 * 
 * NOVIDADE: Suporta Programming on Main (POM) via MRC Prodigy!
 *   - CVs 1-80 programáveis via POM
 *   - Formato NMRA novo (CVs baixos para compatibilidade)
 *   - ACC normal continua funcionando
 *   - LED pisca 3x quando grava CV
 * 
 * MAPEAMENTO CVs (NMRA novo padrão):
 *   - CV1:  Endereço low (default 1)
 *   - CV9:  Endereço high (default 0)
 *   - CV11: Velocidade efeitos (default 25)
 *   - CV29: Config (bit 5 = endereço longo)
 *   - CV39-46: Modo por saída PB0-PB7 (0=ON-OFF, 1=PULSE, 2=BLINK)
 *   - CV47: Estado das saídas (salvo automaticamente)
 * 
 * FUNCIONAMENTO ACC:
 *   - ACC1 a ACC8 controlam PB0 a PB7 individualmente
 *   - F1 = Liga saída, F2 = Desliga saída
 * 
 * MODOS POR SAÍDA:
 *   - 0 = ON-OFF: F1 liga, F2 desliga
 *   - 1 = PULSE: F1 liga, desliga sozinho após tempo
 *   - 2 = BLINK: F1 inicia pisca-pisca, F2 para
 * 
 * DEFAULTS MODELO A:
 *   - CV39 (PB0) = 0 (ON-OFF)
 *   - CV40 (PB1) = 1 (PULSE)
 *   - CV41 (PB2) = 2 (BLINK)
 *   - CV42 (PB3) = 0 (ON-OFF)
 *   - CV43 (PB4) = 1 (PULSE)
 *   - CV44 (PB5) = 2 (BLINK)
 *   - CV45 (PB6) = 0 (ON-OFF)
 *   - CV46 (PB7) = 1 (PULSE)
 * 
 * Boot: 1 longa + 4 curtas = V4.7.0_A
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
 * MODOS DE OPERAÇÃO
 ******************************************************************************/
#define MODE_ONOFF  0
#define MODE_PULSE  1
#define MODE_BLINK  2

/*******************************************************************************
 * EEPROM LAYOUT - CVs NMRA NOVOS (1-80)
 * EEPROM offset 2-3 = Signature
 * EEPROM offset 4+ = CVs (CV1 = offset 4, CV2 = offset 5, etc.)
 * 
 * ATENÇÃO: ATtiny2313A tem bug nos bytes 0 e 1 da EEPROM!
 ******************************************************************************/
#define EE_SIG          2       /* Signature "CA" */
#define EE_CV_BASE      4       /* CV1 começa aqui */

/* CVs usados (offset = CV - 1) */
#define CV_ADDR_L       1       /* CV1 - Endereço low */
#define CV_ADDR_H       9       /* CV9 - Endereço high */
#define CV_SPEED        11      /* CV11 - Velocidade efeitos */
#define CV_CONFIG       29      /* CV29 - Configuração */
#define CV_MODE_BASE    39      /* CV39-46 - Modo por saída */
#define CV_STATE        47      /* CV47 - Estado das saídas */

/* Macro para acessar CV na EEPROM */
#define EE_CV(cv)       (EE_CV_BASE + (cv) - 1)

/*******************************************************************************
 * VARIÁVEIS GLOBAIS
 ******************************************************************************/
static volatile uint16_t dcc_tm;
static volatile uint8_t dcc_pr, dcc_bi, dcc_by, dcc_ln, dcc_st;
static volatile uint8_t pkt[6];  /* Buffer para pacotes (ACC=3, POM=5-6) */
static volatile uint8_t pkt_ok;

static uint16_t base_addr;
static uint8_t outputs_state;
static uint8_t outputs_hw;
static uint8_t out_mode[8];
static uint8_t pulse_time;
static uint8_t pulse_cnt[8];
static uint8_t blink_tmr;
static volatile uint8_t tick, led_t;

/* Para detecção de pacote POM duplicado */
static uint8_t last_pom_cv = 0;
static uint8_t last_pom_val = 0;
static uint8_t pom_count = 0;

/*******************************************************************************
 * FUNÇÕES EEPROM
 ******************************************************************************/
static uint8_t ee_read(uint8_t cv) {
    if(cv < 1 || cv > 80) return 0xFF;
    return eeprom_read_byte((uint8_t*)(uintptr_t)(EE_CV(cv)));
}

static void ee_write(uint8_t cv, uint8_t val) {
    if(cv < 1 || cv > 80) return;
    eeprom_update_byte((uint8_t*)(uintptr_t)(EE_CV(cv)), val);
}

/*******************************************************************************
 * ACK VISUAL - 3 piscadas rápidas (confirma gravação POM)
 ******************************************************************************/
static void ack_visual(void) {
    for(uint8_t i = 0; i < 3; i++) {
        LED_ON();
        _delay_ms(60);
        LED_OFF();
        _delay_ms(60);
    }
}

/*******************************************************************************
 * CONFIGURAÇÃO DEFAULT - MODELO A
 ******************************************************************************/
static void cfg_def(void) {
    /* Signature */
    eeprom_update_byte((uint8_t*)(uintptr_t)EE_SIG, 'C');
    eeprom_update_byte((uint8_t*)(uintptr_t)(EE_SIG + 1), 'A');
    
    /* CVs básicos */
    ee_write(CV_ADDR_L, 1);     /* CV1 = 1 */
    ee_write(CV_ADDR_H, 0);     /* CV9 = 0 */
    ee_write(CV_SPEED, 25);     /* CV11 = 25 */
    ee_write(CV_CONFIG, 0);     /* CV29 = 0 */
    
    /* CV39-46: Modo por saída - 0,1,2,0,1,2,0,1 */
    ee_write(CV_MODE_BASE + 0, MODE_ONOFF);   /* CV39 - PB0 */
    ee_write(CV_MODE_BASE + 1, MODE_PULSE);   /* CV40 - PB1 */
    ee_write(CV_MODE_BASE + 2, MODE_BLINK);   /* CV41 - PB2 */
    ee_write(CV_MODE_BASE + 3, MODE_ONOFF);   /* CV42 - PB3 */
    ee_write(CV_MODE_BASE + 4, MODE_PULSE);   /* CV43 - PB4 */
    ee_write(CV_MODE_BASE + 5, MODE_BLINK);   /* CV44 - PB5 */
    ee_write(CV_MODE_BASE + 6, MODE_ONOFF);   /* CV45 - PB6 */
    ee_write(CV_MODE_BASE + 7, MODE_PULSE);   /* CV46 - PB7 */
    
    ee_write(CV_STATE, 0);      /* CV47 = 0 */
}

/*******************************************************************************
 * CARREGA CONFIGURAÇÃO DA EEPROM
 ******************************************************************************/
static void cfg_load(void) {
    /* Verifica signature */
    if(eeprom_read_byte((uint8_t*)(uintptr_t)EE_SIG) != 'C' || 
       eeprom_read_byte((uint8_t*)(uintptr_t)(EE_SIG + 1)) != 'A') {
        cfg_def();
    }
    
    /* Endereço */
    base_addr = ((ee_read(CV_ADDR_H) & 0x07) << 8) | ee_read(CV_ADDR_L);
    if(base_addr < 1 || base_addr > 2040) base_addr = 1;
    
    /* Velocidade efeitos */
    uint8_t v = ee_read(CV_SPEED);
    pulse_time = (v == 0 || v == 0xFF) ? 25 : v;
    
    /* Modos por saída */
    for(uint8_t i = 0; i < 8; i++) {
        v = ee_read(CV_MODE_BASE + i);
        out_mode[i] = (v > 2) ? MODE_ONOFF : v;
    }
    
    /* Estado das saídas */
    outputs_state = ee_read(CV_STATE);
    if(outputs_state == 0xFF) outputs_state = 0;
}

/*******************************************************************************
 * APLICA MUDANÇA DE CV (recarrega configuração relevante)
 ******************************************************************************/
static void apply_cv_change(uint8_t cv) {
    uint8_t v;
    
    switch(cv) {
        case CV_ADDR_L:
        case CV_ADDR_H:
            /* Recarrega endereço */
            base_addr = ((ee_read(CV_ADDR_H) & 0x07) << 8) | ee_read(CV_ADDR_L);
            if(base_addr < 1 || base_addr > 2040) base_addr = 1;
            break;
            
        case CV_SPEED:
            v = ee_read(CV_SPEED);
            pulse_time = (v == 0 || v == 0xFF) ? 25 : v;
            break;
            
        default:
            /* CV39-46: Modos */
            if(cv >= CV_MODE_BASE && cv < CV_MODE_BASE + 8) {
                uint8_t idx = cv - CV_MODE_BASE;
                v = ee_read(cv);
                out_mode[idx] = (v > 2) ? MODE_ONOFF : v;
            }
            break;
    }
}

/*******************************************************************************
 * SALVA ESTADO DAS SAÍDAS
 ******************************************************************************/
static void save_state(void) {
    static uint8_t last_saved = 0xFF;
    if(outputs_state != last_saved) {
        ee_write(CV_STATE, outputs_state);
        last_saved = outputs_state;
    }
}

/*******************************************************************************
 * PROCESSA SAÍDA INDIVIDUAL
 ******************************************************************************/
static void process_output(uint16_t acc_addr, uint16_t target_addr, uint8_t cmd, uint8_t bit_num) {
    if(acc_addr == target_addr) {
        if(cmd) {
            outputs_state |= (1 << bit_num);
            if(out_mode[bit_num] == MODE_PULSE) {
                pulse_cnt[bit_num] = pulse_time;
            }
        } else {
            outputs_state &= ~(1 << bit_num);
            pulse_cnt[bit_num] = 0;
        }
    }
}

/*******************************************************************************
 * PROCESSA PACOTE POM (Programming on Main)
 * 
 * Formato MRC (descoberto por teste):
 * A MRC envia pacotes POM que o decoder recebe e grava o CV.
 * O CV é passado diretamente (CV1, CV9, etc.)
 * 
 * Formato NMRA Legacy para Accessory:
 * {preamble} 10AAAAAA 0 0AAA11VV 0 VVVVVVVV 0 DDDDDDDD 0 EEEEEEEE 1
 * 
 * Formato NMRA Novo para Accessory:
 * {preamble} 10AAAAAA 0 1ĀĀĀ1AA0 0 1110GGVV 0 VVVVVVVV 0 DDDDDDDD 0 EEEEEEEE 1
 * 
 * Vamos aceitar ambos os formatos!
 ******************************************************************************/
static void process_pom(void) {
    /* Precisa de pelo menos 5 bytes para POM */
    if(dcc_ln < 5) return;
    
    /* Byte 0: deve ser Accessory (10xxxxxx) */
    if((pkt[0] & 0xC0) != 0x80) return;
    
    /* Checksum */
    uint8_t x = 0;
    for(uint8_t i = 0; i < dcc_ln; i++) x ^= pkt[i];
    if(x != 0) return;
    
    uint8_t cv = 0;
    uint8_t val = 0;
    
    /* Detecta formato pelo byte 1 */
    if((pkt[1] & 0x80) == 0) {
        /*
         * FORMATO LEGADO: 0AAA11VV
         * Byte 1: 0AAA11VV (bit7=0, bits 3-2 = 11)
         * Byte 2: VVVVVVVV (CV low)
         * Byte 3: DDDDDDDD (valor)
         */
        if((pkt[1] & 0x0C) != 0x0C) return;  /* Bits 3-2 devem ser 11 */
        
        /* CV = (VV << 8) | VVVVVVVV + 1 */
        uint16_t cv_full = ((pkt[1] & 0x03) << 8) | pkt[2];
        cv = (cv_full + 1) & 0xFF;  /* Pega só os 8 bits baixos */
        val = pkt[3];
        
    } else {
        /*
         * FORMATO NOVO: 1ĀĀĀ1AA0
         * Byte 1: 1ĀĀĀ1AA0 (bit7=1, bit3=1, bit0=0)
         * Byte 2: 1110GGVV (instrução CV, GG=11 para write)
         * Byte 3: VVVVVVVV (CV low)
         * Byte 4: DDDDDDDD (valor)
         */
        if(dcc_ln < 6) return;
        
        /* Verifica bit 3 = 1 (indica POM) e bit 0 = 0 */
        if((pkt[1] & 0x09) != 0x08) return;
        
        /* Byte 2: deve ser instrução CV (1110xxxx) */
        if((pkt[2] & 0xF0) != 0xE0) return;
        
        /* GG = bits 3-2 do byte 2 (11 = write byte) */
        if((pkt[2] & 0x0C) != 0x0C) return;
        
        /* CV = (VV << 8) | VVVVVVVV + 1 */
        uint16_t cv_full = ((pkt[2] & 0x03) << 8) | pkt[3];
        cv = (cv_full + 1) & 0xFF;
        val = pkt[4];
    }
    
    /* Verifica se CV está no range válido (1-80) */
    if(cv < 1 || cv > 80) return;
    
    /*
     * NMRA requer 2 pacotes idênticos antes de gravar!
     * Conta pacotes iguais
     */
    if(cv == last_pom_cv && val == last_pom_val) {
        pom_count++;
    } else {
        last_pom_cv = cv;
        last_pom_val = val;
        pom_count = 1;
    }
    
    /* Só grava após receber 2 pacotes idênticos */
    if(pom_count >= 2) {
        ee_write(cv, val);
        apply_cv_change(cv);
        
        /* ACK visual */
        ack_visual();
        
        /* Reset contador */
        pom_count = 0;
        last_pom_cv = 0;
    }
}

/*******************************************************************************
 * PROCESSAMENTO DE PACOTE DCC
 ******************************************************************************/
static void dcc_pkt(void) {
    if(dcc_ln < 3) return;
    
    /* Checksum geral */
    uint8_t x = 0;
    for(uint8_t i = 0; i < dcc_ln; i++) x ^= pkt[i];
    if(x) return;
    
    /* Byte 0: deve ser Accessory (10xxxxxx) */
    if((pkt[0] & 0xC0) != 0x80) return;
    
    /*
     * Decide se é pacote ACC normal ou POM
     * ACC normal: 3 bytes
     * POM: 5-6 bytes
     */
    if(dcc_ln >= 5) {
        /* Tenta processar como POM */
        process_pom();
        return;
    }
    
    /* Pacote ACC normal (3 bytes) */
    uint8_t a = pkt[0], d = pkt[1];
    
    /* Byte 1: deve ter bit 7 = 1 para ACC normal */
    if((d & 0x80) != 0x80) return;
    
    /* Cálculo do endereço ACC */
    uint16_t d_addr = ((~d >> 4) & 0x07) << 6 | (a & 0x3F);
    uint8_t pair = (d >> 1) & 0x03;
    uint16_t acc_addr = ((d_addr - 1) * 4) + pair + 1;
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
            if(dcc_ln < 6) pkt[dcc_ln++] = dcc_by;  /* Buffer de 6 bytes */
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
    cfg_load();
    
    dcc_st = ST_PRE;
    pkt_ok = 0;
    blink_tmr = 0;
    pom_count = 0;
    last_pom_cv = 0;
    last_pom_val = 0;
    
    for(uint8_t i = 0; i < 8; i++) {
        pulse_cnt[i] = 0;
    }
    
    sei();
    
    /* Boot: 1 longa + 4 curtas = V4.7.0_A */
    LED_ON(); _delay_ms(400); LED_OFF(); _delay_ms(100);
    LED_ON(); _delay_ms(100); LED_OFF(); _delay_ms(100);
    LED_ON(); _delay_ms(100); LED_OFF(); _delay_ms(100);
    LED_ON(); _delay_ms(100); LED_OFF(); _delay_ms(100);
    LED_ON(); _delay_ms(100); LED_OFF();
    
    OUT_PORT = outputs_state;
    outputs_hw = outputs_state;
    
    for(;;) {
        wdt_reset();
        
        if(pkt_ok) {
            dcc_pkt();
            pkt_ok = 0;
        }
        
        if(tick) {
            tick = 0;
            
            if(led_t && --led_t == 0) LED_OFF();
            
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
                
                if(out_mode[i] == MODE_PULSE && pulse_cnt[i] > 0) {
                    pulse_cnt[i]--;
                    if(pulse_cnt[i] == 0) {
                        outputs_state &= ~(1 << i);
                        save_state();
                    }
                }
            }
            
            OUT_PORT = outputs_hw;
        }
    }
}
