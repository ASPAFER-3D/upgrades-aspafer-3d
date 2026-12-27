# CITYFX_A.C e CITYFX_B.C - DECODERS SEPARADOS

## 📋 RESUMO

Dois arquivos separados baseados em **V4.5_A_BASE** e **V4.5_B_BASE** que funcionavam perfeitamente, com **seção DEFAULT no início** para fácil personalização.

## ═══════════════════════════════════════════════════════════════════════════
## CITYFX_A.C - MODELO A (UNITÁRIO)
## ═══════════════════════════════════════════════════════════════════════════

### FUNCIONAMENTO:
- **ACC1-ACC8** controlam **PB0-PB7** separadamente
- **ACC9-ACC16** = próximo bloco de 8
- Cada saída pode ter: **ON-OFF**, **PULSE**, **BLINK**

### CONFIGURAÇÃO (no início do arquivo):
```c
/* ENDEREÇO DCC BASE */
#define DEFAULT_ADDR_LOW      1    /* ACC1-8 */
#define DEFAULT_ADDR_HIGH     0

/* TEMPOS */
#define DEFAULT_PULSE_TIME    25
#define DEFAULT_BLINK_TIME    25

/* MODOS POR SAÍDA (0=ON-OFF, 1=PULSE, 2=BLINK) */
#define DEFAULT_MODE_PB0      0
#define DEFAULT_MODE_PB1      1
#define DEFAULT_MODE_PB2      2
...
```

### EXEMPLOS:
- **Semáforo**: `ADDR_LOW=1`, modos BLINK nas saídas
- **Luzes individuais**: `ADDR_LOW=10`, modos ON-OFF
- **Próximo bloco**: `ADDR_LOW=9` para ACC9-16

---

## ═══════════════════════════════════════════════════════════════════════════
## CITYFX_B.C - MODELO B (TODAS JUNTAS)
## ═══════════════════════════════════════════════════════════════════════════

### FUNCIONAMENTO:
- **ACC único** controla **todas as 8 saídas juntas**
- **F1** = Liga todas (cada uma com seu efeito)
- **F2** = Desliga todas
- Todos os efeitos funcionam: **SODIO**, **FLUOR**, **SOLDA**, **RANDOM**, **TV**

### CONFIGURAÇÃO (no início do arquivo):
```c
/* ENDEREÇO DCC ÚNICO */
#define DEFAULT_ADDR_LOW      1
#define DEFAULT_ADDR_HIGH     0

/* PARÂMETROS */
#define DEFAULT_SPEED         25
#define DEFAULT_INTENS        200
#define DEFAULT_FLICKER       50

/* EFEITOS POR SAÍDA (0-4) */
#define DEFAULT_EFFECT_PB0    0    /* SODIO */
#define DEFAULT_EFFECT_PB1    1    /* FLUOR */
#define DEFAULT_EFFECT_PB2    2    /* SOLDA */
#define DEFAULT_EFFECT_PB3    3    /* RANDOM */
#define DEFAULT_EFFECT_PB4    4    /* TV */
...
```

### EFEITOS DISPONÍVEIS:
- **0 = SODIO**: Acende gradual (rampa), depois fixo
- **1 = FLUOR**: 3 piscadas início + flicker esporádico
- **2 = SOLDA**: Flicker intenso constante
- **3 = RANDOM**: Liga/desliga aleatório (prédios)
- **4 = TV**: Flicker rápido irregular (TV ligada) ⭐

### EXEMPLOS:
- **Casa com TV**: `ADDR_LOW=25`, PB7=TV (4), outros=SODIO/FLUOR
- **Prédios**: `ADDR_LOW=50`, todas=RANDOM (3)
- **Oficina**: `ADDR_LOW=75`, todas=SOLDA (2)

---

## ✅ VANTAGENS DESTA ABORDAGEM

1. **Separação clara**: A e B são arquivos diferentes
2. **Base testada**: V4.5_A_BASE e V4.5_B_BASE funcionavam perfeitamente
3. **Fácil personalizar**: DEFAULT no início, bem visível
4. **Estado salvo**: EEPROM mantém estado após desligar
5. **Sem limite**: Cada arquivo tem espaço para todos os efeitos

## 📝 COMO USAR

1. **Escolha o modelo**: A (Unitário) ou B (Todas juntas)
2. **Abra o arquivo**: CITYFX_A.C ou CITYFX_B.C
3. **Modifique os defaults** no início (linhas 8-35)
4. **Compile e grave** no MCU
5. **Teste na maquete!**

## 🎯 PRÓXIMOS PASSOS

Com os **ATtiny4313** (4KB) ou **placas maiores**:
- Adicionar POM
- Adicionar Service Mode
- Adicionar RGB (Modelo C)
- Mais efeitos e recursos!
