# ILrDOS OS — imagem de sistema para notebook x86_64 (VAIO), boot UEFI

Esta pasta gera uma **imagem de disco própria** (Buildroot + kernel Linux 6.12) para gravar num pendrive/SSD e dar boot
direto no ILrDOS no notebook: sem desktop, sem login, sem apt. (Antes era para Raspberry Pi Zero 2 W, aarch64.)

## O que a imagem faz

- Kernel Linux x86_64 UEFI + firmware Wi-Fi (Intel, Realtek, MediaTek, Qualcomm) + OpenCV (YuNet) + `ilrdosd`.
- Disco GPT: partição **ILRDOS** (FAT, 64 MB: GRUB, kernel, token e configs, editável no Windows) + raiz ext4 **somente leitura**.
- Primeira inicialização gera o token em `ilrdos-token` na partição ILRDOS.
- Wi-Fi vem de `ilrdos.txt` (`WIFI_SSID`, `WIFI_PASS`, `WIFI_COUNTRY`), 2,4 ou 5 GHz; interface sempre `wlan0` (`net.ifnames=0`).
- Webcam interna (UVC) ou USB; áudio: placa USB se existir, senão o HDA interno (microfone/alto-falante do notebook).
- Sem GPIO no notebook: olho, alerta, motores e sensor de impacto ficam **simulados** (aviso no `dmesg`); câmera, voz, rede,
  IoT, frota e portas seriais USB continuam reais.
- Temperatura da CPU lida de `x86_pkg_temp`/`k10temp`/`coretemp`; limites do notebook: 90/97 °C (volta abaixo de 85 °C).
- Console da tela em dois painéis, vermelho sobre preto. Depuração com teclado: segure/pressione ESC no GRUB e escolha a entrada de depuração.

## Autonomia (v1.1.0)

O `ilrdosd` agora decide sozinho, sem ninguém pedir (ligada por padrão; `--no-autonomy` desliga):

- **Pessoas:** varre a câmera a cada 4 s (`--scan-interval`). Com rosto em 2 varreduras seguidas o olho vai para `listen`;
  sem rosto em 3 seguidas volta para `idle`. Só detecta rostos: não identifica ninguém nem guarda imagem.
- **Atenção:** sozinho por 5 min, faz um pulso `think` de 4 s.
- **Calor:** a CPU em 80 °C reduz as varreduras (4x mais lentas); em 85 °C pausa a visão e pisca o alerta vermelho até esfriar (< 75 °C).
- **Wi‑Fi:** se `wlan0` ficar fora do ar por mais de 60 s, reinicia o Wi‑Fi (no máximo uma vez a cada 2 min).
- **Câmera:** 5 varreduras seguidas com erro viram falha; o alerta pisca 5 s por minuto e a leitura tenta de novo a cada 30 s.
- **Controle:** `autonomy on|off|status` no terminal. Um `eye ...` manual vale por 60 s antes de a autonomia reassumir.

Logs: `dmesg | grep autonomia`.

## v2.0.0 na imagem

Conversa, voz, locomoção, IoT e rostos rodam dentro do `ilrdosd`. Na BOOT ficam `ilrdos-robot.txt` (pinos, PC/Ollama),
`ilrdos-iot.txt` (dispositivos/regras) e, depois do primeiro cadastro, `ilrdos-faces.db` (vetores, não fotos; a BOOT é
remontada em escrita só por instantes). Áudio: placa USB (`snd-usb-audio`), escolhida automaticamente.
A build baixa libvosk (aarch64) e o modelo PT-BR do Vosk (`package/ilrdos-vosk`) e o SFace (`scripts/fetch-models.sh`).

## v2.2.0 na imagem: frota de robôs

O `ilrdosd` também coordena **outros robôs** (aspiradores, esfregões, cortadores, robôs de piscina, AGVs, esteiras...).
Na BOOT fica `ilrdos-fleet.txt` (exemplo comentado em `board/ilrdos/ilrdos-fleet.txt.example`); sem o arquivo, a frota fica vazia
e nada muda. Terminal: `fleet list|status [nome]|stop all|<robô|grupo> start|stop|pause|dock`.

## Arduino, ESP32 e placa USB→GPIO

O VAIO não tem GPIO, então o ILrDOS usa USB para falar com o hardware:

- **Arduino / ESP32 (serial):** o kernel traz CDC-ACM (Uno R4, Leonardo, ESP32-S2/S3/C3 com USB nativo) e as pontes CH340/CH341,
  CP210x, FTDI e PL2303 (Uno/Nano clones, ESP32 DevKit). Aparecem em `/dev/ttyACM*`, `/dev/ttyUSB*` e `/dev/serial/by-id/*`
  (o `ilrdosd` aceita esses caminhos em `ilrdos-iot.txt`, `ilrdos-fleet.txt` e no fieldbus).
- **Placa USB→GPIO:** CP2112 e MCP2221A viram `/dev/gpiochipN` (e `/dev/i2c-N`). Ao iniciar, o `ilrdosd` procura esse chip
  sozinho (`--gpio-chip auto`, o padrão) e então olho, alerta, motores, sonar e sensor de impacto passam a ser reais, usando
  os números de pino da placa nas chaves `MOTOR_*`, `SONAR_*` etc. Sem placa, continua simulado. Para forçar: `--gpio-chip /dev/gpiochip1`.
- **FT232H e CH341A (sem driver de GPIO no kernel):** o `ilrdosd` fala com eles direto por USB (libftdi1/libusb). Ligue com
  `GPIO_CHIP=ft232h` ou `GPIO_CHIP=ch341` em `ilrdos-robot.txt` (nunca em `auto`, para não tomar um FT232H que você use como serial).
  FT232H: linhas 0-7 = ADBUS0-7 (o `/dev/ttyUSB` dele some enquanto o ILrDOS o usa). CH341A (ID `1a86:5512`; o CH340 `1a86:7523`
  é só serial): linhas 0-5 = D0-D5, 6-7 só entrada.
  - **Sonar HC-SR04:** a placa mede o eco sozinha. FT232H: rajada em bit-bang (cada byte é uma amostra no relógio da placa).
    CH341A: fluxo de comandos com atraso interno. O período de amostragem é calibrado na primeira medição. Alcance ~4 m;
    TRIG precisa estar numa linha de saída, ECHO pode ser qualquer linha (com divisor 5 V→3,3 V). Enquanto uma medição roda
    (~20 ms) as demais linhas ficam sem atualização, então os motores dão um solavanco curto a cada leitura.
  - **Sensor de impacto:** lido em laço rápido (~1 ms por leitura USB). Módulos com comparador (SW-420) seguram o pulso por
    alguns ms e funcionam; um contato mais curto que isso pode passar batido. O tom do buzzer também é limitado pela latência.
  - Cada operação normal custa ~1 ms de USB: bom para olho, alerta, ponte H e sensores lentos; PWM de motor fica grosseiro.
- Cuidado: essas placas são 3,3 V e têm poucos pinos (CP2112: 8). Motores precisam de ponte H externa, nunca direto no pino.
- Compila e falha com mensagem clara sem a placa; **o FT232H, o CH341A (leitura de pinos e fluxo UIO) e a calibração do sonar nunca foram testados em hardware**.

## Gerar a imagem (Linux, WSL2 ou Docker; ~20 GB livres; a primeira build leva horas)

```sh
sudo apt install build-essential curl xz-utils unzip rsync cpio bc file patch perl python3 libncurses-dev
./os/build.sh
```

Resultado em `~/ilrdos-os-build/dist/ILrDOS-<versão>-x86_64.img.xz`. Variáveis: `BUILDROOT_VERSION`, `BASE_DEFCONFIG`
(padrão `pc_x86_64_efi_defconfig`), `ILRDOS_WORK`, `BUILDROOT_SHA256`.

## Gravar e usar no VAIO

1. Grave o `.img.xz` num pendrive com balenaEtcher (ou Rufus em modo DD).
2. Abra a partição **ILRDOS** no PC e preencha `ilrdos.txt`.
3. No VAIO, entre no menu de boot (F2 / botão ASSIST, varia por modelo), **desligue o Secure Boot**, modo UEFI, e boot pelo pendrive.
4. Espere ~1 min e leia o IP na tela. No PC: `ILrDOS-Terminal.exe <IP> 4317`; o token está em `ilrdos-token` na partição ILRDOS.

## Estado

**Só o código foi testado (compila e sobe em modo simulado e sem GPIO).** A imagem x86_64 ainda NÃO foi construída nem testada
em hardware: boot UEFI no VAIO, Wi-Fi do seu modelo, webcam, áudio (sem firmware SOF; o cmdline força o HDA clássico),
libvosk x86_64 e o modelo Vosk (sem hash). O daemon roda como root e a rede não é cifrada: só em rede privada.
Se o áudio interno não funcionar, use um microfone/alto-falante USB.
