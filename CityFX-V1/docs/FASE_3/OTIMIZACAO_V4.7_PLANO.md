# PLANO DE OTIMIZAÇÃO V4.7.1

## 📋 OTIMIZAÇÕES A APLICAR

### **1. NOMES CURTOS (PRIORIDADE ALTA)**

**Funções:**
- `ee_read()` → `er()`
- `ee_write()` → `ew()`
- `cfg_def()` → `cd()`
- `cfg_load()` → `cl()`
- `ack_visual()` → `av()`
- `save_state()` → `sv()`
- `process_output()` → `po()`
- `process_pom()` → `pp()`
- `apply_cv_change()` → `ac()`
- `dcc_pkt()` → `dp()`
- `hw_init()` → `hi()`

**Variáveis:**
- `outputs_state` → `os`
- `outputs_hw` → `oh`
- `out_mode` → `om`
- `pulse_time` → `pt`
- `pulse_cnt` → `pc`
- `blink_tmr` → `bt`
- `base_addr` → `ba`
- `last_pom_cv` → `lpv`
- `last_pom_val` → `lpw`

**Defines:**
- `BIT_THRESHOLD` → `BT`
- `T_NOISE` → `TN`
- `T_GAP` → `TG`
- `PRE_MIN` → `PM`
- `ST_PRE` → `DS0`
- `ST_DATA` → `DS1`
- `ST_END` → `DS2`
- `MODE_ONOFF` → `MO`
- `MODE_PULSE` → `MP`
- `MODE_BLINK` → `MB`
- `CV_ADDR_L` → `CAL`
- `CV_ADDR_H` → `CAH`
- `CV_SPEED` → `CS`
- `CV_CONFIG` → `CC`
- `CV_MODE_BASE` → `CM`
- `CV_STATE` → `CST`
- `EE_CV_BASE` → `ECB`

### **2. SIMPLIFICAÇÕES (PRIORIDADE ALTA)**

**cfg_def() com loop:**
```c
/* CV39-46: Modo por saída - 0,1,2,0,1,2,0,1 */
static const uint8_t def_modes[8] = {MO,MP,MB,MO,MP,MB,MO,MP};
for(uint8_t i = 0; i < 8; i++) {
    ew(CM + i, def_modes[i]);
}
```

**apply_cv_change() simplificado:**
```c
if(cv == CAL || cv == CAH) {
    ba = ((er(CAH) & 0x07) << 8) | er(CAL);
    if(ba < 1 || ba > 2040) ba = 1;
} else if(cv == CS) {
    uint8_t v = er(CS);
    pt = (v == 0 || v == 0xFF) ? 25 : v;
} else if(cv >= CM && cv < CM + 8) {
    uint8_t idx = cv - CM;
    uint8_t v = er(cv);
    om[idx] = (v > 2) ? MO : v;
}
```

### **3. INLINE (PRIORIDADE MÉDIA)**

**ack_visual() → inline:**
```c
static inline void av(void) {
    for(uint8_t i = 0; i < 3; i++) {
        LED_ON(); _delay_ms(60);
        LED_OFF(); _delay_ms(60);
    }
}
```

**save_state() → inline (se possível):**
```c
static inline void sv(void) {
    static uint8_t ls = 0xFF;
    if(os != ls) {
        ew(CST, os);
        ls = os;
    }
}
```

### **4. OTIMIZAÇÕES ESPECÍFICAS**

**Boot sequence:**
- Usar loop para 4 piscadas curtas (economiza ~10 bytes)

**Processamento de saídas:**
- Simplificar lógica quando possível

---

## 🎯 ORDEM DE APLICAÇÃO

1. ✅ Renomear defines (não quebra código)
2. ✅ Renomear variáveis globais
3. ✅ Renomear funções
4. ✅ Simplificar cfg_def()
5. ✅ Simplificar apply_cv_change()
6. ✅ Inline ack_visual()
7. ✅ Otimizar boot sequence

---

**Estimativa total:** 200-330 bytes economizados
