# Aula 10 — Comunicação UART

## 1. Informações gerais

- Integrante 1 — Kenny Tan Mei
- Integrante 2 — a informar
- Ambiente — FRDM-KL25Z, Zephyr RTOS 4.2.0, PlatformIO e C.
- Objetivo — implementar o Echo Bot e a comunicação assíncrona, verificar os casos de teste e documentar as sequências de TX e RX.

**Uma FRDM-KL25Z atende às duas etapas.** O PC é o outro ponto da comunicação. Conecte um cabo de dados à porta mini-USB **OpenSDA**, perto do botão de reset. O OpenSDA liga a serial do PC à UART0 da placa, que usa PTA1 para RX e PTA2 para TX. Aplique a mesma montagem aos dois firmwares, um por vez. [Enunciado da Aula 10](https://github.com/vthayashi/PSI-Microcontroladores2-Aula10) · [Documentação da FRDM-KL25Z no Zephyr 4.2.0](https://github.com/zephyrproject-rtos/zephyr/blob/v4.2.0/boards/nxp/frdm_kl25z/doc/index.rst)

## 2. Estrutura do repositório

```text
README.md
platformio.ini
src/
  echo_bot/
  async_api/
zephyr/
tests/
docs/
  evidence/
    build/
    echo_bot/
    async_api/
  sequence-diagrams/
```

### Compilação, gravação e teste

No Windows, abra o projeto em um caminho sem acentos, como `C:\Projetos\aula10-uart`, para o Devicetree e o Kconfig do PlatformIO. Para gravar pelo PlatformIO, use o NXP LinkServer no `PATH` com a placa conectada pela porta OpenSDA. Os comandos abaixo compilam os dois ambientes, gravam o Echo Bot via SWD e abrem a serial.

```powershell
pio run
pio run -e echo_bot -t upload
pio device list
pio device monitor -e echo_bot --eol CRLF
```

A serial usa **115200, 8N1, sem controle de fluxo**. Desative o eco local e pressione **RESET** com o monitor aberto. Para gravar e testar a etapa assíncrona, use `async_api` no lugar de `echo_bot`. No VS Code, use `PlatformIO > Project Tasks` e escolha **Upload** no ambiente da etapa desejada.

O PlatformIO passa o ELF de cada ambiente ao LinkServer. Com mais de uma sonda conectada, use `LinkServer probes` e informe o número de série da sonda com `upload_flags = --probe NUMERO_DE_SERIE` no ambiente. Os comandos abaixo permitem gravar e verificar diretamente o ELF da etapa assíncrona.

```powershell
LinkServer flash MKL25Z128xxx4:FRDM-KL25Z load .pio/build/async_api/firmware.elf
LinkServer flash MKL25Z128xxx4:FRDM-KL25Z verify .pio/build/async_api/firmware.elf
```

Feche o monitor antes de executar os testes automáticos. Use a porta correspondente à placa, pressione **RESET** quando o script solicitar e grave o firmware de cada ambiente antes de testar. Na captura final desta atividade, a placa usou `COM21`.

```powershell
$pioPython = "$env:USERPROFILE\.platformio\penv\Scripts\python.exe"
& $pioPython tests/serial_check.py echo_bot COM21
& $pioPython tests/serial_check.py async_api COM21
```

O script também aceita `--binary` e `--daplink` juntos para gravar o binário com a serial já aberta em uma interface DAPLink com reinicialização automática. Cada caso aprovado gera um arquivo `ct*_output.txt`. [Script dos testes seriais](tests/serial_check.py) · [Registro de compilação](docs/evidence/build/platformio.txt)

## 3. Etapa 1 — Echo Bot

### 3.1 Funcionamento

O Echo Bot recebe pela UART0 com interrupções. Ao encontrar CR, LF ou CRLF, a rotina de interrupção enfileira a linha. A thread principal transmite o prefixo `Echo: `, os dados e CRLF por polling. O limite é de 31 bytes por linha. A aplicação sinaliza truncamento e descarta o restante da linha até o próximo delimitador. [Exemplo UART Echo do Zephyr 4.2.0](https://docs.zephyrproject.org/4.2.0/samples/drivers/uart/echo_bot/README.html)

### 3.2 Casos de teste planejados

| Caso | Entrada | Saída e critério de aceitação |
| --- | --- | --- |
| CT1 · Eco básico | `Hello World!<CR>` | Após a saudação, o terminal recebe `Echo: Hello World!<CR><LF>`. |
| CT2 · Linha vazia | Somente `<CR><LF>` | O terminal recebe `Echo: <CR><LF>` uma vez. Aguarda-se 250 ms para verificar a ausência de um eco extra. |
| CT3 · Linha longa | `ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ<LF>`, seguida de `ok<CR><LF>`. | A primeira resposta é `Echo: ABCDEFGHIJKLMNOPQRSTUVWXYZ01234 [truncada]`. A segunda deve ser `Echo: ok`, confirmando a recuperação. |

### 3.3 Implementação

- [Firmware do Echo Bot](src/echo_bot/main.c) — recebe por interrupção, usa a fila do Zephyr e transmite a saudação e as respostas por polling.
- [Parser de linhas](src/echo_bot/line.c) — reúne CRLF em um delimitador, preserva linhas vazias e controla o limite do buffer.

### 3.4 Evidências de funcionamento

[CT1 — Eco básico](docs/evidence/echo_bot/ct1_output.txt) · [CT2 — Linha vazia](docs/evidence/echo_bot/ct2_output.txt) · [CT3 — Linha longa](docs/evidence/echo_bot/ct3_output.txt) · [Teste do parser no PC](docs/evidence/echo_bot/teste-host.txt)

```text
Hello! I'm your echo bot. Tell me something and press enter:
Echo: Hello World!
```

### 3.5 Diagrama de sequência D2

![Sequência do Echo Bot](docs/sequence-diagrams/echo_bot.svg)

[Código D2 do Echo Bot](docs/sequence-diagrams/echo_bot.d2)

## 4. Etapa 2 — UART Async API

### 4.1 Funcionamento

A UART inicia um lote a cada cinco segundos. A thread segue prazos absolutos para evitar que o tempo de envio se acumule entre lotes. Os lotes começam no `Loop 0` e repetem as contagens 3, 4, 1 e 2, o que permite reproduzir o primeiro lote do enunciado e testar toda a faixa de um a quatro pacotes. O prefixo textual `Packet` identifica no terminal cada bloco de cinco bytes enviado por `uart_tx()`. O bloco contém dois-pontos, espaço, índice de um dígito, CR e LF.

Após cada lote par, a aplicação habilita RX até o prazo do lote seguinte. Os bytes recebidos geram `UART_RX_RDY`. A thread exibe o trecho em hexadecimal e ASCII. Estes relatórios usam a saída da mesma UART0 enquanto o receptor está ativo. Após um lote ímpar, a recepção permanece fechada até o próximo lote par. [Exemplo UART Async API do Zephyr 4.2.0](https://github.com/zephyrproject-rtos/zephyr/tree/v4.2.0/samples/drivers/uart/async_api)

### 4.2 Casos de teste planejados

| Caso | Procedimento | Critério de aceitação |
| --- | --- | --- |
| CT1 · Transmissão a cada 5 s | Capturar os lotes 0 a 3. | As contagens são 3, 4, 1 e 2. Os índices de cada lote começam em 0 e chegam em ordem, uma vez. |
| CT2 · Recepção | Enviar `Hello` após `RX is now enabled` e `IGNORADO` após `RX is now disabled`. | O callback exibe `48 65 6C 6C 6F` e `Hello`. O envio com RX fechado não gera `RX_RDY` e não aparece na janela seguinte. |
| CT3 · Temporização dos 5 s | Medir no PC os horários de chegada dos cabeçalhos `Loop 0:` a `Loop 3:` com um relógio monotônico. | Os três intervalos ficam em 5,000 ± 0,350 s, considerando a latência da serial USB e do sistema operacional. |

### 4.3 Implementação

- [Firmware assíncrono](src/async_api/main.c) — agenda os lotes, alterna as janelas e transfere cópias dos dados de `UART_RX_RDY` para a thread por uma fila.
- [Adaptador da UART0](src/async_api/uart_adapter.c) — fornece as operações assíncronas usadas pela aplicação sobre as interrupções do driver LPSCI da FRDM-KL25Z. Aguarda o fim físico de TX antes de emitir `UART_TX_DONE` e alterna dois buffers RX de 32 bytes. [Driver LPSCI no Zephyr 4.2.0](https://github.com/zephyrproject-rtos/zephyr/blob/v4.2.0/drivers/serial/uart_mcux_lpsci.c)
- [Configuração Async do Zephyr](zephyr/async.conf) — habilita a API e seleciona o adaptador para o segundo firmware.

### 4.4 Evidências de funcionamento

[CT1 — Transmissão](docs/evidence/async_api/ct1_output.txt) · [CT2 — Recepção](docs/evidence/async_api/ct2_output.txt) · [CT3 — Intervalos medidos](docs/evidence/async_api/ct3_output.txt) · [Teste do adaptador no PC](docs/evidence/async_api/teste-host.txt)

```text
Loop 0:
Sending 3 packets (packet size: 5)
Packet: 0
Packet: 1
Packet: 2
```

```text
RX is now enabled
UART callback: RX_RDY
Data (HEX): 48 65 6C 6C 6F
Data (ASCII): Hello
```

### 4.5 Diagrama de sequência D2

![Sequência da UART Async API](docs/sequence-diagrams/async_api.svg)

[Código D2 da UART Async API](docs/sequence-diagrams/async_api.d2) · [Referência D2](https://d2lang.com/tour/sequence-diagrams/)

## 5. Conclusões da dupla

O Echo Bot preservou a linha vazia, limitou a linha longa a 31 bytes e respondeu normalmente à linha seguinte. A etapa assíncrona alternou as janelas RX e transmitiu quatro lotes com os intervalos registrados no CT3. O principal desafio foi expor os eventos assíncronos sobre o driver LPSCI e manter o prazo de transmissão enquanto a aplicação processava a recepção.
