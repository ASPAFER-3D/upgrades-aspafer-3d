/*******************************************************************************
 * CITYFX_A - MODELO A (UNITÁRIO: ACC1-8 controlam PB0-PB7 separadamente)
 * ATtiny2313A @ 8MHz Internal RC
 * Versão: 1.0 FINAL
 * 
 * ═══════════════════════════════════════════════════════════════════════════
 * CONFIGURAÇÃO - MODIFICAR AQUI ANTES DE GRAVAR!
 * ═══════════════════════════════════════════════════════════════════════════
 ******************************************************************************/

/* ENDEREÇO DCC BASE (1-2040)
 * Endereço completo = (HIGH << 8) | LOW
 * Exemplo: HIGH=0, LOW=1 = Endereço 1 (ACC1-ACC8 controlam PB0-PB7)
 * Exemplo: HIGH=0, LOW=9 = Endereço 9 (ACC9-ACC16 controlam PB0-PB7)
 */
#define DEFAULT_ADDR_LOW      1    /* 1-255 */
#define DEFAULT_ADDR_HIGH     0    /* 0-7 */

/* TEMPOS (1-255, cada unidade = 20ms)
 * Exemplo: 25 = 500ms, 50 = 1s, 100 = 2s
 */
#define DEFAULT_PULSE_TIME    25   /* Tempo do pulso (500ms) */
#define DEFAULT_BLINK_TIME    25   /* Período do pisca-pisca (500ms ciclo) */

/* MODOS POR SAÍDA:
 *   0 = ON-OFF: F1 liga, F2 desliga (mantém estado)
 *   1 = PULSE:  F1 liga temporário, desliga sozinho após tempo
 *   2 = BLINK:  F1 inicia pisca-pisca contínuo, F2 para
 */
#define DEFAULT_MODE_PB0      0    /* PB0 = ON-OFF */
#define DEFAULT_MODE_PB1      0    /* PB1 = ON-OFF */
#define DEFAULT_MODE_PB2      0    /* PB2 = ON-OFF */
#define DEFAULT_MODE_PB3      0    /* PB3 = ON-OFF */
#define DEFAULT_MODE_PB4      1    /* PB4 = PULSE */
#define DEFAULT_MODE_PB5      1    /* PB5 = PULSE */
#define DEFAULT_MODE_PB6      2    /* PB6 = BLINK */
#define DEFAULT_MODE_PB7      2    /* PB7 = BLINK */

/******************************************************************************/
/*                    NÃO MODIFICAR ABAIXO DESTA LINHA                        */
/******************************************************************************/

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
 * DCC TIMING (valores em µs com prescaler /8 = 1µs/tick)
 ******************************************************************************/
#define BIT_THRESHOLD   150    /* <150µs = bit 1, >150µs = bit 0 */
#define T_NOISE         50     /* Ignora pulsos < 50µs */
#define T_GAP           500    /* Gap > 500µs = reset */
#define PRE_MIN         10     /* Mínimo de 1s no preâmbulo */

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
 * EEPROM LAYOUT (evita bytes 0-1 que são problemáticos no ATtiny2313A)
 ******************************************************************************/
#define EE_SIG      2          /* Assinatura 'CA' */
#define EE_CV       4          /* Base dos CVs */

#define CV_ADDR_L   0          /* CV1: Endereço low */
#define CV_ADDR_H   1          /* CV9: Endereço high */
#define CV_PULSE_T  10         /* CV10: Tempo pulso */
#define CV_BLINK_T  11         /* CV11: Tempo blink */
#define CV_MODE     38         /* CV38-45: Modo por saída */
#define CV_STATE    46         /* CV46: Estado persistente */

/*******************************************************************************
 * VARIÁVEIS GLOBAIS
 ******************************************************************************/
/* DCC Decoder */
static volatile uint16_t dcc_tm;
static volatile uint8_t dcc_pr, dcc_bi, dcc_by, dcc_ln, dcc_st;
static volatile uint8_t pkt[4];
static volatile uint8_t pkt_ok;

/* Configuração */
static uint16_t base_addr;
static uint8_t out_mode[8];
static uint8_t pulse_time;
static uint8_t blink_time;

/* Estado */
static uint8_t outputs_state;      /* Estado lógico (salvo em EEPROM) */
static uint8_t outputs_hw;         /* Estado físico (com blink aplicado) */
static uint8_t pulse_cnt[8];
static uint8_t blink_tmr;
static volatile uint8_t tick;
static volatile uint8_t led_t;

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
    
    eew(CV_ADDR_L, DEFAULT_ADDR_LOW);
    eew(CV_ADDR_H, DEFAULT_ADDR_HIGH);
    eew(CV_PULSE_T, DEFAULT_PULSE_TIME);
    eew(CV_BLINK_T, DEFAULT_BLINK_TIME);
    
    eew(CV_MODE + 0, DEFAULT_MODE_PB0);
    eew(CV_MODE + 1, DEFAULT_MODE_PB1);
    eew(CV_MODE + 2, DEFAULT_MODE_PB2);
    eew(CV_MODE + 3, DEFAULT_MODE_PB3);
    eew(CV_MODE + 4, DEFAULT_MODE_PB4);
    eew(CV_MODE + 5, DEFAULT_MODE_PB5);
    eew(CV_MODE + 6, DEFAULT_MODE_PB6);
    eew(CV_MODE + 7, DEFAULT_MODE_PB7);
    
    eew(CV_STATE, 0);
}

/*******************************************************************************
 * CARREGA CONFIGURAÇÃO
 ******************************************************************************/
static void cfg_ld(void) {
    /* Verifica assinatura */
    if(eeprom_read_byte((uint8_t*)(uintptr_t)EE_SIG) != 'C' || 
       eeprom_read_byte((uint8_t*)(uintptr_t)(EE_SIG + 1)) != 'A') {
        cfg_def();
    }
    
    /* Endereço base */
    base_addr = ((eer(CV_ADDR_H) & 0x07) << 8) | eer(CV_ADDR_L);
    if(base_addr < 1 || base_addr > 2040) base_addr = 1;
    
    /* Tempos */
    uint8_t v = eer(CV_PULSE_T);
    pulse_time = (v == 0 || v == 0xFF) ? DEFAULT_PULSE_TIME : v;
    
    v = eer(CV_BLINK_T);
    blink_time = (v == 0 || v == 0xFF) ? DEFAULT_BLINK_TIME : v;
    
    /* Modos por saída */
    for(uint8_t i = 0; i < 8; i++) {
        v = eer(CV_MODE + i);
        out_mode[i] = (v > 2) ? MODE_ONOFF : v;
    }
    
    /* Estado salvo */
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
 * PROCESSA SAÍDA INDIVIDUAL
 ******************************************************************************/
static void process_output(uint16_t acc_addr, uint8_t bit_num, uint8_t cmd) {
    if(acc_addr != base_addr + bit_num) return;
    
    LED_ON();
    led_t = 8;  /* LED aceso por 160ms */
    
    if(cmd) {
        /* F1: Liga */
        outputs_state |= (1 << bit_num);
        if(out_mode[bit_num] == MODE_PULSE) {
            pulse_cnt[bit_num] = pulse_time;
        }
    } else {
        /* F2: Desliga */
        outputs_state &= ~(1 << bit_num);
        pulse_cnt[bit_num] = 0;
    }
}

/*******************************************************************************
 * PROCESSAMENTO DE PACOTE DCC
 ******************************************************************************/
static void dcc_pkt(void) {
    if(dcc_ln < 3) return;
    
    uint8_t a = pkt[0], d = pkt[1];
    
    /* Verifica checksum XOR */
    uint8_t x = 0;
    for(uint8_t i = 0; i < dcc_ln; i++) x ^= pkt[i];
    if(x) return;
    
    /* Verifica formato de pacote accessory básico */
    if((a & 0xC0) != 0x80) return;  /* Byte 0: 10AAAAAA */
    if((d & 0x80) != 0x80) return;  /* Byte 1: 1AAACDCC */
    
    /* Decodifica endereço NMRA S-9.2.1 */
    uint16_t d_addr = ((~d >> 4) & 0x07) << 6 | (a & 0x3F);
    uint8_t pair = (d >> 1) & 0x03;
    uint16_t acc_addr = ((d_addr - 1) * 4) + pair + 1;
    uint8_t cmd = d & 0x01;  /* 1=F1 (liga), 0=F2 (desliga) */
    
    /* Pisca LED para qualquer pacote ACC na faixa */
    if(acc_addr >= base_addr && acc_addr < base_addr + 8) {
        LED_ON();
        led_t = 3;
    }
    
    /* Processa cada saída */
    for(uint8_t i = 0; i < 8; i++) {
        process_output(acc_addr, i, cmd);
    }
    
    save_state();
}

/*******************************************************************************
 * ISR INT0 - RECEPÇÃO DCC (borda de descida)
 ******************************************************************************/
ISR(INT0_vect) {
    uint16_t n = TCNT1, w;
    
    /* Calcula largura do pulso */
    w = (n >= dcc_tm) ? (n - dcc_tm) : ((0xFFFF - dcc_tm) + n + 1);
    dcc_tm = n;
    
    /* Filtra ruído e detecta gap */
    if(w < T_NOISE) return;
    if(w > T_GAP) {
        dcc_st = ST_PRE;
        dcc_pr = 0;
        return;
    }
    
    /* Determina valor do bit */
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
            if(dcc_ln < 4) pkt[dcc_ln++] = dcc_by;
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
    if(++dv >= 78) {  /* 8MHz/8/256 = ~3906Hz, /78 = ~50Hz */
        dv = 0;
        tick = 1;
    }
}

/*******************************************************************************
 * INICIALIZAÇÃO DO HARDWARE
 ******************************************************************************/
static void hw_init(void) {
    /* Saídas PB0-PB7 */
    OUT_DDR = OUT_ALL;
    OUT_PORT = 0;
    
    /* LED de status em PD1 */
    LED_DDR |= (1 << LED_PIN);
    LED_OFF();
    
    /* Entrada DCC em PD2 (INT0) */
    DDRD &= ~(1 << DCC_PIN);
    
    /* Timer0: tick de ~50Hz para temporização */
    TCCR0A = (1 << WGM01) | (1 << WGM00);  /* Fast PWM */
    TCCR0B = (1 << CS01);                   /* Prescaler /8 */
    TIMSK |= (1 << TOIE0);                  /* Interrupt overflow */
    
    /* Timer1: medição de tempo DCC (prescaler /8 = 1µs/tick) */
    TCCR1A = 0;
    TCCR1B = (1 << CS11);
    
    /* INT0: borda de descida para DCC */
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
    
    /* Inicializa variáveis */
    dcc_st = ST_PRE;
    pkt_ok = 0;
    blink_tmr = 0;
    
    for(uint8_t i = 0; i < 8; i++) {
        pulse_cnt[i] = 0;
    }
    
    sei();
    
    /* Boot: 1 piscada longa + 1 curta = Modelo A */
    LED_ON(); _delay_ms(400); LED_OFF(); _delay_ms(100);
    LED_ON(); _delay_ms(100); LED_OFF();
    
    /* Restaura estado salvo */
    OUT_PORT = outputs_state;
    outputs_hw = outputs_state;
    
    /* Loop principal */
    for(;;) {
        wdt_reset();
        
        /* Processa pacote DCC recebido */
        if(pkt_ok) {
            dcc_pkt();
            pkt_ok = 0;
        }
        
        /* Tick de 20ms */
        if(tick) {
            tick = 0;
            
            /* Atualiza LED de status */
            if(led_t && --led_t == 0) LED_OFF();
            
            /* Timer do blink */
            blink_tmr++;
            if(blink_tmr >= blink_time) blink_tmr = 0;
            uint8_t blink_on = (blink_tmr < (blink_time >> 1));
            
            /* Atualiza saídas */
            outputs_hw = 0;
            for(uint8_t i = 0; i < 8; i++) {
                if(outputs_state & (1 << i)) {
                    if(out_mode[i] == MODE_BLINK) {
                        if(blink_on) outputs_hw |= (1 << i);
                    } else {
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
            
            OUT_PORT = outputs_hw;
        }
    }
}
