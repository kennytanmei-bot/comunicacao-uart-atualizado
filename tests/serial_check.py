"""Executa os casos da Aula 10 e salva saídas medidas na FRDM-KL25Z."""

import argparse
from datetime import datetime
from pathlib import Path
import shutil
from time import monotonic

import serial


ROOT = Path(__file__).resolve().parents[1]
ECHO_BANNER = b"Hello! I'm your echo bot. Tell me something and press enter:"
LONG_LINE = b"ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ"


class SerialSession:
    def __init__(self, port):
        self.port = port
        self.pending = bytearray()

    def send(self, data):
        print(f"PC -> placa: {data!r}", flush=True)
        self.port.write(data)
        self.port.flush()

    def read(self, timeout=1.0):
        deadline = monotonic() + timeout
        while monotonic() < deadline:
            self.pending.extend(self.port.read_until(b"\n"))
            if self.pending.endswith(b"\n"):
                line = bytes(self.pending)
                self.pending.clear()
                print(f"Placa -> PC: {line!r}", flush=True)
                return line
        return None

    def expect(self, text, timeout=1.0):
        received = self.read(timeout)
        if received != text + b"\r\n":
            raise ValueError(f"Esperado {text!r} com CRLF, recebido {received!r}")
        return received.decode("ascii").removesuffix("\r\n")

    def expect_silence(self, timeout):
        if self.read(timeout) is not None:
            raise ValueError("A placa enviou uma linha inesperada.")

    def sync(self, first_line):
        deadline = monotonic() + 30
        while monotonic() < deadline:
            if self.read(0.3) == first_line + b"\r\n":
                return first_line.decode("ascii"), monotonic()
        raise ValueError(f"A placa não enviou {first_line!r} após a reinicialização.")


def test_echo(link):
    banner, _ = link.sync(ECHO_BANNER)

    link.send(b"Hello World!\r")
    basic = link.expect(b"Echo: Hello World!")

    link.send(b"\r\n")
    empty = link.expect(b"Echo: ")
    link.expect_silence(0.25)

    link.send(LONG_LINE + b"\n")
    truncated = link.expect(b"Echo: " + LONG_LINE[:31] + b" [truncada]")
    link.send(b"ok\r\n")
    recovered = link.expect(b"Echo: ok")
    link.expect_silence(0.25)

    return {
        "ct1": [banner, basic, "", "Entrada do PC: Hello World!<CR>"],
        "ct2": [empty, "", "Entrada do PC: <CR><LF>",
                "Uma linha com o prefixo Echo: e um espaço. Nenhuma resposta extra em 250 ms."],
        "ct3": [truncated, recovered, "", f"Entrada do PC: {LONG_LINE.decode()}<LF>",
                "Entrada de recuperação: ok<CR><LF>",
                "31 bytes preservados. Nenhuma resposta extra em 250 ms."],
    }


def test_async(link):
    first_loop, first_time = link.sync(b"Loop 0:")
    transmission, reception, arrival_times = [], [], [first_time]
    for cycle, packets in enumerate((3, 4, 1, 2)):
        if cycle == 0:
            transmission.append(first_loop)
        else:
            transmission.append(link.expect(f"Loop {cycle}:".encode(), timeout=6.5))
            arrival_times.append(monotonic())
        transmission.append(link.expect(f"Sending {packets} packets (packet size: 5)".encode()))
        for index in range(packets):
            transmission.append(link.expect(f"Packet: {index}".encode()))

        state = b"enabled" if cycle % 2 == 0 else b"disabled"
        reception.append(link.expect(b"RX is now " + state))
        if cycle == 0:
            link.send(b"Hello")
            reception += [
                link.expect(b"UART callback: RX_RDY"),
                link.expect(b"Data (HEX): 48 65 6C 6C 6F"),
                link.expect(b"Data (ASCII): Hello"),
            ]
        elif cycle == 1:
            link.send(b"IGNORADO")
            link.expect_silence(0.25)
        elif cycle == 2:
            link.expect_silence(0.25)

    periods = [end - start for start, end in zip(arrival_times, arrival_times[1:])]
    if any(abs(period - 5.0) > 0.35 for period in periods):
        raise ValueError(f"Intervalos fora de 5,000 ± 0,350 s: {periods!r}")
    timing = [
        f"Loop {index}: +{instant - first_time:.3f} s"
        for index, instant in enumerate(arrival_times)
    ]
    timing += [
        "",
        "Intervalos medidos com o relógio monotônico do PC:",
        *(f"Loop {i} -> Loop {i + 1}: {period:.3f} s" for i, period in enumerate(periods)),
        "Faixa de aceitação: 4,650 a 5,350 s.",
    ]

    reception += ["", "PC enviou Hello durante RX aberto.",
                  "PC enviou IGNORADO durante RX fechado. Nenhum RX_RDY extra foi recebido."]
    return {"ct1": transmission, "ct2": reception, "ct3": timing}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("stage", choices=("echo_bot", "async_api"))
    parser.add_argument("port", help="Porta serial da FRDM-KL25Z, por exemplo COM13.")
    parser.add_argument("--binary", type=Path, help="Firmware PlatformIO a gravar, opcional.")
    parser.add_argument("--daplink", type=Path, help="Volume OpenSDA que aceita o firmware.")
    args = parser.parse_args()
    if bool(args.binary) != bool(args.daplink):
        parser.error("--binary e --daplink devem ser usados juntos.")

    try:
        with serial.Serial(args.port, 115200, timeout=0.05, write_timeout=1) as port:
            link = SerialSession(port)
            port.reset_input_buffer()
            if args.binary:
                details = (args.daplink / "DETAILS.TXT").read_text(encoding="ascii")
                if "Daplink Mode: Interface" not in details or "Auto Reset: 1" not in details:
                    raise ValueError("O volume precisa ser uma interface DAPLink com Auto Reset.")
                print(f"Gravando {args.binary.name} em {args.daplink}", flush=True)
                shutil.copyfile(args.binary, args.daplink / f"{args.stage}.bin")
            else:
                print("Pressione RESET na placa agora.", flush=True)
            test = test_echo if args.stage == "echo_bot" else test_async
            evidence = test(link)
            if args.binary and (args.daplink / "FAIL.TXT").exists():
                raise ValueError((args.daplink / "FAIL.TXT").read_text(encoding="ascii"))
    except (ValueError, OSError, serial.SerialException) as error:
        print(f"FAIL - {error}")
        return 1

    directory = ROOT / "docs" / "evidence" / args.stage
    directory.mkdir(parents=True, exist_ok=True)
    timestamp = datetime.now().astimezone().isoformat(timespec="seconds")
    for case, lines in evidence.items():
        filename = directory / f"{case}_output.txt"
        header = f"{case.upper()} | FRDM-KL25Z | {args.port} | 115200 8N1 | {timestamp}"
        filename.write_text("\n".join([header, "", *lines, "", "Resultado: PASS", ""]),
                            encoding="utf-8")
        print(f"{case.upper()} PASS - {filename}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
