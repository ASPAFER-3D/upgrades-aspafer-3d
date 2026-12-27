/*******************************************************************************
 * TESTE BÁSICO ATtiny4313 - BLINK TODAS SAÍDAS
 * 
 * OBJETIVO: Verificar se ATtiny4313 está funcionando
 * 
 * COMPORTAMENTO ESPERADO:
 * - Todas saídas PD0-7 e PB0-7 piscam a cada 0.5 segundos
 * - LED em PD1 deve piscar
 * - Saídas PB0-7 devem piscar
 * 
 * SE NÃO PISCAR = FUSES ERRADOS OU CLOCK MORTO!
 * 
 * FUSES CORRETOS:
 * LFUSE = 0xE4  (8MHz RC interno)
 * HFUSE = 0xDF  (sem brownout)
 * EFUSE = 0xFF  (sem proteção)
 * 
 * Alfonso Rosell - Março 2026
 ******************************************************************************/

#define F_CPU 8000000UL

#include <avr/io.h>
#include <util/delay.h>
#include <avr/wdt.h>

int main(void) {
    // Desabilita watchdog (segurança)
    wdt_disable();
    
    // Configura TODAS as portas como saída
    DDRD = 0xFF;   // PD0-7 como saída
    DDRB = 0xFF;   // PB0-7 como saída
    DDRA = 0xFF;   // PA0-2 como saída (se tiver)
    
    // Inicia tudo desligado
    PORTD = 0x00;
    PORTB = 0x00;
    PORTA = 0x00;
    
    // BOOT TEST: 5 piscadas rápidas para confirmar que está vivo
    for (uint8_t i = 0; i < 5; i++) {
        PORTD = 0xFF;
        PORTB = 0xFF;
        PORTA = 0xFF;
        _delay_ms(100);
        PORTD = 0x00;
        PORTB = 0x00;
        PORTA = 0x00;
        _delay_ms(100);
    }
    
    // Pausa 1 segundo
    _delay_ms(1000);
    
    // Loop infinito: pisca tudo a cada 0.5 segundos
    while(1) {
        // Liga TODAS as saídas
        PORTD = 0xFF;
        PORTB = 0xFF;
        PORTA = 0xFF;
        
        _delay_ms(500);  // Meio segundo ligado
        
        // Desliga TODAS as saídas
        PORTD = 0x00;
        PORTB = 0x00;
        PORTA = 0x00;
        
        _delay_ms(500);  // Meio segundo desligado
    }
    
    return 0;
}
