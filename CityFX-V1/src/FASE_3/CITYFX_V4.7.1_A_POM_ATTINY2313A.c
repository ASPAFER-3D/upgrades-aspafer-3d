/*******************************************************************************
 * CityFX V4.7.1_A_POM - MODELO A COM POM OTIMIZADO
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
 * Boot: 1 longa + 4 curtas = V4.7.1_A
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
#define BT              150
#define TN              50
#define TG              500
#define PM              10

#define DS0             0
#define DS1             1
#define DS2             2

/*******************************************************************************
 * MODOS DE OPERAÇÃO
 ******************************************************************************/
#define MO              0
#define MP              1
#define MB              2

/*******************************************************************************
 * EEPROM LAYOUT - CVs NMRA NOVOS (1-80)
 * EEPROM offset 2-3 = Signature
 * EEPROM offset 4+ = CVs (CV1 = offset 4, CV2 = offset 5, etc.)
 * 
 * ATENÇÃO: ATtiny2313A tem bug nos bytes 0 e 1 da EEPROM!
 ******************************************************************************/
#define ES              2       /* Signature "CA" */
#define ECB             4       /* CV1 começa aqui */

/* CVs usados (offset = CV - 1) */
#define CAL             1       /* CV1 - Endereço low */
#define CAH             9       /* CV9 - Endereço high */
#define CS              11      /* CV11 - Velocidade efeitos */
#define CC              29      /* CV29 - Configuração */
#define CM              39      /* CV39-46 - Modo por saída */
#define CST             47      /* CV47 - Estado das saídas */

/* Macro para acessar CV na EEPROM */
#define EC(cv)          (ECB + (cv) - 1)

/*******************************************************************************
 * VARIÁVEIS GLOBAIS
 ******************************************************************************/
static volatile uint16_t dcc_tm;
static volatile uint8_t dcc_pr, dcc_bi, dcc_by, dcc_ln, dcc_st;
static volatile uint8_t pkt[6];  /* Buffer para pacotes (ACC=3, POM=5-6) */
static volatile uint8_t pkt_ok;

static uint16_t ba;
static uint8_t os;
static uint8_t oh;
static uint8_t om[8];
static uint8_t pt;
static uint8_t pc[8] = {0};
static uint8_t bt;
static volatile uint8_t tick, led_t;

/* Para detecção de pacote POM duplicado */
static uint8_t lpv = 0;
static uint8_t lpw = 0;
static uint8_t pom_count = 0;

/*******************************************************************************
 * FUNÇÕES EEPROM
 ******************************************************************************/
static uint8_t er(uint8_t cv) {
    if(cv < 1 || cv > 80) return 0xFF;
    return eeprom_read_byte((uint8_t*)(uintptr_t)(EC(cv)));
}

static void ew(uint8_t cv, uint8_t val) {
    if(cv < 1 || cv > 80) return;
    eeprom_update_byte((uint8_t*)(uintptr_t)(EC(cv)), val);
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
static void cd(void) {
    /* Signature */
    eeprom_update_byte((uint8_t*)(uintptr_t)ES, 'C');
    eeprom_update_byte((uint8_t*)(uintptr_t)(ES + 1), 'A');
    
    /* CVs básicos */
    ew(CAL, 1);     /* CV1 = 1 */
    ew(CAH, 0);     /* CV9 = 0 */
    ew(CS, 25);     /* CV11 = 25 */
    ew(CC, 0);     /* CV29 = 0 */
    
    /* CV39-46: Modo por saída - 0,1,2,0,1,2,0,1 */
    ew(CM + 0, MO);   /* CV39 - PB0 */
    ew(CM + 1, MP);   /* CV40 - PB1 */
    ew(CM + 2, MB);   /* CV41 - PB2 */
    ew(CM + 3, MO);   /* CV42 - PB3 */
    ew(CM + 4, MP);   /* CV43 - PB4 */
    ew(CM + 5, MB);   /* CV44 - PB5 */
    ew(CM + 6, MO);   /* CV45 - PB6 */
    ew(CM + 7, MP);   /* CV46 - PB7 */
    
    ew(CST, 0);      /* CV47 = 0 */
}

/*******************************************************************************
 * CARREGA CONFIGURAÇÃO DA EEPROM
 ******************************************************************************/
static void cl(void) {
    /* Verifica signature */
    if(eeprom_read_byte((uint8_t*)(uintptr_t)ES) != 'C' || 
       eeprom_read_byte((uint8_t*)(uintptr_t)(ES + 1)) != 'A') {
        cd();
    }
    
    /* Endereço */
    ba = ((er(CAH) & 0x07) << 8) | er(CAL);
    if(ba < 1 || ba > 2040) ba = 1;
    
    /* Velocidade efeitos */
    uint8_t v = er(CS);
    pt = (v == 0 || v == 0xFF) ? 25 : v;
    
    /* Modos por saída */
    for(uint8_t i = 0; i < 8; i++) {
        v = er(CM + i);
        om[i] = (v > 2) ? MO : v;
    }
    
    /* Estado das saídas */
    os = er(CST);
    if(os == 0xFF) os = 0;
}

/*******************************************************************************
 * APLICA MUDANÇA DE CV (recarrega configuração relevante)
 ******************************************************************************/
static void apply_cv_change(uint8_t cv) {
    uint8_t v;
    
    switch(cv) {
        case CAL:
        case CAH:
            /* Recarrega endereço */
            ba = ((er(CAH) & 0x07) << 8) | er(CAL);
            if(ba < 1 || ba > 2040) ba = 1;
            break;
            
        case CS:
            v = er(CS);
            pt = (v == 0 || v == 0xFF) ? 25 : v;
            break;
            
        default:
            /* CV39-46: Modos */
            if(cv >= CM && cv < CM + 8) {
                uint8_t idx = cv - CM;
                v = er(cv);
                om[idx] = (v > 2) ? MO : v;
            }
            break;
    }
}

/*******************************************************************************
 * SALVA ESTADO DAS SAÍDAS
 ******************************************************************************/
static void save_state(void) {
    static uint8_t last_saved = 0xFF;
    if(os != last_saved) {
        ew(CST, os);
        last_saved = os;
    }
}

/*******************************************************************************
 * PROCESSA SAÍDA INDIVIDUAL
 ******************************************************************************/
static void process_output(uint16_t acc_addr, uint16_t target_addr, uint8_t cmd, uint8_t bit_num) {
    if(acc_addr == target_addr) {
        if(cmd) {
            os |= (1 << bit_num);
            if(om[bit_num] == MP) {
                pc[bit_num] = pt;
            }
        } else {
            os &= ~(1 << bit_num);
            pc[bit_num] = 0;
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
    if(cv == lpv && val == lpw) {
        pom_count++;
    } else {
        lpv = cv;
        lpw = val;
        pom_count = 1;
    }
    
    /* Só grava após receber 2 pacotes idênticos */
    if(pom_count >= 2) {
        ew(cv, val);
        apply_cv_change(cv);
        
        /* ACK visual */
        ack_visual();
        
        /* Reset contador */
        pom_count = 0;
        lpv = 0;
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
    process_output(acc_addr, ba + 0, cmd, 0);
    process_output(acc_addr, ba + 1, cmd, 1);
    process_output(acc_addr, ba + 2, cmd, 2);
    process_output(acc_addr, ba + 3, cmd, 3);
    process_output(acc_addr, ba + 4, cmd, 4);
    process_output(acc_addr, ba + 5, cmd, 5);
    process_output(acc_addr, ba + 6, cmd, 6);
    process_output(acc_addr, ba + 7, cmd, 7);
    
    save_state();
    
    if(acc_addr >= ba && acc_addr < ba + 8) {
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
    
    if(w < TN) return;
    if(w > TG) {
        dcc_st = DS0;
        dcc_pr = 0;
        return;
    }
    
    uint8_t b = (w < BT) ? 1 : 0;
    
    switch(dcc_st) {
    case DS0:
        if(b == 1) {
            dcc_pr++;
        } else {
            if(dcc_pr >= PM) {
                dcc_st = DS1;
                dcc_bi = 0;
                dcc_by = 0;
                dcc_ln = 0;
            }
            dcc_pr = 0;
        }
        break;
        
    case DS1:
        dcc_by = (dcc_by << 1) | b;
        dcc_bi++;
        if(dcc_bi == 8) {
            if(dcc_ln < 6) pkt[dcc_ln++] = dcc_by;  /* Buffer de 6 bytes */
            dcc_bi = 0;
            dcc_by = 0;
            dcc_st = DS2;
        }
        break;
        
    case DS2:
        if(b == 1) {
            if(dcc_ln >= 3) pkt_ok = 1;
            dcc_st = DS0;
            dcc_pr = 1;
        } else {
            dcc_st = DS1;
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
    cl();
    
    dcc_st = DS0;
    pkt_ok = 0;
    bt = 0;
    pom_count = 0;
    lpv = 0;
    lpw = 0;
    
    for(uint8_t i = 0; i < 8; i++) {
        pc[i] = 0;
    }
    
    sei();
    
    /* Boot: 1 longa + 4 curtas = V4.7.0_A */
    LED_ON(); _delay_ms(400); LED_OFF(); _delay_ms(100);
    LED_ON(); _delay_ms(100); LED_OFF(); _delay_ms(100);
    LED_ON(); _delay_ms(100); LED_OFF(); _delay_ms(100);
    LED_ON(); _delay_ms(100); LED_OFF(); _delay_ms(100);
    LED_ON(); _delay_ms(100); LED_OFF();
    
    OUT_PORT = os;
    oh = os;
    
    for(;;) {
        wdt_reset();
        
        if(pkt_ok) {
            dcc_pkt();
            pkt_ok = 0;
        }
        
        if(tick) {
            tick = 0;
            
            if(led_t && --led_t == 0) LED_OFF();
            
            bt++;
            if(bt >= pt) bt = 0;
            
            uint8_t blink_on = (bt < (pt >> 1));
            
            oh = 0;
            for(uint8_t i = 0; i < 8; i++) {
                if(os & (1 << i)) {
                    if(om[i] == MB) {
                        if(blink_on) oh |= (1 << i);
                    } else {
                        oh |= (1 << i);
                    }
                }
                
                if(om[i] == MP && pc[i] > 0) {
                    pc[i]--;
                    if(pc[i] == 0) {
                        os &= ~(1 << i);
                        save_state();
                    }
                }
            }
            
            OUT_PORT = oh;
        }
    }
}
