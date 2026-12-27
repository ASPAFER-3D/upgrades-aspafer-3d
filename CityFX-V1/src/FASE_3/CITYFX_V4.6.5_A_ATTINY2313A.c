/*******************************************************************************
 * CityFX V4.6.5_A - MODELO A COM POM (SEM SWITCH) - CV1/CV513
 * ATtiny2313A @ 8MHz Internal RC
 * 
 * BASEADO EM: V4.6.4_A
 * 
 * CORREÇÕES APLICADAS:
 *   - Buffer para 2 pacotes idênticos (padrão NMRA S-9.2.1)
 *   - Checksum corrigido (usa dcc_ln ao invés de 5 fixo)
 *   - Suporte para CV1-512 E CV513-1024 (compatibilidade máxima)
 *   - CV1 = CV513 (endereço low) - Compatível com centrais antigas
 *   - CV9 = CV521 (endereço high)
 *   - CV11 = CV523 (velocidade efeitos)
 *   - CV39-46 = CV551-558 (modo por saída)
 * 
 * PROPÓSITO: Versão TESTE - POM (Programming on Main) SEM Switch
 *   - DETECÇÃO e GRAVAÇÃO de pacotes POM
 *   - SEM Switch S1
 *   - Aceita POM a qualquer momento (sem modo programação)
 *   - Suporta CV1 (compatível com centrais que não suportam CVs > 255)
 * 
 * FUNCIONAMENTO MAIN TRACK (igual V4.6.2_A - 100% PRESERVADO):
 *   - ACC1 a ACC8 controlam PB0 a PB7 individualmente
 *   - F1 = Liga saída, F2 = Desliga saída
 *   - Endereço base em EEPROM CV513 (default 1)
 *   - Estado das saídas salvo em EEPROM
 * 
 * POM (Programming on Main):
 *   - Detecta pacotes POM (NMRA S-9.2.1)
 *   - Requer 2 pacotes idênticos antes de gravar (padrão NMRA)
 *   - Suporta CV1 E CV513 (compatibilidade máxima)
 *   - Grava CVs diretamente na EEPROM
 *   - LED pisca 3x quando grava
 * 
 * Boot: 1 piscada longa + 1 curta = V4.6.5_A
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
 * EEPROM LAYOUT
 * CV513 = offset 0, CV514 = offset 1, etc.
 ******************************************************************************/
#define EE_SIG      2
#define EE_CV       4

#define CV_ADDR_L   0       /* CV513 - Endereço low */
#define CV_ADDR_H   1       /* CV514 - Endereço high */
#define CV_PULSE_T  10      /* CV523 - Velocidade efeitos (x20ms) */
#define CV_MODE     38      /* CV551-558 - Modo por saída (offset 38-45) */
#define CV_STATE    46      /* Estado das saídas */

/*******************************************************************************
 * VARIÁVEIS GLOBAIS
 ******************************************************************************/
static volatile uint16_t dcc_tm;
static volatile uint8_t dcc_pr, dcc_bi, dcc_by, dcc_ln, dcc_st;
static volatile uint8_t pkt[5];  /* Buffer aumentado para POM (5 bytes) */
static volatile uint8_t pkt_ok;

static uint16_t base_addr;
static uint8_t outputs_state;   /* Estado lógico (ligado/desligado) */
static uint8_t outputs_hw;      /* Estado real do hardware (para BLINK) */
static uint8_t out_mode[8];
static uint8_t pulse_time;
static uint8_t pulse_cnt[8];
static uint8_t blink_tmr;       /* Timer global para BLINK */
static volatile uint8_t tick, led_t;
static uint8_t pom_buffer[5];   /* Buffer para comparar 2 pacotes POM idênticos */
static uint8_t pom_count;       /* Contador de pacotes POM recebidos */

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
 * CONFIGURAÇÃO DEFAULT - MODELO A
 * Defaults: 0, 1, 2, 0, 1, 2, 0, 1
 ******************************************************************************/
static void cfg_def(void) {
    eeprom_update_byte((uint8_t*)(uintptr_t)EE_SIG, 'C');
    eeprom_update_byte((uint8_t*)(uintptr_t)(EE_SIG + 1), 'A');
    
    eew(CV_ADDR_L, 1);      /* CV513 = 1 */
    eew(CV_ADDR_H, 0);      /* CV514 = 0 */
    eew(CV_PULSE_T, 25);    /* CV523 = 25 (velocidade efeitos) */
    
    /* CV551-558: Modo por saída - 0,1,2,0,1,2,0,1 */
    eew(CV_MODE + 0, MODE_ONOFF);   /* CV551 - PB0 = ON-OFF */
    eew(CV_MODE + 1, MODE_PULSE);   /* CV552 - PB1 = PULSE */
    eew(CV_MODE + 2, MODE_BLINK);   /* CV553 - PB2 = BLINK */
    eew(CV_MODE + 3, MODE_ONOFF);   /* CV554 - PB3 = ON-OFF */
    eew(CV_MODE + 4, MODE_PULSE);   /* CV555 - PB4 = PULSE */
    eew(CV_MODE + 5, MODE_BLINK);   /* CV556 - PB5 = BLINK */
    eew(CV_MODE + 6, MODE_ONOFF);   /* CV557 - PB6 = ON-OFF */
    eew(CV_MODE + 7, MODE_PULSE);   /* CV558 - PB7 = PULSE */
    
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
    
    uint8_t v = eer(CV_PULSE_T);
    pulse_time = (v == 0 || v == 0xFF) ? 25 : v;
    
    for(uint8_t i = 0; i < 8; i++) {
        v = eer(CV_MODE + i);
        out_mode[i] = (v > 2) ? MODE_ONOFF : v;
    }
    
    outputs_state = eer(CV_STATE);
    if(outputs_state == 0xFF) outputs_state = 0;
}

/*******************************************************************************
 * SALVA ESTADO NA EEPROM
 ******************************************************************************/
static void save_state(void) {
    static uint8_t last_saved = 0xFF;
    if(outputs_state != last_saved) {
        eew(CV_STATE, outputs_state);
        last_saved = outputs_state;
    }
}

/*******************************************************************************
 * ACK VISUAL - 3 piscadas rápidas
 ******************************************************************************/
static void ack_visual(void) {
    for(uint8_t i = 0; i < 3; i++) {
        LED_OFF(); _delay_ms(60);
        LED_ON();  _delay_ms(60);
    }
}

/*******************************************************************************
 * PROCESSA SAÍDA INDIVIDUAL
 ******************************************************************************/
static void process_output(uint16_t acc_addr, uint16_t target_addr, uint8_t cmd, uint8_t bit_num) {
    if(acc_addr == target_addr) {
        if(cmd) {
            /* Liga saída */
            outputs_state |= (1 << bit_num);
            
            /* Se modo PULSE, inicia contagem */
            if(out_mode[bit_num] == MODE_PULSE) {
                pulse_cnt[bit_num] = pulse_time;
            }
        } else {
            /* Desliga saída */
            outputs_state &= ~(1 << bit_num);
            pulse_cnt[bit_num] = 0;
        }
    }
}

/*******************************************************************************
 * DETECÇÃO DE PACOTE POM (NMRA S-9.2.1)
 * Formato: 10AAAAAA 0 1ĀĀĀ1AA0 0 1110GGVV 0 VVVVVVVV 0 DDDDDDDD 0 EEEEEEEE 1
 * Onde: 1110GGVV = GG=11 (Write byte), VV = 2 bits MSB do CV
 *       VVVVVVVV = 8 bits LSB do CV (CV-1)
 *       DDDDDDDD = Valor a gravar
 * 
 * NOTA: Padrão NMRA requer 2 pacotes idênticos antes de gravar
 ******************************************************************************/
static uint8_t is_pom_packet(void) {
    if(dcc_ln < 5) return 0;  /* POM tem 5 bytes */
    
    /* Verifica checksum XOR (CORRIGIDO: usa dcc_ln ao invés de 5 fixo) */
    uint8_t x = 0;
    for(uint8_t i = 0; i < dcc_ln; i++) x ^= pkt[i];
    if(x) {
        pom_count = 0;  /* Reset se checksum inválido */
        return 0;
    }
    
    /* Byte 0: Accessory (10AAAAAA) */
    if((pkt[0] & 0xC0) != 0x80) {
        pom_count = 0;  /* Reset se não é Accessory */
        return 0;
    }
    
    /* Byte 1: POM flag (1ĀĀĀ1AA0) - bit3=1 indica POM */
    if((pkt[1] & 0x89) != 0x88) {
        pom_count = 0;  /* Reset se não é POM */
        return 0;
    }
    
    /* Byte 2: Instrução CV Write (1110GGVV) - GG=11 = Write byte */
    if((pkt[2] & 0xFC) != 0xEC) {
        pom_count = 0;  /* Reset se não é Write CV */
        return 0;
    }
    
    /* POM válido: compara com pacote anterior (padrão NMRA: 2 pacotes idênticos) */
    if(pom_count == 0) {
        /* Primeiro pacote: armazena no buffer */
        for(uint8_t i = 0; i < 5; i++) pom_buffer[i] = pkt[i];
        pom_count = 1;
        return 0;  /* Ainda não processa, espera 2º pacote */
    } else {
        /* Segundo pacote: compara com buffer */
        uint8_t match = 1;
        for(uint8_t i = 0; i < 5; i++) {
            if(pom_buffer[i] != pkt[i]) {
                match = 0;
                break;
            }
        }
        if(match) {
            /* 2 pacotes idênticos: pode processar */
            pom_count = 0;  /* Reset para próximo POM */
            return 1;
        } else {
            /* Diferente: atualiza buffer e reinicia contagem */
            for(uint8_t i = 0; i < 5; i++) pom_buffer[i] = pkt[i];
            pom_count = 1;
            return 0;
        }
    }
}

/*******************************************************************************
 * MAPEIA CV PARA OFFSET NA EEPROM
 * Suporta AMBOS: CV1-512 E CV513-1024 (compatibilidade máxima)
 * CV1 = CV513 (endereço low)
 * CV9 = CV521 (endereço high)
 * CV11 = CV523 (velocidade efeitos)
 * CV39-46 = CV551-558 (modo por saída)
 ******************************************************************************/
static uint8_t cv_to_offset(uint16_t cv_num) {
    /* Converte CV513-1024 para CV1-512 */
    if(cv_num >= 513) {
        cv_num -= 512;
    }
    
    /* Mapeamento CV -> Offset EEPROM */
    if(cv_num == 1) return CV_ADDR_L;      /* CV1 = CV513 - Endereço low */
    if(cv_num == 9) return CV_ADDR_H;      /* CV9 = CV521 - Endereço high */
    if(cv_num == 11) return CV_PULSE_T;    /* CV11 = CV523 - Velocidade efeitos */
    
    /* CV39-46 = CV551-558 - Modo por saída */
    if(cv_num >= 39 && cv_num <= 46) {
        return CV_MODE + (cv_num - 39);
    }
    
    return 0xFF;  /* CV inválido */
}

/*******************************************************************************
 * PROCESSA POM - GRAVA CV
 * Suporta CV1 E CV513 (compatibilidade máxima)
 ******************************************************************************/
static void process_pom(void) {
    /* Extrai CV e valor */
    uint16_t cv = ((pkt[2] & 0x03) << 8) | pkt[3];  /* CV - 1 */
    uint8_t value = pkt[4];  /* Valor a gravar */
    uint16_t cv_num = cv + 1;  /* CV real */
    
    /* Mapeia CV para offset EEPROM */
    uint8_t offset = cv_to_offset(cv_num);
    if(offset == 0xFF) return;  /* CV inválido */
    
    /* Valida valor conforme CV */
    if(offset == CV_ADDR_L) {
        /* CV1/CV513 = Endereço base low (1-255) */
        if(value < 1 || value > 255) return;
    } else if(offset == CV_ADDR_H) {
        /* CV9/CV521 = Endereço base high (0-7) */
        if(value > 7) return;
    } else if(offset == CV_PULSE_T) {
        /* CV11/CV523 = Velocidade efeitos (1-255) */
        if(value < 1 || value == 0xFF) return;
    } else if(offset >= CV_MODE && offset <= CV_MODE + 7) {
        /* CV39-46/CV551-558 = Modo por saída (0-2) */
        if(value > 2) return;
    }
    
    /* Grava na EEPROM */
    eew(offset, value);
    
    /* Recalcula base_addr se for CV1/CV513 ou CV9/CV521 */
    if(offset == CV_ADDR_L || offset == CV_ADDR_H) {
        base_addr = ((eer(CV_ADDR_H) & 0x07) << 8) | eer(CV_ADDR_L);
        if(base_addr < 1 || base_addr > 2040) base_addr = 1;
    }
    
    /* Recarrega pulse_time se for CV11/CV523 */
    if(offset == CV_PULSE_T) {
        pulse_time = (value == 0 || value == 0xFF) ? 25 : value;
    }
    
    /* Recarrega out_mode se for CV39-46/CV551-558 */
    if(offset >= CV_MODE && offset <= CV_MODE + 7) {
        uint8_t idx = offset - CV_MODE;
        out_mode[idx] = (value > 2) ? MODE_ONOFF : value;
    }
    
    /* ACK visual: 3 piscadas */
    ack_visual();
}

/*******************************************************************************
 * PROCESSAMENTO DE PACOTE DCC (MAIN TRACK)
 ******************************************************************************/
static void dcc_pkt(void) {
    if(dcc_ln < 3) return;
    
    uint8_t a = pkt[0], d = pkt[1];
    
    uint8_t x = 0;
    for(uint8_t i = 0; i < dcc_ln; i++) x ^= pkt[i];
    if(x) return;
    
    /* Pacote Accessory */
    if((a & 0xC0) != 0x80) return;
    if((d & 0x80) != 0x80) return;
    
    /*
     * CÁLCULO EXATO DO GEMINI v2.1.6 (QUE FUNCIONOU!)
     * SEM FILTRO DE ACTIVATE!
     */
    uint16_t d_addr = ((~d >> 4) & 0x07) << 6 | (a & 0x3F);
    uint8_t pair = (d >> 1) & 0x03;
    uint16_t acc_addr = ((d_addr - 1) * 4) + pair + 1;
    
    /* Comando ON/OFF = Bit R (bit 0) */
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
    
    /* Salva estado */
    save_state();
    
    /* Feedback estendido */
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
            if(dcc_ln < 5) pkt[dcc_ln++] = dcc_by;  /* Buffer aumentado para POM */
            dcc_bi = 0;
            dcc_by = 0;
            dcc_st = ST_END;
        }
        break;
        
    case ST_END:
        if(b == 1) {
            if(dcc_ln >= 3) pkt_ok = 1;  /* Aceita pacotes de 3 bytes (ACC) ou 5 bytes (POM) */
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
    cfg_ld();
    
    dcc_st = ST_PRE;
    pkt_ok = 0;
    blink_tmr = 0;
    pom_count = 0;  /* Inicializa contador POM */
    
    for(uint8_t i = 0; i < 8; i++) {
        pulse_cnt[i] = 0;
    }
    
    sei();
    
    /* Boot: 1 piscada longa + 1 curta = V4.6.5_A */
    LED_ON(); _delay_ms(400); LED_OFF(); _delay_ms(100);
    LED_ON(); _delay_ms(100); LED_OFF();
    
    OUT_PORT = outputs_state;
    outputs_hw = outputs_state;
    
    for(;;) {
        wdt_reset();
        
        /* Processa pacote DCC */
        if(pkt_ok) {
            /* Verifica POM primeiro (tem 5 bytes) */
            if(dcc_ln >= 5) {
                if(is_pom_packet()) {
                    process_pom();
                } else {
                    /* Não é POM válido, ignora pacotes de 5 bytes */
                }
            } else if(dcc_ln >= 3) {
                /* Pacote ACC normal (3 bytes) */
                dcc_pkt();
            }
            pkt_ok = 0;
        }
        
        if(tick) {
            tick = 0;
            
            /* LED timeout */
            if(led_t && --led_t == 0) LED_OFF();
            
            /* Timer global para BLINK */
            blink_tmr++;
            if(blink_tmr >= pulse_time) blink_tmr = 0;
            
            /* Estado BLINK: ON na primeira metade, OFF na segunda */
            uint8_t blink_on = (blink_tmr < (pulse_time >> 1));
            
            /* Monta estado do hardware */
            outputs_hw = 0;
            for(uint8_t i = 0; i < 8; i++) {
                if(outputs_state & (1 << i)) {
                    /* Saída está logicamente ligada */
                    if(out_mode[i] == MODE_BLINK) {
                        /* BLINK: depende do timer */
                        if(blink_on) outputs_hw |= (1 << i);
                    } else {
                        /* ON-OFF ou PULSE: sempre ligado */
                        outputs_hw |= (1 << i);
                    }
                }
                
                /* Processa PULSE */
                if(out_mode[i] == MODE_PULSE && pulse_cnt[i] > 0) {
                    pulse_cnt[i]--;
                    if(pulse_cnt[i] == 0) {
                        outputs_state &= ~(1 << i);
                        save_state();
                    }
                }
            }
            
            /* Atualiza hardware */
            OUT_PORT = outputs_hw;
        }
    }
}
