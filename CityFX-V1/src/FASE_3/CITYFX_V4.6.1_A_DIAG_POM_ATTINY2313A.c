/*******************************************************************************
 * CityFX V4.6.1_A_DIAG_POM - DIAGNÓSTICO DE PACOTES POM
 * ATtiny2313A @ 8MHz Internal RC
 * 
 * BASEADO EM: V4.5.6_A_BASE (testado e funcionando)
 * 
 * PROPÓSITO: Descobrir o que a MRC envia quando tenta programar POM
 *   - Main Track funcionando NORMAL (ACC1-ACC8)
 *   - Quando recebe pacote de 5+ bytes, mostra nas saídas
 *   - Permite identificar formato do pacote POM
 * 
 * FUNCIONAMENTO:
 *   1. Boot normal (1 longa + 3 curtas = V4.6.1)
 *   2. ACC1-ACC8 funcionam NORMAL
 *   3. Quando recebe pacote LONGO (5+ bytes):
 *      - LED pisca rápido 5x
 *      - PB0-PB7 mostram o BYTE 2 do pacote (em binário)
 *      - Depois de 3 segundos, mostra BYTE 3
 *      - Depois de 3 segundos, mostra BYTE 4
 *      - Depois de 3 segundos, volta ao normal
 * 
 * COMO TESTAR:
 *   1. Coloca no Main Track
 *   2. Testa ACC1 F1 = PB0-PB7 respondem normal
 *   3. Na MRC, tenta programar CV1=5 (ou CV513=5) via POM/OPS
 *   4. Observa o que aparece nas saídas:
 *      - Anota o padrão binário de cada byte
 *      - Isso revela o formato que a MRC usa!
 * 
 * INTERPRETAÇÃO DOS BYTES:
 *   Byte 0: Sempre 10AAAAAA (endereço accessory)
 *   Byte 1: Varia conforme formato:
 *           - NOVO:   1ĀĀĀ1AA0 (bit7=1, bit3=1)
 *           - LEGADO: 0AAA11VV (bit7=0)
 *   Byte 2: Instrução CV (1110GGVV para NOVO, VVVVVVVV para LEGADO)
 *   Byte 3: CV address ou dados
 *   Byte 4: Dados
 * 
 * Boot: 1 longa + 3 curtas = V4.6.1_A_DIAG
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
 ******************************************************************************/
#define EE_SIG      2
#define EE_CV       4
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
static volatile uint8_t pkt[8];  /* Buffer maior para pacotes longos */
static volatile uint8_t pkt_ok;

static uint16_t base_addr;
static uint8_t outputs_state;
static uint8_t outputs_hw;
static uint8_t out_mode[8];
static uint8_t pulse_time;
static uint8_t pulse_cnt[8];
static uint8_t blink_tmr;
static volatile uint8_t tick, led_t;

/* Variáveis para diagnóstico */
static uint8_t diag_mode = 0;      /* 0=normal, 1-4=mostrando bytes */
static uint8_t diag_timer = 0;     /* Timer para trocar byte exibido */
static uint8_t last_pkt[8];        /* Cópia do último pacote longo */
static uint8_t last_pkt_len = 0;   /* Tamanho do último pacote longo */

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
    eew(CV_PULSE_T, 25);
    
    eew(CV_MODE + 0, MODE_ONOFF);
    eew(CV_MODE + 1, MODE_PULSE);
    eew(CV_MODE + 2, MODE_BLINK);
    eew(CV_MODE + 3, MODE_ONOFF);
    eew(CV_MODE + 4, MODE_PULSE);
    eew(CV_MODE + 5, MODE_BLINK);
    eew(CV_MODE + 6, MODE_ONOFF);
    eew(CV_MODE + 7, MODE_PULSE);
    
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
 * SALVA ESTADO
 ******************************************************************************/
static void save_state(void) {
    static uint8_t last_saved = 0xFF;
    if(outputs_state != last_saved) {
        eew(CV_STATE, outputs_state);
        last_saved = outputs_state;
    }
}

/*******************************************************************************
 * PISCA LED RÁPIDO (para indicar pacote longo recebido)
 ******************************************************************************/
static void blink_fast(uint8_t count) {
    for(uint8_t i = 0; i < count; i++) {
        LED_ON();
        _delay_ms(50);
        LED_OFF();
        _delay_ms(50);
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
 * PROCESSAMENTO DE PACOTE DCC NORMAL (ACC)
 ******************************************************************************/
static void dcc_pkt_normal(void) {
    if(dcc_ln < 3) return;
    
    uint8_t a = pkt[0], d = pkt[1];
    
    uint8_t x = 0;
    for(uint8_t i = 0; i < dcc_ln; i++) x ^= pkt[i];
    if(x) return;
    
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
    
    save_state();
    
    if(acc_addr >= base_addr && acc_addr < base_addr + 8) {
        led_t = 8;
    }
}

/*******************************************************************************
 * DETECTA E PROCESSA PACOTE LONGO (possível POM)
 ******************************************************************************/
static void check_long_packet(void) {
    /* Pacote longo = 5+ bytes */
    if(dcc_ln < 5) return;
    
    /* Verifica se é pacote Accessory (byte 0 = 10xxxxxx) */
    if((pkt[0] & 0xC0) != 0x80) return;
    
    /* Verifica checksum */
    uint8_t x = 0;
    for(uint8_t i = 0; i < dcc_ln; i++) x ^= pkt[i];
    if(x) return;
    
    /* É um pacote longo válido para Accessory! */
    /* Salva para diagnóstico */
    for(uint8_t i = 0; i < dcc_ln && i < 8; i++) {
        last_pkt[i] = pkt[i];
    }
    last_pkt_len = dcc_ln;
    
    /* Inicia modo diagnóstico */
    diag_mode = 1;  /* Começa mostrando byte 1 */
    diag_timer = 150;  /* 3 segundos (150 x 20ms) */
    
    /* Feedback: pisca 5x rápido */
    blink_fast(5);
    
    /* Mostra byte 1 nas saídas */
    OUT_PORT = last_pkt[1];
    LED_ON();  /* LED fica aceso durante diagnóstico */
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
            if(dcc_ln < 8) pkt[dcc_ln++] = dcc_by;  /* Buffer de 8 bytes */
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
    cfg_ld();
    
    dcc_st = ST_PRE;
    pkt_ok = 0;
    blink_tmr = 0;
    diag_mode = 0;
    diag_timer = 0;
    
    for(uint8_t i = 0; i < 8; i++) {
        pulse_cnt[i] = 0;
        last_pkt[i] = 0;
    }
    
    sei();
    
    /* Boot: 1 longa + 3 curtas = V4.6.1_A_DIAG */
    LED_ON(); _delay_ms(400); LED_OFF(); _delay_ms(100);
    LED_ON(); _delay_ms(100); LED_OFF(); _delay_ms(100);
    LED_ON(); _delay_ms(100); LED_OFF(); _delay_ms(100);
    LED_ON(); _delay_ms(100); LED_OFF();
    
    OUT_PORT = outputs_state;
    outputs_hw = outputs_state;
    
    for(;;) {
        wdt_reset();
        
        if(pkt_ok) {
            /* Primeiro verifica se é pacote longo */
            if(dcc_ln >= 5 && diag_mode == 0) {
                check_long_packet();
            } 
            /* Se não estiver em modo diagnóstico, processa ACC normal */
            else if(diag_mode == 0) {
                dcc_pkt_normal();
            }
            pkt_ok = 0;
        }
        
        if(tick) {
            tick = 0;
            
            /* Modo diagnóstico: mostra bytes sequencialmente */
            if(diag_mode > 0) {
                if(diag_timer > 0) {
                    diag_timer--;
                } else {
                    /* Próximo byte */
                    diag_mode++;
                    diag_timer = 150;  /* 3 segundos */
                    
                    if(diag_mode == 2 && last_pkt_len >= 3) {
                        /* Mostra byte 2 */
                        OUT_PORT = last_pkt[2];
                        blink_fast(2);  /* 2 piscadas = byte 2 */
                        LED_ON();
                    } else if(diag_mode == 3 && last_pkt_len >= 4) {
                        /* Mostra byte 3 */
                        OUT_PORT = last_pkt[3];
                        blink_fast(3);  /* 3 piscadas = byte 3 */
                        LED_ON();
                    } else if(diag_mode == 4 && last_pkt_len >= 5) {
                        /* Mostra byte 4 */
                        OUT_PORT = last_pkt[4];
                        blink_fast(4);  /* 4 piscadas = byte 4 */
                        LED_ON();
                    } else if(diag_mode == 5 && last_pkt_len >= 6) {
                        /* Mostra byte 5 (checksum) */
                        OUT_PORT = last_pkt[5];
                        blink_fast(5);  /* 5 piscadas = byte 5 */
                        LED_ON();
                    } else {
                        /* Fim do diagnóstico, volta ao normal */
                        diag_mode = 0;
                        diag_timer = 0;
                        LED_OFF();
                        OUT_PORT = outputs_state;
                    }
                }
            } else {
                /* Modo normal */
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
}
