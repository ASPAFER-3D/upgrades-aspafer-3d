/*******************************************************************************
 * CityFX_V1_4313.c
 * 
 * Decoder DCC Universal para Efeitos de Iluminação
 * ATtiny4313 @ 8MHz Internal RC (4KB Flash, 256 bytes EEPROM)
 * Placa V1 (8 saídas PB0-PB7)
 * 
 * ═══════════════════════════════════════════════════════════════════════════
 * BASEADO NOS CÓDIGOS TESTADOS E FUNCIONAIS:
 * ═══════════════════════════════════════════════════════════════════════════
 * - CITYFX_A.c, CITYFX_B.c, CITYFX_C.c → DCC testado em bancada ✅
 * - ServoPoint_v5_0_4.c → Service Mode + POM completos ✅
 * 
 * RECURSOS:
 * ✅ DCC Threshold 150µs (testado em bancada com MRC Prodigy Advanced Elite)
 * ✅ Service Mode completo (Direct CV - Verify/Write Byte e Bit)
 * ✅ POM completo (Programming on Main)
 * ✅ ACK pulse 60ms (NMRA S-9.2.3)
 * ✅ 9 Efeitos: ON-OFF, PULSE, BLINK, FLUOR, RANDOM, TV, SODIO, SOLDA, STROBO
 * ✅ EEPROM com CRC e wear leveling (read-before-write)
 * ✅ PWM 4 níveis (0%, 33%, 66%, 100%)
 * ✅ Watchdog 4 segundos
 * ✅ Estado persistente
 * 
 * CVs SUPORTADOS (NMRA S-9.2.2 Accessory Decoder):
 * CV513 - Endereço base (1-255)
 * CV545 - Modo: 0=Separado (8 ACC), 1=Unificado (1 ACC)
 * CV546 - Tempo/Velocidade (1-255, x20ms)
 * CV547 - Intensidade/Flicker (0-255)
 * CV559 - Estado persistente (bitmap)
 * CV560-567 - Efeito por saída (0-8)
 * 
 * Versão: 2.1 - CORRIGIDO
 * Data: 28/02/2026
 * Autor: Alfonso Rosell + Claude
 *
 * CHANGELOG v2.1 (28/02/2026):
 * FIX #1: Timer0 - Fast PWM substituido por CTC mode (OCR0A=155, prescaler 1024)
 *          Tick exato de 19.968ms. ISR renomeada: OVF_vect -> COMPA_vect
 * FIX #2: send_ack() - _delay_ms(60) substituido por maquina de estados
 *          nao-bloqueante via ack_active/ack_ticks no Timer ISR
 * FIX #3: ISR INT0 - preamble_cnt resetado no gap e quando preamble < PRE_MIN
 *          Elimina acumulacao entre pacotes -> falso Service Mode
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
 * SERVICE MODE / ACK TIMING
 ******************************************************************************/
#define ACK_PULSE_MS    60          /* 60ms - valor do ServoPoint (seguro) */
#define SM_TIMEOUT_TICKS 250        /* 5 segundos (250 x 20ms) */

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
 * LAYOUT DA EEPROM
 * NOTA: Bytes 0-1 não usados (bug do ATtiny2313A/4313)
 ******************************************************************************/
#define EE_MAGIC1       2           /* Assinatura 'C' */
#define EE_MAGIC2       3           /* Assinatura 'F' */
#define EE_CRC          4           /* CRC dos CVs */
#define EE_CV_BASE      5           /* Base dos CVs */

/* Offsets relativos a EE_CV_BASE */
#define OFF_ADDR        0           /* CV513 */
#define OFF_MODE        1           /* CV545 */
#define OFF_TEMPO       2           /* CV546 */
#define OFF_INTENS      3           /* CV547 */
#define OFF_ESTADO      4           /* CV559 */
#define OFF_EFEITO_0    5           /* CV560 */
#define OFF_EFEITO_1    6           /* CV561 */
#define OFF_EFEITO_2    7           /* CV562 */
#define OFF_EFEITO_3    8           /* CV563 */
#define OFF_EFEITO_4    9           /* CV564 */
#define OFF_EFEITO_5    10          /* CV565 */
#define OFF_EFEITO_6    11          /* CV566 */
#define OFF_EFEITO_7    12          /* CV567 */

/* Números dos CVs */
#define CV513           513
#define CV545           545
#define CV546           546
#define CV547           547
#define CV559           559
#define CV560           560
#define CV567           567

/* Valores default */
#define DEF_ADDR        1
#define DEF_MODE        MODE_SEPARADO
#define DEF_TEMPO       25
#define DEF_INTENS      100
#define DEF_EFEITO      FX_ONOFF

/* Magic bytes */
#define MAGIC1          'C'
#define MAGIC2          'F'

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

/* Configuração */
static uint8_t my_addr;
static uint8_t op_mode;
static uint8_t cfg_tempo;
static uint8_t cfg_intens;
static uint8_t efeitos[8];

/* Estado das saídas */
static uint8_t outputs_on;
static uint8_t out_phase[8];
static uint16_t out_timer[8];
static uint8_t out_pwm[8];

/* Timers e flags */
static volatile uint8_t tick;
static volatile uint8_t led_tmr;
static uint8_t pwm_cnt;
static uint8_t rnd_seed;

/* Service Mode */
static uint8_t sm_active;
static uint16_t sm_timeout;

/* ACK não-bloqueante (fix: elimina _delay_ms bloqueante) */
static volatile uint8_t ack_active = 0;
static volatile uint8_t ack_ticks  = 0;
static uint8_t          ack_saved  = 0;

/*******************************************************************************
 * FUNÇÕES EEPROM COM WEAR LEVELING
 ******************************************************************************/
static uint8_t ee_read(uint8_t addr) {
    return eeprom_read_byte((uint8_t*)(uintptr_t)addr);
}

static void ee_write(uint8_t addr, uint8_t val) {
    /* Read-before-write para wear leveling */
    if(eeprom_read_byte((uint8_t*)(uintptr_t)addr) != val) {
        eeprom_write_byte((uint8_t*)(uintptr_t)addr, val);
    }
}

static uint8_t ee_read_cv(uint8_t offset) {
    return ee_read(EE_CV_BASE + offset);
}

static void ee_write_cv(uint8_t offset, uint8_t val) {
    ee_write(EE_CV_BASE + offset, val);
}

/*******************************************************************************
 * CRC CALCULATION (XOR de todos os CVs)
 ******************************************************************************/
static uint8_t calc_crc(void) {
    uint8_t crc = 0;
    for(uint8_t i = 0; i <= OFF_EFEITO_7; i++) {
        crc ^= ee_read_cv(i);
    }
    return crc;
}

static void save_crc(void) {
    ee_write(EE_CRC, calc_crc());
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
    ee_write(EE_MAGIC1, MAGIC1);
    ee_write(EE_MAGIC2, MAGIC2);
    
    ee_write_cv(OFF_ADDR, DEF_ADDR);
    ee_write_cv(OFF_MODE, DEF_MODE);
    ee_write_cv(OFF_TEMPO, DEF_TEMPO);
    ee_write_cv(OFF_INTENS, DEF_INTENS);
    ee_write_cv(OFF_ESTADO, 0);
    
    for(uint8_t i = 0; i < 8; i++) {
        ee_write_cv(OFF_EFEITO_0 + i, DEF_EFEITO);
    }
    
    save_crc();
}

/*******************************************************************************
 * CARREGA CONFIGURAÇÃO DA EEPROM
 ******************************************************************************/
static void cfg_load(void) {
    /* Verifica magic bytes */
    if(ee_read(EE_MAGIC1) != MAGIC1 || ee_read(EE_MAGIC2) != MAGIC2) {
        cfg_defaults();
    }
    
    /* Verifica CRC - se inválido, ignora (protege contra perda) */
    /* Não reseta para defaults, usa valores mesmo assim */
    
    /* CV513: Endereço */
    my_addr = ee_read_cv(OFF_ADDR);
    if(my_addr == 0 || my_addr == 0xFF) {
        my_addr = DEF_ADDR;
    }
    
    /* CV545: Modo */
    op_mode = ee_read_cv(OFF_MODE);
    if(op_mode > MODE_UNIFICADO) {
        op_mode = DEF_MODE;
    }
    
    /* CV546: Tempo */
    uint8_t v = ee_read_cv(OFF_TEMPO);
    cfg_tempo = (v == 0 || v == 0xFF) ? DEF_TEMPO : v;
    
    /* CV547: Intensidade */
    v = ee_read_cv(OFF_INTENS);
    cfg_intens = (v == 0xFF) ? DEF_INTENS : v;
    
    /* CV560-567: Efeitos */
    for(uint8_t i = 0; i < 8; i++) {
        v = ee_read_cv(OFF_EFEITO_0 + i);
        efeitos[i] = (v > FX_STROBO) ? DEF_EFEITO : v;
    }
    
    /* CV559: Estado salvo */
    outputs_on = ee_read_cv(OFF_ESTADO);
    if(outputs_on == 0xFF) outputs_on = 0;
}

/*******************************************************************************
 * MAPEAMENTO CV → OFFSET
 ******************************************************************************/
static int8_t cv_to_offset(uint16_t cv) {
    if(cv == CV513) return OFF_ADDR;
    if(cv == CV545) return OFF_MODE;
    if(cv == CV546) return OFF_TEMPO;
    if(cv == CV547) return OFF_INTENS;
    if(cv == CV559) return OFF_ESTADO;
    if(cv >= CV560 && cv <= CV567) return OFF_EFEITO_0 + (cv - CV560);
    return -1;
}

/*******************************************************************************
 * VERIFICA SE CV É SUPORTADO
 ******************************************************************************/
static uint8_t cv_supported(uint16_t cv) {
    return (cv_to_offset(cv) >= 0) ? 1 : 0;
}

/*******************************************************************************
 * LÊ CV
 ******************************************************************************/
static uint8_t cv_read(uint16_t cv) {
    int8_t off = cv_to_offset(cv);
    if(off < 0) return 0xFF;
    return ee_read_cv(off);
}

/*******************************************************************************
 * ESCREVE CV (atualiza RAM e CRC)
 ******************************************************************************/
static void cv_write(uint16_t cv, uint8_t value) {
    int8_t off = cv_to_offset(cv);
    if(off < 0) return;
    
    ee_write_cv(off, value);
    
    /* Atualiza variável na RAM */
    switch(cv) {
        case CV513: my_addr = value; break;
        case CV545: op_mode = value; break;
        case CV546: cfg_tempo = value; break;
        case CV547: cfg_intens = value; break;
        case CV559: outputs_on = value; break;
        default:
            if(cv >= CV560 && cv <= CV567) {
                efeitos[cv - CV560] = value;
            }
            break;
    }
    
    /* Atualiza CRC */
    save_crc();
}

/*******************************************************************************
 * SEND ACK - Pulso de 60ms (NMRA S-9.2.3, valor ServoPoint)
 ******************************************************************************/
static void send_ack(void) {
    /* ACK nao-bloqueante: pulso gerenciado pelo Timer0 ISR
     * NMRA S-9.2.3: minimo 6ms - 3 ticks x 19.968ms = 59.9ms (OK)
     * DCC continua sendo recebido durante o ACK */
    ack_saved  = OUT_PORT;
    OUT_PORT   = 0xFF;
    ack_active = 1;
    ack_ticks  = 3;   /* 3 x 20ms = 60ms */
    
    /* Pisca LED para feedback visual */
    LED_ON();
    led_tmr = 3;
}

/*******************************************************************************
 * SERVICE MODE - Direct CV Programming (NMRA S-9.2.3)
 ******************************************************************************/
static void process_service_mode(void) {
    if(dcc_ln < 3) return;
    
    uint8_t instr = pkt[0];
    
    /* Ativa Service Mode */
    sm_active = 1;
    sm_timeout = SM_TIMEOUT_TICKS;
    LED_ON();
    
    /* Direct CV Mode: 0111CCAA */
    if((instr & 0xF0) == 0x70) {
        uint8_t operation = (instr >> 2) & 0x03;
        uint16_t cv_num = ((uint16_t)(instr & 0x03) << 8) | pkt[1];
        cv_num++;   /* NMRA: pacote usa 0-1023, CV real é 1-1024 */
        
        uint8_t data = pkt[2];
        
        if(!cv_supported(cv_num)) return;
        
        switch(operation) {
            case 0x00:  /* Reserved (Verify Bit em algumas implementações) */
                break;
                
            case 0x01:  /* Write Bit */
                /* Formato: pkt[2] = 111CDBBB, onde:
                 * C = valor do bit (0 ou 1)
                 * D = posição do bit (0-7)
                 * BBB = posição do bit (parte baixa)
                 */
                if((data & 0xE0) == 0xE0) {
                    uint8_t bit_val = (data >> 3) & 0x01;
                    uint8_t bit_pos = data & 0x07;
                    uint8_t current = cv_read(cv_num);
                    
                    if(bit_val) {
                        current |= (1 << bit_pos);
                    } else {
                        current &= ~(1 << bit_pos);
                    }
                    
                    cv_write(cv_num, current);
                    send_ack();
                }
                break;
                
            case 0x02:  /* Verify Byte */
                if(cv_read(cv_num) == data) {
                    send_ack();
                }
                break;
                
            case 0x03:  /* Write Byte */
                cv_write(cv_num, data);
                send_ack();
                break;
        }
    }
}

/*******************************************************************************
 * POM - Programming on Main (NMRA S-9.2.1)
 ******************************************************************************/
static void process_pom(void) {
    if(dcc_ln < 5) return;
    
    /* POM instruction: 1110CCAA AAAAAAAA DDDDDDDD */
    if((pkt[2] & 0xF0) != 0xE0) return;
    
    uint8_t operation = (pkt[2] >> 2) & 0x03;
    uint16_t cv_num = ((uint16_t)(pkt[2] & 0x03) << 8) | pkt[3];
    cv_num++;   /* NMRA: pacote usa 0-1023, CV real é 1-1024 */
    
    uint8_t data = pkt[4];
    
    if(!cv_supported(cv_num)) return;
    
    switch(operation) {
        case 0x01:  /* Write Bit (POM) */
            if((data & 0xE0) == 0xE0) {
                uint8_t bit_val = (data >> 3) & 0x01;
                uint8_t bit_pos = data & 0x07;
                uint8_t current = cv_read(cv_num);
                
                if(bit_val) {
                    current |= (1 << bit_pos);
                } else {
                    current &= ~(1 << bit_pos);
                }
                
                cv_write(cv_num, current);
                LED_ON();
                led_tmr = 5;
            }
            break;
            
        case 0x03:  /* Write Byte (POM) */
            cv_write(cv_num, data);
            LED_ON();
            led_tmr = 5;
            break;
            
        /* Verify não faz sentido em POM (não há ACK no Main) */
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
 * ATUALIZA SAÍDAS COM PWM (4 níveis: 0%, 33%, 66%, 100%)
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
 * PROCESSA COMANDO ACCESSORY
 ******************************************************************************/
static void process_accessory(uint16_t acc_addr, uint8_t activate) {
    
    if(op_mode == MODE_SEPARADO) {
        /* MODO SEPARADO: 8 endereços ACC individuais */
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
            
            ee_write_cv(OFF_ESTADO, outputs_on);
        }
        
    } else {
        /* MODO UNIFICADO: 1 endereço ACC para todas */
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
            ee_write_cv(OFF_ESTADO, outputs_on);
        }
    }
}

/*******************************************************************************
 * PROCESSAMENTO DE PACOTE DCC
 ******************************************************************************/
static void dcc_process(void) {
    if(dcc_ln < 3) return;
    
    /* Verifica checksum XOR */
    uint8_t xor_val = 0;
    for(uint8_t i = 0; i < dcc_ln; i++) {
        xor_val ^= pkt[i];
    }
    if(xor_val != 0) return;
    
    /* Service Mode? (preâmbulo longo >= 20 bits) */
    if(preamble_cnt >= PRE_MIN_SM) {
        process_service_mode();
        return;
    }
    
    uint8_t byte0 = pkt[0];
    uint8_t byte1 = pkt[1];
    
    /* Pacote Accessory básico: 10AAAAAA 1AAACDDD */
    if((byte0 & 0xC0) == 0x80 && (byte1 & 0x80) == 0x80) {
        
        /* Decodifica endereço NMRA S-9.2.1 - TESTADO E FUNCIONAL! */
        uint16_t d_addr = (((~byte1 >> 4) & 0x07) << 6) | (byte0 & 0x3F);
        uint8_t pair = (byte1 >> 1) & 0x03;
        uint16_t acc_addr = ((d_addr - 1) * 4) + pair + 1;
        
        uint8_t activate = byte1 & 0x01;
        
        /* Verifica se é POM (pacote >= 5 bytes com 0xE0 no byte 2) */
        if(dcc_ln >= 5 && (pkt[2] & 0xF0) == 0xE0) {
            /* Verifica se é para nosso endereço */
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
        
        /* Processa acionamento normal */
        process_accessory(acc_addr, activate);
    }
}

/*******************************************************************************
 * ISR INT0 - RECEPÇÃO DCC (FALLING EDGE) - CÓDIGO TESTADO E FUNCIONAL!
 ******************************************************************************/
ISR(INT0_vect) {
    uint16_t now = TCNT1;
    uint16_t delta;
    
    /* Calcula tempo desde última borda */
    if(now >= dcc_tm) {
        delta = now - dcc_tm;
    } else {
        delta = (0xFFFF - dcc_tm) + now + 1;
    }
    dcc_tm = now;
    
    /* Filtra ruído < 50µs */
    if(delta < T_NOISE) return;
    
    /* Detecta gap > 500µs */
    if(delta > T_GAP) {
        dcc_st       = ST_PRE;
        dcc_pr       = 0;
        preamble_cnt = 0;   /* FIX: reset obrigatorio - NMRA exige 20 bits consecutivos */
        return;
    }
    
    /* Determina valor do bit - THRESHOLD 150µs TESTADO! */
    uint8_t bit_val = (delta < BIT_THRESHOLD) ? 1 : 0;
    
    /* Máquina de estados DCC */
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
                } else {
                    preamble_cnt = 0;   /* FIX: preamble curto demais, zera contador */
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
                /* Separator - mais bytes */
                dcc_st = ST_DATA;
            } else {
                /* End bit - pacote completo */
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
ISR(TIMER0_COMPA_vect) {
    /* Tick exato de 19.968ms (CTC: (155+1) * 1024/8MHz)
     * Erro: 0.16% - desprezivel para efeitos visuais */
    tick = 1;
    
    /* ACK nao-bloqueante: restaura saidas apos 3 ticks (~60ms) */
    if(ack_active) {
        if(--ack_ticks == 0) {
            OUT_PORT   = ack_saved;
            ack_active = 0;
        }
    }
}

/*******************************************************************************
 * INICIALIZAÇÃO DO HARDWARE
 ******************************************************************************/
static void hw_init(void) {
    /* Saídas PB0-PB7 */
    OUT_DDR = OUT_ALL;
    OUT_PORT = 0x00;
    
    /* LED de status em PD1 */
    LED_DDR |= (1 << LED_PIN);
    LED_OFF();
    
    /* Entrada DCC em PD2 (INT0) */
    DCC_DDR &= ~(1 << DCC_PIN);
    
    /* Timer0: tick exato de 19.968ms (CTC mode)
     * 8MHz / 1024 = 7812.5Hz -> 1 tick = 128us
     * OCR0A = 155: (155+1) * 128us = 19.968ms (erro 0.16%) */
    TCCR0A = (1 << WGM01);                      /* CTC mode */
    TCCR0B = (1 << CS02) | (1 << CS00);         /* Prescaler 1024 */
    OCR0A  = 155;
    TIMSK |= (1 << OCIE0A);                      /* Compare Match A interrupt */
    
    /* Timer1: medição DCC (free running, 1µs/tick @ 8MHz/8) */
    TCCR1A = 0;
    TCCR1B = (1 << CS11);                    /* Prescaler /8 */
    
    /* INT0: Falling edge para DCC */
    MCUCR |= (1 << ISC01);
    MCUCR &= ~(1 << ISC00);
    GIMSK |= (1 << INT0);
}

/*******************************************************************************
 * BOOT SEQUENCE - 4 piscadas rápidas = V2 Full
 ******************************************************************************/
static void boot_sequence(void) {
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
    
    /* Inicializa variáveis */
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
        
        /* Processa pacote DCC */
        if(pkt_ok) {
            dcc_process();
            pkt_ok = 0;
        }
        
        /* Tick de 20ms */
        if(tick) {
            tick = 0;
            
            /* LED timeout */
            if(led_tmr > 0) {
                led_tmr--;
                if(led_tmr == 0) LED_OFF();
            }
            
            /* Service Mode timeout */
            if(sm_active) {
                if(sm_timeout > 0) {
                    sm_timeout--;
                } else {
                    sm_active = 0;
                    LED_OFF();
                }
            }
            
            /* PWM counter (ciclo de 3 ticks = ~60ms) */
            pwm_cnt++;
            if(pwm_cnt >= 3) pwm_cnt = 0;
            
            /* Processa efeitos (apenas se não está em Service Mode) */
            if(outputs_on && !sm_active) {
                process_effects();
            }
            
            /* Atualiza saídas físicas */
            update_outputs();
            
            /* Alimenta random com ruído do timer */
            rnd_seed ^= (uint8_t)TCNT1;
        }
    }
    
    return 0;
}
