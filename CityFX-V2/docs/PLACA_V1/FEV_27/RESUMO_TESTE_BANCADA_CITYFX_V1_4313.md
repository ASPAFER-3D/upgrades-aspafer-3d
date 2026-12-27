# CITYFX V1 – ATtiny4313 | Resumo para teste em bancada

## Qual é o último arquivo?

O **último e mais completo** é:

- **`CityFX_V1_4313_CLAUDE.c`** (na raiz de `CityFX_V1`)
- Versão **2.0 FULL** (04/02/2026)
- Inclui: DCC accessory, **Service Mode**, **POM**, ACK, EEPROM com CRC e estado persistente.

Na pasta **FEV 04** existe **`CityFX_v1_4313_Full_04.c`**, que é uma versão mais simples (só DCC accessory, sem Service Mode). Para teste completo em bancada, use o **CLAUDE.c**.

---

## Hardware (placa V1)

| Item        | Pino  | Função                          |
|------------|-------|----------------------------------|
| Saídas     | PB0–PB7 | 8 saídas (luzes/efeitos)       |
| LED status | PD1   | Indicação visual                 |
| Entrada DCC| PD2   | INT0 – sinal DCC                 |
| MCU        | ATtiny4313 @ 8 MHz (RC interno) | |

**Fuses:** Low 0xE4, High 0xDF, Ext 0xFF  

**Compilação:**  
`avr-gcc -mmcu=attiny4313 -Os -DF_CPU=8000000UL -o CityFX_V1_4313.elf CityFX_V1_4313_CLAUDE.c`

---

## Lógica e funcionamento (resumo)

### 1. Boot

- **4 piscadas rápidas** (LED + todas as saídas): confirma que o firmware subiu.
- Depois: **1 piscada longa** = modo **Separado** (8 endereços); **2 piscadas longas** = modo **Unificado** (1 endereço).
- Carrega CVs e estado das saídas da EEPROM (CV559). Se havia saídas ligadas, os efeitos são reiniciados.

### 2. DCC (recepção)

- **INT0** em **borda de descida** em PD2.
- **Timer1** com prescaler /8 para medir largura dos pulsos (1 µs/tick @ 8 MHz).
- **Threshold:** &lt; 150 µs = bit 1, ≥ 150 µs = bit 0 (testado em bancada).
- Ruído &lt; 50 µs ignorado; gap &gt; 500 µs = reset e novo pacote.
- Preâmbulo: mínimo **10 bits** para pacote normal; **20 bits** para **Service Mode** (programação na programação track).

### 3. Tipos de pacote tratados

- **Accessory (comando de saída):**  
  Formato NMRA: `10AAAAAA 1AAACDDD` → endereço acessório + par + ativar/desativar.
- **Modo Separado (CV545=0):** endereços **my_addr** a **my_addr+7** (8 saídas independentes).
- **Modo Unificado (CV545=1):** um único endereço **my_addr** liga/desliga **todas** as 8 saídas.
- **POM (Programming on Main):** pacote com 5 bytes e byte 2 com 0xE0 → Write Byte ou Write Bit nas CVs (na via principal).
- **Service Mode:** preâmbulo longo (≥20 bits) na programação track → Direct CV (Verify Byte, Write Byte, Write Bit) e **ACK** de 60 ms nas saídas.

### 4. Service Mode (programação track)

- Ativo enquanto chegam pacotes de Service Mode; **timeout 5 s** sem pacote desliga o modo.
- **ACK:** pulso de **60 ms** com todas as saídas em 1 (e LED ligado), conforme NMRA / ServoPoint.
- Operações: **Verify Byte**, **Write Byte**, **Write Bit** (formato NMRA Direct CV).

### 5. EEPROM e CVs

- **Magic bytes** ‘C’ e ‘F’ em EE_MAGIC1/EE_MAGIC2; se não bater, grava defaults e CRC.
- **CRC** (XOR dos CVs) para consistência; **read-before-write** para reduzir desgaste.
- **CVs suportados:**

| CV   | Conteúdo           | Observação              |
|------|--------------------|-------------------------|
| 513  | Endereço base      | 1–255                   |
| 545  | Modo               | 0=Separado, 1=Unificado |
| 546  | Tempo              | 1–255 (x20 ms)          |
| 547  | Intensidade        | 0–255                   |
| 559  | Estado persistente | Bitmap das 8 saídas     |
| 560–567 | Efeito por saída | 0–8 (um por canal)      |

### 6. Efeitos (por canal, CV560–567)

- **0 – ON/OFF:** ligado = máximo.
- **1 – PULSE:** liga por um tempo (CV546), depois desliga e tira a saída do `outputs_on`.
- **2 – BLINK:** alterna ligado/desligado com período em CV546.
- **3 – FLUOR:** partida com “acendimento”, depois flicker aleatório.
- **4 – RANDOM:** liga/desliga em intervalos aleatórios.
- **5 – TV:** variação aleatória de brilho (4 níveis).
- **6 – SODIO:** subida em 3 fases até máximo (simula vapor de sódio).
- **7 – SOLDA:** faíscas e variação de brilho (usa cfg_intens).
- **8 – STROBO:** flashes curtos com período relacionado a CV546.

Cada efeito usa **out_phase**, **out_timer** e **out_pwm** por canal; ao **ativar** um canal (DCC), chama-se **start_effect(ch)** para inicializar o estado do efeito.

### 7. Saída (PWM 4 níveis)

- **0%** = desligado  
- **33%** = 1 de 3 ticks  
- **66%** = 2 de 3 ticks  
- **100%** = sempre ligado  

Tick de efeitos ≈ **20 ms** (Timer0); contador **pwm_cnt** 0–2 para fracionar o ciclo. **update_outputs()** aplica **out_pwm[]** às saídas físicas (PORTB).

### 8. Estado persistente

- Ao mudar **outputs_on** (comando DCC accessory), grava **CV559** na EEPROM (estado das 8 saídas).
- No boot, **cfg_load()** lê CV559 e restaura **outputs_on**; em seguida **start_effect()** é chamado para cada canal ligado.

### 9. Loop principal

1. **wdt_reset()** (watchdog 4 s).
2. Se **pkt_ok**: **dcc_process()** (accessory, POM ou Service Mode) e limpa **pkt_ok**.
3. A cada **tick** (~20 ms):
   - Decrementa **led_tmr** e **sm_timeout** (Service Mode).
   - Atualiza **pwm_cnt** (0→1→2→0).
   - Se há saídas ligadas e **não** está em Service Mode: **process_effects()**.
   - **update_outputs()**.
   - Atualiza **rnd_seed** com TCNT1 (ruído).

---

## Checklist rápido para teste em bancada

1. **Alimentação e boot:** 4 piscadas (LED + saídas) e 1 ou 2 piscadas longas (modo).
2. **DCC na via principal:** endereço 1 (ou o programado em CV513); modo Separado: endereços 1–8 acionam canais 0–7; modo Unificado: um endereço liga/desliga tudo.
3. **Efeitos:** alterar CV560–567 e acionar cada canal; conferir PULSE, BLINK, FLUOR, RANDOM, TV, SODIO, SOLDA, STROBO.
4. **Service Mode (programação track):** ler/escrever CV513, CV545, CV546, CV547, CV559, CV560–567; verificar ACK (60 ms nas saídas) e LED.
5. **POM (via principal):** enviar Write Byte/Write Bit para as mesmas CVs e confirmar mudança de endereço/modo/efeito/estado.
6. **Persistência:** ligar algumas saídas, desligar alimentação e religar; estado deve voltar (CV559).
7. **Watchdog:** deixar sem DCC por mais de 4 s; o MCU deve resetar (LED faz nova sequência de boot).

Use **CityFX_V1_4313_CLAUDE.c** como referência de lógica e de teste em bancada.
