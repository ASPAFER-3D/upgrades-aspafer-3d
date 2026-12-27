# COMO CONFIGURAR FLAGS DO COMPILADOR NO MPLAB X

## 🔧 FLAG DO LINKER: `-Wl,--gc-sections`

### **Onde adicionar:**

**OPÇÃO 1: Via Project Properties (RECOMENDADO)**
1. Menu: `File` → `Project Properties` (ou botão direito no projeto → `Properties`)
2. No painel esquerdo: `Conf: [default]` → `Build Tool`
3. Expanda: `AVR/GNU C Linker`
4. Clique em: **`Miscellaneous`** (não em "General"!)
5. No painel direito, procure por campo "Other linker flags" ou campo de texto similar
6. Adicione:
   ```
   -Wl,--gc-sections
   ```
7. Clique em `OK`

**OPÇÃO 2: Via Arquivo Makefile (avançado)**
- Se você editar o Makefile manualmente, adicione na linha `LDFLAGS`:
  ```
  LDFLAGS += -Wl,--gc-sections
  ```

---

## 📋 FLAGS RECOMENDADOS PARA OTIMIZAÇÃO DE TAMANHO

### **1. C Compiler - Optimization:**
- **Optimization Level:** `Optimize for size (-Os)`

### **2. C Compiler - Additional Options:**
Adicione estas flags (uma por linha):
```
-ffunction-sections
-fdata-sections
```

### **3. Linker - Miscellaneous:**
No campo "Other linker flags", adicione:
```
-Wl,--gc-sections
```

---

## 🎯 RESUMO DAS FLAGS

| Flag | Onde | O que faz |
|------|------|-----------|
| `-Os` | C Compiler → Optimization | Otimiza para menor tamanho |
| `-ffunction-sections` | C Compiler → Additional Options | Coloca cada função em seção separada |
| `-fdata-sections` | C Compiler → Additional Options | Coloca cada dado em seção separada |
| `-Wl,--gc-sections` | Linker → Miscellaneous → Other linker flags | Remove seções não usadas |

---

## ⚠️ NOTA IMPORTANTE

- **`-Wl,--gc-sections`** é uma flag do **LINKER**, não do compilador
- Por isso vai em **"Miscellaneous"** do **Linker**, não do C Compiler
- A opção "General" do Linker normalmente não tem campo de texto livre
- Use **"Miscellaneous"** → **"Other linker flags"** que tem campo de texto para flags customizadas

---

**Criado em: 11/01/2026**  
**CityFX Project - Configuração MPLAB X**
