# DEBUG CITYFX_C - NÃO FUNCIONA COM ENDEREÇO 9

## 🔍 PROBLEMA IDENTIFICADO

O CITYFX_C não está funcionando com endereço 9, mas o CITYFX_B funciona com endereço 10.

## ⚠️ POSSÍVEIS CAUSAS

### 1. EEPROM COM DADOS ANTIGOS
- Se você gravou o CITYFX_B antes, a EEPROM tem signature 'C' 'G'
- O CITYFX_C espera signature 'C' 'C'
- Quando o CITYFX_C carrega, ele detecta signature diferente e chama `cfg_def()`
- Mas se você mudou `DEFAULT_ADDR_LOW` para 9 no código, ele deve gravar 9

### 2. VERIFICAÇÃO NECESSÁRIA

**Teste 1: Verificar se o LED pisca ao receber comando**
- Se o LED não pisca: problema na recepção DCC ou endereço errado
- Se o LED pisca mas saídas não funcionam: problema no processamento

**Teste 2: Limpar EEPROM**
- Gravar o CITYFX_C novamente (isso deve limpar a EEPROM se a signature for diferente)
- Ou usar um programador para limpar a EEPROM antes de gravar

**Teste 3: Verificar endereço na EEPROM**
- O código carrega: `my_addr = ((eer(CV_ADDR_H) & 0x07) << 8) | eer(CV_ADDR_L);`
- Se `CV_ADDR_L` na EEPROM não for 9, o endereço estará errado

## ✅ SOLUÇÃO SUGERIDA

1. **Compilar o CITYFX_C com `DEFAULT_ADDR_LOW = 9`**
2. **Gravar no MCU** (isso deve limpar a EEPROM se a signature for diferente)
3. **Testar ACC9 F1/F2** na central DCC

## 📝 DIFERENÇAS ENTRE CITYFX_B E CITYFX_C

| Item | CITYFX_B | CITYFX_C |
|------|----------|----------|
| Signature EEPROM | 'C' 'G' | 'C' 'C' |
| Efeitos | FLUOR, RANDOM, TV | SODIO, SOLDA |
| start_effect() | Sim (inicializa efeitos) | Não (não precisa) |
| Boot com outputs_on | Reinicia efeitos | Não reinicia (OK para SODIO/SOLDA) |

## 🔧 CÓDIGO ESTÁ CORRETO

O código do CITYFX_C está correto e idêntico ao CITYFX_B (exceto pelos efeitos). O problema provavelmente é:
- EEPROM com dados antigos
- Endereço não sendo carregado corretamente
- Ou problema na recepção DCC (menos provável)
