# ANÁLISE: MAIN TRACK NÃO FUNCIONA - V4.4.9_A
## Comparação com V4.5_A_BASE que funciona

---

## 📊 PROBLEMA REPORTADO

### **SINTOMAS:**
1. ❌ **Main Track:** ACC1 a ACC8 + F1/F2 **NÃO FUNCIONAM**
2. ❌ **LED fica aceso** - depois de várias tentativas
3. ✅ **Switch funciona** - apertou switch, LED piscou e apagou
4. ❌ **Program Track:** Só envia energia quando dá ENTER (normal, usuário não sabia)

### **COMPARAÇÃO:**
- ✅ **V4.5_A_BASE:** Main Track funciona perfeitamente
- ❌ **V4.4.9_A:** Main Track NÃO funciona

---

## 🔍 ANÁLISE DO CÓDIGO

### **V4.5_A_BASE (FUNCIONA):**

**Main Loop:**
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
- ❌ NÃO tem `in_service_mode`
- ❌ NÃO tem condição `if(in_service_mode)`
- ✅ Main Track processa **SEMPRE**

---

### **V4.4.9_A (NÃO FUNCIONA):**

**Main Loop:**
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
            dcc_pkt();      /* ⚠️ Main Track só funciona se NÃO estiver em Service Mode */
        }
        pkt_ok = 0;
    }
    
    /* Verifica se sai do Service Mode */
    if(in_service_mode && is_switch_pressed()) {
        /* ... código de saída ... */
    }
    
    /* Processamento de tick - só no modo normal */
    if(!in_service_mode && tick) {
        /* ... efeitos ... */
    }
}
```

**PROBLEMAS IDENTIFICADOS:**

1. **`check_service_mode()` é chamado TODA iteração** se `!in_service_mode`
   - Mesmo com 5 amostras, se houver ruído persistente, pode entrar em Service Mode
   - Uma vez em Service Mode, Main Track não funciona

2. **Se `in_service_mode = 1`, Main Track NÃO processa**
   - `dcc_pkt()` nunca é chamado
   - Saídas não respondem

3. **Saída do Service Mode depende de `is_switch_pressed()`**
   - Se `is_switch_pressed()` não funcionar corretamente, não sai do Service Mode

---

## ⚠️ HIPÓTESE

**O código pode estar entrando em Service Mode sozinho (mesmo com 5 amostras) e não conseguindo sair!**

**Possíveis causas:**
1. Ruído no PD0 faz `is_switch_pressed()` retornar 1 falsamente (mesmo com 5 amostras)
2. `check_service_mode()` detecta como long-press e entra em Service Mode
3. Uma vez em Service Mode, `in_service_mode = 1`
4. Main Track não funciona (só processa `dcc_service()`)
5. Para sair, precisa apertar o switch novamente (6 segundos)
6. Se `is_switch_pressed()` ainda tiver problemas, não sai do Service Mode

---

## 💡 SOLUÇÕES SUGERIDAS

### **SOLUÇÃO 1: ADICIONAR TIMEOUT NO SERVICE MODE**
**Ação:** Se estiver em Service Mode sem receber pacotes Service Mode por X segundos, sair automaticamente

```c
static uint16_t service_mode_timeout = 0;

if(in_service_mode) {
    service_mode_timeout++;
    if(service_mode_timeout >= 60000) {  /* 60 segundos sem pacotes */
        in_service_mode = 0;
        LED_OFF();
        service_mode_timeout = 0;
    }
}
```

---

### **SOLUÇÃO 2: NÃO CHAMAR `check_service_mode()` A CADA ITERAÇÃO**
**Ação:** Só verificar switch periodicamente (ex: a cada 100 iterações)

```c
static uint8_t switch_check_cnt = 0;

if(!in_service_mode && (++switch_check_cnt >= 100)) {
    switch_check_cnt = 0;
    check_service_mode();
}
```

---

### **SOLUÇÃO 3: ADICIONAR FLAG DE "SERVICE MODE ATIVO"**
**Ação:** Só entrar em Service Mode se realmente receber pacotes Service Mode

```c
static uint8_t service_mode_active = 0;

/* No dcc_service(): */
static void dcc_service(void) {
    /* Se recebeu pacote Service Mode válido */
    service_mode_active = 1;
    /* ... processa CV ... */
}

/* No main loop: */
if(in_service_mode && !service_mode_active) {
    /* Não recebeu pacotes Service Mode - sai automaticamente */
    in_service_mode = 0;
    LED_OFF();
}
```

---

### **SOLUÇÃO 4: REMOVER SERVICE MODE TEMPORARIAMENTE (TESTE)**
**Ação:** Comentar `check_service_mode()` e lógica de Service Mode para testar se Main Track funciona

**Código de teste:**
```c
for(;;) {
    wdt_reset();
    
    /* TEMPORÁRIO: Comentar Service Mode para teste */
    /*
    if(!in_service_mode) {
        check_service_mode();
    }
    */
    
    if(pkt_ok) {
        dcc_pkt();  /* SEMPRE processa Main Track */
        pkt_ok = 0;
    }
    
    /* ... resto ... */
}
```

**Se Main Track funcionar assim, o problema é a lógica do Service Mode!**

---

## 🎯 RECOMENDAÇÃO IMEDIATA

**TESTE 1: Remover Service Mode temporariamente**

1. Comentar `check_service_mode()` no main loop
2. Comentar lógica de saída do Service Mode
3. Sempre chamar `dcc_pkt()` (não `dcc_service()`)
4. Testar na bancada

**Se funcionar:** O problema é a lógica do Service Mode  
**Se não funcionar:** O problema é outro (DCC, hardware, etc)

---

**Documento criado em 11/01/2026**  
**CityFX Project - Análise Main Track V4.4.9_A**
