"""Valida as duas FRDM-KL25Z pela saída de diagnóstico da placa B."""

import argparse
from datetime import datetime
from pathlib import Path
from time import monotonic

import serial


ROOT = Path(__file__).resolve().parents[1]
ECHO_BANNER = b"Hello! I'm your echo bot. Tell me something and press enter:"
LONG_LINE = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ"


class SerialSession:
    def __init__(self, port):
        self.port = port
        self.pending = bytearray()

    def read(self, timeout=1.0):
        deadline = monotonic() + timeout
        while monotonic() < deadline:
            self.pending.extend(self.port.read_until(b"\n"))
            if self.pending.endswith(b"\n"):
                line = bytes(self.pending)
                self.pending.clear()
                print(f"Placa B -> PC: {line!r}", flush=True)
                if line.startswith(b"[B] FAIL") or line.startswith(b"[B] ERRO"):
                    raise ValueError(line.decode("ascii").rstrip())
                return line
        return None

    def expect(self, text, timeout=1.0):
        received = self.read(timeout)
        if received != text + b"\r\n":
            raise ValueError(f"Esperado {text!r} com CRLF, recebido {received!r}")
        return received.decode("ascii").removesuffix("\r\n")

    def sync(self, first_line):
        deadline = monotonic() + 30
        while monotonic() < deadline:
            if self.read(0.3) == first_line + b"\r\n":
                return first_line.decode("ascii"), monotonic()
        raise ValueError(f"A placa B não recebeu {first_line!r} pela UART2.")


def test_echo(link):
    banner, _ = link.sync(ECHO_BANNER)
    basic = link.expect(b"Echo: Hello World!")
    link.expect(b"[B] CT1 PASS")

    empty = link.expect(b"Echo: ")
    link.expect(b"[B] CT2 PASS")

    truncated = link.expect(b"Echo: " + LONG_LINE[:31].encode() + b" [truncada]")
    recovered = link.expect(b"Echo: ok")
    link.expect(b"[B] CT3 PASS")

    return {
        "ct1": [banner, basic, "", "Entrada da placa B: Hello World!<CR>"],
        "ct2": [empty, "", "Entrada da placa B: <CR><LF>",
                "A placa B confirmou um único eco após aguardar 250 ms."],
        "ct3": [truncated, recovered, "", f"Entrada da placa B: {LONG_LINE}<LF>",
                "Entrada de recuperação: ok<CR><LF>",
                "A placa B confirmou o limite de 31 bytes e a recuperação."],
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

        if cycle == 0:
            reception.append(link.expect(b"[B] TX UART2: Hello"))
        elif cycle == 1:
            reception.append(link.expect(b"[B] TX UART2: IGNORADO"))
        state = b"enabled" if cycle % 2 == 0 else b"disabled"
        reception.append(link.expect(b"RX is now " + state))
        if cycle == 0:
            reception.extend([
                link.expect(b"UART callback: RX_RDY"),
                link.expect(b"Data (HEX): 48 65 6C 6C 6F"),
                link.expect(b"Data (ASCII): Hello"),
            ])

    periods = [end - start for start, end in zip(arrival_times, arrival_times[1:])]
    if any(abs(period - 5.0) > 0.35 for period in periods):
        raise ValueError(f"Intervalos fora de 5,000 ± 0,350 s: {periods!r}")
    timing = [
        f"Loop {index}: +{instant - first_time:.3f} s"
        for index, instant in enumerate(arrival_times)
    ]
    timing += [
        "",
        "Intervalos de chegada à placa B, registrados pela serial USB:",
        *(f"Loop {i} -> Loop {i + 1}: {period:.3f} s" for i, period in enumerate(periods)),
        "Faixa de aceitação: 4,650 a 5,350 s.",
    ]

    reception += ["", "IGNORADO foi transmitido pela UART2 com RX de A fechado.",
                  "Nenhum RX_RDY extra apareceu até o cabeçalho do Loop 3."]
    return {"ct1": transmission, "ct2": reception, "ct3": timing}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("stage", choices=("echo_bot", "async_api"))
    parser.add_argument("port", help="Porta USB OpenSDA da placa B.")
    args = parser.parse_args()

    try:
        with serial.Serial(args.port, 115200, timeout=0.05) as port:
            port.reset_input_buffer()
            if args.stage == "echo_bot":
                print("Pressione RESET na placa B. A placa A deve estar executando echo_bot.",
                      flush=True)
                evidence = test_echo(SerialSession(port))
            else:
                print("Pressione RESET na placa A. A placa B deve estar executando async_peer.",
                      flush=True)
                evidence = test_async(SerialSession(port))
    except (ValueError, OSError) as error:
        print(f"FAIL - {error}")
        return 1

    directory = ROOT / "docs" / "evidence" / args.stage
    directory.mkdir(parents=True, exist_ok=True)
    timestamp = datetime.now().astimezone().isoformat(timespec="seconds")
    for case, lines in evidence.items():
        filename = directory / f"{case}_output.txt"
        header = f"{case.upper()} | FRDM-KL25Z A ↔ B (UART2) | OpenSDA B {args.port} | {timestamp}"
        filename.write_text("\n".join([header, "", *lines, "", "Resultado: PASS", ""]),
                            encoding="utf-8")
        print(f"{case.upper()} PASS - {filename}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
