# OPÇÃO 3: CHECKLIST DE IMPLEMENTAÇÃO
## Passos para implementar POM + Switch para CVs

---

## ✅ PRÉ-REQUISITOS

### **1. Resolver Problema do Switch (PD0)**
- [ ] Verificar switch periodicamente (não a cada iteração)
- [ ] Processar DCC primeiro, verificar switch depois
- [ ] Testar na bancada (sem entrar em modo programação)
- [ ] Validar que não bloqueia recepção DCC

### **2. Validar POM na Central**
- [ ] Testar se central suporta POM para Accessory
- [ ] Validar formato dos pacotes POM
- [ ] Testar gravação de CV pelo Main Track
- [ ] Validar que funciona com decoder atual

### **3. Analisar Código ASM do Lydo**
- [ ] Ler código ASM (Opções 1 e 2)
- [ ] Entender lógica de detecção POM
- [ ] Entender lógica de gravação CV
- [ ] Entender lógica de 2 pacotes idênticos
- [ ] Identificar diferenças para Opção 3

---

## 🔧 IMPLEMENTAÇÃO

### **FASE 1: Detecção de Switch (6 segundos)**

- [ ] Verificar switch periodicamente (contador)
- [ ] Debounce rigoroso (5 amostras + unanimidade)
- [ ] Detectar long-press de 6 segundos
- [ ] Entrar em "modo programação"
- [ ] LED acende fixo (feedback visual)
- [ ] Testar na bancada

### **FASE 2: Modo Programação**

- [ ] Flag `in_prog_mode` (0 = normal, 1 = programação)
- [ ] Processar pacotes POM quando em modo programação
- [ ] Ignorar verificação de endereço (aceitar qualquer)
- [ ] Feedback visual (LED acende fixo)
- [ ] Testar na bancada

### **FASE 3: Processamento POM**

- [ ] Detectar formato POM (byte 1: bit3 = 1)
- [ ] Verificar formato CV Access Long Form (byte 2: 1110GGVV)
- [ ] Extrair endereço CV (VV + VVVVVVVV)
- [ ] Extrair dado (DDDDDDDD)
- [ ] Aguardar 2 pacotes idênticos
- [ ] Gravar na EEPROM (offset = CV-1)
- [ ] Testar na bancada

### **FASE 4: Saída do Modo Programação**

- [ ] Detectar switch pressionado novamente (2 segundos)
- [ ] Sair do "modo programação"
- [ ] LED apaga
- [ ] Recarregar CVs (`cfg_ld()`)
- [ ] Continuar normal (Main Track)
- [ ] Testar na bancada

---

## 🧪 TESTES

### **TESTE 1: Switch Funciona?**
- [ ] Pressionar switch por 6 segundos
- [ ] LED acende fixo?
- [ ] Entra em modo programação?
- [ ] Main Track para de funcionar (esperado)?

### **TESTE 2: POM Funciona?**
- [ ] Central envia pacote POM
- [ ] Decoder recebe pacote?
- [ ] Processa formato POM?
- [ ] Aguarda 2 pacotes idênticos?
- [ ] Grava CV na EEPROM?
- [ ] CV gravado corretamente?

### **TESTE 3: Saída Funciona?**
- [ ] Pressionar switch novamente (2 segundos)
- [ ] LED apaga?
- [ ] Sai do modo programação?
- [ ] CVs recarregam?
- [ ] Main Track volta a funcionar?

### **TESTE 4: Main Track Continua Funcionando?**
- [ ] Após sair do modo programação
- [ ] ACC1-F1/F2 funcionam?
- [ ] Efeitos funcionam?
- [ ] EEPROM funciona?
- [ ] Estado das saídas preservado?

### **TESTE 5: Múltiplos CVs**
- [ ] Gravar CV513 (endereço)
- [ ] Gravar CV523 (velocidade)
- [ ] Gravar CV531-538 (efeitos/modos)
- [ ] Todos gravam corretamente?
- [ ] Decoder funciona após gravar?

---

## ⚠️ PROBLEMAS POTENCIAIS

### **PROBLEMA 1: Switch (PD0) - Ruído**
- [ ] Falso positivo ao entrar em modo programação?
- [ ] Falso positivo ao sair do modo programação?
- [ ] Main Track para de funcionar sozinho?

**Soluções:**
- Verificar switch periodicamente
- Processar DCC primeiro
- Debounce mais rigoroso

---

### **PROBLEMA 2: POM não Funciona**
- [ ] Central não suporta POM para Accessory?
- [ ] Formato de pacote incorreto?
- [ ] CV não grava na EEPROM?

**Soluções:**
- Validar formato dos pacotes
- Testar com decoder simples primeiro
- Verificar documentação da central

---

### **PROBLEMA 3: Memória**
- [ ] Código não cabe no ATtiny2313A?
- [ ] Modelo A: Passa de 2048 bytes?
- [ ] Modelo B: Aumenta ainda mais?

**Soluções:**
- Otimizar código
- Remover funcionalidades não essenciais
- Considerar ATtiny4313 (4KB) se necessário

---

## 📋 CONCLUSÃO

**Opção 3 é viável se:**
1. ✅ Switch (PD0) funcionar corretamente
2. ✅ Central suportar POM para Accessory
3. ✅ Custo de memória permitir

**Status atual:**
- ⏳ Aguardando validação do switch
- ⏳ Aguardando validação do POM
- ⏳ Aguardando análise do código ASM

---

**Documento criado em 11/01/2026**  
**CityFX Project - Opção 3 Checklist**
