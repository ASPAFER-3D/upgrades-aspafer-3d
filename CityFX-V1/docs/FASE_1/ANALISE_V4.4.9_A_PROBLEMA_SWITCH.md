# ANÁLISE V4.4.9_A - PROBLEMA NO SWITCH
## LED fica aceso, Main Track não funciona

---

## 📊 RESUMO DO PROBLEMA

### **TESTES REALIZADOS:**
1. ✅ **Compilação:** 1948 bytes (95,1% Full) - **PERFEITO!**
2. ❌ **Teste bancada:**
   - Boot: LED piscou 1 vez ✅ (correto)
   - Depois: LED ficou **ACESO DIRETO** ❌ (problema!)
   - Main Track: ACC1 + F1/F2 **NÃO FUNCIONOU** ❌
   - Program Track: CV513 = 1 (funcionou, mas LED acendeu)

### **COMPARAÇÃO:**
- ✅ **V4.5.0_A (BASE):** Funciona perfeitamente
- ❌ **V4.4.9_A:** LED aceso, Main Track não funciona

---

## 🔍 CAUSA RAIZ

### **PROBLEMA: `is_switch_pressed()` SIMPLIFICADO DEMAIS!**

**V4.4.4_A (original - FUNCIONAVA):**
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
- ✅ 5 amostras consecutivas
- ✅ Exige **UNANIMIDADE** (todas HIGH)
- ✅ Mais robusto contra ruído no PD0

**V4.4.9_A (simplificado - NÃO FUNCIONA):**
```c
static uint8_t is_switch_pressed(void) {
    if(!boot_complete) return 0;
    if(!(SW_PINR & (1<<SW_PIN))) return 0;  /* 1ª leitura */
    _delay_ms(30);
    if(!(SW_PINR & (1<<SW_PIN))) return 0;  /* 2ª leitura */
    _delay_ms(30);
    return (SW_PINR & (1<<SW_PIN)) ? 1 : 0;  /* 3ª leitura - PROBLEMA! */
}
```

**Problemas:**
- ❌ Apenas 3 amostras (insuficiente para PD0/RXD)
- ❌ Não exige unanimidade (retorna 1 se última leitura for HIGH)
- ❌ Ruído no PD0 faz retornar 1 sem botão pressionado

---

## ⚠️ O QUE ACONTECE

1. **PD0 é RXD do UART** - pode ter ruído do DCC ou flutuações
2. **Ruído faz `is_switch_pressed()` retornar 1** (falsamente)
3. **`check_service_mode()` entra no `while`**
4. **Ruído persistente faz `press_time` aumentar**
5. **Eventualmente atinge `LONG_PRESS_MS` (6 segundos)**
6. **Entra em Service Mode SOZINHO**
7. **LED fica ON** (definido em `check_service_mode()`)
8. **Main Track NÃO funciona** (só processa `dcc_service()`)

---

## 💡 SOLUÇÃO

### **REVERTER `is_switch_pressed()` PARA 5 AMOSTRAS**

**Código CORRETO:**
```c
static uint8_t is_switch_pressed(void) {
    if(!boot_complete) return 0;
    
    uint8_t count = 0;
    for(uint8_t i = 0; i < 5; i++) {
        if(SW_PINR & (1 << SW_PIN)) {
            count++;
        } else {
            return 0;  /* ⚠️ Se qualquer leitura for LOW, retorna 0 IMEDIATAMENTE */
        }
        _delay_ms(40);  /* Aumentar delay entre leituras */
    }
    
    return (count == 5) ? 1 : 0;  /* Exige TODAS as 5 leituras HIGH */
}
```

**Melhorias:**
1. ✅ 5 amostras (como original)
2. ✅ Retorna 0 imediatamente se qualquer leitura for LOW
3. ✅ Aumenta delay entre leituras (40ms em vez de 30ms)
4. ✅ Exige unanimidade (todas HIGH)

**Economia:** 0 bytes (mesmo tamanho ou maior)
**Razão:** A otimização de 5 para 3 amostras foi **EXAGERADA** e quebrou a funcionalidade!

---

## 📋 CONCLUSÃO

**A otimização de `is_switch_pressed()` foi EXAGERADA!**

**Solução:** REVERTER para 5 amostras ou mais rigoroso.

**Ação:** NÃO fazer V4.4.10_B ainda - corrigir V4.4.9_A primeiro!

---

**Documento criado em 11/01/2026**  
**CityFX Project - Análise Problema V4.4.9_A**
