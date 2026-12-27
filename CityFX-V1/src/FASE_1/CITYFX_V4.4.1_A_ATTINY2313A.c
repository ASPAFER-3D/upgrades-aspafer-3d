/*******************************************************************************
 * CityFX V4.4.0_A - MODELO A INDIVIDUAL COM SERVICE MODE
 * ATtiny2313A @ 8MHz Internal RC
 * 
 * ORIGEM: CityFX_V4.3.5_A (testado e funcionando)
 * 
 * FUNCIONAMENTO MODELO A:
 *   - CV513 define grupo de 8 endereços sequenciais
 *   - CV513=1: ACC1-ACC8 controlam PB0-PB7
 *   - CV513=2: ACC9-ACC16 controlam PB0-PB7
 *   - CV513=3: ACC17-ACC24 controlam PB0-PB7
 *   - Fórmula: base_addr = ((CV513 - 1) * 8) + 1
 * 
 * SERVICE MODE (via Switch S1 no PD0):
 *   - Apertar S1 por 6 segundos: LED pisca, depois fica ACESO FIXO
 *   - No Service Mode: só processa Direct Mode (gravação CVs)
 *   - A cada CV gravada: LED pisca 3x (ACK visual)
 *   - Apertar S1 por 6 segundos novamente: sai do Service Mode
 * 
 * MODOS DE SAÍDA (CV551-558):
 *   - 0 = ON-OFF: F1 liga, F2 desliga
 *   - 1 = PULSE: F1 liga, desliga sozinho após tempo
 *   - 2 = BLINK: F1 inicia pisca-pisca, F2 para
 * 
 * CVs IMPLEMENTADOS:
 *   - CV513: Grupo de endereços (1-255)
 *   - CV514: Endereço high (reservado)
 *   - CV523: Tempo pulse/blink (x20ms)
 *   - CV551-558: Modo por saída (0=ON-OFF, 1=PULSE, 2=BLINK)
 * 
 * DEFAULTS:
 *   - CV513 = 1 (ACC1-ACC8)
 *   - CV523 = 25 (~500ms)
 *   - CV551-558 = 0,1,2,0,1,2,0,1
 * 
 * Boot: 1 piscada longa (400ms) = Modelo A
 ******************************************************************************/

#define F_CPU 8000000UL
#include <avr/io.h>
#include <avr/interrupt.h>
#include <avr/eeprom.h>
#include <avr/wdt.h>
#include <util/delay.h>

/*******************************************************************************
 * HARDWARE DEFINITIONS
 ******************************************************************************/
#define OUT_PORT    PORTB
#define OUT_DDR     DDRB
#define OUT_ALL     0xFF

#define LED_PORT    PORTD
#define LED_DDR     DDRD
#define LED_PIN     PD1

#define SW_PIN      PD0

#define DCC_PIN     PD2

#define LED_ON()    (LED_PORT |= (1<<LED_PIN))
#define LED_OFF()   (LED_PORT &= ~(1<<LED_PIN))
#define LED_TOGGLE() (LED_PORT ^= (1<<LED_PIN))

/*******************************************************************************
 * DCC TIMING (em microsegundos @ 1MHz timer)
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
 * EEPROM LAYOUT - CVs para Accessory Decoder
 * CV513 = offset 0, CV514 = offset 1, etc.
 ******************************************************************************/
#define EE_SIG      2       /* Signature 'CA' */
#define EE_CV       4       /* Base dos CVs */

#define CV_ADDR_L   0       /* CV513 - Grupo de endereços */
#define CV_ADDR_H   1       /* CV514 - Endereço high (reservado) */
#define CV_PULSE_T  10      /* CV523 - Tempo pulse/blink */
#define CV_MODE     38      /* CV551-558 - Modo por saída (offset 38-45) */
#define CV_STATE    46      /* Estado das saídas */

#define CV_BASE_NUM 513     /* Número base dos CVs NMRA */

/*******************************************************************************
 * VARIÁVEIS GLOBAIS
 ******************************************************************************/
/* DCC Receiver */
static volatile uint16_t dcc_tm;
static volatile uint8_t dcc_pr, dcc_bi, dcc_by, dcc_ln, dcc_st;
static volatile uint8_t pkt[4];
static volatile uint8_t pkt_ok;

/* Configuração */
static uint16_t base_addr;
static uint8_t outputs_state;
static uint8_t outputs_hw;
static uint8_t out_mode[8];
static uint8_t pulse_time;
static uint8_t pulse_cnt[8];
static uint8_t blink_tmr;

/* Service Mode */
static uint8_t in_service_mode;

/* Timers */
static volatile uint8_t tick;
static uint8_t led_t;

/*******************************************************************************
 * FUNÇÕES EEPROM
 ******************************************************************************/
static uint8_t eer(uint8_t offset) { 
    return eeprom_read_byte((uint8_t*)(uintptr_t)(EE_CV + offset)); 
}

static void eew(uint8_t offset, uint8_t value) { 
    eeprom_update_byte((uint8_t*)(uintptr_t)(EE_CV + offset), value); 
}

/*******************************************************************************
 * ACK VISUAL - 3 piscadas rápidas
 ******************************************************************************/
static void ack_visual(void) {
    for(uint8_t i = 0; i < 3; i++) {
        LED_OFF(); _delay_ms(60);
        LED_ON();  _delay_ms(60);
    }
    /* Mantém LED aceso (estamos em Service Mode) */
}

/*******************************************************************************
 * CONFIGURAÇÃO DEFAULT - MODELO A
 ******************************************************************************/
static void cfg_def(void) {
    eeprom_update_byte((uint8_t*)(uintptr_t)EE_SIG, 'C');
    eeprom_update_byte((uint8_t*)(uintptr_t)(EE_SIG + 1), 'A');
    
    eew(CV_ADDR_L, 1);      /* CV513 = 1 (ACC1-ACC8) */
    eew(CV_ADDR_H, 0);      /* CV514 = 0 */
    eew(CV_PULSE_T, 25);    /* CV523 = 25 (~500ms) */
    
    /* CV551-558: Modo por saída - 0,1,2,0,1,2,0,1 */
    eew(CV_MODE + 0, MODE_ONOFF);   /* PB0 */
    eew(CV_MODE + 1, MODE_PULSE);   /* PB1 */
    eew(CV_MODE + 2, MODE_BLINK);   /* PB2 */
    eew(CV_MODE + 3, MODE_ONOFF);   /* PB3 */
    eew(CV_MODE + 4, MODE_PULSE);   /* PB4 */
    eew(CV_MODE + 5, MODE_BLINK);   /* PB5 */
    eew(CV_MODE + 6, MODE_ONOFF);   /* PB6 */
    eew(CV_MODE + 7, MODE_PULSE);   /* PB7 */
    
    eew(CV_STATE, 0);
}

/*******************************************************************************
 * CARREGA CONFIGURAÇÃO DA EEPROM
 ******************************************************************************/
static void cfg_ld(void) {
    /* Verifica assinatura */
    if(eeprom_read_byte((uint8_t*)(uintptr_t)EE_SIG) != 'C' || 
       eeprom_read_byte((uint8_t*)(uintptr_t)(EE_SIG + 1)) != 'A') {
        cfg_def();
    }
    
    /* CV513: Grupo de endereços → calcula base_addr */
    uint8_t grupo = eer(CV_ADDR_L);
    if(grupo < 1 || grupo > 255) grupo = 1;
    
    /* MODELO A: base_addr = ((grupo - 1) * 8) + 1 */
    base_addr = ((uint16_t)(grupo - 1) * 8) + 1;
    
    /* CV523: Tempo pulse/blink */
    uint8_t v = eer(CV_PULSE_T);
    pulse_time = (v == 0 || v == 0xFF) ? 25 : v;
    
    /* CV551-558: Modo por saída */
    for(uint8_t i = 0; i < 8; i++) {
        v = eer(CV_MODE + i);
        out_mode[i] = (v > 2) ? MODE_ONOFF : v;
    }
    
    /* Estado salvo */
    outputs_state = eer(CV_STATE);
    if(outputs_state == 0xFF) outputs_state = 0;
}

/*******************************************************************************
 * SALVA ESTADO NA EEPROM (com proteção contra escrita excessiva)
 ******************************************************************************/
static void save_state(void) {
    static uint8_t last_saved = 0xFF;
    if(outputs_state != last_saved) {
        eew(CV_STATE, outputs_state);
        last_saved = outputs_state;
    }
}

/*******************************************************************************
 * PROCESSA SAÍDA INDIVIDUAL - MODELO A
 ******************************************************************************/
static void process_output(uint16_t acc_addr, uint16_t target_addr, uint8_t cmd, uint8_t bit_num) {
    if(acc_addr == target_addr) {
        if(cmd) {
            /* F1: Liga saída */
            outputs_state |= (1 << bit_num);
            if(out_mode[bit_num] == MODE_PULSE) {
                pulse_cnt[bit_num] = pulse_time;
            }
        } else {
            /* F2: Desliga saída */
            outputs_state &= ~(1 << bit_num);
            pulse_cnt[bit_num] = 0;
        }
    }
}

/*******************************************************************************
 * PROCESSAMENTO DE PACOTE DCC - MODO OPERAÇÃO (Main Track)
 ******************************************************************************/
static void dcc_pkt(void) {
    if(dcc_ln < 3) return;
    
    /* Verifica checksum */
    uint8_t x = 0;
    for(uint8_t i = 0; i < dcc_ln; i++) x ^= pkt[i];
    if(x) return;
    
    uint8_t a = pkt[0], d = pkt[1];
    
    /* Pacote Accessory: byte0 = 10AAAAAA, byte1 = 1AAACDDD */
    if((a & 0xC0) != 0x80) return;
    if((d & 0x80) != 0x80) return;
    
    /* Cálculo do endereço (fórmula Gemini v2.1.6 que funcionou) */
    uint16_t d_addr = ((~d >> 4) & 0x07) << 6 | (a & 0x3F);
    uint8_t pair = (d >> 1) & 0x03;
    uint16_t acc_addr = ((d_addr - 1) * 4) + pair + 1;
    
    /* Comando: bit 0 = ON(1) / OFF(0) */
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
    
    /* Feedback estendido se endereço nosso */
    if(acc_addr >= base_addr && acc_addr < base_addr + 8) {
        led_t = 8;
    }
}

/*******************************************************************************
 * PROCESSAMENTO SERVICE MODE - Direct Mode (0x7C = Write CV)
 * Formato: 0111CCAA AAAAAAAA DDDDDDDD
 * CC=11 (Write), AA+AAAAAAAA = CV-1, DDDDDDDD = dados
 ******************************************************************************/
static void dcc_service(void) {
    if(dcc_ln < 3) return;
    
    /* Verifica checksum */
    uint8_t x = 0;
    for(uint8_t i = 0; i < dcc_ln; i++) x ^= pkt[i];
    if(x) return;
    
    /* Direct Mode: byte0 = 0111CCAA */
    if((pkt[0] & 0xF0) != 0x70) return;
    
    uint8_t cmd = (pkt[0] >> 2) & 0x03;
    
    /* CC=11 = Write Byte */
    if(cmd != 0x03) return;
    
    /* CV number = ((AA << 8) | byte1) + 1 */
    uint16_t cv_num = (((uint16_t)(pkt[0] & 0x03) << 8) | pkt[1]) + 1;
    uint8_t cv_data = pkt[2];
    
    /* Só aceita CVs do nosso range: 513-576 (64 CVs) */
    if(cv_num < CV_BASE_NUM) return;
    
    uint16_t offset = cv_num - CV_BASE_NUM;
    if(offset >= 64) return;
    
    /* Grava na EEPROM */
    eew((uint8_t)offset, cv_data);
    
    /* ACK visual */
    ack_visual();
}

/*******************************************************************************
 * ISR INT0 - RECEPÇÃO DCC (borda de descida)
 ******************************************************************************/
ISR(INT0_vect) {
    uint16_t now = TCNT1;
    uint16_t width;
    
    if(now >= dcc_tm) {
        width = now - dcc_tm;
    } else {
        width = (0xFFFF - dcc_tm) + now + 1;
    }
    dcc_tm = now;
    
    /* Filtra ruído */
    if(width < T_NOISE) return;
    
    /* Gap muito longo = reset */
    if(width > T_GAP) {
        dcc_st = ST_PRE;
        dcc_pr = 0;
        return;
    }
    
    /* Decodifica bit: < 150µs = 1, >= 150µs = 0 */
    uint8_t bit = (width < BIT_THRESHOLD) ? 1 : 0;
    
    switch(dcc_st) {
    case ST_PRE:
        if(bit == 1) {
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
        dcc_by = (dcc_by << 1) | bit;
        dcc_bi++;
        if(dcc_bi == 8) {
            if(dcc_ln < 4) pkt[dcc_ln++] = dcc_by;
            dcc_bi = 0;
            dcc_by = 0;
            dcc_st = ST_END;
        }
        break;
        
    case ST_END:
        if(bit == 1) {
            /* Fim do pacote */
            if(dcc_ln >= 3) pkt_ok = 1;
            dcc_st = ST_PRE;
            dcc_pr = 1;
        } else {
            /* Mais um byte vindo */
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
    static uint8_t div = 0;
    if(++div >= 78) {
        div = 0;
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
    
    /* LED como saída */
    LED_DDR |= (1 << LED_PIN);
    LED_OFF();
    
    /* Switch S1 e DCC como entrada (pull-down externo no S1) */
    DDRD &= ~((1 << SW_PIN) | (1 << DCC_PIN));
    PORTD &= ~((1 << SW_PIN) | (1 << DCC_PIN));
    
    /* DESATIVA UART para liberar PD0 (RXD) como GPIO puro */
    UCSRB = 0;
    UCSRC = 0;
    
    /* Timer0: tick ~50Hz */
    TCCR0A = (1 << WGM01) | (1 << WGM00);
    TCCR0B = (1 << CS01);
    TIMSK |= (1 << TOIE0);
    
    /* Timer1: medição de tempo DCC @ 1MHz */
    TCCR1A = 0;
    TCCR1B = (1 << CS11);
    
    /* INT0: borda de descida */
    MCUCR |= (1 << ISC01);
    MCUCR &= ~(1 << ISC00);
    GIMSK |= (1 << INT0);
}

/*******************************************************************************
 * VERIFICA SWITCH S1 - APERTO LONGO DE 6 SEGUNDOS (estilo LYDO)
 * PD0 com pull-down externo: HIGH = pressionado, LOW = solto
 ******************************************************************************/
static void check_switch(void) {
    /* Verifica se S1 está pressionado (PD0 = HIGH) */
    if(!(PIND & (1 << SW_PIN))) return;  /* Se LOW, sai imediatamente */
    
    /* Debounce inicial - confirma que está realmente pressionado */
    _delay_ms(50);
    if(!(PIND & (1 << SW_PIN))) return;  /* Falso positivo, sai */
    
    /* Segunda confirmação após mais 50ms */
    _delay_ms(50);
    if(!(PIND & (1 << SW_PIN))) return;  /* Ainda falso positivo */
    
    /* OK, S1 está definitivamente pressionado - inicia contagem de 6 segundos */
    uint8_t count = 0;
    
    while(PIND & (1 << SW_PIN)) {
        _delay_ms(100);
        wdt_reset();
        
        /* Pisca LED a cada 500ms enquanto conta */
        if(++count % 5 == 0) {
            LED_TOGGLE();
        }
        
        /* Chegou em 6 segundos (60 x 100ms) */
        if(count >= 60) break;
    }
    
    /* Verifica se completou os 6 segundos */
    if(count >= 60) {
        /* Alterna modo */
        in_service_mode = !in_service_mode;
        
        if(in_service_mode) {
            /* Entrou no Service Mode: LED fica ACESO FIXO */
            LED_ON();
        } else {
            /* Saiu do Service Mode: LED apaga, recarrega config */
            LED_OFF();
            cfg_ld();
            OUT_PORT = outputs_state;
            outputs_hw = outputs_state;
        }
        
        /* Espera soltar o botão completamente */
        while(PIND & (1 << SW_PIN)) {
            wdt_reset();
            _delay_ms(10);
        }
        _delay_ms(100);  /* Debounce ao soltar */
        
    } else {
        /* Soltou antes dos 6 segundos - restaura estado do LED */
        if(in_service_mode) {
            LED_ON();
        } else {
            LED_OFF();
        }
    }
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
    in_service_mode = 0;  /* SEMPRE inicia em modo operação */
    
    for(uint8_t i = 0; i < 8; i++) {
        pulse_cnt[i] = 0;
    }
    
    sei();
    
    /* Boot: 1 piscada longa (400ms) = Modelo A V4.4.0 */
    LED_ON(); _delay_ms(400); LED_OFF();
    
    /***************************************************************************
     * BLOQUEIO DE BOOT - IGNORA PD0 POR 2 SEGUNDOS
     * Isso evita que ruído ou flutuação no pino ative Service Mode sozinho
     ***************************************************************************/
    for(uint8_t i = 0; i < 20; i++) {
        _delay_ms(100);
        wdt_reset();
    }
    
    /* Restaura estado das saídas */
    OUT_PORT = outputs_state;
    outputs_hw = outputs_state;
    
    /* Loop principal */
    for(;;) {
        wdt_reset();
        
        /* Verifica Switch S1 (aperto longo 6s) */
        check_switch();
        
        /* Processa pacote DCC */
        if(pkt_ok) {
            if(in_service_mode) {
                dcc_service();      /* Service Mode: só Direct Mode */
            } else {
                dcc_pkt();          /* Operação: pacotes Accessory */
            }
            pkt_ok = 0;
        }
        
        /* Tick ~20ms (só no modo operação) */
        if(tick) {
            tick = 0;
            
            if(!in_service_mode) {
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
                
                /* Atualiza hardware */
                OUT_PORT = outputs_hw;
            }
        }
    }
}
