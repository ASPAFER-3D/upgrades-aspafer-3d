# RESUMO: REAVALIAÇÃO SERVICE MODE
## Decisões e Estratégias

---

## ✅ O QUE FUNCIONA

- **V4.5_A_BASE:** Main Track DCC funciona 100%
- **V4.5_B_BASE:** Main Track DCC funciona 100%
- **Recepção DCC:** ISR INT0 funcionando perfeitamente
- **Processamento Main Track:** ACC1-ACC8 + F1/F2 funcionam

---

## ❌ O QUE NÃO FUNCIONA

- **Service Mode via Program Track:** MCU fica "morto" (sem alimentação)
- **Service Mode via Switch (PD0):** Ruído, bloqueia DCC, falsos positivos

---

## 💡 ESTRATÉGIAS VIÁVEIS

### **1. Service Mode via Main Track (NMRA S-9.2.3)**
- Padrão NMRA
- Funciona sem Program Track
- Compatível com command stations modernas
- Custo: ~50-100 bytes

### **2. CVs via Defaults (Hardcoded)**
- Mais simples possível
- Sem problemas
- Funciona 100%
- Custo: 0 bytes

### **3. CV Programming via Operations Mode**
- Simples de implementar
- Funciona com command stations modernas
- Limitado a CVs específicos
- Custo: 0 bytes

---

## 🎯 RECOMENDAÇÃO

**Curto prazo:** Usar **V4.5_A_BASE e V4.5_B_BASE** (CVs via Defaults)

**Longo prazo:** Se precisar de Service Mode, implementar via Main Track (NMRA S-9.2.3)

---

**Documento criado em 11/01/2026**  
**CityFX Project - Resumo Reavaliação**
