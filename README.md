# Torrador de Café — Controle via Modbus RTU + Artisan

Firmware para **Arduino UNO** que atua como escravo **Modbus RTU**, integrando
os sensores e atuadores de um torrador de café ao software de torra
[Artisan](https://artisan-scope.org/). O Artisan lê os sensores (temperaturas,
peso etc.) e escreve os comandos (potência, exaustor, tambor, portas).

```
 Artisan (PC, mestre Modbus) ──USB/serial 9600 8N1── Arduino UNO (escravo, ID 1) ── sensores / atuadores
```

## Sumário

1. [Estrutura do repositório](#1-estrutura-do-repositório)
2. [Hardware e ligações](#2-hardware-e-ligações)
3. [Gravar o firmware no Arduino](#3-gravar-o-firmware-no-arduino)
4. [Testar sem o Artisan (`mbtest.py`)](#4-testar-sem-o-artisan-mbtestpy)
5. [Configurar o Artisan](#5-configurar-o-artisan)
6. [Calibrar a balança](#6-calibrar-a-balança)
7. [Solução de problemas](#7-solução-de-problemas)
8. [Histórico técnico: biblioteca × implementação própria](#8-histórico-técnico-biblioteca--implementação-própria)
9. [Limitações conhecidas](#9-limitações-conhecidas)

---

## 1. Estrutura do repositório

| Caminho | Descrição |
|---|---|
| `RoasterModbusLib/RoasterModbusLib.ino` | Firmware usando a biblioteca **ModbusRTUSlave** (CMB27) — **recomendado** |
| `RoasterModbus/RoasterModbus.ino` | Mesmo firmware com Modbus RTU **implementado do zero** (sem biblioteca) |
| `docs/REGISTER_MAP.md` | Mapa de registradores — o "contrato" entre Arduino e Artisan |
| `mbtest.py` | Script de teste em Python (pymodbus), sem precisar do Artisan |
| `diagnostics/` | Sketches mínimos usados para diagnosticar a comunicação serial/Modbus |
| `testes_sensor_peso/` | Ensaios de longa duração da célula de carga: dados (`csvs/`, colunas `time_seconds,raw,weight`) e gráficos (`graphs/`) |
| `artisanTelaConfigurada.jpeg` | Captura da tela do Artisan com o perfil do torrador |

Os dois firmwares têm **o mesmo mapa de registradores, pinos e parâmetros**
(ID 1, 9600 8N1). A configuração do Artisan é idêntica para qualquer um deles;
grave apenas um.

## 2. Hardware e ligações

**Placa:** Arduino UNO (testado com clone de chip USB-serial CH340).

### Sensores

| Sensor | Pinos | Registrador |
|---|---|---|
| MLX90614 (infravermelho, I²C) | SDA = A4, SCL = A5 | IR0 temperatura do grão (BT), IR4 ambiente |
| HX711 + célula de carga | DT = D8, SCK = D9 | IR15 peso (g) |
| Sensor de fluxo de ar (analógico) | A0 | IR12 |
| Fim de curso porta de carga | A1 (pull-up interno, HIGH = fechada) | IR13 |
| Fim de curso porta de descarga | A2 (pull-up interno, HIGH = fechada) | IR14 |

ET, temperatura de entrada/exaustão, cor do grão e RPM real ainda são *stubs*
(marcados com `TODO` no código) e retornam 0.

### Atuadores

| Saída | Pino | Tipo | Controlado por |
|---|---|---|---|
| Fonte de calor | D3 | PWM | HR1 (0–100 %) × coil 5 |
| Exaustor | D5 | PWM | HR3 (0–100 %) |
| Motor do tambor | D6 | PWM | HR0 (0–60 RPM) × coil 4 |
| Agitador / vento de resfriamento | D10 | PWM | HR4 (0–100 %) × coil 3 |
| Ventilador de resfriamento | D7 | relé | coil 2 |
| Porta de carga | D4 | relé | coil 0 |
| Porta de descarga | D12 | relé | coil 1 |
| Habilita driver do tambor | D11 | digital | coil 4 |
| Relé mestre do aquecimento | D13 | relé | coil 5 |

"× coil" significa que o PWM só sai se a coil correspondente estiver ligada.
Todas as saídas são ativas em nível **HIGH**. O mapa completo, com escalas,
está em [`docs/REGISTER_MAP.md`](docs/REGISTER_MAP.md).

## 3. Gravar o firmware no Arduino

### Bibliotecas (versões testadas)

| Biblioteca | Versão | Usada por |
|---|---|---|
| Adafruit MLX90614 Library | 2.1.7 | os dois firmwares |
| HX711 Arduino Library (bogde) | 0.7.5 | os dois firmwares |
| ModbusRTUSlave (CMB27) | 3.1.2 | só `RoasterModbusLib` (instala junto ModbusADU, ModbusRTUComm, ModbusSlaveLogic) |

### Pela IDE do Arduino

1. *Ferramentas ▸ Gerenciar Bibliotecas*: instale as bibliotecas acima.
2. Abra `RoasterModbusLib/RoasterModbusLib.ino` (ou `RoasterModbus/RoasterModbus.ino`).
3. *Placa*: **Arduino Uno**; *Porta*: a do Arduino (Linux `/dev/ttyUSB0`, Windows `COMx`).
4. Clique em **Carregar**.

### Pelo `arduino-cli`

```bash
arduino-cli core install arduino:avr
arduino-cli lib install "Adafruit MLX90614 Library" "HX711 Arduino Library" "ModbusRTUSlave"
arduino-cli compile -b arduino:avr:uno RoasterModbusLib
arduino-cli upload  -b arduino:avr:uno -p /dev/ttyUSB0 RoasterModbusLib
```

> **Não abra o Serial Monitor** com o firmware rodando: a serial USB é usada pelo
> Modbus, e só um programa pode usar a porta por vez. No Linux, o usuário precisa
> estar no grupo que tem acesso à porta (`uucp` no Arch, `dialout` no Debian/Ubuntu).

## 4. Testar sem o Artisan (`mbtest.py`)

Lê os 16 registradores de sensores e imprime os valores já em escala. Feche o
Artisan antes de rodar.

```bash
python -m venv .mbvenv
.mbvenv/bin/pip install pymodbus pyserial     # pymodbus 3.10 ou mais novo
.mbvenv/bin/python mbtest.py                  # uma leitura
.mbvenv/bin/python mbtest.py --loop           # atualiza a cada 0,5 s (Ctrl+C sai)
```

A porta (`PORT`) e a velocidade (`BAUD`) ficam no topo do script. Saída esperada
(exemplo): `reg  0  BT (Bean Temp)  raw=305 -> 30.5`.

## 5. Configurar o Artisan

Testado com Artisan **4.x**. Os nomes dos menus abaixo são os da interface em
inglês.

> **Atenção à ordem das entradas:** no Artisan, a **Input 1 vira a curva BT** e a
> **Input 2 vira a curva ET** (no código do Artisan, `canvas.sample_main_device`
> recebe as entradas nessa ordem). Nos dispositivos extras não há inversão: a
> primeira entrada do par vai para a curva 1 e a segunda para a curva 2.

### 5.1 Porta Modbus — *Config ▸ Port… ▸ aba MODBUS*

| Campo | Valor |
|---|---|
| Comm Port | porta do Arduino (`/dev/ttyUSB0`, `COM5`…) |
| Baud Rate | `9600` |
| Byte Size / Parity / Stopbits | `8` / `N` / `1` |
| Timeout | `1.0` |
| Retries | `1` a `3` |
| Delay | `2.0` — o UNO reinicia ao abrir a porta e leva ~2 s para voltar |
| Type | `Serial RTU` |

### 5.2 Entradas (sensores) — mesma aba MODBUS

Para todas: **Device = 1**, **Function = 4** (Input Register), **Mode = C**.
**Decode:** `sInt16` nas temperaturas (Inputs 1–5, aceitam valores negativos) e
`uInt16` nas demais.

| Input | Register | Divider | Vira a curva |
|:---:|:---:|:---:|---|
| 1 | 0 | 1/10 | **BT** (temperatura do grão) |
| 2 | 1 | 1/10 | **ET** (ambiente do tambor) |
| 3 | 2 | 1/10 | curva 1 do extra *+MODBUS 34* (Inlet) — opcional |
| 4 | 3 | 1/10 | curva 2 do extra *+MODBUS 34* (Exhaust) — opcional |
| 5 | 4 | 1/10 | curva 1 do extra *+MODBUS 56* → **Ambiente** |
| 6 | 8 | — | curva 2 do extra *+MODBUS 56* → **Potência %** |
| 7 | 9 | — | curva 1 do extra *+MODBUS 78* → **Exaustor %** |
| 8 | 15 | — | curva 2 do extra *+MODBUS 78* → **Peso (g)** |

### 5.3 Dispositivos — *Config ▸ Device…*

- Aba **ET/BT** → **Meter** → `MODBUS`.
- Aba **Extra Devices** → **Add** para cada linha:

| Device | Label 1 | Label 2 |
|---|---|---|
| `+MODBUS 56` | Ambiente | Potência % |
| `+MODBUS 78` | Exaustor % | Peso |
| `+MODBUS 34` (opcional) | Inlet | Exhaust |

Marque em **LCD**/**Curve** quais canais aparecem no gráfico e nos mostradores.

### 5.4 Botões (coils) — *Config ▸ Events… ▸ aba Buttons*

Um botão por comando, com **Action = Modbus Command**. O comando `wcoil(device, coil, valor)`
escreve uma coil (função 05).

| Botão | Comando | | Botão | Comando |
|---|---|---|---|---|
| Aquecimento ON | `wcoil(1,5,1)` | | Aquecimento OFF | `wcoil(1,5,0)` |
| Tambor ON | `wcoil(1,4,1)` | | Tambor OFF | `wcoil(1,4,0)` |
| Ventilador resfr. ON | `wcoil(1,2,1)` | | Ventilador resfr. OFF | `wcoil(1,2,0)` |
| Agitador ON | `wcoil(1,3,1)` | | Agitador OFF | `wcoil(1,3,0)` |
| Abrir carga | `wcoil(1,0,1)` | | Fechar carga | `wcoil(1,0,0)` |
| Abrir descarga | `wcoil(1,1,1)` | | Fechar descarga | `wcoil(1,1,0)` |

### 5.5 Sliders (valores contínuos) — *Config ▸ Events… ▸ aba Sliders*

**Action = Modbus Command** em todos. `writeSingle(device, registrador, {})` escreve
um holding register (função 06) com o valor do slider no lugar de `{}`.

A ordem abaixo casa com os nomes padrão dos sliders do Artisan
(Air, Drum, Damper, Burner). Para trocar os nomes, use *Config ▸ Events… ▸ aba Config*.

| Slider | Comando | Min | Max | Controla |
|---|---|:---:|:---:|---|
| Air | `writeSingle(1,3,{})` | 0 | 100 | exaustor % (HR3) |
| Drum | `writeSingle(1,0,{})` | 0 | 60 | tambor RPM (HR0) |
| Damper | `writeSingle(1,4,{})` | 0 | 100 | agitador / vento resfr. % (HR4) |
| Burner | `writeSingle(1,1,{})` | 0 | 100 | potência de aquecimento % (HR1) |

Lembre: o PWM do aquecimento, do tambor e do agitador só sai com a coil
correspondente ligada (botões ON da seção 5.4).

### 5.6 Salvar o perfil

*Help ▸ Save Settings…* gera um arquivo `.aset` com toda a configuração; em outro
computador, carregue com *Help ▸ Load Settings…*.

### 5.7 Conferir

1. Grave o firmware e feche o Serial Monitor/`mbtest.py`.
2. No Artisan, clique em **ON**: BT deve mostrar a temperatura do MLX90614
   (~temperatura ambiente, com o sensor apontado para o nada) e ET deve mostrar 0.
   Se estiver ao contrário, as Inputs 1 e 2 estão trocadas (seção 5.2).
3. Mova o slider **Air**: o PWM em D5 deve mudar, e a curva Exaustor % acompanha.
4. Clique **Aquecimento ON** e mova **Burner**: o relé em D13 liga e o PWM sai em D3.

## 6. Calibrar a balança

O peso é calculado como `(leitura − tara) / calibration_factor`, com a tara feita
automaticamente quando o Arduino liga (sem nada sobre a célula).

1. Ligue o Arduino com a balança vazia.
2. Coloque uma massa conhecida `M` (ex.: 500 g) e leia o peso `P` com `mbtest.py` (reg 15).
3. Novo fator = `calibration_factor × P / M`. Edite `calibration_factor` no topo
   do `.ino` e grave novamente.

## 7. Solução de problemas

| Sintoma | Causa provável |
|---|---|
| Artisan: "Modbus Error: failed to connect" | Porta errada, ocupada (Serial Monitor/`mbtest.py` aberto) ou sem permissão |
| Conecta, mas as primeiras leituras falham | Arduino ainda reiniciando — aumente **Delay** (seção 5.1) |
| Todas as leituras falham | Baud diferente de 9600 ou Device ≠ 1 |
| Temperatura 10× maior (ex.: 309 em vez de 30.9) | Falta o *Divider* 1/10 naquela Input |
| BT mostra 0 e ET mostra a temperatura | Inputs 1 e 2 trocadas |
| Peso sempre 0 | HX711 desligado/mal ligado, ou balança vazia |
| Upload falha com `expects sync byte 0x14` | Auto-reset do CH340 falhou; tente o upload de novo |

## 8. Histórico técnico: biblioteca × implementação própria

No início do projeto, a biblioteca `ModbusRTUSlave` (CMB27, v3.1.2) **não
respondia** neste UNO com CH340 (0 % de respostas em teste lado a lado). A hipótese
foi o *framing*: a biblioteca considera o frame terminado após um silêncio de
1,5 caractere (~1,6 ms a 9600), e o CH340 entrega os bytes da USB em rajadas.

Por isso foi escrito o `RoasterModbus.ino`, com Modbus RTU **do zero**: o fim do
frame é detectado por uma **pausa de 4 ms** (mais tolerante), com CRC‑16, broadcast
e respostas de exceção. Funções: `0x01 0x03 0x04 0x05 0x06 0x0F 0x10`.

Em novo teste (nov/2026), **com a mesma versão 3.1.2 da biblioteca**, o problema não
se reproduziu, e as duas versões passaram nos mesmos testes:

| Teste | `RoasterModbusLib` (biblioteca) |
|---|---|
| 200× cada função (01, 03, 04, 05, 06, 0F, 10) a 9600 | 1400/1400, 30–63 ms por requisição |
| Idem a 19200 | 1400/1400, 17–33 ms por requisição |
| Código Modbus do Artisan (leituras, botões `wcoil`, sliders `writeSingle`) | 100/100 amostras, todos os comandos conferidos |

A causa da falha original não foi identificada. O `RoasterModbusLib` é o
recomendado por usar uma biblioteca mantida; o `RoasterModbus` continua no
repositório como alternativa e registro do diagnóstico. Os sketches em
`diagnostics/` (eco serial, "hello", escravo manual mínimo e escravo mínimo com a
biblioteca) foram usados para isolar o problema.

## 9. Limitações conhecidas

- **Sem proteção por perda de comunicação:** se o Artisan fechar ou o cabo soltar,
  as saídas mantêm o último valor (aquecimento inclusive). Um *watchdog* que desliga
  tudo após alguns segundos sem requisição seria a proteção adequada.
- **D13 pisca no boot:** o bootloader do UNO pisca o pino 13 ao reiniciar (o que
  acontece toda vez que a porta é aberta), podendo acionar brevemente o relé de
  aquecimento. Em hardware definitivo, mova `PIN_HEAT_ENABLE` para outro pino.
- **Relés ativos em HIGH:** muitos módulos de relé baratos acionam em LOW; confira
  o seu módulo.
- ET, Inlet, Exhaust, cor do grão e RPM real ainda são stubs (`TODO`); o RPM
  informado é o alvo (HR0), não uma medição.
