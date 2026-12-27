# EXPLICAÇÃO - CITYFX_A, CITYFX_B e CITYFX_C

## ═══════════════════════════════════════════════════════════════════════════
## CITYFX_A.C - MODELO A (UNITÁRIO)
## ═══════════════════════════════════════════════════════════════════════════

**FUNCIONAMENTO:**
- Endereço base: 1 (configurável)
- **ACC1** → PB0 (ON-OFF/PULSE/BLINK)
- **ACC2** → PB1 (ON-OFF/PULSE/BLINK)
- **ACC3** → PB2 (ON-OFF/PULSE/BLINK)
- **ACC4** → PB3 (ON-OFF/PULSE/BLINK)
- **ACC5** → PB4 (ON-OFF/PULSE/BLINK)
- **ACC6** → PB5 (ON-OFF/PULSE/BLINK)
- **ACC7** → PB6 (ON-OFF/PULSE/BLINK)
- **ACC8** → PB7 (ON-OFF/PULSE/BLINK)

**EXEMPLO:**
- Endereço 1: ACC1-ACC8 controlam PB0-PB7
- Endereço 9: ACC9-ACC16 controlam PB0-PB7
- Cada ACC controla **UMA saída separada**

**EFEITOS:** ON-OFF, PULSE, BLINK

---

## ═══════════════════════════════════════════════════════════════════════════
## CITYFX_B.C - MODELO B (TODAS JUNTAS - INTERNOS)
## ═══════════════════════════════════════════════════════════════════════════

**FUNCIONAMENTO:**
- Endereço único: 1 (configurável)
- **ACC1** (F1) → Liga **TODAS** as 8 saídas juntas
- **ACC1** (F2) → Desliga **TODAS** as 8 saídas juntas
- Cada saída tem seu próprio efeito independente

**EXEMPLO:**
- Endereço 1: Apenas ACC1 controla todas as saídas
- Endereço 9: Apenas ACC9 controla todas as saídas
- **UM único ACC** controla **TODAS as 8 saídas**

**EFEITOS:** FLUOR, RANDOM, TV (internos - casas, prédios, comércios)

---

## ═══════════════════════════════════════════════════════════════════════════
## CITYFX_C.C - MODELO C (TODAS JUNTAS - RUA)
## ═══════════════════════════════════════════════════════════════════════════

**FUNCIONAMENTO:**
- Endereço único: 1 (configurável)
- **ACC1** (F1) → Liga **TODAS** as 8 saídas juntas
- **ACC1** (F2) → Desliga **TODAS** as 8 saídas juntas
- Cada saída tem seu próprio efeito independente

**EXEMPLO:**
- Endereço 1: Apenas ACC1 controla todas as saídas
- Endereço 9: Apenas ACC9 controla todas as saídas
- **UM único ACC** controla **TODAS as 8 saídas**

**EFEITOS:** SODIO, SOLDA (rua - iluminação pública)

---

## ⚠️ IMPORTANTE - DIFERENÇA ENTRE MODELOS

### MODELO A (Unitário):
- **8 ACCs** controlam **8 saídas** separadamente
- ACC1 → PB0, ACC2 → PB1, ACC3 → PB2, etc.
- Use quando cada saída precisa ser controlada individualmente

### MODELO B e C (Todas juntas):
- **1 ACC** controla **8 saídas** juntas
- ACC1 (F1) → Liga todas, ACC1 (F2) → Desliga todas
- Use quando todas as saídas devem ligar/desligar juntas (com efeitos diferentes)

---

## 📝 EXEMPLO DE USO NA MAQUETE

### CENÁRIO 1: Semáforo (usa MODELO A)
- Endereço: 1
- ACC1 (F1) → Semáforo 1 liga (BLINK)
- ACC2 (F1) → Semáforo 2 liga (BLINK)
- Cada semáforo controlado separadamente

### CENÁRIO 2: Casa com luzes internas (usa MODELO B)
- Endereço: 25
- ACC25 (F1) → Liga todas as luzes da casa (FLUOR, RANDOM, TV)
- ACC25 (F2) → Desliga todas as luzes
- Todas as luzes ligam/desligam juntas, mas cada uma tem seu efeito

### CENÁRIO 3: Iluminação pública (usa MODELO C)
- Endereço: 50
- ACC50 (F1) → Liga todas as luzes da rua (SODIO, SOLDA)
- ACC50 (F2) → Desliga todas as luzes
- Todas as luzes da rua ligam/desligam juntas

---

## ✅ RESUMO

| Modelo | Endereço | ACCs | Saídas | Controle |
|--------|----------|------|--------|----------|
| **A** | 1 | ACC1-8 | PB0-7 | Separado (cada ACC → 1 saída) |
| **B** | 1 | ACC1 | PB0-7 | Junto (1 ACC → todas as saídas) |
| **C** | 1 | ACC1 | PB0-7 | Junto (1 ACC → todas as saídas) |
