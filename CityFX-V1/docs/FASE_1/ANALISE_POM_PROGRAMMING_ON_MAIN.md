# ANÁLISE: POM - PROGRAMMING ON MAIN (NMRA S-9.2.1)
## Opções para CityFX - Análise e Recomendações

---

## 📊 CONTEXTO

### **O QUE TEMOS:**
- ✅ **V4.5_A_BASE e V4.5_B_BASE:** Main Track DCC funcionam 100%
- ✅ **Recepção DCC:** ISR INT0 funcionando perfeitamente
- ✅ **Processamento:** ACC1-ACC8 + F1/F2 funcionam
- ✅ **EEPROM:** Funciona (valores default)

### **O QUE PRECISAMOS:**
- ❌ **Programação de CVs:** Sem Service Mode no Program Track
- ❌ **Flexibilidade:** Usuário mudar CVs sem reprogramar MCU
- ❌ **Comandos:** POM (Programming on Main) para Accessory Decoders

---

## 🔍 ANÁLISE DAS OPÇÕES POM

### **OPÇÃO 1: POM DIRETO (SEM SWITCH)**

**Como funciona:**
- Command station envia comando POM para endereço específico do decoder
- Decoder recebe e grava CV diretamente
- Não precisa de switch ou modo especial

**Vantagens:**
- ✅ Mais simples (sem switch)
- ✅ Padrão NMRA S-9.2.1
- ✅ Não requer hardware adicional
- ✅ Funciona de forma transparente

**Desvantagens:**
- ⚠️ Precisa saber endereço atual do decoder (CV513)
- ⚠️ MRC pode não suportar POM para Accessory
- ⚠️ Se decoder estiver no endereço errado, não funciona
- ⚠️ Não tem feedback visual (blind write)

**Implementação:**
- Detectar pacote POM (formato específico)
- Verificar endereço destino (deve ser igual ao CV513)
- Gravar CV na EEPROM
- Processar 2 pacotes idênticos antes de gravar

**Compatibilidade:**
- Funciona com command stations modernas (Digitrax, NCE, etc)
- Pode não funcionar com MRC (verificar suporte)
- Funciona com DCC-EX (suporta POM para Accessory)

**Custo de memória:**
- ~30-50 bytes (detecção de pacote POM)
- Processamento similar ao Main Track normal

**Recomendação:** ✅ **BOA OPÇÃO** - Simples, padrão NMRA

---

### **OPÇÃO 2: POM COM SWITCH (MODO APRENDIZADO DE ENDEREÇO)**

**Como funciona:**
- Pressiona S1 por 3 segundos
- LED pisca = "Modo Aprendizado"
- Command station envia comando ACC qualquer
- Decoder captura endereço desse comando
- Grava novo endereço (CV513) na EEPROM
- Sai do modo aprendizado

**Vantagens:**
- ✅ Simples de implementar
- ✅ Funciona com qualquer command station
- ✅ Não requer POM (só precisa de comandos ACC normais)
- ✅ Feedback visual (LED pisca)

**Desvantagens:**
- ⚠️ Só muda endereço (CV513), não outros CVs
- ⚠️ Requer switch (PD0 - pode ter problemas de ruído)
- ⚠️ Usuário precisa saber como usar

**Implementação:**
- `check_switch()` para detectar 3 segundos
- Entrar em "modo aprendizado"
- Processar próximo comando ACC
- Capturar endereço do comando
- Gravar em CV513 (EEPROM)
- Sair do modo aprendizado

**Compatibilidade:**
- Funciona com qualquer command station
- Não requer POM
- Funciona com qualquer comando ACC

**Custo de memória:**
- ~50-80 bytes (lógica de modo aprendizado + switch)
- Pode ter problemas de ruído no PD0

**Recomendação:** ⚠️ **OPÇÃO LIMITADA** - Só muda endereço, requer switch (PD0 problemático)

---

### **OPÇÃO 3: POM + SWITCH PARA CVs (MODO PROGRAMAÇÃO)**

**Como funciona:**
- Pressiona S1 por 6 segundos
- LED acende fixo = "Modo Programação"
- Decoder aceita QUALQUER pacote POM (ignora endereço destino)
- Grava CV recebido na EEPROM
- Pressiona S1 novamente para sair

**Vantagens:**
- ✅ Pode programar qualquer CV
- ✅ Funciona com POM
- ✅ Feedback visual (LED acende)
- ✅ Flexível (qualquer CV)

**Desvantagens:**
- ⚠️ Requer switch (PD0 - pode ter problemas de ruído)
- ⚠️ MRC pode não suportar POM para Accessory
- ⚠️ Mais complexo de implementar
- ⚠️ Usuário precisa saber usar POM

**Implementação:**
- `check_switch()` para detectar 6 segundos
- Entrar em "modo programação"
- Processar pacotes POM (ignorar endereço)
- Gravar CVs na EEPROM
- Sair do modo programação (switch novamente)

**Compatibilidade:**
- Funciona com command stations modernas (Digitrax, NCE, DCC-EX)
- Pode não funcionar com MRC (verificar suporte)
- Requer suporte POM na command station

**Custo de memória:**
- ~80-120 bytes (lógica de modo programação + switch + POM)
- Pode ter problemas de ruído no PD0

**Recomendação:** ⚠️ **OPÇÃO COMPLEXA** - Requer switch (PD0 problemático) e POM na central

---

## 🎯 COMPARAÇÃO DAS OPÇÕES

| Característica | Opção 1 (POM Direto) | Opção 2 (Switch + Aprendizado) | Opção 3 (Switch + POM) |
|----------------|---------------------|--------------------------------|------------------------|
| **Simplicidade** | ✅ Alta | ⚠️ Média | ❌ Baixa |
| **Hardware** | ✅ Sem switch | ⚠️ Switch (PD0) | ⚠️ Switch (PD0) |
| **Flexibilidade** | ✅ Qualquer CV | ❌ Só endereço | ✅ Qualquer CV |
| **Compatibilidade** | ⚠️ Depende da central | ✅ Qualquer central | ⚠️ Depende da central |
| **Custo memória** | ✅ ~30-50 bytes | ⚠️ ~50-80 bytes | ❌ ~80-120 bytes |
| **Feedback visual** | ❌ Não | ✅ LED pisca | ✅ LED acende |
| **Problemas** | MRC suporta? | Ruído PD0 | Ruído PD0 + MRC |

---

## 💡 RECOMENDAÇÕES

### **RECOMENDAÇÃO 1: OPÇÃO 1 (POM DIRETO) - PRIMEIRA ESCOLHA**

**Por quê:**
- ✅ Mais simples (sem switch)
- ✅ Padrão NMRA
- ✅ Não requer hardware adicional
- ✅ Menor custo de memória
- ✅ Sem problemas de ruído

**Quando usar:**
- Command station suporta POM para Accessory
- Usuário sabe endereço do decoder
- Não precisa de feedback visual

**Verificar:**
- MRC suporta POM para Accessory? (testar ou verificar documentação)
- Se não suportar, usar Opção 2 ou 3

---

### **RECOMENDAÇÃO 2: OPÇÃO 2 (SWITCH + APRENDIZADO) - ALTERNATIVA SIMPLES**

**Por quê:**
- ✅ Funciona com qualquer command station
- ✅ Não requer POM
- ✅ Mais simples que Opção 3
- ✅ Feedback visual

**Quando usar:**
- Só precisa mudar endereço (CV513)
- Command station não suporta POM
- Usuário quer simplicidade

**Problema:**
- Switch no PD0 (ruído) - precisa resolver primeiro

---

### **RECOMENDAÇÃO 3: OPÇÃO 3 (SWITCH + POM) - MAIS FLEXÍVEL**

**Por quê:**
- ✅ Pode programar qualquer CV
- ✅ Funciona com POM
- ✅ Flexível

**Quando usar:**
- Precisa programar múltiplos CVs
- Command station suporta POM
- Usuário quer flexibilidade total

**Problema:**
- Switch no PD0 (ruído) - precisa resolver primeiro
- Mais complexo

---

## 📋 CONCLUSÃO

**Melhor opção:** **OPÇÃO 1 (POM DIRETO)**

**Por quê:**
- Mais simples
- Sem problemas de hardware (switch)
- Padrão NMRA
- Menor custo de memória

**Próximo passo:**
1. Testar se MRC suporta POM para Accessory
2. Se suportar: Implementar Opção 1
3. Se não suportar: Considerar Opção 2 ou 3

**Alternativa:**
- Se switch (PD0) for resolvido: Opção 2 ou 3 são viáveis
- Se switch (PD0) continuar problemático: Opção 1 é única viável

---

**Documento criado em 11/01/2026**  
**CityFX Project - Análise POM Programming on Main**
