/* CITYFX V4.6.A ULTRA - MODELO A (INDIVIDUAL) */
/* ATtiny2313A @ 8MHz - OTIMIZADO MAXIMO */

#define F_CPU 8000000UL
#include <avr/io.h>
#include <avr/interrupt.h>
#include <avr/eeprom.h>
#include <avr/wdt.h>
#include <util/delay.h>

/* === HARDWARE === */
#define OPORT PORTB
#define ODDR DDRB
#define OALL 0xFF
#define LPORT PORTD
#define LDDR DDRD
#define LPIN PD1
#define DPIN PD2
#define SPIN PD0

#define LON() (LPORT |= (1<<LPIN))
#define LOFF() (LPORT &= ~(1<<LPIN))

/* === DCC TIMING === */
#define BT 150
#define TN 50
#define TG 500
#define PM 10
#define SP 0
#define SD 1
#define SE 2

/* === MODES === */
#define MO 0  // ON-OFF
#define MP 1  // PULSE
#define MB 2  // BLINK

/* === POM/SWITCH === */
#define LPM 6000
#define EPM 2000
#define PCM 100
#define SCC 100

/* === EEPROM === */
#define ES 2
#define EC 4
#define CAL 0    // CV513
#define CAH 1    // CV514
#define CPT 10   // CV523
#define CM 38    // CV551-558
#define CS 46    // Estado saídas

/* === VARIABLES === */
static volatile uint16_t dt;      // DCC timer
static volatile uint8_t dp, db, dby, dl, ds;  // DCC state
static volatile uint8_t pk[5];    // Packet buffer
static volatile uint8_t pok;      // Packet OK flag
static uint16_t ba;               // Base address
static uint8_t os;                // Outputs state
static uint8_t oh;                // Outputs hardware
static uint8_t om[8];             // Output modes (CV551-558)
static uint8_t pt;                // Pulse time (CV523)
static uint8_t pc[8];             // Pulse counters
static uint8_t bt;                // Blink timer
static volatile uint8_t tk;       // Tick counter
static uint8_t ipm = 0;           // In program mode
static uint8_t scnt = 0;          // Switch counter

/* === EEPROM FUNCTIONS === */
static uint8_t er(uint8_t o) { 
    return eeprom_read_byte((uint8_t*)(uintptr_t)(EC + o)); 
}

static void ew(uint8_t o, uint8_t v) { 
    eeprom_update_byte((uint8_t*)(uintptr_t)(EC + o), v); 
}

/* === DEFAULT CONFIG === */
static void cd(void) {
    if(er(0) != 'C' || er(1) != 'A') {
        ew(0, 'C'); ew(1, 'A');
        ew(CAL, 1); ew(CAH, 0);      // CV513=1, CV514=0
        ew(CPT, 25);                 // CV523=25
        // CV551-558: 0=ON-OFF, 1=PULSE, 2=BLINK
        uint8_t md[] = {0,1,2,0,1,2,0,1};
        for(uint8_t i=0; i<8; i++) ew(CM+i, md[i]);
        ew(CS, 0);                   // Estado inicial
    }
}

/* === LOAD CONFIG === */
static void cl(void) {
    ba = er(CAL) | (er(CAH) << 8);   // CV513 + CV514
    pt = er(CPT);                    // CV523
    for(uint8_t i=0; i<8; i++) om[i] = er(CM+i);  // CV551-558
    os = er(CS);                     // Estado salvo
    oh = os;
    OPORT = oh;
}

/* === SAVE STATE === */
static void ss(void) {
    if(os != er(CS)) ew(CS, os);
}

/* === VISUAL ACK === */
static inline void av(void) {
    for(uint8_t i=0; i<3; i++) {
        LON(); _delay_ms(100);
        LOFF(); _delay_ms(100);
    }
}

/* === SWITCH CHECK === */
static uint8_t isp(void) {
    static uint8_t ls=1, dc=0;
    uint8_t cs = (PIND & (1<<SPIN)) == 0;
    
    if(cs != ls) {
        dc++;
        if(dc >= 5) {
            ls = cs;
            dc = 0;
            return cs;
        }
    } else {
        dc = 0;
    }
    return 0;
}

/* === PROCESS OUTPUT - MODELO A (INDIVIDUAL) === */
static void po(uint16_t aa, uint16_t ta, uint8_t cm, uint8_t bn) {
    if(aa != ta) return;
    
    if(cm == 1) { // F1 - LIGA
        os |= (1<<bn);
        if(om[bn] == MP) pc[bn] = pt;  // Inicia PULSE se modo=1
    } else if(cm == 0) { // F2 - DESLIGA
        os &= ~(1<<bn);
    }
    
    oh = os;
    OPORT = oh;
    ss();
}

/* === DCC PACKET PROCESS === */
static void dpk(void) {
    if(dl < 3) return;
    
    // Checksum
    uint8_t x = 0;
    for(uint8_t i=0; i<dl; i++) x ^= pk[i];
    if(x) return;
    
    // Address byte
    if((pk[0] & 0x80) == 0) return;
    
    // Decode address
    uint16_t aa = ((pk[0] & 0x3F) << 2) | ((pk[1] >> 5) & 0x03);
    uint8_t cm = (pk[1] >> 4) & 0x01;  // F1=1, F2=0
    
    // Check if address is in our range
    if(aa >= ba && aa < ba+8) {
        uint8_t bn = aa - ba;  // Bit number (0-7)
        po(aa, aa, cm, bn);
    }
}

/* === POM DETECTION === */
static uint8_t ipk(void) {
    if(dl < 5) return 0;
    
    // Checksum
    uint8_t x = 0;
    for(uint8_t i=0; i<dl; i++) x ^= pk[i];
    if(x) return 0;
    
    // POM packet format
    if((pk[0] & 0xC0) != 0x80) return 0;  // 10xxxxxx
    if((pk[1] & 0x89) != 0x88) return 0;  // 1xxx1xxx
    if((pk[2] & 0xFC) != 0xEC) return 0;  // 111011xx
    
    return 1;
}

/* === POM WRITE - MODELO A === */
static void ppw(void) {
    uint16_t cv = ((pk[2] & 0x03) << 8) | pk[3];
    uint8_t val = pk[4];
    
    // Map CV to EEPROM offset
    if(cv+1 == 513) {           // CV513 - Endereço base LSB
        ew(CAL, val);
        ba = (ba & 0xFF00) | val;  // Update in RAM
    }
    else if(cv+1 == 514) {      // CV514 - Endereço base MSB
        ew(CAH, val);
        ba = (ba & 0x00FF) | (val << 8);
    }
    else if(cv+1 == 523) {      // CV523 - Tempo PULSE
        ew(CPT, val);
        pt = val;
    }
    else if(cv+1 >= 551 && cv+1 <= 558) {  // CV551-558 - Modos
        uint8_t idx = (cv+1) - 551;
        ew(CM+idx, val);
        om[idx] = val;
    }
    
    av();  // Visual ACK
}

/* === SWITCH HANDLER === */
static void sh(void) {
    static uint16_t pcnt = 0, ecnt = 0;
    
    if(isp()) {
        if(!ipm) {
            // Entrando no modo programação
            if(++pcnt >= (LPM/PCM)) {  // 6 segundos
                ipm = 1;
                LON();  // LED fixo
                pcnt = 0;
            }
        } else {
            // Saindo do modo programação
            if(++ecnt >= (EPM/PCM)) {  // 2 segundos
                ipm = 0;
                LOFF();
                cl();  // Recarrega configuração
                ecnt = 0;
            }
        }
    } else {
        pcnt = 0;
        ecnt = 0;
    }
}

/* === INT0 ISR (DCC) === */
ISR(INT0_vect) {
    uint16_t t = TCNT1;
    uint16_t d = t - dt;
    dt = t;
    
    // Time gap reset
    if(d > TG) {
        dp = 0; db = 0; dby = 0; dl = 0; ds = SP;
    }
    
    if(ds == SP) {
        // Start bit detection
        if(d > PM) { ds = SD; dp = 0; }
    } else if(ds == SD) {
        // Data bits
        if(d < TN) return;
        
        uint8_t b = (d > BT) ? 1 : 0;
        
        if(b == 1) {
            // Data bit
            if(dp < 8) {
                dby = (dby << 1) | 1;
                db++;
                if(db == 8) {
                    if(dl < 5) pk[dl] = dby;
                    dl++;
                    db = 0; dby = 0;
                }
            }
            dp++;
        } else {
            // End of packet
            if(dp >= 8 && dp <= 11) {
                pok = 1;
            }
            ds = SE;
        }
    }
}

/* === TIMER0 ISR (20ms) === */
ISR(TIMER0_OVF_vect) {
    tk++;
    
    // Blink timer (500ms)
    if(++bt >= 25) {
        bt = 0;
        for(uint8_t i=0; i<8; i++) {
            if(om[i] == MB && (os & (1<<i))) {
                oh ^= (1<<i);
                OPORT = oh;
            }
        }
    }
    
    // Pulse timer
    for(uint8_t i=0; i<8; i++) {
        if(pc[i] > 0) {
            pc[i]--;
            if(pc[i] == 0) {
                os &= ~(1<<i);
                oh = os;
                OPORT = oh;
                ss();
            }
        }
    }
    
    // Switch check (100ms)
    if(++scnt >= SCC) {
        scnt = 0;
        sh();
    }
}

/* === HARDWARE INIT === */
static void hi(void) {
    // Ports
    ODDR = OALL;                     // PB0-PB7 como saídas
    LDDR |= (1<<LPIN);               // PD1 como saída (LED)
    DDRD &= ~((1<<DPIN)|(1<<SPIN));  // PD2 e PD0 como entradas
    PORTD |= (1<<SPIN);              // Pull-up no PD0
    
    // Timer0: ~50Hz (20ms)
    TCCR0A = 0;
    TCCR0B = (1<<CS02)|(1<<CS00);    // Prescaler 1024
    TIMSK = (1<<TOIE0);
    
    // Timer1: DCC timing
    TCCR1A = 0;
    TCCR1B = (1<<CS10);              // No prescaler
    
    // INT0: falling edge
    MCUCR = (1<<ISC01);
    GIMSK = (1<<INT0);
    
    // Watchdog
    wdt_enable(WDTO_500MS);
    
    sei();
}

/* === MAIN === */
int main(void) {
    hi();
    cd();
    cl();
    
    // Boot sequence: 1 long, 2 short
    LON(); _delay_ms(500);
    LOFF(); _delay_ms(200);
    for(uint8_t i=0; i<2; i++) {
        LON(); _delay_ms(100);
        LOFF(); _delay_ms(100);
    }
    _delay_ms(300);
    
    for(;;) {
        wdt_reset();
        
        if(pok) {
            if(ipm) {
                // Modo programação: processar POM
                if(ipk()) ppw();
            } else {
                // Modo normal: processar DCC
                dpk();
            }
            pok = 0;
        }
        
        _delay_ms(1);
    }
}