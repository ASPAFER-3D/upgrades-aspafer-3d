# ANÁLISE DE OTIMIZAÇÃO - V4.7.0_A e V4.7.0_B

## 📋 ARQUIVOS ANALISADOS
- `CityFX_V4.7.0_A_POM_ATtiny2313A.c` (589 linhas)
- `CityFX_V4.7.0_B_POM_ATtiny2313A.c` (ainda não lido completamente)

---

## 🔍 OPORTUNIDADES DE OTIMIZAÇÃO IDENTIFICADAS

### **1. NOMES DE FUNÇÕES E VARIÁVEIS (PODE ECONOMIZAR ~50-100 bytes)**

**Funções que podem ser encurtadas:**
- `ee_read()` → `er()` (3 bytes por chamada)
- `ee_write()` → `ew()` (3 bytes por chamada)
- `cfg_def()` → `cd()` (3 bytes por chamada)
- `cfg_load()` → `cl()` (3 bytes por chamada)
- `ack_visual()` → `av()` (3 bytes por chamada)
- `save_state()` → `sv()` (3 bytes por chamada)
- `process_output()` → `po()` (3 bytes por chamada)
- `process_pom()` → `pp()` (3 bytes por chamada)
- `apply_cv_change()` → `ac()` (3 bytes por chamada)
- `dcc_pkt()` → `dp()` (2 bytes por chamada)
- `hw_init()` → `hi()` (2 bytes por chamada)

**Variáveis que podem ser encurtadas:**
- `outputs_state` → `os` (11 bytes)
- `outputs_hw` → `oh` (9 bytes)
- `out_mode` → `om` (7 bytes)
- `pulse_time` → `pt` (9 bytes)
- `pulse_cnt` → `pc` (8 bytes)
- `blink_tmr` → `bt` (8 bytes)
- `base_addr` → `ba` (8 bytes)
- `last_pom_cv` → `lpv` (9 bytes)
- `last_pom_val` → `lpw` (10 bytes)

**Defines que podem ser encurtados:**
- `BIT_THRESHOLD` → `BT` (11 bytes)
- `T_NOISE` → `TN` (6 bytes)
- `T_GAP` → `TG` (5 bytes)
- `PRE_MIN` → `PM` (6 bytes)
- `ST_PRE` → `DS0` (6 bytes)
- `ST_DATA` → `DS1` (7 bytes)
- `ST_END` → `DS2` (6 bytes)
- `MODE_ONOFF` → `MO` (9 bytes)
- `MODE_PULSE` → `MP` (9 bytes)
- `MODE_BLINK` → `MB` (9 bytes)
- `CV_ADDR_L` → `CAL` (9 bytes)
- `CV_ADDR_H` → `CAH` (9 bytes)
- `CV_SPEED` → `CS` (8 bytes)
- `CV_CONFIG` → `CC` (9 bytes)
- `CV_MODE_BASE` → `CM` (11 bytes)
- `CV_STATE` → `CST` (9 bytes)
- `EE_CV_BASE` → `ECB` (10 bytes)

**Estimativa:** ~150-250 bytes economizados

---

### **2. CÓDIGO DUPLICADO**

**Loop de inicialização:**
```c
for(uint8_t i = 0; i < 8; i++) {
    pulse_cnt[i] = 0;
}
```
Pode ser removido se inicializado como `static uint8_t pulse_cnt[8] = {0};`

**Checksum repetido:**
- `process_pom()` calcula checksum
- `dcc_pkt()` calcula checksum
- Pode ser extraído para função inline (economiza ~10 bytes)

---

### **3. FUNÇÕES QUE PODEM SER INLINE**

**`ack_visual()` - usado 1 vez:**
```c
static inline void av(void) {
    for(uint8_t i = 0; i < 3; i++) {
        LED_ON(); _delay_ms(60);
        LED_OFF(); _delay_ms(60);
    }
}
```
**Estimativa:** ~5-10 bytes

**`save_state()` - usado várias vezes:**
Pode ser inline também (economiza ~5 bytes)

---

### **4. SIMPLIFICAÇÕES DE CÓDIGO**

**`cfg_def()` pode usar loop:**
```c
/* CV39-46: Modo por saída - 0,1,2,0,1,2,0,1 */
static const uint8_t def_modes[8] = {0,1,2,0,1,2,0,1};
for(uint8_t i = 0; i < 8; i++) {
    ee_write(CV_MODE_BASE + i, def_modes[i]);
}
```
**Estimativa:** ~20-30 bytes

**`apply_cv_change()` pode ser simplificado:**
```c
/* Em vez de switch, usar ifs diretos */
if(cv == CV_ADDR_L || cv == CV_ADDR_H) {
    /* ... */
} else if(cv == CV_SPEED) {
    /* ... */
} else if(cv >= CV_MODE_BASE && cv < CV_MODE_BASE + 8) {
    /* ... */
}
```
**Estimativa:** ~10-15 bytes

---

### **5. OTIMIZAÇÕES DE LOOP**

**Loop de processamento de saídas (main):**
```c
/* Atual: */
for(uint8_t i = 0; i < 8; i++) {
    if(outputs_state & (1 << i)) {
        if(out_mode[i] == MODE_BLINK) {
            if(blink_on) outputs_hw |= (1 << i);
        } else {
            outputs_hw |= (1 << i);
        }
    }
    /* ... */
}

/* Pode ser: */
uint8_t on = outputs_state;
for(uint8_t i = 0; i < 8; i++) {
    if(on & 1) {
        if(om[i] == MB && !blink_on) on &= ~1;
        oh |= (on & 1) << i;
    }
    on >>= 1;
    /* ... */
}
```
**Estimativa:** ~5-10 bytes

---

### **6. COMBINAÇÕES DE OPERAÇÕES**

**Checksum pode ser calculado uma vez:**
```c
/* Em vez de calcular 2 vezes (process_pom e dcc_pkt) */
/* Calcular no dcc_pkt() e passar para process_pom() */
```

---

## 📊 ESTIMATIVA TOTAL DE ECONOMIA

| Otimização | Estimativa |
|------------|------------|
| Nomes curtos (funções/variáveis/defines) | 150-250 bytes |
| Código duplicado | 10-20 bytes |
| Funções inline | 10-15 bytes |
| Simplificações | 30-45 bytes |
| **TOTAL ESTIMADO** | **200-330 bytes** |

---

## 🎯 PLANO DE IMPLEMENTAÇÃO

### **PRIORIDADE ALTA:**
1. ✅ Encurtar nomes de funções e variáveis
2. ✅ Encurtar defines
3. ✅ Simplificar `cfg_def()` com loop

### **PRIORIDADE MÉDIA:**
4. ✅ Simplificar `apply_cv_change()`
5. ✅ Inline `ack_visual()` e `save_state()`

### **PRIORIDADE BAIXA:**
6. ⚠️ Otimizar loops (pode complicar código)
7. ⚠️ Combinar cálculos de checksum

---

**Próximo passo:** Implementar otimizações de PRIORIDADE ALTA e MÉDIA
