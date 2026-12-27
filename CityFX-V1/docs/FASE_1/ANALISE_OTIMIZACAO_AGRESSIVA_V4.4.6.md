# ANÁLISE DE OTIMIZAÇÃO AGRESSIVA - V4.4.6
## V4.4.6_A: 70 bytes acima | V4.4.6_B: 288 bytes acima

---

## 📊 SITUAÇÃO ATUAL

- **V4.4.6_A:** 2118 bytes (70 bytes acima do limite de 2048)
- **V4.4.6_B:** 2336 bytes (288 bytes acima)
- **V4.5.6_A_BASE:** ✅ Funcionou perfeito (sem Service Mode)
- **V4.5.6_B_BASE:** ✅ Funcionou perfeito (sem Service Mode)

**CONCLUSÃO:** Service Mode está consumindo muito espaço. Precisamos otimizações mais agressivas.

---

## 🔍 ANÁLISE DETALHADA DO CÓDIGO V4.4.6_A

### ÁREAS IDENTIFICADAS PARA OTIMIZAÇÃO:

#### **1. FUNÇÃO `process_output()` - CHAMADA 8 VEZES (LOOP UNROLL)**
**Localização:** Linhas 346-353  
**Problema:** Função pequena chamada 8 vezes com overhead de chamada  
**Economia estimada:** 20-30 bytes

**Código ATUAL:**
```c
process_output(acc_addr, base_addr + 0, cmd, 0);
process_output(acc_addr, base_addr + 1, cmd, 1);
process_output(acc_addr, base_addr + 2, cmd, 2);
process_output(acc_addr, base_addr + 3, cmd, 3);
process_output(acc_addr, base_addr + 4, cmd, 4);
process_output(acc_addr, base_addr + 5, cmd, 5);
process_output(acc_addr, base_addr + 6, cmd, 6);
process_output(acc_addr, base_addr + 7, cmd, 7);
```

**Solução:** Inline direto no loop OU macro
```c
for(uint8_t i = 0; i < 8; i++) {
    if(acc_addr == base_addr + i) {
        if(cmd) {
            outputs_state |= (1 << i);
            if(out_mode[i] == MODE_PULSE) pulse_cnt[i] = pulse_time;
        } else {
            outputs_state &= ~(1 << i);
            pulse_cnt[i] = 0;
        }
    }
}
```

---

#### **2. FUNÇÃO `ack_visual()` - MACRO INLINE**
**Localização:** Linhas 202-209  
**Problema:** Função simples chamada poucas vezes, pode ser macro  
**Economia estimada:** 6-10 bytes

**Código ATUAL:**
```c
static void ack_visual(void) {
    for(uint8_t i = 0; i < 3; i++) {
        LED_ON();
        _delay_ms(80);
        LED_OFF();
        _delay_ms(80);
    }
}
```

**Solução:** Macro inline
```c
#define ack_visual() do { \
    LED_ON(); _delay_ms(80); LED_OFF(); _delay_ms(80); \
    LED_ON(); _delay_ms(80); LED_OFF(); _delay_ms(80); \
    LED_ON(); _delay_ms(80); LED_OFF(); _delay_ms(80); \
} while(0)
```

---

#### **3. FUNÇÃO `is_switch_pressed()` - DEBOUNCE SIMPLIFICADO**
**Localização:** Linhas 182-197  
**Problema:** Loop com 5 amostras + delays = muito código  
**Economia estimada:** 15-25 bytes

**Código ATUAL:**
```c
static uint8_t is_switch_pressed(void) {
    if(!boot_complete) return 0;
    uint8_t count = 0;
    for(uint8_t i = 0; i < DEBOUNCE_SAMPLES; i++) {
        if(SW_PINR & (1 << SW_PIN)) count++;
        _delay_ms(DEBOUNCE_DELAY_MS);
    }
    return (count == DEBOUNCE_SAMPLES) ? 1 : 0;
}
```

**Solução A:** Simplificar para 3 amostras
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

**Solução B:** Mais agressivo - 2 amostras
```c
static uint8_t is_switch_pressed(void) {
    if(!boot_complete || !(SW_PINR & (1<<SW_PIN))) return 0;
    _delay_ms(50);
    return (SW_PINR & (1<<SW_PIN)) ? 1 : 0;
}
```

---

#### **4. FUNÇÃO `check_service_mode()` - SIMPLIFICAR MÓDULO**
**Localização:** Linhas 249-290  
**Problema:** Uso de `press_time % 500` gera código de divisão  
**Economia estimada:** 10-15 bytes

**Código ATUAL:**
```c
if((press_time % 500) == 0) {
    LED_TOGGLE();
}
```

**Solução:** Contador fixo (sem módulo)
```c
uint8_t toggle_cnt = 0;
while(is_switch_pressed()) {
    wdt_reset();
    _delay_ms(PRESS_CHECK_MS);
    press_time += PRESS_CHECK_MS;
    
    toggle_cnt++;
    if(toggle_cnt >= 5) {
        toggle_cnt = 0;
        LED_TOGGLE();
    }
    // ...
}
```

---

#### **5. FUNÇÃO `write_cv()` - REMOVER CHAMADA `cfg_ld()`**
**Localização:** Linhas 214-225  
**Problema:** `cfg_ld()` é muito grande, recarrega tudo  
**Economia estimada:** 50-80 bytes (se remover)

**Análise:** `cfg_ld()` tem ~20 linhas e faz múltiplas leituras EEPROM.  
**Solução:** Recarregar só o CV específico ou remover recarga automática

**Opção 1:** Remover recarga (usuário recarrega depois)
```c
static void write_cv(uint16_t cv_num, uint8_t value) {
    if(cv_num < 513 || cv_num > 576) return;
    eew((uint8_t)(cv_num - 513), value);
    ack_visual();
}
```

**Opção 2:** Recarregar só CV específico (mais complexo)

---

#### **6. FUNÇÃO `cfg_def()` - CONSOLIDAR CHAMADAS EEPROM**
**Localização:** Linhas 133-151  
**Problema:** Múltiplas chamadas `eew()` individuais  
**Economia estimada:** 5-10 bytes

**Código ATUAL:**
```c
eew(CV_MODE + 0, MODE_ONOFF);
eew(CV_MODE + 1, MODE_PULSE);
eew(CV_MODE + 2, MODE_BLINK);
// ... 8 chamadas
```

**Solução:** Loop
```c
uint8_t def_modes[8] = {MODE_ONOFF, MODE_PULSE, MODE_BLINK, MODE_ONOFF, MODE_PULSE, MODE_BLINK, MODE_ONOFF, MODE_PULSE};
for(uint8_t i = 0; i < 8; i++) {
    eew(CV_MODE + i, def_modes[i]);
}
```

**OU melhor:** Array em Flash (PROGMEM) - economiza RAM

---

#### **7. REMOVER VARIÁVEL `blink_on` (INLINE)**
**Localização:** Linha 576  
**Problema:** Variável temporária desnecessária  
**Economia estimada:** 2-4 bytes

**Código ATUAL:**
```c
uint8_t blink_on = (blink_tmr < (pulse_time >> 1));
if(out_mode[i] == MODE_BLINK) {
    if(blink_on) outputs_hw |= (1 << i);
}
```

**Solução:** Inline direto
```c
if(out_mode[i] == MODE_BLINK) {
    if(blink_tmr < (pulse_time >> 1)) outputs_hw |= (1 << i);
} else {
    outputs_hw |= (1 << i);
}
```

---

#### **8. SIMPLIFICAR `check_service_mode()` - REMOVER FEEDBACK LED**
**Localização:** Linhas 262-265  
**Problema:** Toggle LED durante contagem consome espaço  
**Economia estimada:** 8-12 bytes (se remover)

**Solução:** Remover toggle, só feedback final

---

#### **9. SIMPLIFICAR SAÍDA DO SERVICE MODE**
**Localização:** Linhas 538-565  
**Problema:** Lógica complexa com múltiplos delays  
**Economia estimada:** 10-15 bytes

**Código ATUAL:**
```c
if(in_service_mode && is_switch_pressed()) {
    uint8_t exit_cnt = 0;
    while(is_switch_pressed() && exit_cnt < 20) {
        wdt_reset();
        _delay_ms(100);
        exit_cnt++;
        if((exit_cnt & 1) == 0) LED_TOGGLE();
    }
    if(exit_cnt >= 20) {
        in_service_mode = 0;
        LED_OFF();
        _delay_ms(200);
        LED_ON();
        _delay_ms(500);
        LED_OFF();
        while(is_switch_pressed()) {
            wdt_reset();
            _delay_ms(50);
        }
    }
}
```

**Solução:** Simplificar feedback
```c
if(in_service_mode && is_switch_pressed()) {
    uint8_t exit_cnt = 0;
    while(is_switch_pressed() && exit_cnt < 20) {
        wdt_reset();
        _delay_ms(100);
        exit_cnt++;
    }
    if(exit_cnt >= 20) {
        in_service_mode = 0;
        LED_OFF();
        while(is_switch_pressed()) {
            wdt_reset();
            _delay_ms(50);
        }
    }
}
```

---

## 📋 RESUMO DE OTIMIZAÇÕES SUGERIDAS (V4.4.6_A)

| # | Otimização | Economia | Risco | Prioridade |
|---|------------|----------|-------|------------|
| 1 | `process_output()` → loop inline | 20-30 bytes | ⚠️ BAIXO | 🔥 ALTA |
| 2 | `ack_visual()` → macro inline | 6-10 bytes | ⚠️ BAIXO | 🔥 ALTA |
| 3 | `is_switch_pressed()` → 3 amostras | 15-25 bytes | ⚠️ MÉDIO | 🔥 ALTA |
| 4 | `check_service_mode()` → contador fixo | 10-15 bytes | ⚠️ BAIXO | 🔥 ALTA |
| 5 | `write_cv()` → remover `cfg_ld()` | 50-80 bytes | ⚠️ MÉDIO | 🔥 CRÍTICA |
| 6 | `cfg_def()` → loop | 5-10 bytes | ⚠️ BAIXO | ⭐ MÉDIA |
| 7 | `blink_on` → inline | 2-4 bytes | ⚠️ BAIXO | ⭐ MÉDIA |
| 8 | Remover toggle LED (check_service) | 8-12 bytes | ⚠️ BAIXO | ⭐ MÉDIA |
| 9 | Simplificar saída Service Mode | 10-15 bytes | ⚠️ BAIXO | ⭐ MÉDIA |

**TOTAL ESTIMADO:** 126-201 bytes

---

## 🎯 PRIORIDADE DE APLICAÇÃO (V4.4.6_A - 70 bytes)

### **FASE 1 (CRÍTICA - mínimo 70 bytes):**
1. ✅ #5: Remover `cfg_ld()` de `write_cv()` - **50-80 bytes**
2. ✅ #1: `process_output()` → loop inline - **20-30 bytes**
3. ✅ #3: `is_switch_pressed()` → 3 amostras - **15-25 bytes**

**Total Fase 1:** 85-135 bytes (SUFICIENTE!)

### **FASE 2 (se necessário):**
4. ✅ #2: `ack_visual()` → macro - **6-10 bytes**
5. ✅ #4: Contador fixo - **10-15 bytes**
6. ✅ #9: Simplificar saída - **10-15 bytes**

---

## ⚠️ NOTA SOBRE `write_cv()` e `cfg_ld()`

**Problema:** `write_cv()` chama `cfg_ld()` que recarrega TODA a configuração.

**Solução A (RECOMENDADA):** Remover `cfg_ld()` de `write_cv()`
- Usuário precisa fazer reset ou recarregar config manualmente
- **Economia:** 50-80 bytes
- **Impacto:** Config não atualiza imediatamente após gravar CV

**Solução B:** Recarregar só CV específico
- Mais complexo, menor economia
- **Economia:** 20-30 bytes

---

## 🔧 APLICAÇÃO PARA V4.4.6_B

Mesmas otimizações + otimizações específicas do Modelo B (efeitos mais complexos).

**Economia adicional estimada:** +50-100 bytes (devido aos efeitos)

---

**AGUARDANDO APROVAÇÃO PARA APLICAR AS OTIMIZAÇÕES!**

*Documento criado em 11/01/2026*  
*CityFX Project - Otimização Agressiva V4.4.6*
