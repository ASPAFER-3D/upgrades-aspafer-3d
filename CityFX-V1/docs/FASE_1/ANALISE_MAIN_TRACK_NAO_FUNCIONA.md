# ANÁLISE: MAIN TRACK NÃO FUNCIONA - V4.4.9_A
## Problema: ACC1-F1/F2 não respondem no Main Track

---

## 📊 CLARIFICAÇÃO DO PROBLEMA

**O usuário esclareceu:**
- ✅ Service Mode não tem energia nas saídas (NORMAL - só pulso ao gravar CV)
- ❌ **Main Track não responde aos comandos DCC** (ACC1-F1/F2)
- ✅ V4.5_A_BASE funciona perfeitamente no Main Track

**Problema real:** O código não está processando os pacotes DCC do Main Track corretamente!

---

## 🔍 COMPARAÇÃO: V4.5_A_BASE vs V4.4.9_A

### **ISR INT0 - RECEPÇÃO DCC**

Preciso comparar:
1. Variáveis globais (`dcc_tm`, `dcc_pr`, etc)
2. Lógica do ISR INT0
3. Processamento de pacotes (`dcc_pkt()`)
4. Main loop

---

## ⚠️ POSSÍVEIS CAUSAS

1. **ISR INT0 quebrado** - não recebe pacotes DCC
2. **Variáveis globais faltando** - `dcc_tm`, `dcc_pr`, etc
3. **Lógica de recepção diferente** - timing incorreto
4. **Service Mode interferindo** - `check_service_mode()` bloqueando recepção

---

## 💡 PRÓXIMO PASSO

Comparar código do ISR INT0 e variáveis globais entre V4.5_A_BASE e V4.4.9_A para encontrar diferenças!

---

**Documento criado em 11/01/2026**  
**CityFX Project - Análise Main Track**
