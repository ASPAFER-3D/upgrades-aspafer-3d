# NOVA ESTRATÉGIA - DECODERS ESPECÍFICOS POR APLICAÇÃO

## 🎯 CONCEITO

Em vez de tentar fazer um decoder genérico que cabe em 2KB, criar **versões específicas** para cada parte da maquete, onde os defaults são definidos diretamente no código C.

## ✅ VANTAGENS

1. **Sem limite de memória** - Pode usar PULSE, SOLDA, RANDOM, tudo!
2. **Código mais simples** - Sem POM, sem CVs complexos (ou mínimos)
3. **Fácil de personalizar** - Defaults no começo do código, bem visível
4. **Testado e estável** - Usa a BASE que já funciona perfeitamente
5. **Um código por aplicação** - Cada parte da maquete tem seu próprio .c

## 📋 ESTRUTURA PROPOSTA

### 1. TEMPLATE BASE
- Usar versão BASE que funciona (V4.5.6_A_BASE ou similar)
- Remover POM (se tiver)
- Deixar defaults bem destacados no **início do código**

### 2. SEÇÃO DE DEFAULTS (no começo)
```c
/*******************************************************************************
 * CONFIGURAÇÃO ESPECÍFICA - MODIFICAR AQUI!
 ******************************************************************************/
#define DEFAULT_ADDR_LOW      1    /* Endereço base low (1-255) */
#define DEFAULT_ADDR_HIGH     0    /* Endereço base high (0-7) */
#define DEFAULT_PULSE_TIME    25   /* Tempo de pulso (1-255) */
#define DEFAULT_BLINK_TIME    25   /* Tempo de blink (1-255) */

/* Modos por saída (0=ON-OFF, 1=PULSE, 2=BLINK, 3=SOLDA, 4=RANDOM) */
#define DEFAULT_MODE_PB0      0    /* PB0 = ON-OFF */
#define DEFAULT_MODE_PB1      1    /* PB1 = PULSE */
#define DEFAULT_MODE_PB2      2    /* PB2 = BLINK */
#define DEFAULT_MODE_PB3      3    /* PB3 = SOLDA */
#define DEFAULT_MODE_PB4      4    /* PB4 = RANDOM */
#define DEFAULT_MODE_PB5      0    /* PB5 = ON-OFF */
#define DEFAULT_MODE_PB6      1    /* PB6 = PULSE */
#define DEFAULT_MODE_PB7      2    /* PB7 = BLINK */
```

### 3. EXEMPLO DE USO

**Tabela Excel/Calc:**
| Nome Decoder | Arquivo | Endereço | PB0 | PB1 | PB2 | PB3 | PB4 | PB5 | PB6 | PB7 |
|--------------|---------|----------|-----|-----|-----|-----|-----|-----|-----|-----|
| Semáforo 1   | CityFX_SEMAFORO_1.c | 1 | 0 | 0 | 2 | 2 | 2 | 2 | 0 | 0 |
| Farol Praia  | CityFX_FAROL_PRAIA.c | 5 | 4 | 4 | 2 | 2 | 0 | 0 | 0 | 0 |
| Luz Rua 1    | CityFX_LUZ_RUA_1.c | 10 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |

### 4. VERSÃO ÚNICA A+B
Criar um código que tem **todas as funções** do Modelo A e B:
- A: ON-OFF, PULSE, BLINK
- B: SOLDA, RANDOM, FLUOR, SODIO
- Usuário escolhe no default qual modo quer

## 🔧 PRÓXIMOS PASSOS

1. Identificar qual versão BASE usar (V4.5.6_A_BASE?)
2. Criar template com defaults no início
3. Criar versão unificada A+B (opcional)
4. Criar exemplos para diferentes aplicações

## ❓ PERGUNTAS

1. Qual versão BASE você quer usar como template?
   - V4.5_A_BASE (FASE 1) - Testado e funcionando ✅
   - V4.5_B_BASE (FASE 1) - Testado e funcionando ✅
   - V4.6.A_BASE (FASE 2) - Mais recente
   - V4.6.B_BASE (FASE 2) - Mais recente

2. Quer manter alguma funcionalidade além dos defaults?
   - Salvar estado na EEPROM? (útil para manter estado após desligar)
   - Endereço DCC fixo ou variável?

3. Quer criar a versão unificada A+B agora ou depois?
   - Todas as funções: ON-OFF, PULSE, BLINK, SOLDA, RANDOM, FLUOR, SODIO
   - Usuário escolhe no default qual modo quer

## 📝 EXEMPLO DE TEMPLATE

```c
/*******************************************************************************
 * CityFX DECODER ESPECÍFICO - NOME DA APLICAÇÃO
 * ATtiny2313A @ 8MHz Internal RC
 * 
 * BASEADO EM: V4.5_A_BASE (testado e funcionando)
 * 
 *******************************************************************************
 * ═══════════════════════════════════════════════════════════════════════════
 * CONFIGURAÇÃO - MODIFICAR AQUI!
 * ═══════════════════════════════════════════════════════════════════════════
 ******************************************************************************/

/* Endereço DCC base (1-2040) */
#define DEFAULT_ADDR_LOW      1    /* 1-255 */
#define DEFAULT_ADDR_HIGH     0    /* 0-7 */
/* Endereço completo = (HIGH << 8) | LOW = 1 */

/* Tempos (1-255) */
#define DEFAULT_PULSE_TIME    25   /* Tempo pulso (50ms * valor) */
#define DEFAULT_BLINK_TIME    25   /* Tempo blink (50ms * valor) */

/* Modos por saída:
 *   0 = ON-OFF
 *   1 = PULSE  
 *   2 = BLINK
 *   3 = SOLDA (flicker intenso)
 *   4 = RANDOM (liga/desliga aleatório)
 *   5 = FLUOR (3 piscadas + flicker)
 *   6 = SODIO (rampa gradual)
 */
#define DEFAULT_MODE_PB0      0    /* PB0 = ON-OFF */
#define DEFAULT_MODE_PB1      1    /* PB1 = PULSE */
#define DEFAULT_MODE_PB2      2    /* PB2 = BLINK */
#define DEFAULT_MODE_PB3      3    /* PB3 = SOLDA */
#define DEFAULT_MODE_PB4      4    /* PB4 = RANDOM */
#define DEFAULT_MODE_PB5      5    /* PB5 = FLUOR */
#define DEFAULT_MODE_PB6      6    /* PB6 = SODIO */
#define DEFAULT_MODE_PB7      0    /* PB7 = ON-OFF */

/******************************************************************************/
```
