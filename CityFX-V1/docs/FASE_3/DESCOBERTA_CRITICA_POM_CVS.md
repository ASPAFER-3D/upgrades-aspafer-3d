# DESCOBERTA CRÍTICA - POM PARA ACCESSORY DECODERS

## 🔍 **PROBLEMA #1: Muitas centrais NÃO suportam CVs > 255**

**Fontes:**
- JMRI: "Some DCC systems manufactured by Digitrax and NCE cannot program CVs greater than 255."
- Intermountain-railway: "Some Digitrax and NCE DCC systems cannot program CVs higher than 255."

**Sistemas que NÃO programam CVs > 255:**
- Digitrax DCS51 Zephyr Extra
- Digitrax DT400 throttle
- NCE PowerPro (quando na programming track)

**IMPORTANTE:** Isso pode incluir a central MRC também!

---

## 🔍 **PROBLEMA #2: NMRA mudou os CVs de Accessory para 1-512**

**Fonte:** JMRI Documentation

**Tradução:**
> "A NMRA revisou os CVs de Accessory Decoders para reconhecer que, embora o padrão reserve CVs 1-512, com 513-1024 disponíveis, decoders mais antigos podem não ter seguido o padrão. Fabricantes desviaram do padrão por várias razões, como o software da central não ter a capacidade de endereçar CVs maiores que 512. A revisão realocou os CVs de 512-1024 para o range 1-512."

**Isso significa:**
- CV513 → CV1 (endereço)
- CV521 → CV9 (endereço high)
- Decoders DEVEM suportar AMBOS os ranges!

---

## 🔍 **PROBLEMA #3: Dois formatos de pacote POM**

**Fonte:** NMRA S-9.2.1

### **FORMATO NOVO (recomendado):**
```
{preamble} 10AAAAAA 0 1ĀĀĀ1AA0 0 (1110GGVV 0 VVVVVVVV 0 DDDDDDDD) 0 EEEEEEEE 1
```
- Byte 0: `10AAAAAA` (Accessory)
- Byte 1: `1ĀĀĀ1AA0` (bit 7=1, bit 3=1 = POM flag)

### **FORMATO LEGADO (Appendix A - compatibilidade):**
```
{preamble} 0 10AAAAAA 0 0AAA11VV 0 VVVVVVVV 0 DDDDDDDD 0 EEEEEEEE 1
```
- Byte 0: `0`
- Byte 1: `10AAAAAA` (Accessory)
- Byte 2: `0AAA11VV` (bit 7=0, bit 3=1 = POM flag)

**Diferença chave:**
- NOVO: Byte 1 tem bit 7=1, bit 3=1
- LEGADO: Byte 2 tem bit 7=0, bit 3=1

---

## 🎯 **SOLUÇÕES PARA CITYFX**

### **OPÇÃO A: Usar CVs 1-512 (RECOMENDADO para compatibilidade máxima)**

**Mapeamento:**
| CV Atual | CV Novo | Função |
|----------|---------|--------|
| CV513 | CV1 | Endereço low |
| CV521 | CV9 | Endereço high |
| CV523 | CV11 | Velocidade efeitos |
| CV551-558 | CV39-46 | Modo por saída |

**VANTAGEM:** Qualquer central pode programar (incluindo antigas)!

**DESVANTAGEM:** Quebra compatibilidade com código existente que usa CV513

---

### **OPÇÃO B: Suportar AMBOS os ranges (IDEAL)**

**Implementação:**
```c
static uint8_t cv_to_offset(uint16_t cv) {
    /* Suporta tanto CV1-512 quanto CV513-1024 */
    if(cv >= 513) {
        /* Range antigo (513-1024): converte para 1-512 */
        cv -= 512;
    }
    
    /* CV1 = offset 0, CV2 = offset 1, etc */
    if(cv < 1 || cv > 512) return 0xFF;  /* Inválido */
    
    return (uint8_t)(cv - 1);  /* CV1 = offset 0 */
}
```

**Processamento:**
```c
static void process_pom(void) {
    uint16_t cv = ((pkt[2] & 0x03) << 8) | pkt[3];  /* CV - 1 */
    uint8_t value = pkt[4];
    uint16_t cv_num = cv + 1;  /* CV real */
    
    /* Suporta AMBOS: CV1 e CV513 */
    uint8_t offset = cv_to_offset(cv_num);
    if(offset == 0xFF) return;  /* CV inválido */
    
    /* Grava na EEPROM */
    eew(offset, value);
    
    /* Recalcula base_addr se for CV1 ou CV513 */
    if(cv_num == 1 || cv_num == 513) {
        base_addr = ((eer(CV_ADDR_H) & 0x07) << 8) | value;
        if(base_addr < 1 || base_addr > 2040) base_addr = 1;
    }
    
    ack_visual();
}
```

**VANTAGENS:**
- ✅ Compatível com centrais antigas (CV1-512)
- ✅ Compatível com centrais novas (CV513-1024)
- ✅ Máxima compatibilidade

---

### **OPÇÃO C: Detectar formato e mapear automaticamente**

**Implementação:**
```c
/* Detecta formato do pacote (NOVO ou LEGADO) */
static uint8_t is_pom_packet_legacy(void) {
    if(dcc_ln < 5) return 0;
    
    /* Formato LEGADO: Byte 0 = 0, Byte 1 = 10AAAAAA, Byte 2 = 0AAA11VV */
    if(pkt[0] == 0 && (pkt[1] & 0xC0) == 0x80 && (pkt[2] & 0x08) == 0x08) {
        /* Reorganiza bytes para formato padrão */
        /* ... */
        return 1;
    }
    
    return 0;
}
```

**VANTAGEM:** Suporta ambos os formatos de pacote

**DESVANTAGEM:** Mais complexo, mais memória

---

## 📋 **RECOMENDAÇÃO PARA CITYFX**

### **RECOMENDAÇÃO: OPÇÃO B (Suportar AMBOS os ranges)**

**Por quê?**
1. ✅ Máxima compatibilidade (centrais antigas E novas)
2. ✅ Não quebra código existente (ainda aceita CV513)
3. ✅ Permite usar CV1 para centrais que não suportam > 255
4. ✅ Implementação simples (apenas função de mapeamento)

**Implementação:**
1. Criar função `cv_to_offset()` que mapeia CV1-512 e CV513-1024
2. Modificar `process_pom()` para usar mapeamento
3. Testar com CV1 primeiro (mais compatível)
4. Depois testar com CV513 (se central suportar)

---

## 🔧 **PRÓXIMOS PASSOS**

1. **Confirmar qual opção implementar** (recomendo OPÇÃO B)
2. **Modificar código para suportar CV1 E CV513**
3. **Testar com CV1 primeiro** (mais compatível com MRC)
4. **Depois testar com CV513** (se necessário)

---

**Documento criado em:** 12/01/2026  
**Baseado em:** Pesquisa web sobre POM, NMRA S-9.2.1, limitações de centrais DCC
