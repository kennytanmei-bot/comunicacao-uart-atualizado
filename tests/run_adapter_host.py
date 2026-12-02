"""Compila o teste do adaptador com GCC e executa no computador."""

from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory


ROOT = Path(__file__).resolve().parents[1]
MOCKED_HEADERS = ("fsl_uart.h", "zephyr/device.h", "zephyr/drivers/uart.h",
                  "zephyr/irq.h", "zephyr/kernel.h")

with TemporaryDirectory(prefix="uart-host-") as temp:
    folder = Path(temp)
    for name in MOCKED_HEADERS:
        header = folder / name
        header.parent.mkdir(parents=True, exist_ok=True)
        header.write_text("/* As declarações simuladas estão no arquivo de teste. */\n",
                          encoding="utf-8")
    binary = folder / "async_adapter_test.exe"
    subprocess.run(["gcc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-pedantic",
                    "-I", str(folder), "tests/async_adapter_test.c", "-o", str(binary)],
                   cwd=ROOT, check=True)
    subprocess.run([str(binary)], check=True)
