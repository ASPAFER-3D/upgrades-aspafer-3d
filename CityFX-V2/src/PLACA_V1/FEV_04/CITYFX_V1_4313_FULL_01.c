/*******************************************************************************
 * CityFX_V2_4313_Full.c
 * 
 * Decoder DCC Universal para Efeitos de Iluminação
 * ATtiny4313 @ 8MHz Internal RC (4KB Flash, 256 bytes EEPROM)
 * Placa V1 (8 saídas PB0-PB7)
 * 
 * BASEADO NOS CÓDIGOS TESTADOS E FUNCIONAIS:
 * - CITYFX_A.c, CITYFX_B.c, CITYFX_C.c (DCC testado em bancada)
 * - ServoPoint_v5_0_4.c (Service Mode + POM)
 * 
 * FUNCIONAMENTO:
 * - CV545 = 0: SEPARADO - 8 endereços ACC individuais (ACC n até ACC n+7)
 * - CV545 = 1: UNIFICADO - 1 endereço ACC controla todas as 8 saídas
 * - Cada saída tem seu próprio efeito configurável (CV560-567)
 * - Service Mode (ProgTrack) + POM (Programming on Main)
 * 
 * Autor: Alfonso Rosell + Claude
 * Data: 04/02/2026
 * Versão: 2.0
 * 
 ******************************************************************************/

#define F_CPU 8000000UL

#include <avr/io.h>
#include <avr/interrupt.h>
#include <avr/eeprom.h>
#include <avr/wdt.h>
#include <util/delay.h>

/*******************************************************************************
 * CONFIGURAÇÃO DE HARDWARE (Placa V1)
 ******************************************************************************/
#define OUT_PORT        PORTB
#define OUT_DDR         DDRB
#define OUT_ALL         0xFF

#define LED_PORT        PORTD
#define LED_DDR         DDRD
#define LED_PIN         PD1         /* LED status conforme esquema V1 */

#define DCC_PIN         PD2         /* INT0 - entrada DCC */
#define DCC_DDR         DDRD

#define LED_ON()        (LED_PORT |= (1 << LED_PIN))
#define LED_OFF()       (LED_PORT &= ~(1 << LED_PIN))

/*******************************************************************************
 * TIMING DCC - VALORES TESTADOS E FUNCIONAIS EM BANCADA!
 ******************************************************************************/
#define BIT_THRESHOLD   150         /* µs - < 150 = bit 1, >= 150 = bit 0 */
#define T_NOISE         50          /* Ignora pulsos < 50µs */
#define T_GAP           500         /* Gap > 500µs = reset */
#define PRE_MIN         10          /* Mínimo 10 bits "1" no preâmbulo */
#define PRE_MIN_SM      20          /* Mínimo para Service Mode */

/* Estados da máquina DCC */
#define ST_PRE          0
#define ST_DATA         1
#define ST_END          2

/*******************************************************************************
 * MODOS DE OPERAÇÃO (CV545)
 ******************************************************************************/
#define MODE_SEPARADO   0           /* 8 endereços ACC individuais */
#define MODE_UNIFICADO  1           /* 1 endereço ACC para todas */

/*******************************************************************************
 * EFEITOS DISPONÍVEIS (CV560-567)
 ******************************************************************************/
#define FX_ONOFF        0           /* Liga/desliga simples */
#define FX_PULSE        1           /* Pulso temporizado */
#define FX_BLINK        2           /* Pisca-pisca */
#define FX_FLUOR        3           /* Fluorescente */
#define FX_RANDOM       4           /* Ocupação aleatória */
#define FX_TV           5           /* Televisão */
#define FX_SODIO        6           /* Vapor de sódio */
#define FX_SOLDA        7           /* Arco de solda */
#define FX_STROBO       8           /* Strobo */

/*******************************************************************************
 * LAYOUT DA EEPROM - CVs na faixa 513+
 * NOTA: Bytes 0-1 não usados (bug do ATtiny2313A/4313)
 ******************************************************************************/
#define EE_SIG1         2           /* Assinatura 'C' */
#define EE_SIG2         3           /* Assinatura 'F' */

/* Offsets conforme tabela definida pelo Alfonso */
#define EE_ADDR         0           /* CV513: Endereço base */
#define EE_MODE         32          /* CV545: Modo (0=Separado, 1=Unificado) */
#define EE_TEMPO        33          /* CV546: Tempo/Velocidade */
#define EE_INTENS       34          /* CV547: Intensidade/Flicker */
#define EE_ESTADO       46          /* CV559: Estado persistente */
#define EE_EFEITO_0     47          /* CV560: Efeito PB0 */
#define EE_EFEITO_1     48          /* CV561: Efeito PB1 */
#define EE_EFEITO_2     49          /* CV562: Efeito PB2 */
#define EE_EFEITO_3     50          /* CV563: Efeito PB3 */
#define EE_EFEITO_4     51          /* CV564: Efeito PB4 */
#define EE_EFEITO_5     52          /* CV565: Efeito PB5 */
#define EE_EFEITO_6     53          /* CV566: Efeito PB6 */
#define EE_EFEITO_7     54          /* CV567: Efeito PB7 */

/* Base da EEPROM para CVs (evita bytes 0-1) */
#define EE_CV_BASE      4

/* Números dos CVs para Service Mode/POM */
#define CV513           513
#define CV545           545
#define CV546           546
#define CV547           547
#define CV559           559
#define CV560           560
#define CV561           561
#define CV562           562
#define CV563           563
#define CV564           564
#define CV565           565
#define CV566           566
#define CV567           567

/* Valores default */
#define DEF_ADDR        1
#define DEF_MODE        MODE_SEPARADO
#define DEF_TEMPO       25          /* 25 x 20ms = 500ms */
#define DEF_INTENS      100
#define DEF_EFEITO      FX_ONOFF

/*******************************************************************************
 * VARIÁVEIS GLOBAIS
 ******************************************************************************/

/* DCC State Machine */
static volatile uint16_t dcc_tm;
static volatile uint8_t dcc_st;
static volatile uint8_t dcc_pr;
static volatile uint8_t dcc_bi;
static volatile uint8_t dcc_by;
static volatile uint8_t dcc_ln;
static volatile uint8_t pkt[6];
static volatile uint8_t pkt_ok;
static volatile uint16_t preamble_cnt;

/* Configuração (carregada da EEPROM) */
static uint8_t my_addr;             /* CV513 */
static uint8_t op_mode;             /* CV545 */
static uint8_t cfg_tempo;           /* CV546 */
static uint8_t cfg_intens;          /* CV547 */
static uint8_t efeitos[8];          /* CV560-567 */

/* Estado das saídas */
static uint8_t outputs_on;          /* Bitmap: quais estão ativas */
static uint8_t out_phase[8];
static uint16_t out_timer[8];
static uint8_t out_pwm[8];          /* Nível PWM 0-3 */

/* Timers e flags */
static volatile uint8_t tick;
static volatile uint8_t led_tmr;
static uint8_t pwm_cnt;
static uint8_t rnd_seed;

/* Service Mode */
static uint8_t sm_active;
static uint16_t sm_timeout;

/*******************************************************************************
 * FUNÇÕES EEPROM
 ******************************************************************************/
static uint8_t ee_read(uint8_t offset) {
    return eeprom_read_byte((uint8_t*)(uintptr_t)(EE_CV_BASE + offset));
}

static void ee_write(uint8_t offset, uint8_t val) {
    eeprom_update_byte((uint8_t*)(uintptr_t)(EE_CV_BASE + offset), val);
}

/*******************************************************************************
 * GERADOR RANDOM (LFSR 8-bit)
 ******************************************************************************/
static uint8_t rnd(void) {
    rnd_seed ^= (rnd_seed << 3);
    rnd_seed ^= (rnd_seed >> 5);
    rnd_seed ^= (rnd_seed << 4);
    return rnd_seed;
}

/*******************************************************************************
 * CONFIGURAÇÃO DEFAULT
 ******************************************************************************/
static void cfg_defaults(void) {
    eeprom_update_byte((uint8_t*)(uintptr_t)EE_SIG1, 'C');
    eeprom_update_byte((uint8_t*)(uintptr_t)EE_SIG2, 'F');
    
    ee_write(EE_ADDR, DEF_ADDR);
    ee_write(EE_MODE, DEF_MODE);
    ee_write(EE_TEMPO, DEF_TEMPO);
    ee_write(EE_INTENS, DEF_INTENS);
    ee_write(EE_ESTADO, 0);
    
    for(uint8_t i = 0; i < 8; i++) {
        ee_write(EE_EFEITO_0 + i, DEF_EFEITO);
    }
}

/*******************************************************************************
 * CARREGA CONFIGURAÇÃO DA EEPROM
 ******************************************************************************/
static void cfg_load(void) {
    /* Verifica assinatura */
    if(eeprom_read_byte((uint8_t*)(uintptr_t)EE_SIG1) != 'C' || 
       eeprom_read_byte((uint8_t*)(uintptr_t)EE_SIG2) != 'F') {
        cfg_defaults();
    }
    
    /* CV513: Endereço */
    my_addr = ee_read(EE_ADDR);
    if(my_addr == 0 || my_addr == 0xFF) {
        my_addr = DEF_ADDR;
        ee_write(EE_ADDR, my_addr);
    }
    
    /* CV545: Modo */
    op_mode = ee_read(EE_MODE);
    if(op_mode > MODE_UNIFICADO) {
        op_mode = DEF_MODE;
        ee_write(EE_MODE, op_mode);
    }
    
    /* CV546: Tempo */
    uint8_t v = ee_read(EE_TEMPO);
    cfg_tempo = (v == 0 || v == 0xFF) ? DEF_TEMPO : v;
    
    /* CV547: Intensidade */
    v = ee_read(EE_INTENS);
    cfg_intens = (v == 0xFF) ? DEF_INTENS : v;
    
    /* CV560-567: Efeitos */
    for(uint8_t i = 0; i < 8; i++) {
        v = ee_read(EE_EFEITO_0 + i);
        efeitos[i] = (v > FX_STROBO) ? DEF_EFEITO : v;
    }
    
    /* CV559: Estado salvo */
    outputs_on = ee_read(EE_ESTADO);
    if(outputs_on == 0xFF) outputs_on = 0;
}

/*******************************************************************************
 * MAPEAMENTO CV → OFFSET EEPROM
 ******************************************************************************/
static uint8_t cv_to_offset(uint16_t cv) {
    switch(cv) {
        case CV513: return EE_ADDR;
        case CV545: return EE_MODE;
        case CV546: return EE_TEMPO;
        case CV547: return EE_INTENS;
        case CV559: return EE_ESTADO;
        case CV560: return EE_EFEITO_0;
        case CV561: return EE_EFEITO_1;
        case CV562: return EE_EFEITO_2;
        case CV563: return EE_EFEITO_3;
        case CV564: return EE_EFEITO_4;
        case CV565: return EE_EFEITO_5;
        case CV566: return EE_EFEITO_6;
        case CV567: return EE_EFEITO_7;
        default: return 0xFF;
    }
}

/*******************************************************************************
 * VERIFICA SE CV É SUPORTADO
 ******************************************************************************/
static uint8_t cv_supported(uint16_t cv) {
    return (cv_to_offset(cv) != 0xFF) ? 1 : 0;
}

/*******************************************************************************
 * LÊ CV
 ******************************************************************************/
static uint8_t cv_read(uint16_t cv) {
    uint8_t offset = cv_to_offset(cv);
    if(offset == 0xFF) return 0xFF;
    return ee_read(offset);
}

/*******************************************************************************
 * ESCREVE CV (atualiza RAM também)
 ******************************************************************************/
static void cv_write(uint16_t cv, uint8_t value) {
    uint8_t offset = cv_to_offset(cv);
    if(offset == 0xFF) return;
    
    ee_write(offset, value);
    
    /* Atualiza variável na RAM */
    switch(cv) {
        case CV513: my_addr = value; break;
        case CV545: op_mode = value; break;
        case CV546: cfg_tempo = value; break;
        case CV547: cfg_intens = value; break;
        case CV559: outputs_on = value; break;
        case CV560: efeitos[0] = value; break;
        case CV561: efeitos[1] = value; break;
        case CV562: efeitos[2] = value; break;
        case CV563: efeitos[3] = value; break;
        case CV564: efeitos[4] = value; break;
        case CV565: efeitos[5] = value; break;
        case CV566: efeitos[6] = value; break;
        case CV567: efeitos[7] = value; break;
    }
}

/*******************************************************************************
 * INICIA EFEITO NO CANAL
 ******************************************************************************/
static void start_effect(uint8_t ch) {
    out_phase[ch] = 0;
    out_timer[ch] = 0;
    out_pwm[ch] = 0;
    
    uint8_t fx = efeitos[ch];
    
    switch(fx) {
        case FX_FLUOR:
            out_phase[ch] = 1;
            out_timer[ch] = 6;
            break;
        case FX_RANDOM:
            out_timer[ch] = (rnd() & 0x7F) + 20;
            break;
        case FX_TV:
            out_timer[ch] = (rnd() & 0x0F) + 2;
            out_pwm[ch] = 3;
            break;
        case FX_SODIO:
            out_timer[ch] = cfg_tempo;
            break;
        case FX_SOLDA:
            out_timer[ch] = rnd() & 0x1F;
            break;
        case FX_PULSE:
            out_timer[ch] = cfg_tempo;
            out_pwm[ch] = 3;
            break;
        case FX_BLINK:
        case FX_STROBO:
            out_pwm[ch] = 3;
            break;
        default:
            out_pwm[ch] = 3;
            break;
    }
}

/*******************************************************************************
 * PROCESSA EFEITOS (chamado a cada tick de 20ms)
 ******************************************************************************/
static void process_effects(void) {
    for(uint8_t i = 0; i < 8; i++) {
        if(!(outputs_on & (1 << i))) {
            out_pwm[i] = 0;
            continue;
        }
        
        uint8_t fx = efeitos[i];
        
        switch(fx) {
            case FX_ONOFF:
                out_pwm[i] = 3;
                break;
                
            case FX_PULSE:
                if(out_timer[i] > 0) {
                    out_timer[i]--;
                    out_pwm[i] = 3;
                } else {
                    out_pwm[i] = 0;
                    outputs_on &= ~(1 << i);
                }
                break;
                
            case FX_BLINK:
                out_timer[i]++;
                if(out_timer[i] >= cfg_tempo) out_timer[i] = 0;
                out_pwm[i] = (out_timer[i] < (cfg_tempo >> 1)) ? 3 : 0;
                break;
                
            case FX_STROBO:
                out_timer[i]++;
                if(out_timer[i] >= (cfg_tempo >> 2)) out_timer[i] = 0;
                out_pwm[i] = (out_timer[i] < 2) ? 3 : 0;
                break;
                
            case FX_FLUOR:
                if(out_phase[i] == 1) {
                    if(out_timer[i] > 0) {
                        out_timer[i]--;
                        out_pwm[i] = (out_timer[i] & 1) ? 2 : 0;
                    } else {
                        out_phase[i] = 2;
                        out_pwm[i] = 3;
                    }
                } else {
                    if(rnd() < 8) {
                        out_pwm[i] = (rnd() < 128) ? 2 : 1;
                    } else {
                        out_pwm[i] = 3;
                    }
                }
                break;
                
            case FX_RANDOM:
                if(out_timer[i] > 0) {
                    out_timer[i]--;
                } else {
                    out_phase[i] ^= 1;
                    out_timer[i] = (rnd() & 0x7F) + 20;
                }
                out_pwm[i] = out_phase[i] ? 3 : 0;
                break;
                
            case FX_TV:
                if(out_timer[i] > 0) {
                    out_timer[i]--;
                } else {
                    uint8_t r = rnd() & 0x03;
                    out_pwm[i] = (r == 0) ? 3 : (r == 1) ? 2 : (r == 2) ? 1 : 0;
                    out_timer[i] = (rnd() & 0x07) + 1;
                }
                break;
                
            case FX_SODIO:
                if(out_phase[i] < 3) {
                    if(out_timer[i] > 0) {
                        out_timer[i]--;
                    } else {
                        out_phase[i]++;
                        out_pwm[i] = out_phase[i];
                        if(out_phase[i] < 3) out_timer[i] = cfg_tempo;
                    }
                } else {
                    out_pwm[i] = 3;
                }
                break;
                
            case FX_SOLDA:
                if(out_phase[i] == 0) {
                    if(out_timer[i] > 0) {
                        out_timer[i]--;
                        out_pwm[i] = 0;
                    } else {
                        if(rnd() < cfg_intens) {
                            out_phase[i] = 1;
                            out_timer[i] = (rnd() & 0x1F) + 10;
                        } else {
                            out_timer[i] = (rnd() & 0x0F) + 5;
                        }
                    }
                } else {
                    if(out_timer[i] > 0) {
                        out_timer[i]--;
                        uint8_t r = rnd();
                        out_pwm[i] = (r < 100) ? 3 : (r < 180) ? 2 : (r < 230) ? 1 : 0;
                    } else {
                        out_phase[i] = 0;
                        out_timer[i] = (rnd() & 0x3F) + 20;
                        out_pwm[i] = 0;
                    }
                }
                break;
        }
    }
}

/*******************************************************************************
 * ATUALIZA SAÍDAS COM PWM (4 níveis)
 ******************************************************************************/
static void update_outputs(void) {
    uint8_t out = 0;
    
    for(uint8_t i = 0; i < 8; i++) {
        if(out_pwm[i] == 3) {
            out |= (1 << i);
        } else if(out_pwm[i] == 2 && pwm_cnt < 2) {
            out |= (1 << i);
        } else if(out_pwm[i] == 1 && pwm_cnt < 1) {
            out |= (1 << i);
        }
    }
    
    OUT_PORT = out;
}

/*******************************************************************************
 * SEND ACK - Pulso de 6ms (NMRA S-9.2.3)
 ******************************************************************************/
static void send_ack(void) {
    OUT_PORT = 0xFF;
    _delay_ms(6);
    OUT_PORT = 0x00;
}

/*******************************************************************************
 * SERVICE MODE - Direct CV Programming (baseado ServoPoint)
 ******************************************************************************/
static void process_service_mode(void) {
    if(dcc_ln < 3) return;
    
    uint8_t instr = pkt[0];
    
    /* Direct CV Mode: 0111CCAA */
    if((instr & 0xF0) == 0x70) {
        sm_active = 1;
        sm_timeout = 250;
        
        uint8_t operation = (instr >> 2) & 0x03;
        uint16_t cv_num = ((uint16_t)(instr & 0x03) << 8) | pkt[1];
        cv_num++;
        
        uint8_t data = pkt[2];
        
        LED_ON();
        
        switch(operation) {
            case 0x02:  /* Verify Byte */
                if(cv_supported(cv_num)) {
                    if(cv_read(cv_num) == data) {
                        send_ack();
                    }
                }
                break;
                
            case 0x03:  /* Write Byte */
                if(cv_supported(cv_num)) {
                    cv_write(cv_num, data);
                    send_ack();
                }
                break;
        }
    }
}

/*******************************************************************************
 * POM - Programming on Main (baseado ServoPoint)
 ******************************************************************************/
static void process_pom(void) {
    if(dcc_ln < 5) return;
    if((pkt[2] & 0xF0) != 0xE0) return;
    
    uint8_t operation = (pkt[2] >> 2) & 0x03;
    uint16_t cv_num = ((uint16_t)(pkt[2] & 0x03) << 8) | pkt[3];
    cv_num++;
    
    uint8_t data = pkt[4];
    
    if(operation == 0x03) {
        if(cv_supported(cv_num)) {
            cv_write(cv_num, data);
            LED_ON();
            led_tmr = 5;
        }
    }
}

/*******************************************************************************
 * PROCESSA COMANDO ACCESSORY
 ******************************************************************************/
static void process_accessory(uint16_t acc_addr, uint8_t activate) {
    
    if(op_mode == MODE_SEPARADO) {
        /*************************************************************
         * MODO SEPARADO: 8 endereços ACC individuais
         * ACC(n) → PB0, ACC(n+1) → PB1, ... ACC(n+7) → PB7
         *************************************************************/
        if(acc_addr >= my_addr && acc_addr < (my_addr + 8)) {
            uint8_t ch = acc_addr - my_addr;
            
            LED_ON();
            led_tmr = 8;
            
            if(activate) {
                outputs_on |= (1 << ch);
                start_effect(ch);
            } else {
                outputs_on &= ~(1 << ch);
                out_pwm[ch] = 0;
            }
            
            ee_write(EE_ESTADO, outputs_on);
        }
        
    } else {
        /*************************************************************
         * MODO UNIFICADO: 1 endereço ACC para todas as 8 saídas
         * F1 = Liga TODAS, F2 = Desliga TODAS
         *************************************************************/
        if(acc_addr == my_addr) {
            LED_ON();
            led_tmr = 8;
            
            if(activate) {
                outputs_on = 0xFF;
                for(uint8_t i = 0; i < 8; i++) {
                    start_effect(i);
                }
            } else {
                outputs_on = 0;
                for(uint8_t i = 0; i < 8; i++) {
                    out_pwm[i] = 0;
                }
            }
            
            OUT_PORT = outputs_on ? 0xFF : 0x00;
            ee_write(EE_ESTADO, outputs_on);
        }
    }
}

/*******************************************************************************
 * PROCESSAMENTO DE PACOTE DCC
 ******************************************************************************/
static void dcc_process(void) {
    if(dcc_ln < 3) return;
    
    /* Verifica checksum */
    uint8_t xor_val = 0;
    for(uint8_t i = 0; i < dcc_ln; i++) {
        xor_val ^= pkt[i];
    }
    if(xor_val != 0) return;
    
    /* Service Mode? (preâmbulo longo) */
    if(preamble_cnt >= PRE_MIN_SM) {
        process_service_mode();
        return;
    }
    
    uint8_t byte0 = pkt[0];
    uint8_t byte1 = pkt[1];
    
    /* Pacote Accessory: 10AAAAAA 1AAACDDD */
    if((byte0 & 0xC0) == 0x80 && (byte1 & 0x80) == 0x80) {
        
        /* Decodifica endereço NMRA S-9.2.1 - TESTADO E FUNCIONAL! */
        uint16_t d_addr = (((~byte1 >> 4) & 0x07) << 6) | (byte0 & 0x3F);
        uint8_t pair = (byte1 >> 1) & 0x03;
        uint16_t acc_addr = ((d_addr - 1) * 4) + pair + 1;
        
        uint8_t activate = byte1 & 0x01;
        
        /* POM? */
        if(dcc_ln >= 5 && (pkt[2] & 0xF0) == 0xE0) {
            if(op_mode == MODE_SEPARADO) {
                if(acc_addr >= my_addr && acc_addr < (my_addr + 8)) {
                    process_pom();
                }
            } else {
                if(acc_addr == my_addr) {
                    process_pom();
                }
            }
            return;
        }
        
        /* Processa acionamento */
        process_accessory(acc_addr, activate);
    }
}

/*******************************************************************************
 * ISR INT0 - RECEPÇÃO DCC (FALLING EDGE) - TESTADO E FUNCIONAL!
 ******************************************************************************/
ISR(INT0_vect) {
    uint16_t now = TCNT1;
    uint16_t delta;
    
    if(now >= dcc_tm) {
        delta = now - dcc_tm;
    } else {
        delta = (0xFFFF - dcc_tm) + now + 1;
    }
    dcc_tm = now;
    
    if(delta < T_NOISE) return;
    
    if(delta > T_GAP) {
        dcc_st = ST_PRE;
        dcc_pr = 0;
        return;
    }
    
    /* Bit: < 150µs = 1, >= 150µs = 0 */
    uint8_t bit_val = (delta < BIT_THRESHOLD) ? 1 : 0;
    
    switch(dcc_st) {
        case ST_PRE:
            if(bit_val == 1) {
                dcc_pr++;
                if(dcc_pr > 30) dcc_pr = 30;
            } else {
                if(dcc_pr >= PRE_MIN) {
                    preamble_cnt = dcc_pr;
                    dcc_st = ST_DATA;
                    dcc_bi = 0;
                    dcc_by = 0;
                    dcc_ln = 0;
                }
                dcc_pr = 0;
            }
            break;
            
        case ST_DATA:
            dcc_by = (dcc_by << 1) | bit_val;
            dcc_bi++;
            if(dcc_bi == 8) {
                if(dcc_ln < 6) pkt[dcc_ln++] = dcc_by;
                dcc_bi = 0;
                dcc_by = 0;
                dcc_st = ST_END;
            }
            break;
            
        case ST_END:
            if(bit_val == 0) {
                dcc_st = ST_DATA;
            } else {
                if(dcc_ln >= 3) pkt_ok = 1;
                dcc_st = ST_PRE;
                dcc_pr = 1;
            }
            break;
    }
}

/*******************************************************************************
 * ISR TIMER0 - TICK ~50Hz (20ms)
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
    OUT_DDR = OUT_ALL;
    OUT_PORT = 0x00;
    
    LED_DDR |= (1 << LED_PIN);
    LED_OFF();
    
    DCC_DDR &= ~(1 << DCC_PIN);
    
    /* Timer0: tick 50Hz */
    TCCR0A = (1 << WGM01) | (1 << WGM00);
    TCCR0B = (1 << CS01);
    TIMSK |= (1 << TOIE0);
    
    /* Timer1: medição DCC (free running, 1µs/tick) */
    TCCR1A = 0;
    TCCR1B = (1 << CS11);
    
    /* INT0: Falling edge */
    MCUCR |= (1 << ISC01);
    MCUCR &= ~(1 << ISC00);
    GIMSK |= (1 << INT0);
}

/*******************************************************************************
 * BOOT SEQUENCE
 ******************************************************************************/
static void boot_sequence(void) {
    /* 4 piscadas rápidas = V2 Full */
    for(uint8_t i = 0; i < 4; i++) {
        LED_ON();
        OUT_PORT = 0xFF;
        _delay_ms(100);
        LED_OFF();
        OUT_PORT = 0x00;
        _delay_ms(100);
    }
    
    _delay_ms(200);
    
    /* Indica modo: 1 longa = Separado, 2 longas = Unificado */
    uint8_t blinks = (op_mode == MODE_SEPARADO) ? 1 : 2;
    for(uint8_t i = 0; i < blinks; i++) {
        LED_ON();
        _delay_ms(400);
        LED_OFF();
        _delay_ms(200);
    }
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
    dcc_pr = 0;
    pkt_ok = 0;
    pwm_cnt = 0;
    rnd_seed = 0xAB;
    sm_active = 0;
    sm_timeout = 0;
    
    for(uint8_t i = 0; i < 8; i++) {
        out_phase[i] = 0;
        out_timer[i] = 0;
        out_pwm[i] = 0;
    }
    
    sei();
    
    boot_sequence();
    
    /* Restaura estado salvo */
    if(outputs_on) {
        for(uint8_t i = 0; i < 8; i++) {
            if(outputs_on & (1 << i)) {
                start_effect(i);
            }
        }
    }
    
    /* Loop principal */
    for(;;) {
        wdt_reset();
        
        if(pkt_ok) {
            dcc_process();
            pkt_ok = 0;
        }
        
        if(tick) {
            tick = 0;
            
            if(led_tmr > 0) {
                led_tmr--;
                if(led_tmr == 0) LED_OFF();
            }
            
            if(sm_active) {
                if(sm_timeout > 0) sm_timeout--;
                else { sm_active = 0; LED_OFF(); }
            }
            
            pwm_cnt++;
            if(pwm_cnt >= 3) pwm_cnt = 0;
            
            if(outputs_on && !sm_active) {
                process_effects();
            }
            
            update_outputs();
            
            rnd_seed ^= (uint8_t)TCNT1;
        }
    }
    
    return 0;
}
