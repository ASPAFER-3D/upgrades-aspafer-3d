# ANÁLISE POM - PROBLEMAS COMUNS E SOLUÇÕES

## 📋 PROBLEMA REPORTADO
- ✅ DCC funciona perfeitamente (ACC1-ACC8)
- ❌ POM não grava CV513 (LED não pisca)
- Central MRC: Menu CV → ENTER → Número → Enter (procedimento normal)

---

## 🔍 DESCOBERTAS DA PESQUISA

### **1. POM GERALMENTE SÓ ESCREVE, NÃO LÊ**
- **Fonte:** Fóruns DCC e documentação NCE
- **Implicação:** Não há confirmação de leitura no POM
- **Significado:** O LED pode não piscar mesmo que a gravação funcione
- **Teste necessário:** Verificar se CV513 foi realmente gravado (reiniciar decoder e testar novo endereço)

### **2. POM REQUER 2 PACOTES IDÊNTICOS (NMRA S-9.2.1)**
- **Padrão NMRA:** POM requer receber 2 pacotes idênticos antes de gravar
- **Razão:** Reduz erros de transmissão
- **Problema atual:** Código processa imediatamente após 1 pacote
- **Solução:** Adicionar buffer para comparar 2 pacotes consecutivos

### **3. CENTRAL MRC E ACCESSORY DECODERS**
- **Documentação MRC:** POM pode funcionar diferente para Accessory vs Locomotive
- **Problema comum:** Muitas centrais implementam POM principalmente para Locomotive Decoders
- **Verificação necessária:** Confirmar se MRC realmente envia POM para Accessory Decoders

### **4. FORMATO DE PACOTE POM**
- **Padrão NMRA S-9.2.1:** Formato específico para Accessory Decoders
- **Problema potencial:** Central pode usar formato ligeiramente diferente
- **Teste necessário:** Capturar pacotes reais enviados pela central (se possível)

### **5. DECODER PRECISA ESTAR NO ENDEREÇO CORRETO**
- **POM vs Service Mode:** Service Mode é broadcast, POM precisa do endereço correto
- **Implicação:** O decoder precisa estar configurado no endereço que a central está enviando
- **Teste:** Verificar se o endereço base do decoder está correto

---

## 💡 POSSÍVEIS CAUSAS DO PROBLEMA

### **CAUSA 1: Código processa apenas 1 pacote (falta 2 pacotes idênticos)**
- **Probabilidade:** ALTA
- **Solução:** Adicionar buffer para comparar 2 pacotes consecutivos
- **Complexidade:** MÉDIA

### **CAUSA 2: Detecção muito restritiva (máscaras incorretas)**
- **Probabilidade:** MÉDIA
- **Solução:** Simplificar detecção temporariamente para debug
- **Complexidade:** BAIXA

### **CAUSA 3: Central MRC não envia formato NMRA S-9.2.1**
- **Probabilidade:** MÉDIA
- **Solução:** Aceitar formatos alternativos ou usar Service Mode
- **Complexidade:** ALTA

### **CAUSA 4: POM não funciona para Accessory na central MRC**
- **Probabilidade:** BAIXA (usuário confirma que central suporta POM)
- **Solução:** Verificar documentação específica da central
- **Complexidade:** BAIXA

### **CAUSA 5: Checksum falhando**
- **Probabilidade:** MÉDIA
- **Solução:** Verificar cálculo de checksum (usar dcc_ln ao invés de 5 fixo)
- **Complexidade:** BAIXA

---

## 🔧 SOLUÇÕES RECOMENDADAS

### **SOLUÇÃO 1: Adicionar buffer para 2 pacotes idênticos (PRIORITÁRIO)**
```c
static uint8_t pom_buffer[5];
static uint8_t pom_count = 0;

static uint8_t is_pom_packet(void) {
    if(dcc_ln < 5) return 0;
    
    /* ... validações ... */
    
    /* Compara com pacote anterior */
    if(pom_count == 0) {
        /* Primeiro pacote: armazena */
        for(uint8_t i = 0; i < 5; i++) pom_buffer[i] = pkt[i];
        pom_count = 1;
        return 0;  /* Ainda não processa */
    } else {
        /* Segundo pacote: compara */
        uint8_t match = 1;
        for(uint8_t i = 0; i < 5; i++) {
            if(pom_buffer[i] != pkt[i]) {
                match = 0;
                break;
            }
        }
        if(match) {
            pom_count = 0;  /* Reset */
            return 1;  /* Processa */
        } else {
            /* Diferente: atualiza buffer */
            for(uint8_t i = 0; i < 5; i++) pom_buffer[i] = pkt[i];
            pom_count = 1;
            return 0;
        }
    }
}
```

### **SOLUÇÃO 2: Simplificar detecção temporariamente (DEBUG)**
- Aceitar qualquer pacote de 5 bytes com checksum válido
- Adicionar LED piscando para confirmar recepção
- Depois, refinar validações

### **SOLUÇÃO 3: Usar dcc_ln no checksum (CORREÇÃO)**
```c
/* ERRADO: */
for(uint8_t i = 0; i < 5; i++) x ^= pkt[i];

/* CORRETO: */
for(uint8_t i = 0; i < dcc_ln; i++) x ^= pkt[i];
```

### **SOLUÇÃO 4: Adicionar timeout para buffer de 2 pacotes**
- Se passar muito tempo sem segundo pacote, resetar buffer
- Evitar bloqueio permanente

---

## 📋 PRÓXIMOS PASSOS

1. **Implementar buffer de 2 pacotes idênticos** (Solução 1)
2. **Corrigir checksum para usar dcc_ln** (Solução 3)
3. **Adicionar debug visual temporário** (piscar LED quando receber qualquer pacote de 5 bytes)
4. **Testar se CV513 foi realmente gravado** (reiniciar decoder e testar novo endereço)
5. **Simplificar detecção se necessário** (Solução 2)

---

**Documento criado em:** 12/01/2026  
**Baseado em:** Pesquisa web sobre POM, NMRA S-9.2.1, central MRC
