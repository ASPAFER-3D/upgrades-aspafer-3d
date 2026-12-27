# PROBLEMA V4.4.9_A - ANÁLISE DETALHADA
## LED fica aceso, Main Track não funciona

---

## 📊 PROBLEMAS REPORTADOS

### **1. LED FICA ACESO DIRETO (sem apagar)**
- ✅ Boot: LED piscou uma vez (correto)
- ❌ Depois: LED ficou **ACESO DIRETO** sem apagar

### **2. MAIN TRACK NÃO FUNCIONA**
- ❌ ACC1 + F1/F2: **NÃO FUNCIONOU**
- ❌ Testado antes e depois do LED acender
- ✅ V4.5.0_A (BASE) funciona perfeitamente

### **3. PROGRAM TRACK**
- CV513 = 1: LED acendeu sem piscar, ficou um pouco e apagou

---

## 🔍 ANÁLISE DO CÓDIGO

### **COMPARAÇÃO: V4.5_A_BASE (FUNCIONA) vs V4.4.9_A (NÃO FUNCIONA)**

#### **V4.5_A_BASE (FUNCIONA):**
```c
for(;;) {
    wdt_reset();
    
    if(pkt_ok) {
        dcc_pkt();  /* ⚠️ SEMPRE processa Main Track */
        pkt_ok = 0;
    }
    
    if(tick) {
        /* ... processamento de efeitos ... */
    }
}
```

**Características:**
- ❌ NÃO tem `check_service_mode()`
- ❌ NÃO tem `is_switch_pressed()`
- ❌ NÃO tem `in_service_mode`
- ✅ Main Track funciona **SEMPRE**

---

#### **V4.4.9_A (NÃO FUNCIONA):**
```c
for(;;) {
    wdt_reset();
    
    if(!in_service_mode) {
        check_service_mode();  /* ⚠️ PROBLEMA: chamada toda iteração! */
    }
    
    if(pkt_ok) {
        if(in_service_mode) {
            dcc_service();  /* ⚠️ Se em Service Mode, Main Track NÃO funciona! */
        } else {
            dcc_pkt();
        }
        pkt_ok = 0;
    }
    
    /* ... resto ... */
}
```

**Características:**
- ✅ TEM `check_service_mode()` - chamada TODA iteração se não está em Service Mode
- ✅ TEM `is_switch_pressed()` - apenas 3 amostras (SIMPLIFICADO DEMAIS!)
- ✅ TEM `in_service_mode` - quando = 1, Main Track NÃO funciona

---

## ⚠️ PROBLEMA IDENTIFICADO

### **PROBLEMA CRÍTICO: `is_switch_pressed()` está retornando 1 por ruído!**

**Código ATUAL (V4.4.9_A):**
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

**Problema:**
1. PD0 é RXD do UART - **pode ter ruído do DCC ou flutuações**
2. Apenas **3 amostras** não são suficientes
3. Ruído pode fazer as 3 leituras retornarem HIGH
4. Função retorna 1 **mesmo sem botão pressionado**
5. `check_service_mode()` entra no `while`
6. Ruído persistente faz `press_time` aumentar
7. Eventualmente atinge `LONG_PRESS_MS` (6 segundos)
8. Entra em Service Mode **SOZINHO**
9. LED fica ON (definido em `check_service_mode()`)
10. Main Track não funciona (só processa `dcc_service()`)

---

## 🔍 COMPARAÇÃO: V4.4.4_A vs V4.4.9_A

### **V4.4.4_A (versão original - tinha 5 amostras):**
```c
static uint8_t is_switch_pressed(void) {
    if(!boot_complete) return 0;
    
    uint8_t count = 0;
    for(uint8_t i = 0; i < DEBOUNCE_SAMPLES; i++) {  /* 5 amostras */
        if(SW_PINR & (1 << SW_PIN)) count++;
        _delay_ms(DEBOUNCE_DELAY_MS);  /* 20ms */
    }
    
    return (count == DEBOUNCE_SAMPLES) ? 1 : 0;  /* Exige TODAS HIGH */
}
```

**Características:**
- ✅ 5 amostras
- ✅ Exige TODAS as leituras HIGH (unanimidade)
- ✅ Mais robusto contra ruído

### **V4.4.9_A (simplificado - apenas 3 amostras):**
```c
static uint8_t is_switch_pressed(void) {
    if(!boot_complete) return 0;
    if(!(SW_PINR & (1<<SW_PIN))) return 0;
    _delay_ms(30);
    if(!(SW_PINR & (1<<SW_PIN))) return 0;
    _delay_ms(30);
    return (SW_PINR & (1<<SW_PIN)) ? 1 : 0;
}
```

**Problema:**
- ❌ Apenas 3 amostras
- ❌ Não exige unanimidade (retorna 1 se última leitura for HIGH)
- ❌ MENOS robusto contra ruído

---

## 💡 SOLUÇÕES SUGERIDAS

### **SOLUÇÃO 1: VOLTAR PARA 5 AMOSTRAS (RECOMENDADA)**
**Ação:** Reverter `is_switch_pressed()` para usar 5 amostras com unanimidade

**Código NOVO:**
```c
static uint8_t is_switch_pressed(void) {
    if(!boot_complete) return 0;
    
    uint8_t count = 0;
    for(uint8_t i = 0; i < 5; i++) {
        if(SW_PINR & (1 << SW_PIN)) count++;
        else return 0;  /* ⚠️ Se qualquer leitura for LOW, retorna 0 imediatamente */
        _delay_ms(40);  /* Aumentar delay entre leituras */
    }
    
    return (count == 5) ? 1 : 0;  /* Exige TODAS as 5 leituras HIGH */
}
```

**Economia:** 0 bytes (mesmo tamanho ou maior)
**Razão:** A otimização de 5 para 3 amostras foi **EXAGERADA** e quebrou a funcionalidade!

---

### **SOLUÇÃO 2: ADICIONAR PROTEÇÃO EXTRA NO MAIN LOOP**
**Ação:** Não chamar `check_service_mode()` a cada iteração

**Código NOVO:**
```c
static uint8_t last_switch_check = 0;

for(;;) {
    wdt_reset();
    
    /* Só verifica switch a cada N iterações */
    if(!in_service_mode && (++last_switch_check >= 10)) {
        last_switch_check = 0;
        check_service_mode();
    }
    
    /* ... resto ... */
}
```

---

### **SOLUÇÃO 3: USAR CAPACITOR 100uF (HARDWARE)**
**O usuário vai testar:** Capacitor 100uF em paralelo com pull-down 10K
- Ajuda a filtrar ruído
- Mas o problema também precisa ser resolvido no software

---

### **SOLUÇÃO 4: REMOVER SERVICE MODE (TEMPORÁRIO)**
**Ação:** Se não conseguir resolver, remover Service Mode e usar só Program Track

---

## 🎯 CONCLUSÃO

**O problema é que simplificamos DEMAIS o `is_switch_pressed()`!**

**A otimização de 5 para 3 amostras foi EXAGERADA e quebrou a funcionalidade.**

**Solução: REVERTER para 5 amostras ou até mais rigoroso!**

---

## 📋 AÇÃO RECOMENDADA

**ANTES de fazer V4.4.10_B, PRECISAMOS CORRIGIR V4.4.9_A!**

1. ✅ Reverter `is_switch_pressed()` para 5 amostras (ou mais)
2. ✅ Testar com capacitor 100uF
3. ✅ Se ainda não funcionar, considerar remover Service Mode

---

**Documento criado em 11/01/2026**  
**CityFX Project - Problema V4.4.9_A**
