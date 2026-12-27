/*******************************************************************************
 * CityFX V4.3.6_A - MODELO A + SERVICE MODE (DIRECT MODE)
 * ATtiny2313A @ 8MHz Internal RC
 * * ORIGEM: CityFX_V4.3.5_A (Base Estável) + Lógica Service Mode Bancada
 * * NOVIDADE V4.3.6:
 * - Service Mode via Switch (PD0):
 * - Pressionar S1 alterna entre Modo Operação e Modo Service.
 * - LED Fixo = Modo Service Ativo.
 * - LED Piscando = Confirmação visual de gravação (ACK).
 * - Permite gravar qualquer CV via Direct Mode (ex: CV513, CV523, CV55x).
 * * FUNCIONAMENTO:
 * - ACC1 a ACC8 controlam PB0 a PB7 individualmente
 * - F1 = Liga saída
 * - F2 = Desliga saída
 * - Endereço base em EEPROM CV513 (default 1)
 * * MAPA DE CVs (Offsets internos baseados em CV513):
 * - CV513 (Offset 0): Endereço base Low
 * - CV514 (Offset 1): Endereço base High
 * - CV523 (Offset 10): Velocidade efeitos/Blink Time
 * - CV551-558 (Offset 38-45): Modo por saída (0=ON-OFF, 1=PULSE, 2=BLINK)
 * * HARDWARE:
 * - PB0-PB7: Saídas
 * - PD1: LED Status
 * - PD2: DCC Input (INT0)
 * - PD0: Switch Service Mode (Pull-down externo 10k, Ativo em HIGH)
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
#define SW_PIN      PD0     /* Novo: Switch para Service Mode */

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
#define CV_BASE_NUM 513     /* CV Base para cálculo de offset */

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
static volatile uint8_t pkt[4];
static volatile uint8_t pkt_ok;

/* Controle Service Mode */
static uint8_t in_service_mode = 0;

/* Controle Modelo A */
static uint16_t base_addr;
static uint8_t outputs_state;   /* Estado lógico (ligado/desligado) */
static uint8_t outputs_hw;      /* Estado real do hardware (para BLINK) */
static uint8_t out_mode[8];
static uint8_t pulse_time;
static uint8_t pulse_cnt[8];
static uint8_t blink_tmr;       /* Timer global para BLINK */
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
 * FEEDBACK VISUAL PARA SERVICE MODE (ACK)
 * Pisca LED 3x - SEM ATIVAR SAÍDAS (Segurança Bancada)
 ******************************************************************************/
static void ack_visual(void) {
    for(uint8_t i = 0; i < 3; i++) {
        LED_OFF();
        _delay_ms(80);
        LED_ON();
        _delay_ms(80);
    }
    /* Retorna LED para estado de "Service Mode Ativo" (Aceso) */
    LED_ON();
}

/*******************************************************************************
 * PROCESSAMENTO SERVICE MODE (DIRECT MODE)
 ******************************************************************************/
static void dcc_service(void) {
    /* Verifica integridade básica */
    uint8_t x = 0;
    for(uint8_t i = 0; i < dcc_ln; i++) x ^= pkt[i];
    if(x) return;

    /* Filtro para Pacote Direct Mode (0111CCAA) */
    /* Byte 0 deve começar com 0111 (0x70) */
    if ((pkt[0] & 0xF0) == 0x70) {
        
        uint8_t cmd = (pkt[0] >> 2) & 0x03; // Extrai bits de comando CC
        
        // Calcula o endereço da CV (10 bits)
        // CV Real = Valor do Pacote + 1
        uint16_t packet_cv = ((pkt[0] & 0x03) << 8) | pkt[1];
        uint16_t target_cv = packet_cv + 1;
        
        uint8_t data = pkt[2];

        /* Comando WRITE (11 binário = 0x03) */
        if (cmd == 0x03) { 
            /* Verifica se a CV alvo está dentro do nosso range (>= 513) */
            if (target_cv >= CV_BASE_NUM) {
                uint16_t offset = target_cv - CV_BASE_NUM;
                
                /* Limite de segurança da EEPROM (até CV580 aprox) */
                if (offset < 64) {
                    eew((uint8_t)offset, data);
                    ack_visual(); /* Feedback Visual Sucesso */
                }
            }
        }
        /* Comando VERIFY (01 binário = 0x01) - Opcional, apenas Visual */
        else if (cmd == 0x01) {
            if (target_cv >= CV_BASE_NUM) {
                uint16_t offset = target_cv - CV_BASE_NUM;
                if (offset < 64) {
                    if (eer((uint8_t)offset) == data) {
                        ack_visual();
                    }
                }
            }
        }
    }
}

/*******************************************************************************
 * PROCESSA SAÍDA INDIVIDUAL (Modo Normal)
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
 * PROCESSAMENTO DE PACOTE DCC (Modo Normal)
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
    
    /* Configura PD0 (Switch) como entrada sem pull-up interno 
     * (esquema usa pull-down externo) */
    DDRD &= ~(1 << SW_PIN);
    PORTD &= ~(1 << SW_PIN);
    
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
    in_service_mode = 0;
    
    for(uint8_t i = 0; i < 8; i++) {
        pulse_cnt[i] = 0;
    }
    
    sei();
    
    /* Boot: 1 piscada longa + 1 curta = V4.3.5/6_A */
    LED_ON(); _delay_ms(400); LED_OFF(); _delay_ms(100);
    LED_ON(); _delay_ms(100); LED_OFF();
    
    OUT_PORT = outputs_state;
    outputs_hw = outputs_state;
    
    for(;;) {
        wdt_reset();
        
        /* --- VERIFICAÇÃO DO SWITCH SERVICE MODE --- */
        if (bit_is_set(PIND, SW_PIN)) {
            _delay_ms(50); // Debounce
            if (bit_is_set(PIND, SW_PIN)) {
                
                // Alterna estado
                in_service_mode = !in_service_mode;
                
                if (in_service_mode) {
                    /* Entrou em Service Mode */
                    LED_ON(); // LED Fixo = Modo Bancada
                    // Limpa buffer para evitar processar lixo
                    pkt_ok = 0;
                } else {
                    /* Saiu do Service Mode */
                    LED_OFF();
                    cfg_ld(); // RECARREGA DADOS DA EEPROM (Vital)
                    
                    // Restaura estado inicial das saídas
                    OUT_PORT = outputs_state;
                }
                
                // Espera soltar o botão
                while(bit_is_set(PIND, SW_PIN)) {
                    wdt_reset();
                }
            }
        }
        
        /* --- PROCESSAMENTO DCC --- */
        if(pkt_ok) {
            if (in_service_mode) {
                // Modo Exclusivo de Bancada (Direct Mode)
                dcc_service();
            } else {
                // Modo Normal de Maquete (Acessórios)
                dcc_pkt();
            }
            pkt_ok = 0;
        }
        
        /* --- LÓGICA DE TEMPO (Só executa se NÃO estiver em Service Mode) --- */
        if(tick && !in_service_mode) {
            tick = 0;
            
            /* LED timeout */
            if(led_t && --led_t == 0) LED_OFF();
            
            /* Timer global para BLINK */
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