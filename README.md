# Aula 10 — Comunicação UART entre duas FRDM-KL25Z

## 1. Informações gerais

- Integrante 1 — Kenny Tan Mei
- Integrante 2 — a informar
- Ambiente — duas FRDM-KL25Z, Zephyr RTOS 4.2.0, PlatformIO e C.
- Objetivo — testar o Echo Bot e a UART Async API com os dados trafegando diretamente entre dois microcontroladores. [Enunciado da Aula 10](https://github.com/vthayashi/PSI-Microcontroladores2-Aula10)

## 2. Montagem, estrutura e execução

### Ligações entre as placas

Com ambas as placas desligadas, faça as três ligações abaixo. Use os conectores Arduino na borda do lado dos pinos digitais. **D12 e D11 são vizinhos, próximos de D13 e GND.**

| Placa A | Placa B |
| --- | --- |
| **D12** (PTD3, TX da UART2, J2 pino 10) | **D11** (PTD2, RX da UART2, J2 pino 8) |
| **D11** (PTD2, RX da UART2, J2 pino 8) | **D12** (PTD3, TX da UART2, J2 pino 10) |
| **GND** (J2 pino 14) | **GND** (J2 pino 14) |

Alimente cada placa pelo seu próprio cabo USB, conectado ao **OpenSDA**. Use somente os três jumpers da tabela. O enlace opera em **3,3 V, 115200 baud, 8N1**, sem controle de fluxo. A UART0 da placa B envia o registro ao monitor USB. A comunicação do experimento e os dados de entrada dos testes passam pela UART2 entre as placas. [Pinagem oficial da FRDM-KL25Z](https://www.nxp.com/docs/en/supporting-information/FRDM-KL25Z-Quick-Reference-Card.pdf#page=2) · [Funções UART2 dos pinos no SDK da NXP](https://mcuxpresso.nxp.com/api_doc/comp/246/a04547_source.html)

### Compilação e gravação

Abra o projeto em um caminho sem acentos no Windows. No terminal do PlatformIO, execute `pio run` para compilar os quatro ambientes. Com o NXP LinkServer no `PATH`, use `LinkServer probes` e `pio device list` para identificar cada sonda e sua porta. Associe a sonda e a porta pelo número de série USB. Na bancada da atividade, A usou `COM13` e B usou `COM20`.

| Etapa | Placa A | Placa B |
| --- | --- | --- |
| Echo Bot | `echo_bot` | `echo_peer` |
| Async API | `async_api` | `async_peer` |

Grave um par de firmwares por vez. Os exemplos abaixo usam números de série de sonda, obtidos com `LinkServer probes`. Troque `SERIAL_DA_SONDA_A`, `SERIAL_DA_SONDA_B` e `COM_DA_PLACA_B` pelos valores da sua bancada.

```powershell
$sondaA = 'SERIAL_DA_SONDA_A'
$sondaB = 'SERIAL_DA_SONDA_B'
$portaB = 'COM_DA_PLACA_B'
pio run

# Etapa 1. Grave A antes de B.
LinkServer flash --probe $sondaA MKL25Z128xxx4:FRDM-KL25Z load .pio/build/echo_bot/firmware.elf
LinkServer flash --probe $sondaB MKL25Z128xxx4:FRDM-KL25Z load .pio/build/echo_peer/firmware.elf
pio device monitor -e echo_peer --port $portaB
```

Com o monitor aberto, pressione **RESET na placa B** para repetir a sequência do Echo Bot. Feche o monitor antes de trocar de etapa. Se a saudação não aparecer, confira os jumpers. A USB da placa A mostra `[A] echo_bot pronto` e informa quando o pedido de início chega pela UART2.

```powershell
# Etapa 2. Grave B antes de A.
LinkServer flash --probe $sondaB MKL25Z128xxx4:FRDM-KL25Z load .pio/build/async_peer/firmware.elf
LinkServer flash --probe $sondaA MKL25Z128xxx4:FRDM-KL25Z load .pio/build/async_api/firmware.elf
pio device monitor -e async_peer --port $portaB
```

Com o monitor aberto, pressione **RESET na placa A** para começar no `Loop 0`. B envia `Hello` e `IGNORADO` automaticamente.

Para gravar pelo botão **Upload** de um ambiente no VS Code com ambas as sondas conectadas, informe `upload_flags = --probe NUMERO_DE_SERIE` na seção daquele ambiente do [platformio.ini](platformio.ini). As tarefas estão em **PlatformIO → Project Tasks → ambiente → Upload**. [Gravação de firmware com LinkServer](https://mcuxpresso.nxp.com/linkserver/latest/FlashDrivers.html)

Para registrar as evidências, feche o monitor e execute o script com o par correspondente já gravado. O script lê a USB da placa B e informa qual placa deve ser reiniciada.

```powershell
$pioPython = "$env:USERPROFILE\.platformio\penv\Scripts\python.exe"
& $pioPython tests/serial_check.py echo_bot $portaB
& $pioPython tests/serial_check.py async_api $portaB
```

| Caminho | Conteúdo |
| --- | --- |
| `src/echo_bot/`, `src/async_api/` | Firmwares da placa A |
| `src/peer/` | Código comum e firmwares da placa B |
| `zephyr/link.overlay` | UART2 e seleção de pinos em ambas as placas |
| `tests/` | Testes no PC e captura de evidências pela USB de B |
| `docs/evidence/`, `docs/sequence-diagrams/` | Registros e diagramas D2 |

[Registro de compilação](docs/evidence/build/platformio.txt) · [Identificação da bancada](docs/evidence/build/portas-seriais.txt)

## 3. Etapa 1 — Echo Bot

### 3.1 Funcionamento

B envia um pedido de início pela UART2 e A responde com a saudação. B envia as entradas de teste. A recebe os bytes por interrupção, agrupa CR, LF ou CRLF e enfileira cada linha para transmissão por polling. A mantém até 31 bytes e sinaliza truncamento de linhas maiores. B recebe os ecos, verifica as respostas e exibe os resultados pela USB. [Exemplo UART Echo do Zephyr 4.2.0](https://docs.zephyrproject.org/4.2.0/samples/drivers/uart/echo_bot/README.html)

### 3.2 Casos de teste

| Caso | Entrada enviada por B | Critério de aceitação em B |
| --- | --- | --- |
| CT1 · Eco básico | `Hello World!<CR>` | Receber `Echo: Hello World!<CR><LF>` uma vez após a saudação. |
| CT2 · Linha vazia | `<CR><LF>` | Receber `Echo: <CR><LF>` uma vez, sem uma segunda linha nos próximos 250 ms. |
| CT3 · Linha longa | `ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ<LF>`, em seguida `ok<CR><LF>`. | Receber `Echo: ABCDEFGHIJKLMNOPQRSTUVWXYZ01234 [truncada]` e depois `Echo: ok`. |

### 3.3 Implementação

- [Echo Bot em A](src/echo_bot/main.c) usa RX por interrupção e TX por polling na UART2.
- [Cliente Echo em B](src/peer/echo.c) sincroniza com A, gera as entradas e verifica as respostas.
- [Parser de linhas](src/echo_bot/line.c) controla o delimitador e o limite de 31 bytes.

### 3.4 Evidências de funcionamento

[CT1 — Eco básico](docs/evidence/echo_bot/ct1_output.txt) · [CT2 — Linha vazia](docs/evidence/echo_bot/ct2_output.txt) · [CT3 — Linha longa](docs/evidence/echo_bot/ct3_output.txt) · [Teste do parser no PC](docs/evidence/echo_bot/teste-host.txt)

```text
Hello! I'm your echo bot. Tell me something and press enter:
Echo: Hello World!
```

### 3.5 Diagrama de sequência D2

![Sequência do Echo Bot entre as placas](docs/sequence-diagrams/echo_bot.svg)

[Código D2 do Echo Bot](docs/sequence-diagrams/echo_bot.d2)

## 4. Etapa 2 — UART Async API

### 4.1 Funcionamento

A envia lotes pela UART2 a cada cinco segundos, com 3, 4, 1 e 2 pacotes sucessivamente. Cada registro usa o prefixo `Packet` e um bloco de cinco bytes composto por dois-pontos, espaço, índice, CR e LF. B recebe os lotes por interrupção e exibe as linhas no monitor USB.

A abre RX ao fim dos lotes pares, começando no `Loop 0`. B envia `Hello` ao receber o anúncio da primeira janela aberta. A entrega os bytes via `UART_RX_RDY` e transmite o relatório em HEX e ASCII de volta para B. Com RX fechado no `Loop 1`, B envia `IGNORADO` para verificar o descarte. [Exemplo UART Async API do Zephyr](https://github.com/zephyrproject-rtos/zephyr/tree/v4.2.0/samples/drivers/uart/async_api)

### 4.2 Casos de teste

| Caso | Procedimento | Critério de aceitação |
| --- | --- | --- |
| CT1 · Transmissão | B recebe os lotes 0 a 3. | Receber 3, 4, 1 e 2 pacotes, com índices em ordem a partir de 0. |
| CT2 · Recepção | B envia `Hello` com RX de A aberto e `IGNORADO` com RX fechado. | A devolve `48 65 6C 6C 6F` e `Hello`. B não recebe um callback extra de `IGNORADO`. |
| CT3 · Temporização | Registrar pela USB de B a chegada dos quatro cabeçalhos `Loop`. | Os três intervalos ficam em 5,000 ± 0,350 s. |

### 4.3 Implementação

- [Aplicação assíncrona em A](src/async_api/main.c) usa prazos absolutos para os lotes e recebe trechos em `UART_RX_RDY`.
- [Adaptador Async em A](src/async_api/uart_adapter.c) implementa a Async API sobre as interrupções do driver MCUX da UART2. A confirmação de TX ocorre após o último byte, e o RX usa dois buffers de 32 bytes.
- [Cliente assíncrono em B](src/peer/async.c) reage ao estado de RX anunciado por A, envia os estímulos pela UART2 e exibe os dados recebidos.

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

![Sequência da UART Async API entre as placas](docs/sequence-diagrams/async_api.svg)

[Código D2 da UART Async API](docs/sequence-diagrams/async_api.d2) · [Referência D2](https://d2lang.com/tour/sequence-diagrams/)

## 5. Conclusões da dupla

A placa B gera as entradas, recebe e mostra os resultados pela USB. A placa A executa o eco e alterna TX/RX da etapa assíncrona. Os testes verificam as respostas e os tempos a partir de B, com os dois fluxos na UART2 física.
