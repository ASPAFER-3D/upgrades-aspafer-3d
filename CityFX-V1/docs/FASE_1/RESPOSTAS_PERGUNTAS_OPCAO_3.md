# RESPOSTAS - PERGUNTAS OPÇÃO 3
## Decisões para Implementação

---

## ❓ PERGUNTA 1: S1 com capacitor 100uF funcionando melhor?

**RESPOSTA:** ⏳ **NÃO SABEMOS AINDA - PRECISA TESTAR**

**Contexto:**
- Problema anterior: Ruído no PD0 (RXD) causava falsos positivos
- Já tentado: 5 amostras + unanimidade
- Já tentado: Capacitor 100uF
- Solução no plano: Verificar S1 periodicamente (não a cada iteração)

**Recomendação:**
- ✅ **Testar primeiro** antes de implementar Opção 3
- ✅ **Verificar S1 periodicamente** (contador a cada 100 iterações)
- ✅ **Processar DCC primeiro**, verificar S1 depois
- ✅ **Se funcionar:** Implementar Opção 3
- ✅ **Se não funcionar:** Considerar Opção 1 (POM Direto) ou manter defaults

---

## ❓ PERGUNTA 2: Tempo de long-press?

**OPÇÕES:**
- **3 segundos:** Mais rápido, pode acionar acidentalmente
- **6 segundos:** Mais seguro, menos acionamento acidental

**RECOMENDAÇÃO:** ✅ **6 SEGUNDOS**

**Por quê:**
- ✅ Mais seguro contra acionamento acidental
- ✅ Dá tempo para o usuário perceber
- ✅ Feedback visual (LED) fica mais claro
- ✅ Padrão comum em outros decoders
- ✅ Não é muito tempo (ainda é aceitável)

**Implementação:**
- `LONG_PRESS_MS = 6000` (6 segundos)
- Verificar periodicamente (ex: a cada 100ms)
- 60 verificações = 6 segundos

---

## ❓ PERGUNTA 3: Timeout automático?

**OPÇÕES:**
- **30 segundos:** Sugestão do plano
- **60 segundos:** Mais tempo, mas pode esquecer no modo
- **Sem timeout:** Precisa sempre apertar S1

**RECOMENDAÇÃO:** ✅ **30 SEGUNDOS**

**Por quê:**
- ✅ Protege contra esquecer no modo programação
- ✅ Tempo suficiente para programar vários CVs
- ✅ Usuário pode sair manualmente com S1 se necessário
- ✅ Bom equilíbrio entre segurança e usabilidade
- ✅ Não é muito tempo (não atrapalha)

**Implementação:**
- `PROG_TIMEOUT_TICKS = 1500` (1500 x 20ms = 30 segundos)
- Reset timeout a cada CV gravado
- Decrementar a cada tick (20ms)
- Se timeout = 0, sair do modo programação

---

## ❓ PERGUNTA 4: Criar código de DETECÇÃO primeiro?

**RESPOSTA:** ✅ **SIM! EXCELENTE IDEIA!**

**Por quê:**
- ✅ Código pequeno (~100 bytes)
- ✅ Permite testar se MRC envia formato correto
- ✅ Valida antes de implementar tudo
- ✅ Reduz risco de erro
- ✅ Feedback rápido

**SUGESTÃO:**

### **Versão de Teste (Apenas Detecção):**

**Funcionalidade:**
1. Verificar S1 por 6 segundos → Entra em modo programação
2. LED acende fixo
3. Detectar pacotes POM
4. LED pisca 3x quando detecta POM (não grava ainda)
5. Logar formato dos pacotes (se possível)
6. Sair do modo programação (S1 ou timeout)

**Código necessário:**
- Detecção de S1 (6 segundos)
- Modo programação (flag)
- Detecção de pacote POM (função `is_pom_packet()`)
- Feedback visual (LED)
- Timeout

**Benefícios:**
- ✅ Valida se MRC envia POM
- ✅ Valida formato dos pacotes
- ✅ Testa detecção antes de implementar gravação
- ✅ Código pequeno (~100 bytes)
- ✅ Fácil de testar

**Próximo passo:**
- Testar na bancada
- Validar formato dos pacotes
- Se funcionar: Implementar gravação completa

---

## 📋 RESUMO DAS DECISÕES

### **DECISÃO 1: Long-press**
✅ **6 SEGUNDOS** (recomendado)

### **DECISÃO 2: Timeout**
✅ **30 SEGUNDOS** (recomendado)

### **DECISÃO 3: Código de Detecção**
✅ **SIM, CRIAR PRIMEIRO** (recomendado)

### **DECISÃO 4: S1 com capacitor**
⏳ **TESTAR PRIMEIRO** (antes de implementar)

---

## 🎯 PRÓXIMOS PASSOS

1. ✅ **Decisões tomadas:** Long-press 6s, Timeout 30s, Detecção primeiro
2. ⏳ **Testar S1:** Verificar se funciona com verificação periódica
3. ⏳ **Criar código de detecção:** Versão de teste (~100 bytes)
4. ⏳ **Testar na bancada:** Validar formato dos pacotes POM
5. ⏳ **Implementar gravação:** Após validar detecção

---

**Documento criado em 11/01/2026**  
**CityFX Project - Respostas Perguntas Opção 3**
