# PROBLEMA: MAIN TRACK NÃO FUNCIONA - V4.4.9_A
## ACC1-F1/F2 não respondem no Main Track

---

## 📊 CLARIFICAÇÃO

**O usuário esclareceu:**
- ✅ Service Mode não tem energia nas saídas (NORMAL - só pulso ao gravar CV)
- ❌ **Main Track não responde aos comandos DCC** (ACC1-F1/F2)
- ✅ V4.5_A_BASE funciona perfeitamente no Main Track

**Problema real:** O código não está processando os pacotes DCC do Main Track!

---

## 🔍 POSSÍVEIS CAUSAS

1. **`check_service_mode()` bloqueando recepção DCC**
   - Chamada a cada iteração se `!in_service_mode`
   - Usa `_delay_ms()` que pode bloquear recepção
   - `is_switch_pressed()` usa `_delay_ms(40)` 5 vezes = 200ms!

2. **ISR INT0 quebrado**
   - Comparar código ISR INT0 com V4.5_A_BASE

3. **`dcc_pkt()` quebrado**
   - Comparar código `dcc_pkt()` com V4.5_A_BASE

4. **Main loop bloqueando**
   - `check_service_mode()` pode estar ocupando muito tempo

---

## ⚠️ PROBLEMA CRÍTICO IDENTIFICADO

**`check_service_mode()` é chamado TODA iteração se `!in_service_mode`!**

```c
for(;;) {
    wdt_reset();
    
    if(!in_service_mode) {
        check_service_mode();  /* ⚠️ PROBLEMA: chamada TODA iteração! */
    }
    
    if(pkt_ok) {
        if(in_service_mode) {
            dcc_service();
        } else {
            dcc_pkt();
        }
        pkt_ok = 0;
    }
}
```

**Dentro de `check_service_mode()`:**
```c
static void check_service_mode(void) {
    if(!is_switch_pressed()) return;  /* ⚠️ is_switch_pressed() usa _delay_ms(40) 5 vezes! */
    
    /* ... mais código ... */
}
```

**Dentro de `is_switch_pressed()`:**
```c
static uint8_t is_switch_pressed(void) {
    if(!boot_complete) return 0;
    
    uint8_t count = 0;
    for(uint8_t i = 0; i < 5; i++) {
        if(SW_PINR & (1 << SW_PIN)) {
            count++;
        } else {
            return 0;
        }
        _delay_ms(40);  /* ⚠️ 5 x 40ms = 200ms de delay! */
    }
    
    return (count == 5) ? 1 : 0;
}
```

**PROBLEMA:** `check_service_mode()` é chamado TODA iteração, e `is_switch_pressed()` usa 200ms de `_delay_ms()`!

**Isso bloqueia o processamento de `pkt_ok` por 200ms a cada iteração!**

---

## 💡 SOLUÇÃO

**NÃO chamar `check_service_mode()` a cada iteração!**

**Opção 1:** Só verificar switch periodicamente
```c
static uint8_t switch_check_cnt = 0;

if(!in_service_mode && (++switch_check_cnt >= 50)) {
    switch_check_cnt = 0;
    check_service_mode();
}
```

**Opção 2:** Verificar switch ANTES de processar DCC
```c
if(pkt_ok) {
    /* Processa DCC PRIMEIRO */
    if(in_service_mode) {
        dcc_service();
    } else {
        dcc_pkt();
    }
    pkt_ok = 0;
}

/* Verifica switch DEPOIS (se não está em Service Mode) */
if(!in_service_mode) {
    check_service_mode();
}
```

**Opção 3:** Remover `check_service_mode()` temporariamente para teste

---

## 📋 PRÓXIMOS PASSOS

1. Comparar código completo do main loop
2. Testar removendo `check_service_mode()` temporariamente
3. Se funcionar, otimizar `check_service_mode()` para não bloquear

---

**Documento criado em 11/01/2026**  
**CityFX Project - Problema Main Track V4.4.9_A**
