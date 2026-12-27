# ANÁLISE V4.4.8_B - SERVICE MODE
## Modelo B: 260 bytes acima (era 288, foi para 304, agora 260)

---

## 🔍 ANÁLISE DO PROBLEMA

O usuário reportou que mesmo removendo o efeito SOLDA, o modelo B ainda está com 260 bytes acima (era 288, foi para 304, agora 260). Isso sugere que:

1. ✅ Remover SOLDA ajudou (288 → 260 = -28 bytes)
2. ❌ Ainda está 260 bytes acima do limite
3. ⚠️ O usuário suspeita de erro no bloco Service Mode

---

## 📊 COMPARAÇÃO: V4.4.8_B vs V4.5_B_BASE

### **V4.5_B_BASE (sem Service Mode):**
- ✅ Funciona perfeitamente
- ✅ Cabe nos 2KB
- Sem código de Service Mode

### **V4.4.8_B (com Service Mode):**
- ❌ 260 bytes acima
- Tem código de Service Mode

**Diferença:** Service Mode + otimizações = ~260 bytes

---

## 🔎 ANÁLISE DO SERVICE MODE NO MODELO B

### **Funções Service Mode no V4.4.8_B:**
1. `check_switch()` - ~90 linhas
2. `dcc_service()` - ~25 linhas
3. `ack_visual()` - função inline (~3 linhas)
4. Variáveis: `in_service_mode`

### **Problemas Identificados:**

#### **1. `check_switch()` está MUITO COMPLEXA**
**Localização:** Linhas 503-551 (49 linhas!)

**Código ATUAL:**
```c
static void check_switch(void) {
    if(!(PIND & (1 << SW_PIN))) return;
    
    _delay_ms(50);
    if(!(PIND & (1 << SW_PIN))) return;
    
    _delay_ms(50);
    if(!(PIND & (1 << SW_PIN))) return;
    
    uint16_t press_time = 0;
    
    while(PIND & (1 << SW_PIN)) {
        _delay_ms(100);
        wdt_reset();
        
        press_time += 100;
        
        if(press_time >= 6000) break;
    }
    
    if(press_time >= 6000) {
        in_service_mode = !in_service_mode;
        
        if(in_service_mode) {
            LED_ON();
        } else {
            LED_OFF();
            cfg_ld();  /* ⚠️ PROBLEMA: chama cfg_ld() que é GRANDE! */
            if(outputs_on) {
                for(uint8_t i = 0; i < 8; i++) {
                    start_effect(i);
                }
            }
        }
        
        while(PIND & (1 << SW_PIN)) {
            wdt_reset();
            _delay_ms(10);
        }
        _delay_ms(100);
        
    } else {
        if(in_service_mode) {
            LED_ON();
        } else {
            LED_OFF();
        }
    }
}
```

**Problemas:**
1. ⚠️ **`cfg_ld()` dentro de `check_switch()`** - `cfg_ld()` é grande (~30 linhas)
2. ⚠️ **Loop `start_effect()` dentro de `check_switch()`** - código adicional
3. ⚠️ **Lógica duplicada** - `if/else` no final pode ser simplificado
4. ⚠️ **`uint16_t press_time`** - poderia ser `uint8_t count` (0-60)

---

## 💡 SUGESTÕES DE OTIMIZAÇÃO

### **SUGESTÃO 1: Remover `cfg_ld()` de `check_switch()`**
**Como no modelo A:**
- `cfg_ld()` só no boot e após gravar CV (se necessário)
- Não recarrega após sair do Service Mode
- Usuário faz reset se necessário

**Economia:** 30-50 bytes (tamanho de `cfg_ld()`)

### **SUGESTÃO 2: Simplificar `check_switch()`**
**Código NOVO:**
```c
static void check_switch(void) {
    if(!(PIND & (1 << SW_PIN))) return;
    _delay_ms(50);
    if(!(PIND & (1 << SW_PIN))) return;
    _delay_ms(50);
    if(!(PIND & (1 << SW_PIN))) return;
    
    uint8_t count = 0;
    while(PIND & (1 << SW_PIN) && count < 60) {
        _delay_ms(100);
        wdt_reset();
        count++;
    }
    
    if(count >= 60) {
        in_service_mode = !in_service_mode;
        if(in_service_mode) {
            LED_ON();
        } else {
            LED_OFF();
            /* REMOVIDO: cfg_ld() e start_effect() */
        }
        while(PIND & (1 << SW_PIN)) {
            wdt_reset();
            _delay_ms(10);
        }
        _delay_ms(100);
    } else {
        if(in_service_mode) LED_ON();
        else LED_OFF();
    }
}
```

**Economia:** 40-70 bytes

### **SUGESTÃO 3: Simplificar ainda mais o else final**
**Economia:** 5-10 bytes

---

## 📋 RESUMO DE OTIMIZAÇÕES PARA V4.4.9_B

1. ✅ **Remover `cfg_ld()` de `check_switch()`** - 30-50 bytes
2. ✅ **Remover loop `start_effect()` de `check_switch()`** - 10-15 bytes
3. ✅ **Simplificar `check_switch()` - uint8_t count em vez de uint16_t** - 5-10 bytes
4. ✅ **Simplificar else final** - 5-10 bytes

**Total estimado:** 50-85 bytes

**Nota:** Ainda faltaria ~175 bytes, mas seria um bom começo. Outras otimizações podem ser necessárias nos efeitos.

---

**Documento criado em 11/01/2026**  
**CityFX Project - Análise Service Mode V4.4.8_B**
