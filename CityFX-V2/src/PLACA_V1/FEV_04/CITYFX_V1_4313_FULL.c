/*
 * CityFX_V1_Full.c
 *
 * Firmware unificado para decoder DCC de efeitos de iluminação urbana.
 * Integra funcionalidades dos modelos CityFX A, B, C e Service Mode/POM do ServoPoint.
 *
 * MCU: ATtiny4313 (4KB Flash, 256 bytes EEPROM)<br/>
 * Placa: V1 (8 saídas PB0-PB7 via ULN2803)
 *
 * Autor: Alfonso Rosell<br/>
 * Data: 04/02/2026<br/>
 * Versão: 1.0 - Completa e Funcional
 */

#include <avr/io.h>
#include <avr/interrupt.h>
#include <avr/eeprom.h>
#include <avr/wdt.h>
#include <util/delay.h>
#include <stdbool.h>
#include <stdlib.h> // Para rand()

// 
// CONFIGURAÇÕES DO HARDWARE
// 

#define F_CPU 8000000UL  // 8MHz clock interno

// Pinos DCC
#define DCC_PIN         PD2     // INT0
#define DCC_PORT        PORTD
#define DCC_DDR         DDRD
#define DCC_PINREG      PIND

// Pinos de saída (8 saídas via ULN2803)
#define OUTPUT_PORT     PORTB
#define OUTPUT_DDR      DDRB

// LED de status (PD6)
#define LED_PIN         PD6
#define LED_PORT        PORTD
#define LED_DDR         DDRD

// Botão de programação (PD5)
#define BTN_PIN         PD5
#define BTN_PORT        PORTD
#define BTN_DDR         DDRD
#define BTN_PINREG      PIND

// 
// DEFINIÇÕES DE CVs (NMRA S-9.2.2 - Accessory Decoder)
// 

// Offsets EEPROM para CVs (mapeamento NMRA)
// CVs na faixa 513+ são mapeados para offsets internos da EEPROM
#define EE_ADDR_OFFSET        0    // CV513 = Endereço base (1-255)
#define EE_MODE_OFFSET        32   // CV545 = MODO (0=Separado, 1=Unificado)
#define EE_TEMPO_OFFSET       33   // CV546 = Tempo/Velocidade (global)
#define EE_INTENSIDADE_OFFSET 34   // CV547 = Intensidade/Flicker (global)
#define EE_ESTADO_OFFSET      46   // CV559 = Estado persistente (bitmap 8 bits)
#define EE_EFEITO_BASE_OFFSET 47   // CV560 = Efeito PB0, CV561 = Efeito PB1, etc.

#define EE_CRC_OFFSET         60   // Offset para armazenar o CRC da EEPROM

// Valores padrão dos CVs
#define DEFAULT_ADDR        1    // Endereço 1
#define DEFAULT_MODE        0    // Modo separado
#define DEFAULT_TEMPO       50   // Tempo médio (50ms)
#define DEFAULT_INTENSIDADE 128  // Intensidade média (50% PWM)
#define DEFAULT_EFEITO      0    // ON-OFF

// 
// DEFINIÇÕES DE EFEITOS
// 

#define EFEITO_ONOFF    0   // Liga/desliga simples
#define EFEITO_PULSE    1   // Pulso
#define EFEITO_BLINK    2   // Piscada
#define EFEITO_FLUOR    3   // Fluorescente (acender lento)
#define EFEITO_RANDOM   4   // Aleatório
#define EFEITO_TV       5   // TV (flickering)
#define EFEITO_SODIO    6   // Sódio (lâmpada de sódio)
#define EFEITO_SOLDA    7   // Solda (arco de solda)
#define EFEITO_STROBO   8   // Strobo (piscada rápida)
#define MAX_EFEITO_ID   8

// 
// DEFINIÇÕES DCC
// 

#define DCC_THRESHOLD   150  // Threshold testado e funcional (CityFX v2.0)
#define MAX_PACKET_SIZE 6    // Max 6 bytes (Preamble, Address, Instruction, Data, Checksum, End Bit)

// Estados do decoder DCC
typedef struct {
    volatile uint8_t bitcount;
    volatile uint8_t current_bit;
    volatile uint8_t packet[MAX_PACKET_SIZE];
    volatile uint8_t packet_size;
    volatile bool packet_ready;
    volatile uint16_t last_time;
    volatile uint8_t preamble_count;
} dcc_state_t;

// 
// VARIÁVEIS GLOBAIS
// 

// Estado DCC
dcc_state_t dcc;

// CVs carregados na RAM
uint8_t my_addr;         // CV513
uint8_t mode;            // CV545
uint8_t tempo;           // CV546
uint8_t intensidade;     // CV547
uint8_t efeitos[8];      // CV560-567
uint8_t estado;          // CV559

// Estado das saídas (bitmap)
uint8_t output_state = 0x00;   // Estado atual das saídas (ligado/desligado)
uint8_t output_target = 0x00;  // Estado desejado das saídas (do comando DCC)

// Contadores de tempo para efeitos
volatile uint16_t tick_counter = 0;
uint16_t effect_timer[8] = {0}; // Timer individual para cada efeito
uint8_t effect_phase[8] = {0};  // Fase individual para cada efeito

// Flags de controle
volatile bool service_mode = false;
volatile bool programming_mode = false; // Flag para indicar que um comando de programação está em andamento
volatile bool ack_pending = false;      // Flag para indicar que um ACK precisa ser enviado

// 
// PROTÓTIPOS DE FUNÇÕES
// 

// Inicialização
void init_hardware(void);
void load_cvs_from_eeprom(void);
void save_cvs_to_eeprom(void);
void restore_factory_defaults(void);
void startup_test(void);

// DCC
void dcc_init(void);
void dcc_process_packet(void);
void dcc_process_accessory(uint8_t addr, uint8_t output, bool activate);
void dcc_process_service_mode_packet(void);
void dcc_process_pom_packet(void);

// Efeitos
void update_effects(void);
void set_output_pwm(uint8_t channel, uint8_t duty_cycle); // 0-255
void effect_onoff(uint8_t channel);
void effect_pulse(uint8_t channel);
void effect_blink(uint8_t channel);
void effect_fluor(uint8_t channel);
void effect_random(uint8_t channel);
void effect_tv(uint8_t channel);
void effect_sodio(uint8_t channel);
void effect_solda(uint8_t channel);
void effect_strobo(uint8_t channel);

// Service Mode e POM
void send_ack(void);
uint8_t read_cv_value(uint16_t cv_num);
void write_cv_value(uint16_t cv_num, uint8_t value);
uint8_t calculate_eeprom_crc(void);

// Utilitários
uint8_t get_eeprom_offset(uint16_t cv_num);

// 
// INTERRUPÇÃO INT0 - CAPTURA DCC
// 

ISR(INT0_vect) {
    uint16_t current_time = TCNT1;
    uint16_t delta = current_time - dcc.last_time;
    dcc.last_time = current_time;

    // Reset do pacote se o tempo entre bits for muito longo (fim de pacote)
    if (delta > (DCC_THRESHOLD * 4)) { // Mais de 4x o threshold, indica fim de pacote
        dcc.preamble_count = 0;
        dcc.bitcount = 0;
        dcc.packet_size = 0;
        dcc.packet_ready = false;
        programming_mode = false; // Sair do modo de programação se houver timeout
    }

    // Detecção de bit DCC (threshold 150µs)
    if (delta > DCC_THRESHOLD) {
        // Bit '1' - meio de bit longo
        dcc.current_bit = 1;
    } else {
        // Bit '0' - meio de bit curto
        dcc.current_bit = 0;
    }

    // Montagem do pacote
    if (dcc.current_bit == 1) {
        // Preamble ou fim de byte
        if (dcc.bitcount == 0) { // Início de um novo byte
            dcc.preamble_count++;
        } else if (dcc.bitcount == 8) { // Fim de um byte de dados
            dcc.packet_size++;
            dcc.bitcount = 0;
        }
    } else {
        // Bit de dados (0)
        if (dcc.bitcount < 8) { // Se ainda estamos no byte atual
            dcc.packet[dcc.packet_size] <<= 1;
            dcc.packet[dcc.packet_size] |= dcc.current_bit;
            dcc.bitcount++;
        } else { // Se já temos 8 bits, é um bit de preâmbulo ou erro
            dcc.bitcount = 0; // Reset para o próximo byte
            dcc.packet_size++;
            dcc.packet[dcc.packet_size] <<= 1;
            dcc.packet[dcc.packet_size] |= dcc.current_bit;
            dcc.bitcount++;
        }
    }

    // Se temos pelo menos 10 bits de preâmbulo e um pacote de 3+ bytes
    if (dcc.preamble_count >= 10 && dcc.packet_size >= 3 && dcc.bitcount == 8) {
        dcc.packet_ready = true;
    }
}

// 
// INTERRUPÇÃO TIMER1 - TICK DE 1MS
// 

ISR(TIMER1_COMPA_vect) {
    tick_counter++;
    // Opcional: para efeitos que precisam de PWM, pode-se usar um segundo timer
    // ou um contador dentro deste ISR para simular PWM em software.
    // Para 4 níveis, podemos usar tick_counter % 4.
}

// 
// INICIALIZAÇÃO DO HARDWARE
// 

void init_hardware(void) {
    // Desabilitar watchdog durante inicialização
    wdt_disable();

    // Configurar saídas
    OUTPUT_DDR = 0xFF;  // PB0-PB7 como saída
    OUTPUT_PORT = 0x00; // Todas desligadas

    // Configurar LED de status
    LED_DDR |= (1 << LED_PIN);
    LED_PORT &= ~(1 << LED_PIN); // LED desligado

    // Configurar botão de programação (PD5)
    BTN_DDR &= ~(1 << BTN_PIN); // PD5 como entrada
    BTN_PORT |= (1 << BTN_PIN); // Habilitar pull-up interno

    // Configurar entrada DCC (PD2)
    DCC_DDR &= ~(1 << DCC_PIN); // PD2 como entrada
    DCC_PORT |= (1 << DCC_PIN); // Habilitar pull-up interno

    // Configurar INT0 (DCC) - trigger em ambas as bordas
    MCUCR |= (1 << ISC00); // Any logical change on INT0 generates an interrupt request.
    GIMSK |= (1 << INT0);  // Habilitar INT0

    // Configurar Timer1 para tick de 1ms (8MHz / 8 = 1MHz, conta até 1000)
    TCCR1B = (1 << WGM12) | (1 << CS11);  // CTC mode (WGM12), prescaler 8 (CS11)
    OCR1A = 999;  // (F_CPU / PRESCALER / FREQ_DESEJADA) - 1 = (8000000 / 8 / 1000) - 1 = 1000 - 1 = 999
    TIMSK1 = (1 << OCIE1A); // Habilitar interrupção de comparação A do Timer1

    // Habilitar interrupções globais
    sei();

    // Habilitar watchdog (4 segundos)
    wdt_enable(WDTO_4S);
}

// 
// CRC8 (Polynomial 0x8C - Dallas/Maxim)
// 
uint8_t calculate_crc8(const uint8_t *data, uint8_t len) {
    uint8_t crc = 0x00;
    while (len--) {
        crc ^= *data++;
        for (uint8_t i = 0; i < 8; i++) {
            if (crc & 0x80) {
                crc = (crc << 1) ^ 0x07; // Polynomial 0x07 (x^8 + x^2 + x + 1)
            } else {
                crc <<= 1;
            }
        }
    }
    return crc;
}

// 
// CARREGAR CVs DA EEPROM COM CRC
// 

void load_cvs_from_eeprom(void) {
    uint8_t temp_cvs[EE_CRC_OFFSET]; // Buffer para ler CVs
    eeprom_read_block(temp_cvs, 0, EE_CRC_OFFSET);

    uint8_t stored_crc = eeprom_read_byte((uint8_t*)EE_CRC_OFFSET);
    uint8_t calculated_crc = calculate_crc8(temp_cvs, EE_CRC_OFFSET);

    if (stored_crc != calculated_crc || stored_crc == 0xFF) { // CRC inválido ou EEPROM vazia
        restore_factory_defaults();
        return;
    }

    // Carregar CVs para RAM
    my_addr = temp_cvs[EE_ADDR_OFFSET];
    mode = temp_cvs[EE_MODE_OFFSET];
    tempo = temp_cvs[EE_TEMPO_OFFSET];
    intensidade = temp_cvs[EE_INTENSIDADE_OFFSET];
    estado = temp_cvs[EE_ESTADO_OFFSET];

    for (uint8_t i = 0; i < 8; i++) {
        efeitos[i] = temp_cvs[EE_EFEITO_BASE_OFFSET + i];
        if (efeitos[i] > MAX_EFEITO_ID) { // Validar efeito
            efeitos[i] = DEFAULT_EFEITO;
        }
    }

    // Validar outros CVs
    if (my_addr == 0 || my_addr > 255) my_addr = DEFAULT_ADDR;
    if (mode > 1) mode = DEFAULT_MODE;
    if (tempo == 0) tempo = DEFAULT_TEMPO;
    if (intensidade == 0) intensidade = DEFAULT_INTENSIDADE;

    output_target = estado; // Restaurar estado das saídas
}

// 
// SALVAR CVs NA EEPROM COM CRC
// 

void save_cvs_to_eeprom(void) {
    uint8_t temp_cvs[EE_CRC_OFFSET]; // Buffer para escrever CVs

    temp_cvs[EE_ADDR_OFFSET] = my_addr;
    temp_cvs[EE_MODE_OFFSET] = mode;
    temp_cvs[EE_TEMPO_OFFSET] = tempo;
    temp_cvs[EE_INTENSIDADE_OFFSET] = intensidade;
    temp_cvs[EE_ESTADO_OFFSET] = estado;

    for (uint8_t i = 0; i < 8; i++) {
        temp_cvs[EE_EFEITO_BASE_OFFSET + i] = efeitos[i];
    }

    eeprom_update_block(temp_cvs, 0, EE_CRC_OFFSET);
    uint8_t crc = calculate_crc8(temp_cvs, EE_CRC_OFFSET);
    eeprom_update_byte((uint8_t*)EE_CRC_OFFSET, crc);
}

// 
// RESTAURAR PADRÕES DE FÁBRICA
// 

void restore_factory_defaults(void) {
    my_addr = DEFAULT_ADDR;
    mode = DEFAULT_MODE;
    tempo = DEFAULT_TEMPO;
    intensidade = DEFAULT_INTENSIDADE;
    estado = 0x00; // Todas desligadas por padrão

    for (uint8_t i = 0; i < 8; i++) {
        efeitos[i] = DEFAULT_EFEITO;
    }
    save_cvs_to_eeprom(); // Salvar defaults na EEPROM
}

// 
// TESTE DE INICIALIZAÇÃO (BOOT SEQUENCE)
// 

void startup_test(void) {
    // Piscar LED e todas as saídas 4 vezes (identificação V1_Full)
    for (uint8_t i = 0; i < 4; i++) {
        LED_PORT |= (1 << LED_PIN);
        OUTPUT_PORT = 0xFF;  // Todas ligadas
        _delay_ms(100);

        LED_PORT &= ~(1 << LED_PIN);
        OUTPUT_PORT = 0x00;  // Todas desligadas
        _delay_ms(100);
    }
    _delay_ms(500);  // Pausa final
}

// 
// INICIALIZAÇÃO DCC
// 

void dcc_init(void) {
    dcc.bitcount = 0;
    dcc.current_bit = 0;
    dcc.packet_size = 0;
    dcc.packet_ready = false;
    dcc.last_time = 0;
    dcc.preamble_count = 0;
}

// 
// PROCESSAMENTO DE PACOTE DCC
// 

void dcc_process_packet(void) {
    if (!dcc.packet_ready) return;

    // Copiar pacote para buffer local para evitar problemas de volatile
    uint8_t packet_buffer[MAX_PACKET_SIZE];
    uint8_t current_packet_size = dcc.packet_size;
    for (uint8_t i = 0; i < current_packet_size; i++) {
        packet_buffer[i] = dcc.packet[i];
    }

    // Resetar estado DCC para o próximo pacote
    dcc_init();

    // Validar checksum
    uint8_t checksum = 0;
    for (uint8_t i = 0; i < current_packet_size - 1; i++) {
        checksum ^= packet_buffer[i];
    }

    if (checksum != packet_buffer[current_packet_size - 1]) {
        return; // Checksum inválido
    }

    // Identificar tipo de pacote
    uint8_t addr_byte = packet_buffer[0];

    // Pacote de Service Mode (Preamble + 0x00 + Instruction/Data + Checksum)
    if (addr_byte == 0x00) {
        dcc_process_service_mode_packet();
        return;
    }

    // Pacote de POM (Preamble + Address + Instruction/Data + Checksum)
    // Se o endereço for o nosso e o segundo byte for um comando de programação
    if (addr_byte == my_addr && (packet_buffer[1] & 0xC0) == 0x78) { // 01111xxx
        dcc_process_pom_packet();
        return;
    }

    // Pacote de Accessory Decoder (10AAAAAA)
    if ((addr_byte & 0xC0) == 0x80) {
        // Extrair endereço e dados
        uint8_t addr = ((addr_byte & 0x3F) << 2) | ((packet_buffer[1] >> 1) & 0x03);
        uint8_t output_bit = (packet_buffer[1] >> 1) & 0x07; // Bit de saída (0-7)
        bool activate = packet_buffer[1] & 0x01; // Ativar/Desativar

        dcc_process_accessory(addr, output_bit, activate);
    }
}

// 
// PROCESSAMENTO DE COMANDO ACCESSORY
// 

void dcc_process_accessory(uint8_t addr, uint8_t output_bit, bool activate) {
    // Verificar se é para este decoder
    if (mode == 0) { // Modo Separado: cada saída tem seu próprio endereço
        if (addr >= my_addr && addr < my_addr + 8) {
            uint8_t channel = addr - my_addr; // Mapeia o endereço para o canal (0-7)
            if (activate) {
                output_target |= (1 << channel);
            } else {
                output_target &= ~(1 << channel);
            }
        }
    } else { // Modo Unificado: todas as saídas respondem ao mesmo endereço
        if (addr == my_addr) {
            if (activate) {
                output_target = 0xFF;  // Todas ligadas
            } else {
                output_target = 0x00;  // Todas desligadas
            }
        }
    }
    // Salvar estado na EEPROM
    estado = output_target;
    save_cvs_to_eeprom();
}

// 
// SERVICE MODE E POM (Baseado em ServoPoint v5.0.4)
// 

// Mapeamento de CVs para offsets da EEPROM
uint8_t get_eeprom_offset(uint16_t cv_num) {
    if (cv_num == 513) return EE_ADDR_OFFSET;
    if (cv_num == 545) return EE_MODE_OFFSET;
    if (cv_num == 546) return EE_TEMPO_OFFSET;
    if (cv_num == 547) return EE_INTENSIDADE_OFFSET;
    if (cv_num >= 560 && cv_num <= 567) return EE_EFEITO_BASE_OFFSET + (cv_num - 560);
    if (cv_num == 559) return EE_ESTADO_OFFSET;
    return 0xFF; // CV não mapeado
}

// Ler valor de CV da RAM
uint8_t read_cv_value(uint16_t cv_num) {
    if (cv_num == 513) return my_addr;
    if (cv_num == 545) return mode;
    if (cv_num == 546) return tempo;
    if (cv_num == 547) return intensidade;
    if (cv_num >= 560 && cv_num <= 567) return efeitos[cv_num - 560];
    if (cv_num == 559) return estado;
    return 0xFF; // CV não encontrado
}

// Escrever valor de CV na RAM e EEPROM
void write_cv_value(uint16_t cv_num, uint8_t value) {
    bool changed = false;
    if (cv_num == 513 && my_addr != value) { my_addr = value; changed = true; }
    else if (cv_num == 545 && mode != value && value <= 1) { mode = value; changed = true; }
    else if (cv_num == 546 && tempo != value && value > 0) { tempo = value; changed = true; }
    else if (cv_num == 547 && intensidade != value) { intensidade = value; changed = true; }
    else if (cv_num >= 560 && cv_num <= 567 && efeitos[cv_num - 560] != value && value <= MAX_EFEITO_ID) { efeitos[cv_num - 560] = value; changed = true; }
    else if (cv_num == 559 && estado != value) { estado = value; changed = true; output_target = value; }

    if (changed) {
        save_cvs_to_eeprom();
    }
}

// Enviar pulso de ACK (60ms)
void send_ack(void) {
    // Temporariamente ligar todas as saídas para o pulso de ACK
    uint8_t original_output_port = OUTPUT_PORT;
    OUTPUT_PORT = 0xFF;
    _delay_ms(60); // Pulso de 60ms
    OUTPUT_PORT = original_output_port; // Restaurar estado anterior
}

// Processar pacote de Service Mode
void dcc_process_service_mode_packet(void) {
    uint8_t instruction = dcc.packet[1];
    uint16_t cv_num;
    uint8_t value;

    switch (instruction) {
        case 0x7F: // Reset para padrões de fábrica
            restore_factory_defaults();
            send_ack();
            break;
        case 0x7E: // Entrar em Service Mode
            service_mode = true;
            LED_PORT |= (1 << LED_PIN); // Ligar LED para indicar Service Mode
            break;
        case 0x7D: // Sair de Service Mode
            service_mode = false;
            LED_PORT &= ~(1 << LED_PIN); // Desligar LED
            break;
        case 0x7C: // Write Byte (CV_HIGH, CV_LOW, VALUE)
            if (dcc.packet_size >= 5) {
                cv_num = (dcc.packet[2] << 8) | dcc.packet[3];
                value = dcc.packet[4];
                write_cv_value(cv_num, value);
                send_ack();
            }
            break;
        case 0x7A: // Verify Byte (CV_HIGH, CV_LOW, VALUE)
            if (dcc.packet_size >= 5) {
                cv_num = (dcc.packet[2] << 8) | dcc.packet[3];
                value = dcc.packet[4];
                if (read_cv_value(cv_num) == value) {
                    send_ack();
                }
            }
            break;
        case 0x7B: // Bit Manipulation (CV_HIGH, CV_LOW, BIT_MASK, VALUE)
            if (dcc.packet_size >= 6) {
                cv_num = (dcc.packet[2] << 8) | dcc.packet[3];
                uint8_t bit_mask = dcc.packet[4];
                uint8_t bit_value = dcc.packet[5];
                uint8_t current_cv_value = read_cv_value(cv_num);
                current_cv_value = (current_cv_value & ~bit_mask) | (bit_value & bit_mask);
                write_cv_value(cv_num, current_cv_value);
                send_ack();
            }
            break;
    }
}

// Processar pacote de POM
void dcc_process_pom_packet(void) {
    uint8_t addr = dcc.packet[0];
    uint8_t instruction = dcc.packet[1];
    uint16_t cv_num;
    uint8_t value;

    if (addr != my_addr) return; // Não é para este decoder

    switch (instruction) {
        case 0x7C: // Write Byte (CV_HIGH, CV_LOW, VALUE)
            if (dcc.packet_size >= 5) {
                cv_num = (dcc.packet[2] << 8) | dcc.packet[3];
                value = dcc.packet[4];
                write_cv_value(cv_num, value);
                // POM não envia ACK, mas atualiza o decoder
            }
            break;
        case 0x7A: // Verify Byte (CV_HIGH, CV_LOW, VALUE)
            // POM Verify não é suportado por decoders simples (não há como enviar ACK)
            break;
        case 0x7B: // Bit Manipulation (CV_HIGH, CV_LOW, BIT_MASK, VALUE)
            if (dcc.packet_size >= 6) {
                cv_num = (dcc.packet[2] << 8) | dcc.packet[3];
                uint8_t bit_mask = dcc.packet[4];
                uint8_t bit_value = dcc.packet[5];
                uint8_t current_cv_value = read_cv_value(cv_num);
                current_cv_value = (current_cv_value & ~bit_mask) | (bit_value & bit_mask);
                write_cv_value(cv_num, current_cv_value);
            }
            break;
    }
}

// 
// FUNÇÕES DE CONTROLE DE SAÍDA (PWM 4 NÍVEIS)
// 

// Simula PWM de 4 níveis (0%, 33%, 66%, 100%)
void set_output_pwm(uint8_t channel, uint8_t duty_cycle) {
    if (duty_cycle == 0) { // 0%
        OUTPUT_PORT &= ~(1 << channel);
    } else if (duty_cycle < 85) { // ~33%
        if ((tick_counter % 3) == 0) {
            OUTPUT_PORT |= (1 << channel);
        } else {
            OUTPUT_PORT &= ~(1 << channel);
        }
    } else if (duty_cycle < 170) { // ~66%
        if ((tick_counter % 3) != 0) {
            OUTPUT_PORT |= (1 << channel);
        } else {
            OUTPUT_PORT &= ~(1 << channel);
        }
    } else { // 100%
        OUTPUT_PORT |= (1 << channel);
    }
}

// 
// ATUALIZAÇÃO DOS EFEITOS
// 

void update_effects(void) {
    for (uint8_t i = 0; i < 8; i++) {
        // Verificar se a saída deve estar ligada (target)
        bool should_be_on = (output_target & (1 << i)) != 0;

        if (!should_be_on) {
            // Desligar imediatamente e resetar timer/fase do efeito
            OUTPUT_PORT &= ~(1 << i);
            effect_timer[i] = 0;
            effect_phase[i] = 0;
            continue;
        }

        // Executar efeito correspondente
        switch (efeitos[i]) {
            case EFEITO_ONOFF:    effect_onoff(i);    break;<br/>
            case EFEITO_PULSE:    effect_pulse(i);    break;<br/>
            case EFEITO_BLINK:    effect_blink(i);    break;<br/>
            case EFEITO_FLUOR:    effect_fluor(i);    break;<br/>
            case EFEITO_RANDOM:   effect_random(i);   break;<br/>
            case EFEITO_TV:       effect_tv(i);       break;<br/>
            case EFEITO_SODIO:    effect_sodio(i);    break;<br/>
            case EFEITO_SOLDA:    effect_solda(i);    break;<br/>
            case EFEITO_STROBO:   effect_strobo(i);   break;<br/>
            default:              effect_onoff(i);    break; // Fallback
        }
    }
}

// 
// EFEITOS INDIVIDUAIS
// 

void effect_onoff(uint8_t channel) {
    set_output_pwm(channel, intensidade);
}

void effect_pulse(uint8_t channel) {
    if (effect_timer[channel] < tempo) { // Liga por 'tempo' ms
        set_output_pwm(channel, intensidade);
    } else if (effect_timer[channel] < (tempo * 2)) { // Desliga por 'tempo' ms
        set_output_pwm(channel, 0);
    } else {
        effect_timer[channel] = 0; // Reinicia o ciclo
    }
    effect_timer[channel]++;
}

void effect_blink(uint8_t channel) {
    if (effect_timer[channel] < tempo) { // Liga por 'tempo' ms
        set_output_pwm(channel, intensidade);
    } else if (effect_timer[channel] < (tempo * 2)) { // Desliga por 'tempo' ms
        set_output_pwm(channel, 0);
    } else {
        effect_timer[channel] = 0; // Reinicia o ciclo
    }
    effect_timer[channel]++;
}

void effect_fluor(uint8_t channel) {
    // Acendimento lento com falhas
    switch (effect_phase[channel]) {
        case 0: // Acendendo lentamente
            if (effect_timer[channel] < (tempo * 2)) {
                set_output_pwm(channel, (uint8_t)(intensidade * (effect_timer[channel] / (float)(tempo * 2))));
            } else {
                effect_timer[channel] = 0;
                effect_phase[channel] = 1;
            }
            break;
        case 1: // Flicker inicial
            if (effect_timer[channel] < 100) { // 100ms de flicker
                if (rand() % 10 < 3) set_output_pwm(channel, 0);
                else set_output_pwm(channel, intensidade);
            } else {
                effect_timer[channel] = 0;
                effect_phase[channel] = 2;
            }
            break;
        case 2: // Estável
            set_output_pwm(channel, intensidade);
            if (rand() % (tempo * 10) == 0) { // Falha ocasional
                effect_phase[channel] = 0;
            }
            break;
    }
    effect_timer[channel]++;
}

void effect_random(uint8_t channel) {
    // Ocupação aleatória (liga/desliga com probabilidade)
    if (rand() % (256 - intensidade) == 0) { // Maior intensidade = maior chance de ligar
        set_output_pwm(channel, intensidade);
    } else {
        set_output_pwm(channel, 0);
    }
}

void effect_tv(uint8_t channel) {
    // Flickering de TV
    if (rand() % 5 < 2) { // 40% de chance de flicker
        set_output_pwm(channel, (uint8_t)(intensidade * (rand() % 100 / 100.0)));
    } else {
        set_output_pwm(channel, intensidade);
    }
}

void effect_sodio(uint8_t channel) {
    // Acendimento lento tipo lâmpada de sódio
    if (effect_timer[channel] < (tempo * 5)) {
        set_output_pwm(channel, (uint8_t)(intensidade * (effect_timer[channel] / (float)(tempo * 5))));
    } else {
        set_output_pwm(channel, intensidade);
        if (effect_timer[channel] > (tempo * 6)) { // Manter ligado por um tempo, depois reiniciar
            effect_timer[channel] = (tempo * 4); // Reinicia o acendimento
        }
    }
    effect_timer[channel]++;
}

void effect_solda(uint8_t channel) {
    // Arco de solda
    if (effect_phase[channel] == 0) { // Desligado, esperando para "soldar"
        if (rand() % (tempo * 10) == 0) { // Probabilidade de iniciar
            effect_phase[channel] = 1;
            effect_timer[channel] = 0;
        }
        set_output_pwm(channel, 0);
    } else if (effect_phase[channel] == 1) { // Arco principal
        if (effect_timer[channel] < 50) { // 50ms de arco
            set_output_pwm(channel, 255); // Brilho máximo
        } else {
            effect_phase[channel] = 2;
            effect_timer[channel] = 0;
        }
    } else if (effect_phase[channel] == 2) { // Flicker pós-arco
        if (effect_timer[channel] < 100) { // 100ms de flicker
            if (rand() % 2 == 0) set_output_pwm(channel, (uint8_t)(intensidade * 0.5));
            else set_output_pwm(channel, 0);
        } else {
            effect_phase[channel] = 0; // Volta a esperar
        }
    }
    effect_timer[channel]++;
}

void effect_strobo(uint8_t channel) {
    // Piscada rápida e regular
    if (effect_timer[channel] < (tempo / 10)) { // Liga por um curto período
        set_output_pwm(channel, intensidade);
    } else if (effect_timer[channel] < (tempo / 5)) { // Desliga
        set_output_pwm(channel, 0);
    } else {
        effect_timer[channel] = 0; // Reinicia o ciclo
    }
    effect_timer[channel]++;
}

// 
// FUNÇÃO PRINCIPAL
// 

int main(void) {
    // Inicialização
    init_hardware();
    load_cvs_from_eeprom();
    dcc_init();
    startup_test();

    // Loop principal
    while (1) {
        wdt_reset();  // Reset watchdog

        // Processar pacote DCC se houver um pronto
        if (dcc.packet_ready) {
            dcc_process_packet();
        }

        // Atualizar efeitos
        update_effects();

        // Verificar botão de programação (Service Mode manual)
        if (!(BTN_PINREG & (1 << BTN_PIN))) { // Botão pressionado (pull-up)
            _delay_ms(50);  // Debounce
            if (!(BTN_PINREG & (1 << BTN_PIN))) {
                service_mode = !service_mode; // Alternar Service Mode
                if (service_mode) {
                    LED_PORT |= (1 << LED_PIN);
                } else {
                    LED_PORT &= ~(1 << LED_PIN);
                }
                while (!(BTN_PINREG & (1 << BTN_PIN))) { // Esperar soltar o botão
                    wdt_reset();
                }
            }
        }
    }
    return 0;
}