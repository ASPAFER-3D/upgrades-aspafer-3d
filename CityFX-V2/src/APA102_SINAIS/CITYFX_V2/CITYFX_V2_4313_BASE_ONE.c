// File name: CityFX_V2_BASE_FIXED.c<br/>
// Description: DCC Decoder V2 with ULN2803 driver, 8 high-power outputs, Service Mode, and POM<br/>
// MCU: ATtiny4313<br/>
// Clock: 8 MHz internal<br/>
// Fuses: Low 0xE4, High 0xDF, Ext 0xFF<br/>
// Author: Alfonso Rosell<br/>
// Date: 2026<br/>
// Version: 2.0 FIXED

#include <avr/io.h>
#include <avr/interrupt.h>
#include <avr/eeprom.h>
#include <avr/wdt.h>
#include <util/delay.h>
#include <stdint.h>
#include <stdbool.h>

// Hardware Configuration
// DCC Input
#define DCC_PIN     PD2
#define DCC_PORT    PORTD
#define DCC_DDR     DDRD

// Service Mode Button
#define BTN_PIN     PD5
#define BTN_PORT    PIND
#define BTN_DDR     DDRD

// Status LED
#define LED_PIN     PD1
#define LED_PORT    PORTD
#define LED_DDR     DDRD

// ULN2803 Outputs (PB0-PB7)
// All PORTB pins are outputs

// DCC Configuration
#define THRESHOLD_US        150
#define MIN_HALF_BIT_US     30
#define MAX_HALF_BIT_US     500
#define ACK_DURATION_MS     60

// DCC States
#define DCC_PREAMBLE        0
#define DCC_GETDATA         1
#define DCC_ENDBIT          2

// EEPROM Map (CVs)
#define EE_MAGIC_C          0
#define EE_MAGIC_V          1
#define EE_ADDR             2     // CV513: Address (1-127)<br/>
#define EE_MODE             3     // CV545: 0=Separate, 1=Unificado<br/>
#define EE_SPEED            4     // CV546: Servo speed<br/>
#define EE_RANGE            5     // CV547: Servo range<br/>
#define EE_INTENSITY        6     // CV559: Global intensity<br/>
#define EE_EFFECTS          7     // CV560-567: Effect type per channel (8 bytes)

// Global Variables
// DCC packet buffer
volatile uint8_t dcc_buffer[6];
volatile uint8_t dcc_bit_count = 0;
volatile uint8_t dcc_byte_count = 0;
volatile uint8_t dcc_state = DCC_PREAMBLE;
volatile uint16_t last_time = 0;
volatile bool packet_ready = false;

// Configuration
uint8_t my_addr = 1;
uint8_t operation_mode = 0;  // 0=Separate, 1=Unified
uint8_t servo_speed = 50;
uint8_t servo_range = 50;
uint8_t global_intensity = 255;
uint8_t effect_type[8] = {0};

// Output state
uint8_t output_state = 0x00;

// Service Mode
volatile bool service_mode = false;
volatile uint16_t service_timeout = 0; // Not used in this version, but kept for future expansion

// Function Prototypes
void init_hardware(void);
void load_config(void);
void save_config(void);
void boot_test(void);
void process_dcc_packet(void);
void handle_accessory_command(uint8_t addr, uint8_t output, uint8_t activate);
void service_mode_verify_byte(uint16_t cv_addr, uint8_t value);
void service_mode_verify_bit(uint16_t cv_addr, uint8_t bit_pos, uint8_t bit_val);
void service_mode_write_byte(uint16_t cv_addr, uint8_t value);
void service_mode_write_bit(uint16_t cv_addr, uint8_t bit_pos, uint8_t bit_val);
void send_ack_pulse(void);
void pom_write_cv(uint16_t cv_addr, uint8_t value);
void update_outputs(void);
uint8_t read_cv(uint16_t cv_addr);
void write_cv(uint16_t cv_addr, uint8_t value);

// Function Implementations

void init_hardware(void)
{
    // Disable interrupts during setup
    cli();
    
    // Configure outputs
    DDRB = 0xFF;    // All PORTB as outputs (ULN2803)
    PORTB = 0x00;   // All outputs OFF
    
    DDRD |= (1 << LED_PIN);    // LED as output
    PORTD &= ~(1 << LED_PIN);  // LED OFF
    
    // Configure button with pull-up
    DDRD &= ~(1 << BTN_PIN);    // Button as input
    PORTD |= (1 << BTN_PIN);    // Enable pull-up
    
    // Configure DCC input
    DDRD &= ~(1 << DCC_PIN);    // DCC as input
    PORTD &= ~(1 << DCC_PIN);   // No pull-up
    
    // Configure Timer1 for microsecond counting
    TCCR1A = 0;
    TCCR1B = (1 << CS11);  // Prescaler 8: 1 tick = 1µs @ 8MHz
    TCNT1 = 0;
    
    // Configure INT0 (DCC input) - any logical change
    MCUCR = (1 << ISC00);
    GIMSK = (1 << INT0);
    
    // Enable watchdog timer (2s timeout)
    wdt_enable(WDTO_2S);
    
    // Enable interrupts
    sei();
}

void load_config(void)
{
    // Check magic number
    if (eeprom_read_byte((uint8_t*)EE_MAGIC_C) != 'C' ||
        eeprom_read_byte((uint8_t*)EE_MAGIC_V) != 'V') {
        // First boot: initialize with defaults
        my_addr = 1;
        operation_mode = 0;
        servo_speed = 50;
        servo_range = 50;
        global_intensity = 255;
        for (uint8_t i = 0; i < 8; i++) {
            effect_type[i] = 0;
        }
        save_config();
        return;
    }
    
    // Load from EEPROM
    my_addr = eeprom_read_byte((uint8_t*)EE_ADDR);
    operation_mode = eeprom_read_byte((uint8_t*)EE_MODE);
    servo_speed = eeprom_read_byte((uint8_t*)EE_SPEED);
    servo_range = eeprom_read_byte((uint8_t*)EE_RANGE);
    global_intensity = eeprom_read_byte((uint8_t*)EE_INTENSITY);
    for (uint8_t i = 0; i < 8; i++) {
        effect_type[i] = eeprom_read_byte((uint8_t*)(EE_EFFECTS + i));
    }
}

void save_config(void)
{
    // Write magic number
    eeprom_update_byte((uint8_t*)EE_MAGIC_C, 'C');
    eeprom_update_byte((uint8_t*)EE_MAGIC_V, 'V');
    
    // Write configuration
    eeprom_update_byte((uint8_t*)EE_ADDR, my_addr);
    eeprom_update_byte((uint8_t*)EE_MODE, operation_mode);
    eeprom_update_byte((uint8_t*)EE_SPEED, servo_speed);
    eeprom_update_byte((uint8_t*)EE_RANGE, servo_range);
    eeprom_update_byte((uint8_t*)EE_INTENSITY, global_intensity);
    for (uint8_t i = 0; i < 8; i++) {
        eeprom_update_byte((uint8_t*)(EE_EFFECTS + i), effect_type[i]);
    }
}

uint8_t read_cv(uint16_t cv_addr)
{
    switch(cv_addr) {
        case 513: return my_addr;<br/>
        case 545: return operation_mode;<br/>
        case 546: return servo_speed;<br/>
        case 547: return servo_range;<br/>
        case 559: return global_intensity;<br/>
        case 560: case 561: case 562: case 563:<br/>
        case 564: case 565: case 566: case 567:
            return effect_type[cv_addr - 560];
        default: return 0; // Should not happen with valid CVs
    }
}

void write_cv(uint16_t cv_addr, uint8_t value)
{
    switch(cv_addr) {
        case 513:
            if (value >= 1 && value <= 127) { // Valid DCC accessory address range
                my_addr = value;
                save_config();
            }
            break;
        case 545:
            if (value <= 1) { // 0 or 1
                operation_mode = value;
                save_config();
            }
            break;
        case 546:
            servo_speed = value; // No range check, any value is valid
            save_config();
            break;
        case 547:
            if (value >= 1 && value <= 100) { // Percentage
                servo_range = value;
                save_config();
            }
            break;
        case 559:
            global_intensity = value; // 0-255
            save_config();
            break;
        case 560: case 561: case 562: case 563:<br/>
        case 564: case 565: case 566: case 567:
            effect_type[cv_addr - 560] = value; // Effect type, range depends on implemented effects
            save_config();
            break;
    }
}

void boot_test(void)
{
    // 4 quick blinks on all outputs (ULN2803)
    for (uint8_t i = 0; i < 4; i++) {
        PORTB = 0xFF;
        _delay_ms(100);
        PORTB = 0x00;
        _delay_ms(100);
    }
    _delay_ms(200);
    
    // Indicate mode: 1 blink = Separate, 2 blinks = Unified<br/>
    uint8_t blinks = (operation_mode == 0) ? 1 : 2;
    for (uint8_t i = 0; i < blinks; i++) {
        PORTB = 0xFF; // All outputs ON
        _delay_ms(300);
        PORTB = 0x00; // All outputs OFF
        _delay_ms(300);
    }
}

ISR(INT0_vect)
{
    uint16_t current_time = TCNT1;
    uint16_t delta = current_time - last_time;
    last_time = current_time;
    
    // Filter glitches (very short pulses)
    if (delta < MIN_HALF_BIT_US) return;
    
    // Timeout: restart state machine if pulse is too long (no DCC signal)
    if (delta > MAX_HALF_BIT_US) {
        dcc_state = DCC_PREAMBLE;
        dcc_bit_count = 0;
        return;
    }
    
    // Determine bit value (1 or 0) based on pulse width
    // Short pulse (delta < THRESHOLD_US) is a '1' bit
    // Long pulse (delta >= THRESHOLD_US) is a '0' bit
    uint8_t bit = (delta < THRESHOLD_US) ? 1 : 0;
    
    switch(dcc_state) {
        case DCC_PREAMBLE:
            if (bit == 1) { // Preamble consists of '1' bits
                dcc_bit_count++;
                if (dcc_bit_count >= 10) { // At least 10 '1' bits for preamble
                    dcc_state = DCC_GETDATA;
                    dcc_bit_count = 0;
                    dcc_byte_count = 0;
                    // Initialize first byte with 0 for shifting
                    dcc_buffer[0] = 0;
                }
            } else { // If a '0' bit is received, reset preamble count
                dcc_bit_count = 0;
            }
            break;
            
        case DCC_GETDATA:
            dcc_buffer[dcc_byte_count] = (dcc_buffer[dcc_byte_count] << 1) | bit;
            dcc_bit_count++;
            if (dcc_bit_count == 8) { // Byte complete
                dcc_state = DCC_ENDBIT;
                dcc_bit_count = 0;
            }
            break;
            
        case DCC_ENDBIT:
            if (bit == 0) {  // End bit '0' indicates more data bytes to follow
                dcc_byte_count++;
                if (dcc_byte_count >= 6) { // Max 6 bytes in buffer, reset if overflow
                    dcc_state = DCC_PREAMBLE;
                } else {
                    dcc_state = DCC_GETDATA;
                    // Initialize next byte with 0 for shifting
                    dcc_buffer[dcc_byte_count] = 0;
                }
            } else {  // End bit '1' indicates end of packet
                packet_ready = true;
                dcc_state = DCC_PREAMBLE; // Reset for next packet
            }
            break;
    }
}

void process_dcc_packet(void)
{
    if (!packet_ready) return;
    
    // Atomically copy packet data
    cli();
    uint8_t packet[6];
    uint8_t len = dcc_byte_count + 1; // Number of bytes received
    for (uint8_t i = 0; i < len; i++) {
        packet[i] = dcc_buffer[i];
    }
    packet_ready = false;
    sei();
    
    // Verify XOR checksum (last byte is XOR sum)
    uint8_t xor_check = 0;
    for (uint8_t i = 0; i < len; i++) {
        xor_check ^= packet[i];
    }
    if (xor_check != 0) return; // Checksum failed
    
    // Check for Service Mode (address 0)
    if (service_mode && packet[0] == 0) {
        uint8_t cmd = (packet[1] >> 2) & 0x03; // Command bits (00, 01, 10, 11)
        uint16_t cv_addr = ((packet[1] & 0x03) << 8) | packet[2]; // CV address (10 bits)
        cv_addr++;  // CVs are 1-indexed in DCC, our internal map is 0-indexed for convenience
        
        if (cmd == 0x01) {  // Verify Byte (01)
            service_mode_verify_byte(cv_addr, packet[3]);
        } else if (cmd == 0x00) {  // Write Byte (00)
            service_mode_write_byte(cv_addr, packet[3]);
        } else if (cmd == 0x03) {  // Verify Bit (11)
            uint8_t bit_pos = packet[3] & 0x07; // Bit position 0-7
            uint8_t bit_val = (packet[3] >> 3) & 0x01; // Expected bit value
            service_mode_verify_bit(cv_addr, bit_pos, bit_val);
        } else if (cmd == 0x02) {  // Write Bit (10)
            uint8_t bit_pos = packet[3] & 0x07; // Bit position 0-7
            uint8_t bit_val = (packet[3] >> 3) & 0x01; // Bit value to write
            service_mode_write_bit(cv_addr, bit_pos, bit_val);
        }
        return;
    }
    
    // Check for POM (Programming On Main)
    // Packet format: 1110CCVV VVVVVVVV DDDDDDDD
    // First byte (packet[0]) is address, second byte (packet[1]) is instruction
    // Instruction byte for POM write starts with 1110 (0xE0)
    if ((packet[0] & 0xC0) == 0x80 && len >= 5) { // Check if it's an accessory packet (first bit 1) and enough bytes
        if ((packet[1] & 0xFC) == 0xE0) {  // Check for POM write instruction (1110xxxx)
            uint16_t cv_addr = ((packet[1] & 0x03) << 8) | packet[2]; // CV address (10 bits)
            cv_addr++; // CVs are 1-indexed
            pom_write_cv(cv_addr, packet[3]); // Data byte is packet[3]
            return;
        }
    }
    
    // Accessory decoder command (standard DCC accessory packet)
    // Packet format: 01AAAAAA 1AAACDDD
    // A = address, C = activate/deactivate, D = output pair
    if ((packet[0] & 0xC0) == 0x80) { // First byte starts with 01 (accessory address)
        uint8_t addr = ((packet[0] & 0x3F) << 2) | ((packet[1] >> 1) & 0x03); // 9-bit address
        // DCC accessory addresses are 1-indexed, but the calculation above results in 0-indexed.
        // For simplicity, we'll use this 0-indexed address and compare with my_addr.
        
        uint8_t output_pair = (packet[1] >> 1) & 0x07; // Output pair (0-7)
        uint8_t activate = packet[1] & 0x01; // Activate (1) or Deactivate (0)
        
        // The DCC standard defines 4 outputs per accessory address.
        // Here we map to 8 individual channels.
        // output_pair 0-3 maps to channels 0-3, output_pair 4-7 maps to channels 4-7
        // The 'output' parameter in handle_accessory_command will be 0-7.
        
        // For simplicity, we'll use the output_pair as the channel index directly.
        // This means each DCC accessory address controls 8 outputs (0-7).
        // If you want to map DCC output pairs (A1, A2, A3, A4) to specific channels,
        // this logic needs to be adjusted.
        
        // For now, let's assume output_pair directly maps to our 8 channels.
        // This means a single DCC accessory command can control one of the 8 outputs.
        // Example: Addr 1, Output 0, Activate 1 -> turns on channel 0 for Addr 1.
        // This is a common interpretation for simple accessory decoders.
        
        handle_accessory_command(addr, output_pair, activate);
    }
}

void handle_accessory_command(uint8_t addr, uint8_t channel_idx, uint8_t activate)
{
    // DCC accessory addresses are 1-indexed. Our 'my_addr' is 1-indexed.
    // The 'addr' received from DCC packet is 0-indexed (0-255).
    // So, if my_addr is 1, the DCC packet address will be 0.
    // If my_addr is 80, the DCC packet address will be 79.
    // We need to compare 'addr' with (my_addr - 1).
    
    if (operation_mode == 1) {  // Unified mode: one address controls all 8 channels
        if (addr == (my_addr - 1)) { // Compare with 0-indexed address
            if (channel_idx < 8) { // Ensure channel is within bounds
                if (activate) {
                    output_state |= (1 << channel_idx);
                } else {
                    output_state &= ~(1 << channel_idx);
                }
                update_outputs();
            }
        }
    } else {  // Separate mode: each channel has its own address (my_addr to my_addr+7)
        // Calculate the base address for the 8 channels.
        // If my_addr is 1, channels are 1,2,3,4,5,6,7,8.
        // If my_addr is 80, channels are 80,81,82,83,84,85,86,87.
        // The received 'addr' is 0-indexed.
        // So, if my_addr is 80, the first channel is controlled by DCC address 79.
        // The 8th channel is controlled by DCC address 79 + 7 = 86.
        
        if (addr >= (my_addr - 1) && addr < (my_addr - 1 + 8)) {
            uint8_t local_channel = addr - (my_addr - 1); // Map to 0-7
            
            // In separate mode, the 'channel_idx' from the DCC packet is usually ignored
            // or used to select one of 4 sub-addresses.
            // For simplicity here, we assume the 'addr' directly selects the channel.
            // The 'channel_idx' (output_pair) from the DCC packet is not used in this logic.
            
            if (activate) {
                output_state |= (1 << local_channel);
            } else {
                output_state &= ~(1 << local_channel);
            }
            update_outputs();
        }
    }
}

void service_mode_verify_byte(uint16_t cv_addr, uint8_t value)
{
    if (read_cv(cv_addr) == value) {
        send_ack_pulse();
    }
}

void service_mode_verify_bit(uint16_t cv_addr, uint8_t bit_pos, uint8_t bit_val)
{
    uint8_t cv_value = read_cv(cv_addr);
    uint8_t actual_bit = (cv_value >> bit_pos) & 0x01;
    if (actual_bit == bit_val) {
        send_ack_pulse();
    }
}

void service_mode_write_byte(uint16_t cv_addr, uint8_t value)
{
    write_cv(cv_addr, value);
    send_ack_pulse();
}

void service_mode_write_bit(uint16_t cv_addr, uint8_t bit_pos, uint8_t bit_val)
{
    uint8_t cv_value = read_cv(cv_addr);
    if (bit_val) {
        cv_value |= (1 << bit_pos);
    } else {
        cv_value &= ~(1 << bit_pos);
    }
    write_cv(cv_addr, cv_value);
    send_ack_pulse();
}

void send_ack_pulse(void)
{
    PORTB = 0xFF;  // All outputs ON (to draw current for ACK)
    _delay_ms(ACK_DURATION_MS);
    PORTB = 0x00;  // All outputs OFF
}

void pom_write_cv(uint16_t cv_addr, uint8_t value)
{
    write_cv(cv_addr, value);
    
    // Visual feedback: 3 blinks on status LED
    for (uint8_t i = 0; i < 3; i++) {
        PORTD |= (1 << LED_PIN);
        _delay_ms(100);
        PORTD &= ~(1 << LED_PIN);
        _delay_ms(100);
    }
}

void update_outputs(void)
{
    // Simple direct output (effects will be added later)
    PORTB = output_state;
}

int main(void)
{
    init_hardware();
    load_config();
    boot_test();
    
    uint8_t last_btn_state = 1; // Assume button is not pressed initially (pull-up)
    
    while(1) {
        wdt_reset(); // Reset watchdog timer
        
        // Check Service Mode button
        // Read button state (0 if pressed, 1 if released due to pull-up)
        uint8_t current_btn_state = (PIND & (1 << BTN_PIN)) ? 1 : 0;
        
        // Detect falling edge (button pressed)
        if (current_btn_state == 0 && last_btn_state == 1) {
            _delay_ms(30);  // Debounce delay
            // Re-check button state after debounce
            if ((PIND & (1 << BTN_PIN)) == 0) {
                service_mode = !service_mode; // Toggle Service Mode
                if (service_mode) {
                    PORTD |= (1 << LED_PIN);  // Status LED ON when in Service Mode
                } else {
                    PORTD &= ~(1 << LED_PIN);  // Status LED OFF
                }
                // Wait for button release to prevent multiple toggles
                while ((PIND & (1 << BTN_PIN)) == 0) {
                    wdt_reset(); // Keep watchdog happy
                }
            }
        }
        last_btn_state = current_btn_state; // Update last button state
        
        // Process DCC packets if any are ready
        process_dcc_packet();
        
        // Update physical outputs based on current state (or effects)
        update_outputs();
        
        /*
        // UNCOMMENT FOR BASIC BLINK TEST (no DCC required)
        // This will toggle PB0 every 1 second for hardware validation
        PORTB ^= (1 << PB0); // Toggle PB0
        _delay_ms(1000);     // Wait 1 second
        */
    }
    
    return 0; // Should never be reached
}