# COMO ADICIONAR FLAG DO LINKER NO MPLAB X
## Solução para o erro: `-Wl,--gc-sections: No such file or directory`

---

## ⚠️ PROBLEMA

O erro indica que o compilador está tentando tratar `-Wl,--gc-sections` como um arquivo em vez de uma flag. Isso acontece quando:

1. A flag foi colocada no lugar errado (C Compiler em vez de Linker)
2. A flag foi colocada no campo errado dentro do Linker
3. Há espaços ou caracteres especiais incorretos

---

## ✅ SOLUÇÃO CORRETA

### **OPÇÃO 1: ADICIONAR NO LINKER → MISCELLANEOUS (RECOMENDADO)**

1. Menu: `File` → `Project Properties` (ou botão direito no projeto → `Properties`)
2. No painel esquerdo: `Conf: [default]` → `Build Tool`
3. Expanda: **`AVR/GNU C Linker`**
4. Clique em: **`Miscellaneous`**
5. No painel direito, procure pelo campo: **"Other linker flags"**
6. **IMPORTANTE:** Adicione APENAS:
   ```
   -Wl,--gc-sections
   ```
   **SEM aspas, SEM espaços extras, APENAS isso na linha**

7. Clique em `OK`

---

## ❌ O QUE NÃO FAZER

### **ERRO 1: Colocar no C Compiler**
- ❌ **NÃO** coloque em `AVR/GNU C Compiler` → `Miscellaneous`
- ✅ Coloque APENAS em `AVR/GNU C Linker` → `Miscellaneous`

### **ERRO 2: Colocar no campo errado**
- ❌ **NÃO** coloque em "General" ou outros campos
- ✅ Coloque APENAS em "Miscellaneous" → "Other linker flags"

### **ERRO 3: Sintaxe incorreta**
- ❌ **NÃO** use: `"-Wl,--gc-sections"` (com aspas)
- ❌ **NÃO** use: `-Wl, --gc-sections` (com espaço após vírgula)
- ✅ Use: `-Wl,--gc-sections` (SEM aspas, SEM espaços)

---

## 🔧 ALTERNATIVA: NÃO USAR A FLAG (POR ENQUANTO)

**Se ainda estiver dando erro, você pode SIMPLESMENTE NÃO USAR essa flag por enquanto!**

A flag `-Wl,--gc-sections` ajuda a reduzir o tamanho do código, mas:
- ✅ **NÃO é obrigatória** para o código funcionar
- ✅ **NÃO é crítica** para resolver o problema de espaço
- ✅ As otimizações de código são mais importantes

**Ação:** Remova a flag do campo "Other linker flags" e compile normalmente. Foque nas otimizações de código (remover PULSE, otimizar Service Mode, etc.)

---

## 📋 RESUMO

1. ✅ A flag vai em **Linker** → **Miscellaneous** → **Other linker flags**
2. ✅ Sintaxe: `-Wl,--gc-sections` (SEM aspas, SEM espaços)
3. ✅ Se der erro, simplesmente NÃO USE por enquanto
4. ✅ Foque nas otimizações de código primeiro

---

**Criado em: 11/01/2026**  
**CityFX Project - Solução Erro Flag Linker**
