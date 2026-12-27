# OPÇÃO 3: POM + SWITCH PARA CVs - ESTRATÉGIA DE IMPLEMENTAÇÃO
## Análise e Recomendações (SEM CÓDIGO)

---

## 📊 CONTEXTO

### **ESCOLHA DO USUÁRIO:**
- ✅ **Opção 3:** Switch + POM para CVs (qualquer CV)
- ✅ **Razão:** Quer poder programar TODOS os CVs pelo Main Track
- ✅ **Central:** Suporta POM (consegue gravar cada CV separado no Main Track)
- ✅ **Referência:** Já tem código ASM do Lydo (Opções 1 e 2)

---

## 🎯 OBJETIVO

**Implementar Opção 3:**
- Switch (PD0) por 6 segundos = Entra em "Modo Programação"
- LED acende fixo = Feedback visual
- Decoder aceita QUALQUER pacote POM (ignora endereço destino)
- Grava CV recebido na EEPROM
- Switch novamente = Sai do modo programação

---

## 🔍 ANÁLISE DA IMPLEMENTAÇÃO

### **COMPONENTES NECESSÁRIOS:**

1. **Detecção de Switch (PD0):**
   - Long-press de 6 segundos
   - Debounce rigoroso (já tentado 5 amostras)
   - Problema: Ruído no PD0 (RXD)

2. **Modo Programação:**
   - Flag `in_prog_mode`
   - LED acende fixo (feedback)
   - Processa pacotes POM sem verificar endereço

3. **Processamento POM:**
   - Detectar formato POM (1ĀĀĀ1AA0 - bit3=1)
   - Extrair endereço CV (VV + VVVVVVVV)
   - Extrair dado (DDDDDDDD)
   - Aguardar 2 pacotes idênticos
   - Gravar na EEPROM (offset = CV-1)

4. **Saída do Modo Programação:**
   - Switch novamente (2 segundos)
   - Recarregar CVs (cfg_ld())
   - Reset ou continuar normal

---

## ⚠️ PROBLEMAS IDENTIFICADOS

### **PROBLEMA 1: Switch no PD0 (RXD)**

**Problemas:**
- PD0 é RXD do UART - compartilhado
- Ruído pode causar falsos positivos
- Já tentado: 5 amostras + unanimidade
- Já tentado: Capacitor 100uF
- Ainda problemático

**Soluções possíveis:**
- ✅ Capacitor 100uF (já testado)
- ✅ 5 amostras com unanimidade (já implementado)
- ⚠️ Aumentar delay entre amostras? (40ms já é alto)
- ⚠️ Verificar switch periodicamente (não a cada iteração)?
- ❌ Hardware alternativo (não viável - 50 placas)

**Recomendação:**
- Verificar switch PERIODICAMENTE (ex: a cada 100 iterações)
- Processar DCC PRIMEIRO, verificar switch DEPOIS
- Não bloquear recepção DCC com delays

---

### **PROBLEMA 2: Bloqueio de DCC**

**Problema:**
- `check_switch()` chamado a cada iteração bloqueia DCC
- `is_switch_pressed()` usa `_delay_ms()` = bloqueia
- Main Track para de funcionar

**Solução:**
- Verificar switch PERIODICAMENTE (não a cada iteração)
- Processar DCC PRIMEIRO, verificar switch DEPOIS
- Usar contador para reduzir frequência de verificação

---

### **PROBLEMA 3: Custo de Memória**

**Estimativa:**
- Detecção de switch: ~50-80 bytes (já existe)
- Modo programação: ~20-30 bytes
- Processamento POM: ~40-60 bytes
- Total: ~110-170 bytes

**Status atual:**
- V4.4.9_A: 1948 bytes (95,1% Full) - **PERFEITO!**
- V4.4.9_B: 2314 bytes (266 bytes acima) - **PROBLEMA!**

**Impacto:**
- Modelo A: Pode caber (se otimizado)
- Modelo B: Já está acima, precisa de mais otimizações

---

## 💡 ESTRATÉGIA DE IMPLEMENTAÇÃO

### **FASE 1: Resolver Problema do Switch**

**Abordagem:**
1. Verificar switch PERIODICAMENTE (não a cada iteração)
2. Usar contador: `switch_check_cnt`
3. Verificar a cada N iterações (ex: 100)
4. Processar DCC PRIMEIRO, verificar switch DEPOIS

**Vantagens:**
- Não bloqueia recepção DCC
- Reduz falsos positivos (menos verificações)
- Mantém debounce rigoroso

---

### **FASE 2: Implementar Modo Programação**

**Lógica:**
1. Detectar switch pressionado por 6 segundos
2. Entrar em "modo programação" (`in_prog_mode = 1`)
3. LED acende fixo (feedback visual)
4. Processar pacotes POM:
   - Ignorar verificação de endereço
   - Aceitar qualquer pacote POM
   - Gravar CV na EEPROM

---

### **FASE 3: Processar Pacotes POM**

**Algoritmo:**
1. Receber pacote DCC (como Main Track normal)
2. Verificar formato POM:
   - Byte 0: `10AAAAAA` (formato Accessory)
   - Byte 1: `1ĀĀĀ1AA0` (bit3 = 1 indica POM)
   - Byte 2: `1110GGVV` (formato CV Access Long Form)
3. Se em "modo programação":
   - Ignorar verificação de endereço
   - Processar POM
4. Extrair:
   - Endereço CV (VV + VVVVVVVV)
   - Dado (DDDDDDDD)
5. Aguardar 2 pacotes idênticos
6. Gravar na EEPROM (offset = CV-1)

---

### **FASE 4: Saída do Modo Programação**

**Lógica:**
1. Detectar switch pressionado novamente (2 segundos)
2. Sair do "modo programação" (`in_prog_mode = 0`)
3. LED apaga
4. Recarregar CVs (`cfg_ld()`)
5. Continuar normal

---

## 🔄 FLUXO DE FUNCIONAMENTO

### **MODO NORMAL:**
1. Main Track funciona normalmente
2. Switch verificado periodicamente (a cada 100 iterações)
3. DCC processado normalmente

### **ENTRADA EM MODO PROGRAMAÇÃO:**
1. Usuário pressiona switch por 6 segundos
2. Sistema detecta (após N verificações)
3. Entra em "modo programação"
4. LED acende fixo
5. Processa pacotes POM (ignora endereço)

### **MODO PROGRAMAÇÃO:**
1. Central envia pacotes POM
2. Decoder processa (ignora endereço destino)
3. Grava CVs na EEPROM
4. Aguarda 2 pacotes idênticos antes de gravar

### **SAÍDA DO MODO PROGRAMAÇÃO:**
1. Usuário pressiona switch novamente (2 segundos)
2. Sistema detecta
3. Sai do "modo programação"
4. LED apaga
5. Recarrega CVs
6. Continua normal

---

## 📋 CHECKLIST DE IMPLEMENTAÇÃO

### **ANTES DE IMPLEMENTAR:**

1. ✅ **Resolver problema do switch:**
   - Verificar periodicamente (não a cada iteração)
   - Processar DCC primeiro
   - Testar na bancada

2. ✅ **Validar POM na central:**
   - Testar se consegue gravar CVs pelo Main Track
   - Validar formato dos pacotes
   - Testar com decoder simples

3. ✅ **Analisar código ASM do Lydo:**
   - Entender lógica de detecção POM
   - Entender lógica de gravação CV
   - Entender lógica de 2 pacotes idênticos

---

### **IMPLEMENTAÇÃO:**

1. ⏳ **Detecção de switch (6 segundos):**
   - Verificar periodicamente
   - Debounce rigoroso
   - Feedback visual (LED)

2. ⏳ **Modo programação:**
   - Flag `in_prog_mode`
   - LED acende fixo
   - Processar POM sem verificar endereço

3. ⏳ **Processamento POM:**
   - Detectar formato POM
   - Extrair endereço CV
   - Extrair dado
   - Aguardar 2 pacotes idênticos
   - Gravar na EEPROM

4. ⏳ **Saída do modo programação:**
   - Switch novamente (2 segundos)
   - Recarregar CVs
   - Continuar normal

---

### **TESTES:**

1. ⏳ **Teste 1: Switch funciona?**
   - Pressionar 6 segundos
   - LED acende?
   - Entra em modo programação?

2. ⏳ **Teste 2: POM funciona?**
   - Central envia POM
   - Decoder recebe?
   - Grava CV na EEPROM?

3. ⏳ **Teste 3: Saída funciona?**
   - Switch novamente
   - Sai do modo programação?
   - CVs recarregam?

4. ⏳ **Teste 4: Main Track continua funcionando?**
   - Após sair do modo programação
   - ACC1-F1/F2 funcionam?
   - Efeitos funcionam?

---

## 🎯 RECOMENDAÇÕES

### **PRIORIDADE 1: Resolver Switch**

**Antes de implementar Opção 3:**
1. Resolver problema do switch (PD0 - ruído)
2. Verificar periodicamente (não a cada iteração)
3. Processar DCC primeiro
4. Testar na bancada

**Se switch não funcionar:**
- Opção 3 não é viável
- Considerar Opção 1 (POM Direto) se central suportar
- Ou manter CVs via defaults (V4.5_A_BASE)

---

### **PRIORIDADE 2: Validar POM**

**Antes de implementar:**
1. Testar se central suporta POM para Accessory
2. Validar formato dos pacotes POM
3. Testar com decoder simples primeiro

**Se POM não funcionar:**
- Opção 3 não é viável
- Considerar Opção 2 (Switch + Aprendizado de endereço)
- Ou manter CVs via defaults

---

### **PRIORIDADE 3: Analisar Código ASM**

**Antes de implementar:**
1. Analisar código ASM do Lydo (Opções 1 e 2)
2. Entender lógica de detecção POM
3. Entender lógica de gravação CV
4. Entender lógica de 2 pacotes idênticos

**Usar como referência:**
- Não copiar código ASM diretamente
- Adaptar lógica para C
- Manter estrutura do V4.5_A_BASE

---

## 📋 CONCLUSÃO

**Opção 3 é viável se:**
1. ✅ Switch (PD0) funcionar corretamente
2. ✅ Central suportar POM para Accessory
3. ✅ Custo de memória permitir (110-170 bytes)

**Próximos passos:**
1. Resolver problema do switch (verificar periodicamente)
2. Validar POM na central (testar)
3. Analisar código ASM do Lydo (referência)
4. Implementar Opção 3 (após validar)

---

**Documento criado em 11/01/2026**  
**CityFX Project - Opção 3 POM + Switch Estratégia**
