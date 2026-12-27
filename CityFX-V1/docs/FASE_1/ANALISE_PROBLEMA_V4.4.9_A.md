# ANÁLISE DO PROBLEMA V4.4.9_A
## Modelo A: LED fica aceso direto, Main Track não funciona

---

## 📊 PROBLEMAS REPORTADOS

### **1. LED FICA ACESO DIRETO (sem apagar)**
- Boot: LED piscou uma vez ✅ (correto)
- Depois de um tempo: LED ficou **ACESO DIRETO** ❌ (problema!)
- Não apaga mais

### **2. MAIN TRACK NÃO FUNCIONA**
- ACC1 + F1/F2: **NÃO FUNCIONOU** ❌
- Testado antes e depois do LED acender
- V4.5.0_A (BASE) funciona perfeitamente ✅

### **3. PROGRAM TRACK**
- CV513 = 1: LED acendeu sem piscar
- Ficou um pouco e apagou
- Depois voltou ao Main e não funcionou

---

## 🔍 ANÁLISE DO CÓDIGO V4.4.9_A

### **PROBLEMA 1: `is_switch_pressed()` pode estar ativando sozinho**

**Código ATUAL:**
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

**Problema:** Com apenas 3 amostras, ruído no PD0 (RXD) pode fazer a função retornar 1 mesmo sem botão pressionado!

**Razão:** PD0 é RXD do UART, pode ter ruído do DCC ou flutuações.

---

### **PROBLEMA 2: `check_service_mode()` pode estar entrando sozinho**

**Código ATUAL:**
```c
static void check_service_mode(void) {
    if(!is_switch_pressed()) return;
    
    uint16_t press_time = 0;
    
    while(is_switch_pressed()) {
        wdt_reset();
        _delay_ms(PRESS_CHECK_MS);
        press_time += PRESS_CHECK_MS;
        
        if(press_time >= LONG_PRESS_MS) {
            in_service_mode = 1;
            LED_ON();  /* ⚠️ PROBLEMA: LED fica ON e não apaga! */
            
            while(is_switch_pressed()) {
                wdt_reset();
                _delay_ms(50);
            }
            
            ack_visual();
            return;
        }
    }
    
    LED_OFF();
}
```

**Problemas:**
1. Se `is_switch_pressed()` retornar 1 por ruído, entra no while
2. Se o ruído persistir, `press_time` aumenta
3. Eventualmente atinge `LONG_PRESS_MS` e entra em Service Mode
4. LED fica ON e não apaga mais

---

### **PROBLEMA 3: MAIN TRACK não funciona quando em Service Mode**

**Código no main loop:**
```c
if(pkt_ok) {
    if(in_service_mode) {
        dcc_service();  /* ⚠️ Se em Service Mode, só processa Service Mode! */
    } else {
        dcc_pkt();      /* Main Track só funciona se NÃO estiver em Service Mode */
    }
    pkt_ok = 0;
}
```

**Problema:** Se entrou em Service Mode por erro, Main Track nunca funciona!

---

## 💡 ANÁLISE COMPARATIVA: V4.5.0_A (BASE) vs V4.4.9_A

### **V4.5.0_A (BASE - FUNCIONA):**
- ❌ NÃO tem Service Mode
- ❌ NÃO tem `check_service_mode()`
- ❌ NÃO tem `is_switch_pressed()`
- ✅ Main Track funciona sempre

### **V4.4.9_A (NÃO FUNCIONA):**
- ✅ TEM Service Mode
- ✅ TEM `check_service_mode()` chamada no main loop
- ✅ TEM `is_switch_pressed()` com apenas 3 amostras
- ❌ Main Track não funciona (entra em Service Mode sozinho)

---

## 🎯 CONCLUSÃO

**O problema é que `is_switch_pressed()` está retornando 1 por ruído no PD0 (RXD), fazendo o código entrar em Service Mode sozinho!**

**Quando está em Service Mode:**
- LED fica ON (definido em `check_service_mode()`)
- Main Track não funciona (só processa `dcc_service()`)
- Não sai do Service Mode porque não tem como detectar corretamente

---

## 🔧 SOLUÇÕES SUGERIDAS

### **SOLUÇÃO 1: MELHORAR `is_switch_pressed()` - DEBOUNCE MAIS RIGOROSO**
**Ação:** Voltar para 5 amostras OU aumentar delay entre amostras

**Código NOVO:**
```c
static uint8_t is_switch_pressed(void) {
    if(!boot_complete) return 0;
    
    /* Verificação inicial */
    if(!(SW_PINR & (1<<SW_PIN))) return 0;
    
    /* Debounce rigoroso: 5 amostras */
    uint8_t count = 0;
    for(uint8_t i = 0; i < 5; i++) {
        _delay_ms(40);  /* Aumentar delay */
        if(SW_PINR & (1<<SW_PIN)) count++;
        else return 0;  /* Se qualquer leitura for LOW, não está pressionado */
    }
    
    /* Exige TODAS as leituras HIGH */
    return (count == 5) ? 1 : 0;
}
```

---

### **SOLUÇÃO 2: ADICIONAR VERIFICAÇÃO NO MAIN LOOP**
**Ação:** Só chamar `check_service_mode()` se realmente necessário, e com proteção extra

---

### **SOLUÇÃO 3: REMOVER Service Mode DO MODELO A**
**Ação:** Se Service Mode está causando problemas, remover completamente

---

### **SOLUÇÃO 4: USAR HARDWARE (Capacitor 100uF)**
**O usuário vai testar:** Capacitor 100uF em paralelo com pull-down 10K
- Ajuda a filtrar ruído
- Mas o problema também precisa ser resolvido no software

---

## ⚠️ RECOMENDAÇÃO

**ANTES de fazer V4.4.10_B, PRECISAMOS CORRIGIR V4.4.9_A!**

**Ações:**
1. ✅ Melhorar `is_switch_pressed()` - debounce mais rigoroso
2. ✅ Adicionar proteções extras
3. ✅ Testar com capacitor
4. ✅ Se não funcionar, considerar remover Service Mode do modelo A

---

**Documento criado em 11/01/2026**  
**CityFX Project - Análise Problema V4.4.9_A**
