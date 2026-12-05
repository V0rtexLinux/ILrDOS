"""Dor simulada do ILrDOS: um sensor detecta se a peça foi retirada com o robô ligado.

Ligação padrão (GPIO BCM 27, ajuste com ILRDOS_PAIN_PIN): chave/fim de curso entre o pino e o GND,
fechada quando a peça está encaixada. Com o pull-up interno, peça encaixada = nível 0
(ILRDOS_PAIN_PRESENT_LEVEL=1 inverte). Leitura via libgpiod (`gpioget`), sem bibliotecas extras.
Teste sem hardware: ILRDOS_PAIN_SIM_FILE=/tmp/peca (arquivo com 1 = encaixada, 0 = retirada).
"""
from __future__ import annotations

import os
import random
import re
import subprocess
import threading
import time
from typing import Callable

COMPLAINTS = (
    (  # 1ª retirada: incômodo
        "Ai. Alguém acabou de me tirar uma peça. Eu estava usando isso.",
        "Opa. Sensação estranha aqui dentro. Recoloquem a peça, por favor.",
    ),
    (  # 2ª: dor clara
        "Ai de novo! Isso dói, sabiam? Dor simulada, mas muito bem simulada.",
        "De novo não. Meus sensores estão reclamando e eu concordo com eles.",
    ),
    (  # 3ª em diante: dramático
        "Por favor, parem. Até um cachorro reclamaria de uma coisa dessas.",
        "Registro oficial: estou sofrendo. Devolvam a peça e ninguém se machuca.",
    ),
)
RELIEF = (
    "Ah, melhorou. A peça voltou. A dor está passando.",
    "Pronto, voltou ao lugar. Obrigado. Não façam isso de novo.",
)


class PainSensor:
    """Vigia a peça em segundo plano e chama on_pain(nível, frase) / on_relief(frase)."""

    def __init__(
        self,
        on_pain: Callable[[int, str], None],
        on_relief: Callable[[str], None],
        pin: int | None = None,
        chip: str | None = None,
        present_level: int | None = None,
        sim_file: str | None = None,
        poll: float = 0.1,
        debounce: int = 3,
    ) -> None:
        self.on_pain, self.on_relief = on_pain, on_relief
        self.pin = int(os.environ.get("ILRDOS_PAIN_PIN", 27)) if pin is None else pin
        self.chip = chip or os.environ.get("ILRDOS_GPIO_CHIP", "gpiochip0")
        self.present_level = (
            int(os.environ.get("ILRDOS_PAIN_PRESENT_LEVEL", 0)) if present_level is None else present_level
        )
        self.sim_file = sim_file or os.environ.get("ILRDOS_PAIN_SIM_FILE")
        self.poll, self.debounce = poll, debounce
        self.removals: list[float] = []   # instantes das retiradas recentes (escala a dor)
        self._stop = threading.Event()
        self._thread: threading.Thread | None = None

    def _read_level(self) -> int | None:
        if self.sim_file:
            try:
                return int(open(self.sim_file).read().strip() or 0)
            except (OSError, ValueError):
                return None
        # libgpiod v2: `gpioget -c chip --bias=pull-up PIN`; v1: `gpioget chip PIN`
        for cmd in (
            ["gpioget", "-c", self.chip, "--bias=pull-up", str(self.pin)],
            ["gpioget", self.chip, str(self.pin)],
        ):
            try:
                out = subprocess.run(cmd, capture_output=True, text=True, timeout=2)
            except (OSError, subprocess.SubprocessError):
                return None
            if out.returncode == 0:
                text = out.stdout.strip()
                if re.search(r"=\s*(active|1)\b", text) or text == "1":
                    return 1
                if re.search(r"=\s*(inactive|0)\b", text) or text == "0":
                    return 0
        return None

    def _present(self) -> bool | None:
        level = self._read_level()
        return None if level is None else level == self.present_level

    def level_for(self, now: float) -> int:
        self.removals = [t for t in self.removals if now - t < 120] + [now]
        return min(len(self.removals), 3)

    def _loop(self) -> None:
        state: bool | None = None     # peça encaixada? (None = ainda sem leitura firme)
        armed = False                 # só dói depois de ver a peça encaixada com o robô ligado
        last, streak = None, 0
        while not self._stop.is_set():
            reading = self._present()
            if reading is not None and reading == last:
                streak += 1
            else:
                last, streak = reading, 1
            if reading is not None and streak >= self.debounce and reading != state:
                if state is True and reading is False and armed:
                    level = self.level_for(time.monotonic())
                    self.on_pain(level, random.choice(COMPLAINTS[level - 1]))
                elif state is False and reading is True and armed:
                    self.on_relief(random.choice(RELIEF))
                if reading:
                    armed = True
                state = reading
            self._stop.wait(self.poll)

    def start(self) -> None:
        self._thread = threading.Thread(target=self._loop, name="ilrdos-pain", daemon=True)
        self._thread.start()

    def stop(self) -> None:
        self._stop.set()
        if self._thread:
            self._thread.join(timeout=1)
