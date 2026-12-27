# POM - DETALHES DE IMPLEMENTAÇÃO
## NMRA S-9.2.1 - Programming on Main para Accessory Decoders

---

## 📋 FORMATO DO PACOTE POM (NMRA S-9.2.1)

### **PACOTE POM PARA ACCESSORY DECODER:**
```
{preamble} 10AAAAAA 0 1ĀĀĀ1AA0 0 (1110GGVV 0 VVVVVVVV 0 DDDDDDDD) 0 EEEEEEEE 1
```

**Onde:**
- `10AAAAAA` = Primeiro byte de endereço (Accessory)
- `1ĀĀĀ1AA0` = Segundo byte
  - `ĀĀĀ` = bits invertidos do endereço (A8, A7, A6)
  - bit3 = 1 (indica POM)
  - `AA` = bits A5, A4
  - bit0 = 0
- `1110GGVV` = Instrução CV Access Long Form
  - `GG = 11` = Write byte
  - `GG = 01` = Verify byte
  - `VV` = 2 bits MSB do endereço CV
- `VVVVVVVV` = 8 bits LSB do endereço CV (CV-1)
- `DDDDDDDD` = Dado a gravar
- `EEEEEEEE` = XOR checksum

---

## 🔍 DETALHES TÉCNICOS

### **CV513 = Offset 0 na EEPROM**

**Para CV513:**
- CV-1 = 513-1 = 512
- VV VVVVVVVV = 10 00000000 (512 em binário)
- VV = 10 (2 bits MSB)
- VVVVVVVV = 00000000 (8 bits LSB)

**Para CV514:**
- CV-1 = 514-1 = 513
- VV VVVVVVVV = 10 00000001 (513 em binário)
- VV = 10 (2 bits MSB)
- VVVVVVVV = 00000001 (8 bits LSB)

---

### **REGRAS IMPORTANTES:**

1. **NÃO precisa de ACK** - É "blind write" (grava sem confirmação)
2. **Precisa receber 2 pacotes idênticos** antes de gravar (reduz erros)
3. **O decoder deve estar no endereço correto** - diferente do Service Mode que é broadcast
4. **GG = 11** = Write byte (gravar)
5. **GG = 01** = Verify byte (verificar, não gravar)

---

## 💡 LÓGICA DE DETECÇÃO

### **OPÇÃO 1: POM DIRETO**

**Algoritmo:**
1. Receber pacote DCC (como Main Track normal)
2. Verificar formato POM:
   - Byte 0: `10AAAAAA` (formato Accessory)
   - Byte 1: `1ĀĀĀ1AA0` (bit3 = 1 indica POM)
   - Byte 2: `1110GGVV` (formato CV Access Long Form)
3. Verificar endereço destino (byte 0 e bits de byte 1) = CV513?
4. Se sim, processar:
   - Extrair endereço CV (VV + VVVVVVVV)
   - Extrair dado (DDDDDDDD)
   - Aguardar 2º pacote idêntico
   - Gravar na EEPROM (offset = CV-1)
5. Continuar processamento normal (Main Track)

---

### **OPÇÃO 2: SWITCH + APRENDIZADO**

**Algoritmo:**
1. Detectar switch pressionado por 3 segundos
2. Entrar em "modo aprendizado"
3. LED pisca (feedback visual)
4. Próximo comando ACC:
   - Capturar endereço do comando
   - Gravar em CV513 (EEPROM offset 0)
5. Sair do modo aprendizado
6. Reset (ou continuar normal)

---

### **OPÇÃO 3: SWITCH + POM PARA CVs**

**Algoritmo:**
1. Detectar switch pressionado por 6 segundos
2. Entrar em "modo programação"
3. LED acende fixo (feedback visual)
4. Processar pacotes POM:
   - Ignorar verificação de endereço (aceitar qualquer)
   - Extrair endereço CV
   - Extrair dado
   - Aguardar 2º pacote idêntico
   - Gravar na EEPROM
5. Detectar switch novamente para sair
6. Sair do modo programação
7. Recarregar CVs (cfg_ld())

---

## ⚠️ CONSIDERAÇÕES IMPORTANTES

### **PROBLEMA 1: Switch no PD0 (Opções 2 e 3)**

- PD0 é RXD do UART - compartilhado
- Ruído pode causar falsos positivos
- Precisa resolver antes de implementar

**Soluções possíveis:**
- Capacitor maior (já testado 100uF)
- Debounce mais rigoroso (já tentado 5 amostras)
- Hardware alternativo (não viável para 50 placas)

---

### **PROBLEMA 2: Compatibilidade MRC (Todas opções)**

- MRC pode não suportar POM para Accessory
- Verificar documentação da central
- Testar se possível

**Soluções:**
- Se não suportar: Usar Opção 2 (não requer POM)
- Se suportar: Usar Opção 1 (mais simples)

---

### **PROBLEMA 3: Custo de Memória**

**Opção 1:** ~30-50 bytes
- Detecção de pacote POM
- Processamento de CV
- Gravação EEPROM

**Opção 2:** ~50-80 bytes
- Lógica de switch
- Modo aprendizado
- Captura de endereço

**Opção 3:** ~80-120 bytes
- Lógica de switch
- Modo programação
- Processamento POM completo
- Recarga de CVs

---

## 📋 PRÓXIMOS PASSOS

1. **Verificar compatibilidade MRC:**
   - Testar se central suporta POM para Accessory
   - Verificar documentação
   - Se não suportar, descartar Opção 1 e 3

2. **Se MRC suportar POM:**
   - Implementar Opção 1 (POM Direto)
   - Testar na bancada
   - Validar funcionamento

3. **Se MRC não suportar POM:**
   - Resolver problema do switch (PD0)
   - Implementar Opção 2 (Switch + Aprendizado)
   - Testar na bancada

4. **Se precisar de mais CVs:**
   - Resolver problema do switch (PD0)
   - Implementar Opção 3 (Switch + POM)
   - Testar na bancada

---

**Documento criado em 11/01/2026**  
**CityFX Project - POM Implementação Detalhes**
