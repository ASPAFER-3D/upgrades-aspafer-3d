# CITYFX.C - DECODER DCC UNIFICADO

## 📋 RESUMO

Arquivo unificado que combina **V4.5_A_BASE** (Unitário) e **V4.5_B_BASE** (Todas juntas) em um único código.

## ═══════════════════════════════════════════════════════════════════════════
## CONFIGURAÇÃO - MODIFICAR NO INÍCIO DO ARQUIVO
## ═══════════════════════════════════════════════════════════════════════════

### 1. MODO DE OPERAÇÃO
```c
#define DEFAULT_OP_MODE       0    /* 0=Unitário, 1=Todas juntas */
```
- **0 = UNITÁRIO**: ACC1-ACC8 controlam PB0-PB7 separadamente (Modo A)
- **1 = TODAS JUNTAS**: ACC único controla todas as 8 saídas juntas (Modo B)

### 2. ENDEREÇO DCC
```c
#define DEFAULT_ADDR_LOW      1    /* 1-255 */
#define DEFAULT_ADDR_HIGH     0    /* 0-7 */
```
Endereço completo = (HIGH << 8) | LOW

**Exemplos:**
- LOW=1, HIGH=0 → Endereço 1 (ACC1-8)
- LOW=25, HIGH=0 → Endereço 25 (ACC25-32)
- LOW=1, HIGH=1 → Endereço 257 (ACC257-264)

### 3. TEMPOS
```c
#define DEFAULT_PULSE_TIME    25   /* Tempo pulso (~500ms) */
#define DEFAULT_BLINK_TIME    25   /* Tempo blink (~500ms) */
#define DEFAULT_SPEED         25   /* Velocidade efeitos (~500ms) */
#define DEFAULT_INTENS        200  /* Intensidade PWM (0-255) */
#define DEFAULT_FLICKER       50   /* Intervalo flicker (0-255) */
```

### 4. EFEITOS POR SAÍDA
```c
#define DEFAULT_EFFECT_PB0    0    /* PB0 = ON-OFF */
#define DEFAULT_EFFECT_PB1    1    /* PB1 = PULSE */
#define DEFAULT_EFFECT_PB2    2    /* PB2 = BLINK */
#define DEFAULT_EFFECT_PB3    3    /* PB3 = SOLDA */
#define DEFAULT_EFFECT_PB4    4    /* PB4 = RANDOM */
#define DEFAULT_EFFECT_PB5    5    /* PB5 = FLUOR */
#define DEFAULT_EFFECT_PB6    6    /* PB6 = SODIO */
#define DEFAULT_EFFECT_PB7    7    /* PB7 = TV */
```

**EFEITOS DISPONÍVEIS:**
- **0 = ON-OFF**: Liga/desliga simples
- **1 = PULSE**: Liga, desliga sozinho após tempo
- **2 = BLINK**: Pisca-pisca contínuo
- **3 = SOLDA**: Flicker intenso constante
- **4 = RANDOM**: Liga/desliga aleatório (prédios)
- **5 = FLUOR**: 3 piscadas início + flicker esporádico
- **6 = SODIO**: Acende gradual (rampa), depois fixo
- **7 = TV**: Flicker rápido irregular (TV ligada) ⭐ NOVO!

## 🎮 FUNCIONAMENTO

### MODO UNITÁRIO (OP_MODE = 0)
- ACC1 controla PB0
- ACC2 controla PB1
- ACC3 controla PB2
- ...
- ACC8 controla PB7
- Cada saída pode ter efeito: ON-OFF, PULSE, BLINK
- (Efeitos 3-7 são convertidos para ON-OFF/PULSE/BLINK)

### MODO TODAS JUNTAS (OP_MODE = 1)
- ACC único (definido por ADDR_LOW/ADDR_HIGH) controla todas as 8 saídas
- F1 = Liga todas (cada uma com seu efeito)
- F2 = Desliga todas
- Todos os efeitos 0-7 funcionam

## 💾 EEPROM

- Estado das saídas é **salvo automaticamente** na EEPROM
- Configuração é **carregada** na inicialização
- Se EEPROM estiver vazia/corrompida, usa os defaults do código

## ⚡ EFEITO TV

O efeito TV (7) simula uma TV ligada:
- Flicker rápido e irregular
- Alterna entre: Ligado (100%), Médio (66%), Baixo (33%), Off
- Velocidade varia aleatoriamente (1-8 ticks)
- Ideal para simular uma TV antiga em uma casa na maquete

## 📝 EXEMPLO DE USO

**Exemplo 1: Semáforo (Unitário)**
```c
#define DEFAULT_OP_MODE       0
#define DEFAULT_ADDR_LOW      1
#define DEFAULT_EFFECT_PB0    2    /* Blink */
#define DEFAULT_EFFECT_PB1    2    /* Blink */
#define DEFAULT_EFFECT_PB2    0    /* ON-OFF */
```

**Exemplo 2: Casa com TV (Todas juntas)**
```c
#define DEFAULT_OP_MODE       1
#define DEFAULT_ADDR_LOW      25
#define DEFAULT_EFFECT_PB0    6    /* SODIO (luzes) */
#define DEFAULT_EFFECT_PB1    5    /* FLUOR (luzes) */
#define DEFAULT_EFFECT_PB7    7    /* TV */
```

**Exemplo 3: Prédios (Todas juntas)**
```c
#define DEFAULT_OP_MODE       1
#define DEFAULT_ADDR_LOW      50
#define DEFAULT_EFFECT_PB0    4    /* RANDOM */
#define DEFAULT_EFFECT_PB1    4    /* RANDOM */
#define DEFAULT_EFFECT_PB2    4    /* RANDOM */
```

## 🚀 PRÓXIMOS PASSOS

1. Compilar `CITYFX.C`
2. Modificar os defaults no início conforme necessário
3. Gravar no MCU
4. Testar na maquete!
