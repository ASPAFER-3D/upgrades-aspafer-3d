# RESUMO PROJETO CITYFX - SOLICITAÇÃO DE AJUDA
## Decodificador DCC Light para ATtiny2313A (2KB Flash)

---

## 📋 CONTEXTO DO PROJETO

**Projeto:** CityFX - Decodificador DCC Universal Light para Modelismo Ferroviário  
**Microcontrolador:** ATtiny2313A @ 8MHz Internal RC  
**Limite crítico:** 2048 bytes Flash (2KB)  
**Hardware:** 50 placas já fabricadas (não pode mudar pinagem)  
**Modelos:** A (Individual) e B (Grupo) - mesma base, funcionalidades diferentes

---

## 🎯 OBJETIVO ATUAL

**Problema:** V4.4.9_A compilou perfeitamente (1948 bytes), mas **não funciona na bancada:**
- ✅ Boot: LED piscou 1 vez (correto)
- ❌ Depois: LED ficou **ACESO DIRETO** sem apagar
- ❌ Main Track: ACC1 + F1/F2 **NÃO FUNCIONOU**
- ❌ Parece entrar em Service Mode sozinho

**Objetivo:** Corrigir V4.4.9_A e depois otimizar V4.4.9_B (266 bytes acima do limite)

---

## 📊 SITUAÇÃO ATUAL

### **MODELO A (V4.4.9_A):**
- ✅ **Compilação:** 1948 bytes (95,1% Full) - **PERFEITO!**
- ❌ **Funcionamento:** LED aceso direto, Main Track não funciona
- ✅ **V4.5.0_A (BASE):** Funciona perfeitamente (sem Service Mode)

### **MODELO B (V4.4.9_B):**
- ❌ **Compilação:** 2314 bytes (266 bytes acima do limite de 2048)
- ⏳ **Funcionamento:** Não testado ainda (não compila)

---

## 🔍 HISTÓRICO DO PROBLEMA

### **VERSÕES ANTERIORES:**

**V4.4.4_A (original - FUNCIONAVA):**
- Service Mode funcionando
- `is_switch_pressed()` com **5 amostras** e unanimidade
- Compilava mas estava perto do limite

**V4.4.5_A a V4.4.8_A:**
- Múltiplas otimizações para reduzir código
- Service Mode ainda funcionando

**V4.4.9_A (atual - NÃO FUNCIONA):**
- `is_switch_pressed()` simplificado para **3 amostras** (otimização excessiva)
- Compila perfeitamente (1948 bytes)
- **NÃO funciona na bancada** - LED aceso direto, Main Track não funciona

### **PROBLEMA IDENTIFICADO:**

**Causa raiz:** `is_switch_pressed()` simplificado demais!

**Código ATUAL (V4.4.9_A - NÃO FUNCIONA):**
```c
static uint8_t is_switch_pressed(void) {
    if(!boot_complete) return 0;
    if(!(SW_PINR & (1<<SW_PIN))) return 0;  /* 1ª leitura */
    _delay_ms(30);
    if(!(SW_PINR & (1<<SW_PIN))) return 0;  /* 2ª leitura */
    _delay_ms(30);
    return (SW_PINR & (1<<SW_PIN)) ? 1 : 0;  /* 3ª leitura */
}
```

**Problemas:**
- ❌ Apenas 3 amostras (insuficiente para PD0/RXD)
- ❌ Não exige unanimidade (retorna 1 se última leitura for HIGH)
- ❌ Ruído no PD0 (RXD do UART) faz retornar 1 sem botão pressionado
- ❌ Entra em Service Mode sozinho

**Código ORIGINAL (V4.4.4_A - FUNCIONAVA):**
```c
static uint8_t is_switch_pressed(void) {
    if(!boot_complete) return 0;
    
    uint8_t count = 0;
    for(uint8_t i = 0; i < 5; i++) {  /* 5 amostras */
        if(SW_PINR & (1 << SW_PIN)) count++;
        _delay_ms(20);
    }
    
    return (count == 5) ? 1 : 0;  /* Exige TODAS HIGH */
}
```

**Características:**
- ✅ 5 amostras consecutivas
- ✅ Exige unanimidade (todas HIGH)
- ✅ Mais robusto contra ruído

---

## 🎯 REQUISIÇÃO DE AJUDA

### **PROBLEMA 1: V4.4.9_A NÃO FUNCIONA (URGENTE)**

**Sintomas:**
- LED fica aceso direto após boot
- Main Track não funciona (ACC1 + F1/F2 não responde)
- Parece entrar em Service Mode sozinho

**Análise:**
- `is_switch_pressed()` simplificado de 5 para 3 amostras
- Ruído no PD0 (RXD do UART) faz detectar botão falsamente
- Entra em Service Mode sozinho após alguns segundos

**Solução tentada:**
- Reverter `is_switch_pressed()` para 5 amostras com unanimidade
- Usuário vai adicionar capacitor 100uF no hardware (ajuda, mas não resolve completamente)

**Perguntas:**
1. A reversão para 5 amostras resolve o problema?
2. Existe uma solução melhor que balance código vs robustez?
3. Podemos usar outro pino para o switch? (PD0 é RXD, pode ter ruído)

---

### **PROBLEMA 2: V4.4.9_B NÃO COMPILA (266 BYTES ACIMA)**

**Sintoma:**
- 2314 bytes (266 bytes acima do limite de 2048)

**Otimizações já aplicadas:**
- Removido efeito SOLDA (economizou ~28 bytes)
- Simplificado `cfg_def()` com loop/array
- `ack_visual()` como inline function
- Removido toggle LED em `check_switch()`
- Removido `cfg_ld()` e `start_effect()` de `check_switch()`
- Simplificado `check_switch()` para usar `uint8_t count`

**Efeitos atuais:**
- SODIO (0): Rampa de acendimento gradual
- FLUOR (1): 3 piscadas iniciais + flicker esporádico (COMPLEXO)
- RANDOM (2): Liga/desliga aleatório

**Perguntas:**
1. Podemos remover FLUOR (mais complexo, ~50-80 bytes)?
2. Podemos simplificar RANDOM (~10-15 bytes)?
3. Podemos remover Service Mode do modelo B (~100-150 bytes)?
4. Outras otimizações agressivas possíveis?

---

## 🔧 HARDWARE

**Pinos críticos:**
- **PD0 (RXD):** Switch S1 (pull-down 10K externo) - **PROBLEMA DE RUÍDO!**
- **PD1:** LED de status
- **PD2 (INT0):** Entrada DCC
- **PB0-PB7:** 8 saídas (lâmpadas)

**Características:**
- 50 placas já fabricadas (não pode mudar pinagem significativamente)
- Pull-down externo 10K no PD0
- Usuário vai testar capacitor 100uF para ajudar no filtro

---

## 📁 ESTRUTURA DO CÓDIGO

### **FUNÇÕES CRÍTICAS:**

**Service Mode:**
- `is_switch_pressed()`: Detecta botão (PROBLEMA ATUAL!)
- `check_service_mode()`: Verifica long-press e entra em Service Mode
- `dcc_service()`: Processa pacotes Service Mode (0x7C)

**Main Track:**
- `dcc_pkt()`: Processa pacotes Main Track (ACC + F1/F2)
- `process_output()` / `process_effects()`: Controla saídas

**EEPROM:**
- `cfg_def()`: Define valores default
- `cfg_ld()`: Carrega configuração
- `write_cv()`: Escreve CV (Service Mode)

---

## 🎯 OBJETIVOS FINAIS

1. **V4.4.9_A:** Corrigir `is_switch_pressed()` e testar na bancada
2. **V4.4.9_B:** Reduzir 266 bytes (remover FLUOR? Remover Service Mode?)
3. **Ambos:** Compilar dentro de 2048 bytes
4. **Ambos:** Funcionar perfeitamente na bancada

---

## ⚠️ RESTRIÇÕES IMPORTANTES

1. **Não alterar rotinas DCC principais** - funcionam perfeitamente
2. **Não alterar pinagem** - 50 placas já fabricadas
3. **Testar sempre** - metodologia: BASE primeiro, depois Service Mode
4. **Priorizar funcionalidade** - melhor não compilar que funcionar mal

---

## 📝 NOTAS TÉCNICAS

**Compilador:** AVR/GNU C Compiler 5.4.0  
**Otimização:** `-Os` (optimize for size)  
**Flags:** `-ffunction-sections -fdata-sections -Wl,--gc-sections`  
**IDE:** Microchip Studio (Atmel Studio)

**Técnicas já usadas:**
- Funções inline
- Remoção de efeitos não essenciais
- Simplificação de loops
- Remoção de código duplicado
- Uso de arrays para defaults

---

## 🤔 PERGUNTAS ESPECÍFICAS

1. **Para V4.4.9_A:**
   - 5 amostras são suficientes ou precisamos de mais?
   - Existe alternativa melhor que não aumente muito o código?
   - Podemos usar outro pino para o switch? (limitações de hardware)

2. **Para V4.4.9_B:**
   - Remover FLUOR economiza quanto? (~50-80 bytes estimados)
   - Remover Service Mode do modelo B é viável? (~100-150 bytes estimados)
   - Outras otimizações agressivas possíveis sem quebrar funcionalidade?

3. **Geral:**
   - Existem técnicas específicas para AVR/ATtiny que economizam código?
   - Podemos usar recursos do hardware (interrupts, timers) para reduzir código?
   - Existem bibliotecas AVR otimizadas que podemos usar?

---

## 📅 PRÓXIMOS PASSOS

1. ✅ Corrigir `is_switch_pressed()` no V4.4.9_A (5 amostras)
2. ⏳ Testar V4.4.9_A na bancada (com capacitor 100uF)
3. ⏳ Se funcionar, otimizar V4.4.9_B (266 bytes)
4. ⏳ Testar V4.4.9_B na bancada

---

**Documento criado em 11/01/2026**  
**CityFX Project - Resumo para Claude**  
**Versão:** V4.4.9_A corrigido (is_switch_pressed revertido para 5 amostras)
