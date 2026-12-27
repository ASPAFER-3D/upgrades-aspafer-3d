# SOLUÇÃO DEFINITIVA: PD0/RXD para Service Mode - ATtiny2313A
## CityFX Universal Light Decoder

---

## 1. ANÁLISE DO PROBLEMA

### O que está acontecendo:
O pino **PD0 (pino físico 2)** no ATtiny2313A tem função dupla:
- **RXD** - UART Receive Data
- **GPIO** - General Purpose I/O

**PROBLEMA IDENTIFICADO na pesquisa:**
O pino PD0/RXD no ATtiny2313 apresenta comportamento anômalo quando configurado como entrada GPIO, mesmo com UART desabilitada. Usuários no AVRFreaks reportaram:
- Tensões flutuantes abaixo de 100mV
- Padrões analógicos irregulares no osciloscópio
- Comportamento INPUT-only mesmo tentando OUTPUT

**SEU HARDWARE ATUAL:**
- S1 conectado a PD0
- Pull-down externo de 10K para GND
- S1 pressionado = PD0 vai a VCC (5V)
- S1 solto = PD0 vai a GND via 10K

**O QUE ACONTECE NO BOOT:**
1. MCU inicia
2. PD0 está em estado indefinido (flutuando) durante alguns microssegundos
3. Ruído/interferência do DCC pode forçar transições falsas
4. Firmware detecta "botão pressionado" falsamente
5. Entra em Service Mode imediatamente

---

## 2. SOLUÇÕES SEM MODIFICAR O HARDWARE (50 PLACAS)

### SOLUÇÃO A: FILTRO RC NO SOFTWARE + AMOSTRAGEM MÚLTIPLA
**Custo: ZERO - Só firmware**

Em vez de ler PD0 uma vez, lemos múltiplas vezes com intervalos e exigimos **unanimidade**.

```c
// CRITÉRIO RIGOROSO: 10 leituras consecutivas = 1 durante 500ms
#define SW_SAMPLES      10      // Número de amostras
#define SW_INTERVAL_MS  50      // Intervalo entre amostras
#define SW_TOTAL_MS     500     // Tempo total de amostragem

uint8_t read_switch_safe(void)
{
    uint8_t pressed_count = 0;
    
    for(uint8_t i = 0; i < SW_SAMPLES; i++) {
        if(PIND & (1 << PD0)) {  // Se HIGH (botão pressionado)
            pressed_count++;
        }
        _delay_ms(SW_INTERVAL_MS);
    }
    
    // EXIGE 100% DAS LEITURAS COMO HIGH
    return (pressed_count == SW_SAMPLES) ? 1 : 0;
}
```

**Por que funciona:**
- Ruído/flutuação causa leituras inconsistentes
- 10 leituras em 500ms elimina ruído transitório
- Só considera "pressionado" se TODAS as 10 leituras forem HIGH

---

### SOLUÇÃO B: PERÍODO DE BLOQUEIO NO BOOT (MAIS SIMPLES)
**Custo: ZERO - Só firmware**

Ignora completamente PD0 nos primeiros 3 segundos após boot.

```c
void boot_sequence(void)
{
    // Desabilita UART completamente PRIMEIRO
    UCSRB = 0;
    UCSRC = 0;
    
    // Configura PD0 como entrada
    DDRD &= ~(1 << PD0);
    PORTD &= ~(1 << PD0);  // Sem pull-up interno (já tem pull-down externo)
    
    // LED boot signature
    blink_status(1, 400, 0);  // 1 piscada longa = Model A
    
    // PERÍODO DE BLOQUEIO: 3 segundos ignorando PD0
    // Durante este tempo, estabiliza a alimentação e DCC
    for(uint16_t i = 0; i < 30; i++) {
        _delay_ms(100);
        // NÃO lê PD0 aqui!
    }
    
    // Agora pode verificar switch
}
```

---

### SOLUÇÃO C: DETECÇÃO DE LONG-PRESS ULTRA-RIGOROSA (RECOMENDADA)
**Custo: ZERO - Só firmware**

Combina:
1. Período de bloqueio no boot
2. Amostragem múltipla
3. Exige 6 segundos CONTÍNUOS de botão pressionado
4. Debounce triplo

```c
#define BOOT_BLOCK_MS       3000    // 3 segundos de bloqueio no boot
#define LONG_PRESS_MS       6000    // 6 segundos para entrar em Service Mode
#define DEBOUNCE_READS      5       // 5 leituras para validar
#define DEBOUNCE_DELAY_MS   10      // 10ms entre leituras

volatile uint8_t boot_complete = 0;

// Leitura com debounce rigoroso
uint8_t is_switch_pressed(void)
{
    if(!boot_complete) return 0;  // Bloqueado durante boot
    
    uint8_t count = 0;
    for(uint8_t i = 0; i < DEBOUNCE_READS; i++) {
        if(PIND & (1 << PD0)) count++;
        _delay_ms(DEBOUNCE_DELAY_MS);
    }
    
    // Exige 100% das leituras HIGH
    return (count == DEBOUNCE_READS) ? 1 : 0;
}

// Verifica long-press de 6 segundos
uint8_t check_long_press(void)
{
    if(!is_switch_pressed()) return 0;
    
    uint16_t press_time = 0;
    
    while(is_switch_pressed()) {
        _delay_ms(100);
        press_time += 100;
        
        // Feedback visual a cada 500ms
        if((press_time % 500) == 0) {
            PORTD ^= (1 << LED_STATUS);
        }
        
        // Atingiu 6 segundos?
        if(press_time >= LONG_PRESS_MS) {
            return 1;
        }
    }
    
    // Soltou antes de 6 segundos
    PORTD &= ~(1 << LED_STATUS);
    return 0;
}
```

---

## 3. SOLUÇÕES COM MODIFICAÇÃO MÍNIMA DE HARDWARE

### SOLUÇÃO D: ADICIONAR CAPACITOR 100nF
**Custo: ~$0.01 por placa**

Adicione um capacitor cerâmico de **100nF** em paralelo com o pull-down de 10K.

```
Circuito atual:          Circuito modificado:
                         
    VCC                      VCC
     |                        |
    [S1] Botão               [S1] Botão
     |                        |
     +-----> PD0              +-----> PD0
     |                        |
    [10K]                    [10K]---+---[100nF]
     |                        |      |      |
    GND                      GND    GND    GND
```

**Por que funciona:**
- τ = R × C = 10K × 100nF = 1ms
- Filtro passa-baixa elimina ruído de alta frequência
- DCC tem pulsos de 58-116µs, muito mais rápido que 1ms
- Ruído DCC é filtrado, pressão do botão (lenta) passa

**COMO INSTALAR:**
1. Solde o capacitor 100nF entre o pino PD0 e GND
2. Pode ser soldado diretamente nos pads do resistor 10K

---

### SOLUÇÃO E: MUDAR PULL-DOWN DE 10K PARA 4.7K (PULL MAIS FORTE)
**Custo: ~$0.01 por placa**

```
Substituir: R pull-down de 10K
Por:        R pull-down de 4.7K
```

**Por que funciona:**
- Pull-down mais forte = maior corrente drenando para GND
- Maior imunidade a ruído e interferência
- Tensão em repouso mais próxima de 0V
- Margem de ruído aumentada

**Cálculo:**
- Com 10K: I_pulldown = 5V / 10K = 0.5mA
- Com 4.7K: I_pulldown = 5V / 4.7K = 1.06mA
- Dobra a força do pull-down

---

### SOLUÇÃO F: COMBINAÇÃO CAPACITOR + RESISTOR MENOR (MELHOR)
**Custo: ~$0.02 por placa**

```
Componentes:
- R pull-down: 4.7K (substituir o 10K)
- C filtro: 100nF (adicionar)

Circuito:
    VCC
     |
    [S1]
     |
     +-----> PD0
     |
    [4.7K]---+---[100nF]
     |       |      |
    GND     GND    GND
```

**Constante de tempo:** τ = 4.7K × 100nF = 0.47ms
**Frequência de corte:** fc = 1/(2π×τ) = 339Hz

Qualquer ruído acima de 339Hz é atenuado!
DCC tem componentes de ~10KHz a ~17KHz = fortemente filtrado!

---

## 4. SOLUÇÃO ALTERNATIVA: SERVICE MODE AUTOMÁTICO (SEM SWITCH)

Se nenhuma solução de hardware funcionar, podemos usar **Service Mode Automático**:

### Como funciona:
1. Decoder detecta que está na **Programming Track** (sem pacotes ACC)
2. Automaticamente aceita comandos Direct Mode CV
3. Não precisa de switch

```c
// Timeout para detectar Programming Track
#define PROG_TRACK_TIMEOUT_MS   2000    // 2 segundos sem pacote ACC

volatile uint16_t last_acc_packet_time = 0;

// No processamento de pacotes:
void process_packet(void)
{
    // ... checksum ...
    
    if((byte0 & 0xC0) == 0x80) {
        process_accessory_packet();
        last_acc_packet_time = get_time_ms();  // Reset timeout
    }
    else if((byte0 & 0xF0) == 0x70) {
        // Pacote Service Mode!
        // Se não recebeu ACC packet há 2 segundos, aceita
        if(get_time_ms() - last_acc_packet_time > PROG_TRACK_TIMEOUT_MS) {
            process_service_mode_packet();
        }
    }
}
```

**Vantagens:**
- Zero modificação de hardware
- Funciona com qualquer command station
- Comportamento igual a decoders comerciais

**Desvantagens:**
- Precisa desconectar do Main track
- Conectar à Programming Track
- Pode precisar de mais código (espaço Flash)

---

## 5. RECOMENDAÇÃO FINAL

### Para suas 50 placas, recomendo em ordem de preferência:

| Prioridade | Solução | Custo | Dificuldade | Eficácia |
|------------|---------|-------|-------------|----------|
| 1ª | **C - Long-press Ultra-rigoroso** | $0 | Fácil | Alta |
| 2ª | **F - 4.7K + 100nF** | $0.02 | Média | Muito Alta |
| 3ª | **D - Só capacitor 100nF** | $0.01 | Fácil | Alta |
| 4ª | **Service Mode Automático** | $0 | Média | Alta |

---

## 6. PRÓXIMO PASSO

Alfonso, qual solução você quer que eu implemente?

1. **Solução C** - Criar código V4.4.4_A com long-press ultra-rigoroso (só software)
2. **Solução F** - Você adiciona 4.7K + 100nF e eu crio código otimizado
3. **Service Mode Automático** - Elimina o switch completamente

Aguardo sua decisão para criar o código!

---

## ANEXO: Valores de componentes recomendados

| Componente | Valor | Código | Onde comprar |
|------------|-------|--------|--------------|
| Capacitor cerâmico | 100nF (0.1µF) | 104 | Qualquer loja |
| Resistor | 4.7K | Amarelo-Violeta-Vermelho | Qualquer loja |
| Capacitor cerâmico | 47nF | 473 | Alternativa |
| Resistor | 3.3K | Laranja-Laranja-Vermelho | Alternativa mais forte |

---

*Documento criado em 11/01/2026*
*CityFX Project - ATtiny2313A DCC Decoder*
