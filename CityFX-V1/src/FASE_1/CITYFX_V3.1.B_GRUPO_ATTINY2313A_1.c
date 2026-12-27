/*******************************************************************************
 * CityFX v3.1.B - MODELO B GRUPO - SERVICE MODE CORRIGIDO
 * ATtiny2313A @ 8MHz Internal RC
 * 
 * CORREÇÕES v3.1:
 * - Service Mode: Suporte completo NMRA S-9.2.3
 *   - Direct Mode (CV 1-1024)
 *   - Physical Register Mode (Registers 1-8)
 *   - Paged Mode (via Page Register)
 * - ACK: Interrupções desabilitadas durante pulso de 6ms
 * - Mapeamento CV1-CV255 para CV513-CV767 (compatibilidade)
 * - Timeout de Service Mode: 20ms conforme NMRA
 * - Contador de Reset Packets para entrada robusta
 * 
 * BASE: v3.0.B + correções de timing DCC + F1/F2 bit R
 * 
 * FUNCIONAMENTO MODELO B (GRUPO):
 * - CV513 (ou CV1) = endereço único (default 1)
 * - F1 = Liga TODAS as saídas (com seus efeitos)
 * - F2 = Desliga TODAS as saídas
 * - CV531-538 = Tipo de efeito por saída (SODIUM/FLUOR/WELD/RANDOM)
 * - CV523 = Velocidade dos efeitos
 * - CV524 = Intensidade PWM
 * 
 * Boot: 3 piscadas = v3.1.B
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
 * DCC TIMING - CORRIGIDO PARA DB107!
 ******************************************************************************/
#define BIT_THRESHOLD   150     /* µs - CRÍTICO! Descoberto nos testes */
#define T_NOISE         50      /* Filtro de ruído */
#define T_GAP           500     /* Reset se gap > 500µs */
#define PRE_MIN         10      /* Mínimo bits de preâmbulo normal */
#define PRE_SVC_MIN     20      /* Mínimo bits de preâmbulo Service Mode */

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
 * NOTA: Bytes 0 e 1 são problemáticos no ATtiny2313A
 ******************************************************************************/
#define EE_SIG      2       /* Signature 'CG' (2 bytes) */
#define EE_CV       4       /* Base dos CVs */

/* Offsets dos CVs (relativo a EE_CV) - Mapeamento NMRA Accessory */
/* CV513 = offset 0, CV514 = offset 1, etc. */
#define CV_ADDR_L   0       /* CV513 - Endereço base low */
#define CV_ADDR_H   1       /* CV514 - Reservado */
#define CV_TIME_F1  2       /* CV515 - Time F1 (reservado) */
#define CV_TIME_F2  3       /* CV516 - Time F2 (reservado) */
#define CV_TIME_F3  4       /* CV517 - Time F3 (reservado) */
#define CV_TIME_F4  5       /* CV518 - Time F4 (reservado) */
#define CV_VERSION  6       /* CV519 - Versão (read-only, = 31 para v3.1) */
#define CV_MFG_ID   7       /* CV520 - Manufacturer ID (read-only, = 13) */
#define CV_ADDR_MSB 8       /* CV521 - Endereço MSB */
#define CV_SPEED    10      /* CV523 - Velocidade efeitos */
#define CV_INTENS   11      /* CV524 - Intensidade PWM */
#define CV_FX_BASE  18      /* CV531-538 - Efeitos (offset 18-25) */
#define CV_MODE_BASE 38     /* CV551-558 - Modo por saída (offset 38-45) */

/* Valores fixos */
#define MFG_ID_VALUE    13      /* ID do fabricante (DIY) */
#define VERSION_VALUE   31      /* Versão 3.1 */

/*******************************************************************************
 * SERVICE MODE - NMRA S-9.2.3
 ******************************************************************************/
#define SVC_TIMEOUT_MS      20      /* Timeout 20ms para sair do Service Mode */
#define SVC_RESET_COUNT     3       /* Mínimo Reset Packets antes de comando */
#define SVC_CMD_REPEAT      2       /* Pacotes idênticos necessários */

/* Physical Register para CV mapping (Accessory Decoder) */
/* Register 1 (000) -> CV513, Register 7 (110) -> CV519, Register 8 (111) -> CV520 */
static const uint8_t reg_to_cv[8] = {
    0,      /* Reg 1 (000) -> CV513 (offset 0) - Endereço LSB */
    1,      /* Reg 2 (001) -> CV514 (offset 1) - Reservado */
    2,      /* Reg 3 (010) -> CV515 (offset 2) - Time F1 */
    3,      /* Reg 4 (011) -> CV516 (offset 3) - Time F2 */
    0xFF,   /* Reg 5 (100) -> CV541 - Config (não implementado) */
    0xFE,   /* Reg 6 (101) -> Page Register (especial) */
    6,      /* Reg 7 (110) -> CV519 (offset 6) - Version */
    7       /* Reg 8 (111) -> CV520 (offset 7) - Manufacturer ID */
};

/*******************************************************************************
 * VARIÁVEIS GLOBAIS
 ******************************************************************************/
/* DCC */
static volatile uint16_t dcc_tm;
static volatile uint8_t dcc_pr, dcc_bi, dcc_by, dcc_ln, dcc_st;
static volatile uint8_t pkt[6];     /* Aumentado para 6 bytes (Direct Mode usa 4) */
static volatile uint8_t pkt_ok;

/* Service Mode */
static volatile uint8_t svc;            /* Flag: em Service Mode */
static volatile uint8_t svc_reset_cnt;  /* Contador de Reset Packets */
static volatile uint16_t svc_timer;     /* Timer para timeout */
static uint8_t page_reg;                /* Page Register (default 1) */
static uint8_t last_cmd[4];             /* Último comando (para verificar repetição) */
static uint8_t last_cmd_cnt;            /* Contador de comandos idênticos */

/* Configuração */
static uint16_t my_addr;
static uint8_t fx_tp[8], fx_spd, intens;

/* PWM e efeitos */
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
    /* Signature */
    eeprom_update_byte((uint8_t*)(uintptr_t)EE_SIG, 'C');
    eeprom_update_byte((uint8_t*)(uintptr_t)(EE_SIG + 1), 'G');
    
    /* CV513-514: Endereço = 1 */
    eew(CV_ADDR_L, 1);
    eew(CV_ADDR_H, 0);
    
    /* CV519: Version (read-only mas gravamos default) */
    eew(CV_VERSION, VERSION_VALUE);
    
    /* CV520: Manufacturer ID (read-only mas gravamos default) */
    eew(CV_MFG_ID, MFG_ID_VALUE);
    
    /* CV521: Endereço MSB = 0 */
    eew(CV_ADDR_MSB, 0);
    
    /* CV531-538: Efeitos default */
    eew(CV_FX_BASE + 0, FX_WELD);    /* PB0 = Solda */
    for(uint8_t i = 1; i < 8; i++) {
        eew(CV_FX_BASE + i, FX_RANDOM);  /* PB1-7 = Random */
    }
    
    /* CV523-524: Velocidade e intensidade */
    eew(CV_SPEED, 128);
    eew(CV_INTENS, 255);
}

/*******************************************************************************
 * CARREGA CONFIGURAÇÃO
 ******************************************************************************/
static void cfg_ld(void) {
    /* Verifica signature */
    if(eeprom_read_byte((uint8_t*)(uintptr_t)EE_SIG) != 'C' || 
       eeprom_read_byte((uint8_t*)(uintptr_t)(EE_SIG + 1)) != 'G') {
        cfg_def();
    }
    
    /* Carrega endereço */
    my_addr = ((eer(CV_ADDR_MSB) & 0x07) << 8) | eer(CV_ADDR_L);
    if(my_addr < 1 || my_addr > 2044) my_addr = 1;
    
    /* Carrega efeitos */
    for(uint8_t i = 0; i < 8; i++) {
        uint8_t v = eer(CV_FX_BASE + i);
        fx_tp[i] = (v > 3) ? FX_RANDOM : v;
    }
    
    /* Carrega velocidade e intensidade */
    uint8_t v = eer(CV_SPEED);
    fx_spd = (v == 0 || v == 0xFF) ? 128 : v;
    
    v = eer(CV_INTENS);
    intens = (v == 0 || v == 0xFF) ? 255 : v;
    
    /* Page Register default */
    page_reg = 1;
}

/*******************************************************************************
 * SERVICE MODE ACK - CRÍTICO: Interrupções desabilitadas!
 * NMRA S-9.2.3: Pulso >= 60mA por 6ms ±1ms
 ******************************************************************************/
static void dcc_ack(void) {
    uint8_t sreg_save = SREG;
    cli();  /* DESABILITA INTERRUPÇÕES - CRÍTICO! */
    
    LED_ON();
    OUT_PORT = OUT_ALL;     /* Liga todas as saídas para consumir corrente */
    
    /* Delay preciso de 8ms (6ms + margem) sem interrupções */
    _delay_ms(8);
    
    OUT_PORT = 0;           /* Desliga saídas */
    LED_OFF();
    
    SREG = sreg_save;       /* Restaura estado das interrupções */
}

/*******************************************************************************
 * CONVERTE CV PARA OFFSET NA EEPROM
 * Suporta CV1-255 mapeados para CV513-767 (compatibilidade)
 * Retorna 0xFF se CV inválido
 ******************************************************************************/
static uint8_t cv_to_offset(uint16_t cv) {
    /* CV 1-255 são mapeados para CV 513-767 (NMRA permite ambos) */
    if(cv >= 1 && cv <= 255) {
        cv = cv + 512;  /* CV1 -> CV513, CV2 -> CV514, etc. */
    }
    
    /* Agora verifica range CV513-558 (nosso range suportado) */
    if(cv >= 513 && cv <= 558) {
        return cv - 513;  /* CV513 -> offset 0 */
    }
    
    return 0xFF;  /* CV inválido */
}

/*******************************************************************************
 * VERIFICA SE CV É READ-ONLY
 ******************************************************************************/
static uint8_t cv_is_readonly(uint8_t offset) {
    /* CV519 (Version) e CV520 (Manufacturer ID) são read-only */
    if(offset == CV_VERSION || offset == CV_MFG_ID) {
        return 1;
    }
    return 0;
}

/*******************************************************************************
 * SERVICE MODE - DIRECT MODE
 * Formato: 0111CCAA AAAAAAAA DDDDDDDD EEEEEEEE
 ******************************************************************************/
static void svc_direct_mode(void) {
    uint8_t cmd = pkt[0];
    uint8_t cc = (cmd >> 2) & 0x03;
    uint16_t cv_addr = ((cmd & 0x03) << 8) | pkt[1];
    uint16_t cv = cv_addr + 1;  /* CV number = address + 1 */
    uint8_t dat = pkt[2];
    
    /* Verifica checksum */
    uint8_t xor_check = pkt[0] ^ pkt[1] ^ pkt[2] ^ pkt[3];
    if(xor_check != 0) return;
    
    /* Converte CV para offset */
    uint8_t offset = cv_to_offset(cv);
    if(offset == 0xFF) return;
    
    switch(cc) {
        case 0x01:  /* Verify Byte */
            if(eer(offset) == dat) {
                dcc_ack();
            }
            break;
            
        case 0x03:  /* Write Byte */
            if(!cv_is_readonly(offset)) {
                eew(offset, dat);
                dcc_ack();
                cfg_ld();  /* Recarrega configuração */
            }
            break;
            
        case 0x02:  /* Bit Manipulation */
            {
                /* Formato do byte de dados: 111KDBBB */
                uint8_t bbb = dat & 0x07;           /* Posição do bit */
                uint8_t d_bit = (dat >> 3) & 0x01;  /* Valor do bit */
                uint8_t k = (dat >> 4) & 0x01;      /* 0=Verify, 1=Write */
                
                uint8_t cv_val = eer(offset);
                uint8_t bit_val = (cv_val >> bbb) & 0x01;
                
                if(k == 0) {
                    /* Verify Bit */
                    if(bit_val == d_bit) {
                        dcc_ack();
                    }
                } else {
                    /* Write Bit */
                    if(!cv_is_readonly(offset)) {
                        if(d_bit) {
                            cv_val |= (1 << bbb);
                        } else {
                            cv_val &= ~(1 << bbb);
                        }
                        eew(offset, cv_val);
                        dcc_ack();
                        cfg_ld();
                    }
                }
            }
            break;
    }
}

/*******************************************************************************
 * SERVICE MODE - PHYSICAL REGISTER / PAGED MODE
 * Formato: 0111CRRR DDDDDDDD EEEEEEEE
 ******************************************************************************/
static void svc_register_mode(void) {
    uint8_t cmd = pkt[0];
    uint8_t c = (cmd >> 3) & 0x01;      /* 0=Verify, 1=Write */
    uint8_t rrr = cmd & 0x07;           /* Register 0-7 */
    uint8_t dat = pkt[1];
    
    /* Verifica checksum */
    uint8_t xor_check = pkt[0] ^ pkt[1] ^ pkt[2];
    if(xor_check != 0) return;
    
    /* Register 6 (101) = Page Register */
    if(rrr == 5) {
        if(c == 0) {
            /* Verify Page Register */
            if(page_reg == dat) {
                dcc_ack();
            }
        } else {
            /* Write Page Register */
            page_reg = dat;
            if(page_reg == 0) page_reg = 1;  /* Page 0 não existe */
            dcc_ack();
        }
        return;
    }
    
    /* Calcula offset do CV */
    uint8_t offset;
    
    if(rrr <= 3) {
        /* Data Registers 1-4 (000-011) - Paged Mode */
        /* CV = ((page_reg - 1) * 4) + rrr + 1 */
        /* Offset = CV - 513 (se CV >= 513) ou CV + 512 - 513 = CV - 1 */
        uint16_t cv = ((page_reg - 1) * 4) + rrr + 1;
        offset = cv_to_offset(cv);
    } else {
        /* Physical Registers 5, 7, 8 (100, 110, 111) */
        offset = reg_to_cv[rrr];
    }
    
    /* Offset especial 0xFE = Page Register (já tratado) */
    /* Offset especial 0xFF = inválido */
    if(offset >= 0xFE) return;
    
    if(c == 0) {
        /* Verify */
        if(eer(offset) == dat) {
            dcc_ack();
        }
    } else {
        /* Write */
        if(!cv_is_readonly(offset)) {
            eew(offset, dat);
            dcc_ack();
            cfg_ld();
        }
    }
}

/*******************************************************************************
 * SERVICE MODE - PROCESSA PACOTE
 ******************************************************************************/
static void dcc_svc(void) {
    if(dcc_ln < 3) return;
    
    uint8_t cmd = pkt[0];
    
    /* Verifica se é comando de Service Mode válido (0111xxxx) */
    if((cmd & 0xF0) != 0x70) {
        /* Pacote não é Service Mode - sai do modo */
        svc = 0;
        return;
    }
    
    /* Verifica se recebemos o mesmo comando 2 vezes (NMRA requirement) */
    uint8_t same = 1;
    for(uint8_t i = 0; i < dcc_ln && i < 4; i++) {
        if(pkt[i] != last_cmd[i]) {
            same = 0;
            break;
        }
    }
    
    if(same) {
        last_cmd_cnt++;
    } else {
        /* Novo comando - salva e começa a contar */
        for(uint8_t i = 0; i < dcc_ln && i < 4; i++) {
            last_cmd[i] = pkt[i];
        }
        last_cmd_cnt = 1;
    }
    
    /* Só executa após receber 2 pacotes idênticos */
    if(last_cmd_cnt < SVC_CMD_REPEAT) {
        svc_timer = SVC_TIMEOUT_MS;  /* Reset timeout */
        return;
    }
    
    /* Reset timer e contador */
    svc_timer = SVC_TIMEOUT_MS;
    last_cmd_cnt = 0;
    
    /* LED feedback */
    LED_ON();
    led_t = 10;
    
    /* Determina modo pelo formato do pacote */
    if(dcc_ln == 4) {
        /* 4 bytes = Direct Mode */
        svc_direct_mode();
    } else if(dcc_ln == 3) {
        /* 3 bytes = Physical Register ou Paged Mode */
        svc_register_mode();
    }
}

/*******************************************************************************
 * PROCESSAMENTO DE PACOTE DCC - OPERATIONS MODE
 ******************************************************************************/
static void dcc_pkt(void) {
    if(dcc_ln < 3) return;
    
    uint8_t a = pkt[0], d = pkt[1];
    
    /* Verifica checksum */
    uint8_t x = 0;
    for(uint8_t i = 0; i < dcc_ln; i++) x ^= pkt[i];
    if(x) return;
    
    /*
     * DETECÇÃO DE SERVICE MODE - NMRA S-9.2.3
     * 
     * Reset Packet: 0x00 0x00 0x00 (3 bytes, todos zero exceto checksum)
     * Service Mode: Entrada após Reset Packet seguido de comando 0111xxxx
     */
    if(a == 0 && d == 0 && dcc_ln == 3) {
        /* Reset Packet - incrementa contador */
        svc_reset_cnt++;
        if(svc_reset_cnt >= SVC_RESET_COUNT && svc) {
            /* Já em Service Mode, mantém timer ativo */
            svc_timer = SVC_TIMEOUT_MS;
        }
        LED_ON();
        led_t = 2;
        return;
    }
    
    /* Verifica se pode entrar em Service Mode */
    /* NMRA: Service Mode packet precedido por Reset Packet */
    if(svc_reset_cnt >= SVC_RESET_COUNT && (a & 0xF0) == 0x70) {
        /* Entra em Service Mode */
        if(!svc) {
            svc = 1;
            svc_timer = SVC_TIMEOUT_MS;
            page_reg = 1;
            last_cmd_cnt = 0;
            LED_ON();
            led_t = 20;
        }
    }
    
    /* Se em Service Mode, processa pacote de Service Mode */
    if(svc) {
        dcc_svc();
        svc_reset_cnt = 0;  /* Reset contador após comando válido */
        return;
    }
    
    /* Não é Service Mode - reset contador */
    svc_reset_cnt = 0;
    
    /* Pacote Accessory: 10AAAAAA 1AAACDDD */
    if((a & 0xC0) != 0x80) return;
    if((d & 0x80) != 0x80) return;
    
    LED_ON();
    led_t = 3;
    
    /*
     * CÁLCULO DO ENDEREÇO - FÓRMULA CORRIGIDA!
     * 
     * Byte0: 10AAAAAA (A5-A0)
     * Byte1: 1AAACDDD
     *        AAA = A8-A6 invertidos (bits 6-4)
     *        C = activate (bit 3) - só processa se C=1
     *        DD = pair (bits 2-1)
     *        D = R (bit 0) = ON/OFF
     */
    uint16_t al = a & 0x3F;
    uint16_t ah = ((~d) >> 4) & 0x07;
    uint16_t d_addr = (ah << 6) | al;
    
    uint8_t pair = (d >> 1) & 0x03;
    uint8_t activate = (d >> 3) & 0x01;
    uint8_t cmd_r = d & 0x01;  /* BIT R = COMANDO ON/OFF! */
    
    /* Calcula endereço do acessório */
    uint16_t acc_addr = ((d_addr - 1) * 4) + pair + 1;
    
    /* Só processa se activate=1 (botão pressionado) */
    if(!activate) return;
    
    /* Verifica se é para nós */
    if(acc_addr != my_addr) return;
    
    /* LÓGICA F1/F2 CORRIGIDA! */
    /* F1 (R=1) = Liga todas, F2 (R=0) = Desliga todas */
    led_t = 10;
    all_on = cmd_r;  /* USA BIT R, NÃO BIT D! */
    
    /* Reset dos contadores de efeito */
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
        /* Acende gradualmente como lâmpada de sódio */
        sp = (256 - fx_spd) >> 2;
        if(sp < 1) sp = 1;
        if((fx_c[c] % sp) == 0 && fx_s[c] < intens) {
            fx_s[c] += 2;
            if(fx_s[c] > intens) fx_s[c] = intens;
        }
        pwm[c] = fx_s[c];
        break;
        
    case FX_FLUOR:
        /* Pisca no início como fluorescente */
        pwm[c] = (fx_c[c] < 20) ? ((rnd8() & 1) ? intens : 0) : intens;
        break;
        
    case FX_WELD:
        /* Arco de solda aleatório */
        sp = (256 - fx_spd) >> 3;
        if(sp < 2) sp = 2;
        if((fx_c[c] % sp) == 0) {
            uint8_t r = rnd8();
            pwm[c] = (r > 80) ? intens : (r > 40) ? (intens >> 1) : 0;
        }
        break;
        
    case FX_RANDOM:
        /* Liga/desliga aleatório (ocupação de prédio) */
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
 * ISR INT0 - RECEPÇÃO DCC COM THRESHOLD CORRIGIDO!
 ******************************************************************************/
ISR(INT0_vect) {
    uint16_t n = TCNT1, w;
    
    /* Calcula delta */
    w = (n >= dcc_tm) ? (n - dcc_tm) : ((0xFFFF - dcc_tm) + n + 1);
    dcc_tm = n;
    
    /* Filtro de ruído e gap */
    if(w < T_NOISE) return;
    if(w > T_GAP) {
        dcc_st = ST_PRE;
        dcc_pr = 0;
        return;
    }
    
    /* THRESHOLD CORRIGIDO! < 150µs = bit 1, >= 150µs = bit 0 */
    uint8_t b = (w < BIT_THRESHOLD) ? 1 : 0;
    
    /* Máquina de estados DCC */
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
            if(dcc_ln < 6) pkt[dcc_ln++] = dcc_by;
            dcc_bi = 0;
            dcc_by = 0;
            dcc_st = ST_END;
        }
        break;
        
    case ST_END:
        if(b == 1) {
            /* End bit - pacote completo */
            if(dcc_ln >= 3) pkt_ok = 1;
            dcc_st = ST_PRE;
            dcc_pr = 1;
        } else {
            /* Separator - mais bytes */
            dcc_st = ST_DATA;
            dcc_bi = 0;
            dcc_by = 0;
        }
        break;
    }
}

/*******************************************************************************
 * ISR TIMER0 - PWM POR SOFTWARE + TIMEOUT SERVICE MODE
 ******************************************************************************/
ISR(TIMER0_OVF_vect) {
    static uint8_t ms_cnt = 0;
    
    /* PWM por software (só se não em Service Mode) */
    if(!svc) {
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
    }
    
    /* Contador de milissegundos (aproximado) */
    ms_cnt++;
    if(ms_cnt >= 31) {  /* ~1ms @ 8MHz/8/256 */
        ms_cnt = 0;
        
        /* Service Mode timeout */
        if(svc && svc_timer > 0) {
            svc_timer--;
            if(svc_timer == 0) {
                /* Timeout - sai do Service Mode */
                svc = 0;
                page_reg = 1;
                LED_OFF();
            }
        }
    }
    
    /* Tick para efeitos (~50Hz) */
    static uint8_t dv = 0;
    if(++dv >= 78) {
        dv = 0;
        tick = 1;
    }
}

/*******************************************************************************
 * INICIALIZAÇÃO DO HARDWARE
 ******************************************************************************/
static void hw_init(void) {
    /* Saídas */
    OUT_DDR = OUT_ALL;
    OUT_PORT = 0;
    
    /* LED status */
    LED_DDR |= (1 << LED_PIN);
    LED_OFF();
    
    /* DCC input */
    DDRD &= ~(1 << DCC_PIN);
    
    /* Timer0: Fast PWM, prescaler 8 */
    TCCR0A = (1 << WGM01) | (1 << WGM00);
    TCCR0B = (1 << CS01);
    TIMSK |= (1 << TOIE0);
    
    /* Timer1: Free running, prescaler 8 (1µs/tick @ 8MHz) */
    TCCR1A = 0;
    TCCR1B = (1 << CS11);
    
    /* INT0: Falling edge */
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
    rnd = 42;
    dcc_st = ST_PRE;
    dcc_pr = 0;
    pkt_ok = 0;
    svc = 0;
    svc_reset_cnt = 0;
    svc_timer = 0;
    page_reg = 1;
    last_cmd_cnt = 0;
    all_on = 0;
    
    for(uint8_t i = 0; i < 8; i++) {
        pwm[i] = 0;
        fx_c[i] = 0;
        fx_s[i] = 0;
    }
    
    for(uint8_t i = 0; i < 4; i++) {
        last_cmd[i] = 0;
    }
    
    sei();
    
    /* Boot: 3 piscadas = v3.1.B */
    LED_ON(); _delay_ms(80); LED_OFF(); _delay_ms(80);
    LED_ON(); _delay_ms(80); LED_OFF(); _delay_ms(80);
    LED_ON(); _delay_ms(80); LED_OFF();
    
    /* Loop principal */
    for(;;) {
        wdt_reset();
        
        if(pkt_ok) {
            dcc_pkt();
            pkt_ok = 0;
        }
        
        if(tick) {
            tick = 0;
            
            /* LED timeout */
            if(led_t && --led_t == 0) LED_OFF();
            
            /* Atualiza efeitos (só se não em Service Mode) */
            if(!svc) {
                for(uint8_t i = 0; i < 8; i++) {
                    fx_upd(i);
                }
            }
        }
    }
}
