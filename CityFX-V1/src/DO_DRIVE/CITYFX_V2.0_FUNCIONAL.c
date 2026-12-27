/*******************************************************************************
 * CityFX Universal Light Decoder v2.0
 * ATtiny2313A @ 8MHz Internal RC
 * 
 * FUNCIONAL - Baseado nos testes bem sucedidos
 * 
 * DESCOBERTAS DOS TESTES:
 * - Hardware entrega FULL BITS (não half-bits)
 * - Threshold correto: 150µs (< 150 = bit 1, >= 150 = bit 0)
 * - Pacotes Accessory detectados com sucesso
 * 
 * FUNCIONAMENTO:
 * - Endereço base configurado em CV513 (default = 1)
 * - 8 saídas: PB0-PB7
 * - LED de status: PD1
 * 
 * MODO GRUPO (este firmware):
 * - Um endereço controla 8 saídas
 * - Accessory Address = CV513
 * - Bits de dados controlam saídas diretamente
 * 
 * Boot: LED pisca 2x lento
 * 
 ******************************************************************************/

#define F_CPU 8000000UL

#include <avr/io.h>
#include <avr/interrupt.h>
#include <avr/eeprom.h>
#include <util/delay.h>

/*******************************************************************************
 * CONFIGURAÇÃO DE HARDWARE
 ******************************************************************************/
#define LED_STATUS      PD1
#define DCC_PIN         PD2

/* Saídas PB0-PB7 */
#define OUTPUT_PORT     PORTB
#define OUTPUT_DDR      DDRB

/*******************************************************************************
 * CONFIGURAÇÃO DCC
 ******************************************************************************/
#define BIT_THRESHOLD   150     /* µs - CRÍTICO! Descoberto nos testes */

/* Estados da máquina DCC */
#define ST_PREAMBLE     0
#define ST_GETDATA      1
#define ST_ENDBIT       2

/*******************************************************************************
 * CVs - Configuration Variables
 * NOTA: EEPROM bytes 0 e 1 são problemáticos no ATtiny2313A
 ******************************************************************************/
#define CV_ADDR_LOW     2       /* CV513 - Endereço baixo (EEPROM pos 2) */
#define CV_ADDR_HIGH    3       /* CV521 - Endereço alto (EEPROM pos 3) */
#define CV_OUTPUTS      4       /* Estado das saídas (EEPROM pos 4) */

/* Valores default */
#define DEFAULT_ADDR    1

/*******************************************************************************
 * VARIÁVEIS GLOBAIS
 ******************************************************************************/
volatile uint16_t last_time = 0;
volatile uint8_t state = ST_PREAMBLE;
volatile uint8_t preamble_ones = 0;
volatile uint8_t bit_count = 0;
volatile uint8_t current_byte = 0;
volatile uint8_t pkt_len = 0;
volatile uint8_t pkt[6];
volatile uint8_t pkt_ready = 0;

/* Configuração do decoder */
uint16_t my_address = DEFAULT_ADDR;
uint8_t output_state = 0;

/*******************************************************************************
 * ISR INT0 - Recepção DCC
 ******************************************************************************/
ISR(INT0_vect)
{
    uint16_t now = TCNT1;
    uint16_t delta;
    uint8_t bit_val;
    
    /* Calcula tempo desde última interrupção */
    if(now >= last_time) {
        delta = now - last_time;
    } else {
        delta = (0xFFFF - last_time) + now + 1;
    }
    last_time = now;
    
    /* Filtra ruído (< 50µs) e gaps (> 500µs) */
    if(delta < 50) return;
    if(delta > 500) {
        state = ST_PREAMBLE;
        preamble_ones = 0;
        return;
    }
    
    /* Determina valor do bit - THRESHOLD DESCOBERTO NOS TESTES */
    bit_val = (delta < BIT_THRESHOLD) ? 1 : 0;
    
    /* Máquina de estados DCC */
    switch(state) {
        
    case ST_PREAMBLE:
        if(bit_val == 1) {
            preamble_ones++;
        } else {
            /* Start bit recebido */
            if(preamble_ones >= 10) {
                state = ST_GETDATA;
                bit_count = 0;
                current_byte = 0;
                pkt_len = 0;
            }
            preamble_ones = 0;
        }
        break;
        
    case ST_GETDATA:
        current_byte = (current_byte << 1) | bit_val;
        bit_count++;
        
        if(bit_count >= 8) {
            if(pkt_len < 6) {
                pkt[pkt_len++] = current_byte;
            }
            state = ST_ENDBIT;
        }
        break;
        
    case ST_ENDBIT:
        bit_count = 0;
        current_byte = 0;
        
        if(bit_val == 0) {
            /* Separator - mais dados */
            state = ST_GETDATA;
        } else {
            /* End bit - pacote completo */
            if(pkt_len >= 3) {
                pkt_ready = 1;
            }
            state = ST_PREAMBLE;
            preamble_ones = 1;
        }
        break;
    }
}

/*******************************************************************************
 * FUNÇÕES AUXILIARES
 ******************************************************************************/

/* Lê CV da EEPROM */
uint8_t read_cv(uint8_t cv_num)
{
    return eeprom_read_byte((uint8_t*)(uintptr_t)cv_num);
}

/* Escreve CV na EEPROM */
void write_cv(uint8_t cv_num, uint8_t value)
{
    eeprom_write_byte((uint8_t*)(uintptr_t)cv_num, value);
}

/* Carrega configuração da EEPROM */
void load_config(void)
{
    uint8_t addr_low = read_cv(CV_ADDR_LOW);
    uint8_t addr_high = read_cv(CV_ADDR_HIGH);
    
    /* Verifica se EEPROM está virgem (0xFF) */
    if(addr_low == 0xFF) {
        addr_low = DEFAULT_ADDR;
        write_cv(CV_ADDR_LOW, addr_low);
    }
    if(addr_high == 0xFF) {
        addr_high = 0;
        write_cv(CV_ADDR_HIGH, addr_high);
    }
    
    my_address = ((uint16_t)addr_high << 8) | addr_low;
    if(my_address == 0 || my_address > 511) {
        my_address = DEFAULT_ADDR;
    }
    
    /* Carrega último estado das saídas */
    output_state = read_cv(CV_OUTPUTS);
    if(output_state == 0xFF) {
        output_state = 0;
    }
}

/* Atualiza saídas físicas */
void update_outputs(void)
{
    OUTPUT_PORT = output_state;
}

/* Pisca LED de status */
void blink_status(uint8_t times, uint16_t on_ms, uint16_t off_ms)
{
    for(uint8_t i = 0; i < times; i++) {
        PORTD |= (1 << LED_STATUS);
        for(uint16_t j = 0; j < on_ms; j++) _delay_ms(1);
        PORTD &= ~(1 << LED_STATUS);
        for(uint16_t j = 0; j < off_ms; j++) _delay_ms(1);
    }
}

/*******************************************************************************
 * PROCESSAMENTO DE PACOTES DCC
 ******************************************************************************/
void process_accessory_packet(void)
{
    /*
     * Formato Basic Accessory Packet:
     * Byte 0: 10AAAAAA  (A = endereço bits 0-5)
     * Byte 1: 1AAACDDD  (A = endereço bits 6-8 INVERTIDOS, C = activate, D = output)
     * Byte 2: checksum
     * 
     * Endereço do decoder = ((~(byte1 >> 4) & 0x07) << 6) | (byte0 & 0x3F)
     * Output pair = (byte1 >> 1) & 0x03
     * Output select = byte1 & 0x01
     * Activate = (byte1 >> 3) & 0x01
     */
    
    uint8_t byte0 = pkt[0];
    uint8_t byte1 = pkt[1];
    
    /* Extrai endereço do decoder */
    uint16_t addr_low = byte0 & 0x3F;
    uint16_t addr_high = (~byte1 >> 4) & 0x07;
    uint16_t decoder_addr = (addr_high << 6) | addr_low;
    
    /* Verifica se é para nós */
    /* Nota: alguns sistemas usam endereço base diferente */
    /* Vamos aceitar tanto decoder_addr quanto decoder_addr+1 */
    if(decoder_addr != my_address && decoder_addr != (my_address - 1)) {
        return;
    }
    
    /* Extrai comando */
    uint8_t output_pair = (byte1 >> 1) & 0x03;  /* 0-3 = qual par de saídas */
    uint8_t output_sel = byte1 & 0x01;           /* 0 ou 1 dentro do par */
    uint8_t activate = (byte1 >> 3) & 0x01;      /* 1 = ON, 0 = OFF */
    
    /* Calcula número da saída (0-7) */
    uint8_t output_num = (output_pair << 1) | output_sel;
    
    /* Atualiza estado da saída */
    if(activate) {
        output_state |= (1 << output_num);
    } else {
        output_state &= ~(1 << output_num);
    }
    
    /* Atualiza hardware */
    update_outputs();
    
    /* Salva estado na EEPROM (com proteção contra escrita excessiva) */
    static uint8_t last_saved = 0xFF;
    if(output_state != last_saved) {
        write_cv(CV_OUTPUTS, output_state);
        last_saved = output_state;
    }
    
    /* Feedback visual */
    PORTD |= (1 << LED_STATUS);
    _delay_ms(50);
    PORTD &= ~(1 << LED_STATUS);
}

void process_packet(void)
{
    /* Verifica checksum */
    uint8_t xor_val = 0;
    for(uint8_t i = 0; i < pkt_len; i++) {
        xor_val ^= pkt[i];
    }
    
    if(xor_val != 0) {
        return;  /* Checksum falhou */
    }
    
    /* Identifica tipo de pacote */
    uint8_t byte0 = pkt[0];
    
    /* Pacote Accessory: 10xxxxxx */
    if((byte0 & 0xC0) == 0x80) {
        process_accessory_packet();
    }
    
    /* Ignora outros tipos de pacote */
}

/*******************************************************************************
 * MAIN
 ******************************************************************************/
int main(void)
{
    /* Configura I/O */
    OUTPUT_DDR = 0xFF;          /* PB0-PB7 como saída */
    OUTPUT_PORT = 0x00;         /* Todas apagadas inicialmente */
    
    DDRD |= (1 << LED_STATUS);  /* LED status como saída */
    DDRD &= ~(1 << DCC_PIN);    /* DCC como entrada */
    
    /* Boot: 2 piscadas lentas */
    blink_status(2, 300, 300);
    
    /* Carrega configuração */
    load_config();
    
    /* Restaura último estado das saídas */
    update_outputs();
    
    /* Timer1: free running, prescaler 8 (1µs/tick @ 8MHz) */
    TCCR1A = 0;
    TCCR1B = (1 << CS11);
    TCNT1 = 0;
    
    /* INT0: Falling edge */
    MCUCR |= (1 << ISC01);
    MCUCR &= ~(1 << ISC00);
    GIMSK |= (1 << INT0);
    
    last_time = TCNT1;
    
    sei();
    
    /* Loop principal */
    while(1) {
        if(pkt_ready) {
            pkt_ready = 0;
            process_packet();
        }
    }
    
    return 0;
}
