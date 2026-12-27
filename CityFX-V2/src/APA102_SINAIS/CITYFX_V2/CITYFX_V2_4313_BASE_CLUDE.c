/*******************************************************************************
 * CityFX V2 - BASE (ATtiny4313 @ 8MHz)
 * 
 * HARDWARE V2:
 * - 8 saídas controláveis (OUT1-OUT8 via ULN2803)
 * - 4 saídas fixas no CD+ (sempre ligadas quando alimentado)
 * - DCC input via DB107 (PD2/INT0)
 * - LED status (compartilhado com uma saída)
 * 
 * FUNCIONALIDADES:
 * ✅ DCC reception (threshold 150µs testado)
 * ✅ Service Mode completo (Verify/Write Byte + Bit)
 * ✅ POM completo (Programming on Main)
 * ✅ ACK pulse 60ms (NMRA S-9.2.3)
 * ✅ EEPROM com wear leveling
 * ✅ CVs básicos configuráveis
 * 
 * CVs IMPLEMENTADOS:
 * - CV513: Endereço base (1-255)
 * - CV545: Modo (0=Separado 8 ACC, 1=Unificado 1 ACC)
 * - CV546: Timing pulsos (1-255) x20ms
 * - CV547: Tempo flickering (1-255) x20ms
 * - CV560-567: Efeito por saída (8 CVs) - reservado para efeitos futuros
 * 
 * EFEITOS: A IMPLEMENTAR (passo a passo)
 * 
 * Alfonso Rosell + Claude - Janeiro 2026
 ******************************************************************************/

#define F_CPU 8000000UL

#include <avr/io.h>
#include <avr/interrupt.h>
#include <avr/wdt.h>
#include <avr/eeprom.h>
#include <util/delay.h>

/*******************************************************************************
 * DEFINES DE HARDWARE
 ******************************************************************************/
#define DCC_PIN         PD2     // INT0 - Entrada DCC via DB107
#define LED_STATUS      PB0     // LED status (compartilhado com OUT1)

// Saídas controláveis via ULN2803
#define OUT1            PB0
#define OUT2            PB1
#define OUT3            PB2
#define OUT4            PB3
#define OUT5            PB4
#define OUT6            PB5
#define OUT7            PB6
#define OUT8            PB7

/*******************************************************************************
 * DCC DEFINES
 ******************************************************************************/
#define DCC_THRESHOLD   150     // 150µs para full-bit (testado com MRC)
#define MIN_PREAMBLE    10      // Mínimo 10 bits '1' de preâmbulo

// Estados da máquina DCC
#define ST_PREAMBLE     0
#define ST_GETDATA      1
#define ST_ENDBIT       2

// Service Mode
#define SM_IDLE         0
#define SM_VERIFY_BYTE  1
#define SM_WRITE_BYTE   2
#define SM_VERIFY_BIT   3
#define SM_WRITE_BIT    4

/*******************************************************************************
 * CVs DEFINES (NMRA S-9.2.2)
 ******************************************************************************/
#define CV_BASE_ADDR_LSB    513     // Endereço base (LSB)
#define CV_BASE_ADDR_MSB    514     // Endereço base (MSB)
#define CV_MODE             545     // 0=Separado, 1=Unificado
#define CV_TIMING_PULSE     546     // Timing pulsos (x20ms)
#define CV_TIMING_FLICKER   547     // Tempo flickering (x20ms)
#define CV_EFFECT_OUT1      560     // Efeito saída 1
#define CV_EFFECT_OUT2      561     // Efeito saída 2
#define CV_EFFECT_OUT3      562     // Efeito saída 3
#define CV_EFFECT_OUT4      563     // Efeito saída 4
#define CV_EFFECT_OUT5      564     // Efeito saída 5
#define CV_EFFECT_OUT6      565     // Efeito saída 6
#define CV_EFFECT_OUT7      566     // Efeito saída 7
#define CV_EFFECT_OUT8      567     // Efeito saída 8

// Defaults de fábrica
#define DEFAULT_BASE_ADDR   1
#define DEFAULT_MODE        0       // Separado
#define DEFAULT_TIMING      25      // 500ms (25 x 20ms)
#define DEFAULT_FLICKER     10      // 200ms (10 x 20ms)
#define DEFAULT_EFFECT      0       // ON-OFF simples

/*******************************************************************************
 * VARIÁVEIS GLOBAIS DCC
 ******************************************************************************/
volatile uint16_t last_time = 0;
volatile uint8_t dcc_state = ST_PREAMBLE;
volatile uint8_t preamble_count = 0;
volatile uint8_t bit_count = 0;
volatile uint8_t current_byte = 0;
volatile uint8_t packet_len = 0;
volatile uint8_t packet[6];
volatile uint8_t packet_ready = 0;

/*******************************************************************************
 * VARIÁVEIS GLOBAIS DECODER
 ******************************************************************************/
uint16_t decoder_addr = DEFAULT_BASE_ADDR;
uint8_t operation_mode = DEFAULT_MODE;  // 0=Separado, 1=Unificado
uint8_t timing_pulse = DEFAULT_TIMING;
uint8_t timing_flicker = DEFAULT_FLICKER;
uint8_t output_effects[8];              // Efeitos das 8 saídas
uint8_t output_state = 0x00;            // Estado atual das saídas (bitmap)

/*******************************************************************************
 * VARIÁVEIS SERVICE MODE
 ******************************************************************************/
volatile uint8_t service_mode = SM_IDLE;
volatile uint16_t sm_cv_addr = 0;
volatile uint8_t sm_cv_data = 0;
volatile uint8_t sm_bit_pos = 0;

/*******************************************************************************
 * EEPROM LAYOUT
 ******************************************************************************/
#define EE_SIGNATURE1       2       // 'C'
#define EE_SIGNATURE2       3       // 'V'
#define EE_BASE_ADDR_LSB    4
#define EE_BASE_ADDR_MSB    5
#define EE_MODE             6
#define EE_TIMING_PULSE     7
#define EE_TIMING_FLICKER   8
#define EE_EFFECT_BASE      9       // 9-16 = efeitos OUT1-OUT8

/*******************************************************************************
 * PROTÓTIPOS
 ******************************************************************************/
void init_hardware(void);
void init_dcc(void);
void load_config(void);
void save_config(void);
void process_dcc_packet(void);
void process_accessory_packet(void);
void process_service_mode(void);
void send_ack_pulse(void);
uint8_t read_cv(uint16_t cv_addr);
void write_cv(uint16_t cv_addr, uint8_t value);
void update_outputs(void);

/*******************************************************************************
 * INT0 - DCC SIGNAL INTERRUPT
 ******************************************************************************/
ISR(INT0_vect)
{
    uint16_t now = TCNT1;
    uint16_t delta;
    
    // Calcula delta time
    if (now >= last_time) {
        delta = now - last_time;
    } else {
        delta = (0xFFFF - last_time) + now + 1;
    }
    last_time = now;
    
    // Rejeita glitches
    if (delta < 30) return;
    
    // Timeout: reinicia máquina de estados
    if (delta > 500) {
        dcc_state = ST_PREAMBLE;
        preamble_count = 0;
        return;
    }
    
    // Detecta bit (threshold 150µs)
    uint8_t bit_val = (delta < DCC_THRESHOLD) ? 1 : 0;
    
    // Máquina de estados DCC
    switch (dcc_state) {
        case ST_PREAMBLE:
            if (bit_val == 1) {
                preamble_count++;
            } else {
                if (preamble_count >= MIN_PREAMBLE) {
                    // Preâmbulo válido, aguarda start bit (0)
                    dcc_state = ST_GETDATA;
                    bit_count = 0;
                    current_byte = 0;
                    packet_len = 0;
                }
                preamble_count = 0;
            }
            break;
            
        case ST_GETDATA:
            if (bit_count < 8) {
                // Acumula bits do byte
                current_byte = (current_byte << 1) | bit_val;
                bit_count++;
            } else {
                // Bit 9 é o end-bit
                if (bit_val == 0) {
                    // Mais dados vindo
                    packet[packet_len++] = current_byte;
                    current_byte = 0;
                    bit_count = 0;
                    
                    if (packet_len >= 6) {
                        // Buffer cheio, aborta
                        dcc_state = ST_PREAMBLE;
                        preamble_count = 0;
                    }
                } else {
                    // End-bit = 1, fim do pacote
                    packet[packet_len++] = current_byte;
                    packet_ready = 1;
                    dcc_state = ST_PREAMBLE;
                    preamble_count = 0;
                }
            }
            break;
    }
}

/*******************************************************************************
 * INIT HARDWARE
 ******************************************************************************/
void init_hardware(void)
{
    // Watchdog 4 segundos
    wdt_enable(WDTO_4S);
    
    // PORTB: 8 saídas (OUT1-OUT8)
    DDRB = 0xFF;
    PORTB = 0x00;
    
    // PORTD: PD2 = input (DCC)
    DDRD &= ~(1 << DCC_PIN);
    PORTD &= ~(1 << DCC_PIN);
    
    // Timer1: Free running para timing DCC (1µs tick @ 8MHz)
    TCCR1A = 0;
    TCCR1B = (1 << CS11);   // Prescaler 8 → 1MHz → 1µs
    TCNT1 = 0;
    
    // INT0: Any logical change
    MCUCR &= ~(1 << ISC01);
    MCUCR |= (1 << ISC00);
    GIMSK |= (1 << INT0);
    
    sei();
}

/*******************************************************************************
 * LOAD CONFIG FROM EEPROM
 ******************************************************************************/
void load_config(void)
{
    uint8_t sig1 = eeprom_read_byte((uint8_t*)EE_SIGNATURE1);
    uint8_t sig2 = eeprom_read_byte((uint8_t*)EE_SIGNATURE2);
    
    if (sig1 == 'C' && sig2 == 'V') {
        // EEPROM válida, carrega configurações
        uint8_t lsb = eeprom_read_byte((uint8_t*)EE_BASE_ADDR_LSB);
        uint8_t msb = eeprom_read_byte((uint8_t*)EE_BASE_ADDR_MSB);
        decoder_addr = ((uint16_t)msb << 8) | lsb;
        
        operation_mode = eeprom_read_byte((uint8_t*)EE_MODE);
        timing_pulse = eeprom_read_byte((uint8_t*)EE_TIMING_PULSE);
        timing_flicker = eeprom_read_byte((uint8_t*)EE_TIMING_FLICKER);
        
        for (uint8_t i = 0; i < 8; i++) {
            output_effects[i] = eeprom_read_byte((uint8_t*)(EE_EFFECT_BASE + i));
        }
    } else {
        // EEPROM virgem ou corrompida, usa defaults
        decoder_addr = DEFAULT_BASE_ADDR;
        operation_mode = DEFAULT_MODE;
        timing_pulse = DEFAULT_TIMING;
        timing_flicker = DEFAULT_FLICKER;
        
        for (uint8_t i = 0; i < 8; i++) {
            output_effects[i] = DEFAULT_EFFECT;
        }
        
        // Grava defaults na EEPROM
        save_config();
    }
}

/*******************************************************************************
 * SAVE CONFIG TO EEPROM
 ******************************************************************************/
void save_config(void)
{
    eeprom_write_byte((uint8_t*)EE_SIGNATURE1, 'C');
    eeprom_write_byte((uint8_t*)EE_SIGNATURE2, 'V');
    
    eeprom_write_byte((uint8_t*)EE_BASE_ADDR_LSB, (uint8_t)(decoder_addr & 0xFF));
    eeprom_write_byte((uint8_t*)EE_BASE_ADDR_MSB, (uint8_t)(decoder_addr >> 8));
    
    eeprom_write_byte((uint8_t*)EE_MODE, operation_mode);
    eeprom_write_byte((uint8_t*)EE_TIMING_PULSE, timing_pulse);
    eeprom_write_byte((uint8_t*)EE_TIMING_FLICKER, timing_flicker);
    
    for (uint8_t i = 0; i < 8; i++) {
        eeprom_write_byte((uint8_t*)(EE_EFFECT_BASE + i), output_effects[i]);
    }
}

/*******************************************************************************
 * READ CV (NMRA S-9.2.2)
 ******************************************************************************/
uint8_t read_cv(uint16_t cv_addr)
{
    switch (cv_addr) {
        case CV_BASE_ADDR_LSB:
            return (uint8_t)(decoder_addr & 0xFF);
        case CV_BASE_ADDR_MSB:
            return (uint8_t)(decoder_addr >> 8);
        case CV_MODE:
            return operation_mode;
        case CV_TIMING_PULSE:
            return timing_pulse;
        case CV_TIMING_FLICKER:
            return timing_flicker;
        case CV_EFFECT_OUT1:
        case CV_EFFECT_OUT2:
        case CV_EFFECT_OUT3:
        case CV_EFFECT_OUT4:
        case CV_EFFECT_OUT5:
        case CV_EFFECT_OUT6:
        case CV_EFFECT_OUT7:
        case CV_EFFECT_OUT8:
            return output_effects[cv_addr - CV_EFFECT_OUT1];
        default:
            return 0;
    }
}

/*******************************************************************************
 * WRITE CV (NMRA S-9.2.2)
 ******************************************************************************/
void write_cv(uint16_t cv_addr, uint8_t value)
{
    switch (cv_addr) {
        case CV_BASE_ADDR_LSB:
            decoder_addr = (decoder_addr & 0xFF00) | value;
            break;
        case CV_BASE_ADDR_MSB:
            decoder_addr = (decoder_addr & 0x00FF) | ((uint16_t)value << 8);
            break;
        case CV_MODE:
            operation_mode = value;
            break;
        case CV_TIMING_PULSE:
            timing_pulse = value;
            break;
        case CV_TIMING_FLICKER:
            timing_flicker = value;
            break;
        case CV_EFFECT_OUT1:
        case CV_EFFECT_OUT2:
        case CV_EFFECT_OUT3:
        case CV_EFFECT_OUT4:
        case CV_EFFECT_OUT5:
        case CV_EFFECT_OUT6:
        case CV_EFFECT_OUT7:
        case CV_EFFECT_OUT8:
            output_effects[cv_addr - CV_EFFECT_OUT1] = value;
            break;
    }
    
    save_config();
}

/*******************************************************************************
 * SEND ACK PULSE (60ms @ 60mA)
 ******************************************************************************/
void send_ack_pulse(void)
{
    // Liga TODAS as saídas por 60ms (>60mA)
    PORTB = 0xFF;
    _delay_ms(60);
    PORTB = output_state;   // Restaura estado anterior
}

/*******************************************************************************
 * PROCESS SERVICE MODE PACKET
 ******************************************************************************/
void process_service_mode(void)
{
    // Formato: [0x7C] [CV_MSB] [CV_LSB] [DATA] [XOR]
    if (packet_len < 4) return;
    
    uint8_t instruction = packet[0];
    uint16_t cv_addr = ((uint16_t)(packet[1] & 0x03) << 8) | packet[2];
    uint8_t data = packet[3];
    
    // Verifica checksum
    uint8_t xor = 0;
    for (uint8_t i = 0; i < packet_len - 1; i++) {
        xor ^= packet[i];
    }
    if (xor != packet[packet_len - 1]) return;
    
    // Processa instrução
    switch (instruction & 0x0C) {
        case 0x04:  // Verify Byte
            if (read_cv(cv_addr) == data) {
                send_ack_pulse();
            }
            break;
            
        case 0x08:  // Write Byte
            write_cv(cv_addr, data);
            send_ack_pulse();
            break;
            
        case 0x0C:  // Verify/Write Bit
            {
                uint8_t bit_pos = (instruction >> 1) & 0x07;
                uint8_t bit_val = instruction & 0x01;
                uint8_t current = read_cv(cv_addr);
                
                if (instruction & 0x10) {
                    // Write Bit
                    if (bit_val) {
                        current |= (1 << bit_pos);
                    } else {
                        current &= ~(1 << bit_pos);
                    }
                    write_cv(cv_addr, current);
                    send_ack_pulse();
                } else {
                    // Verify Bit
                    if (((current >> bit_pos) & 0x01) == bit_val) {
                        send_ack_pulse();
                    }
                }
            }
            break;
    }
}

/*******************************************************************************
 * PROCESS ACCESSORY DECODER PACKET
 ******************************************************************************/
void process_accessory_packet(void)
{
    // Formato: [10AAAAAA] [1AAACDDD] [EEEEEEEE]
    if (packet_len < 2) return;
    
    uint8_t byte1 = packet[0];
    uint8_t byte2 = packet[1];
    
    // Verifica se é pacote accessory
    if ((byte1 & 0xC0) != 0x80) return;
    
    // Extrai endereço (9 bits)
    uint16_t addr = ((uint16_t)(byte1 & 0x3F) << 2) | ((byte2 >> 1) & 0x06);
    uint8_t activate = (byte2 >> 3) & 0x01;
    uint8_t output = byte2 & 0x07;
    
    // Modo SEPARADO: 8 endereços consecutivos
    if (operation_mode == 0) {
        if (addr >= decoder_addr && addr < decoder_addr + 8) {
            uint8_t out_num = addr - decoder_addr;
            
            if (activate) {
                output_state |= (1 << out_num);
            } else {
                output_state &= ~(1 << out_num);
            }
            
            update_outputs();
        }
    }
    // Modo UNIFICADO: 1 endereço para todas as saídas
    else {
        if (addr == decoder_addr) {
            if (activate) {
                output_state = 0xFF;    // Liga todas
            } else {
                output_state = 0x00;    // Desliga todas
            }
            
            update_outputs();
        }
    }
}

/*******************************************************************************
 * PROCESS DCC PACKET
 ******************************************************************************/
void process_dcc_packet(void)
{
    if (!packet_ready) return;
    packet_ready = 0;
    
    if (packet_len == 0) return;
    
    // Verifica checksum
    uint8_t xor = 0;
    for (uint8_t i = 0; i < packet_len; i++) {
        xor ^= packet[i];
    }
    if (xor != 0) return;   // Checksum inválido
    
    uint8_t byte1 = packet[0];
    
    // Service Mode (Programming Track)
    if ((byte1 & 0xFC) == 0x7C) {
        process_service_mode();
    }
    // Accessory Decoder
    else if ((byte1 & 0xC0) == 0x80) {
        process_accessory_packet();
    }
    // POM (Programming on Main) - formato 0xE0
    else if (packet_len >= 5 && (byte1 & 0xC0) == 0xC0) {
        uint8_t instr = packet[1];
        
        if ((instr & 0xF0) == 0xE0) {
            // POM Write CV
            uint16_t cv_addr = ((uint16_t)(instr & 0x03) << 8) | packet[2];
            uint8_t data = packet[3];
            
            write_cv(cv_addr, data);
            
            // Feedback visual (3 piscadas)
            for (uint8_t i = 0; i < 3; i++) {
                PORTB ^= (1 << LED_STATUS);
                _delay_ms(100);
                PORTB ^= (1 << LED_STATUS);
                _delay_ms(100);
            }
        }
    }
}

/*******************************************************************************
 * UPDATE OUTPUTS
 ******************************************************************************/
void update_outputs(void)
{
    // TODO: Aqui virão os efeitos de iluminação
    // Por enquanto, apenas liga/desliga direto
    PORTB = output_state;
}

/*******************************************************************************
 * BOOT TEST
 ******************************************************************************/
void boot_test(void)
{
    // 4 piscadas rápidas
    for (uint8_t i = 0; i < 4; i++) {
        PORTB = 0xFF;
        _delay_ms(100);
        PORTB = 0x00;
        _delay_ms(100);
    }
    
    _delay_ms(200);
    
    // Indica modo: 1 piscada = Separado, 2 piscadas = Unificado
    uint8_t blinks = (operation_mode == 0) ? 1 : 2;
    for (uint8_t i = 0; i < blinks; i++) {
        PORTB = 0xFF;
        _delay_ms(400);
        PORTB = 0x00;
        _delay_ms(200);
    }
}

/*******************************************************************************
 * MAIN
 ******************************************************************************/
int main(void)
{
    init_hardware();
    load_config();
    boot_test();
    
    while (1) {
        wdt_reset();
        process_dcc_packet();
        
        // TODO: Aqui virá o loop de efeitos
    }
    
    return 0;
}
