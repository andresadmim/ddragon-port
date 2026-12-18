# Changelog

Todos los cambios notables de **ddragon-port** se documentan en este archivo.

## [v0.1.0] - 2026-12-18

### Primera versión jugable (Windows x64 y Linux x64)
- **Hardware completo de Double Dragon (1987 arcade)**:
  - CPU principal **HD6309 / MC6809** con bankswitching (`0x3808`, 6 bancos de 16 KB) e interrupciones `NMI` (VBlank), `FIRQ` (monedas/servicio) e `IRQ` (sub-CPU).
  - Sub-CPU **HD63701 / M6801** (`63701.bin`) con `com_ram` compartida (`0x2000`/`0x8000`) y handshake completo.
  - Placa de sonido **MC6809** (`21j-0-1`) + **Yamaha YM2151 (OPM)** FM + doble **OKI MSM5205 ADPCM** (`21j-6` / `21j-7`) a 55.930 Hz estéreo vía SDL3 Audio.
- **Video fiel al arcade**:
  - Viewport visible exacto `256×224` a `57,44 Hz` (sin overscan superior).
  - Paleta `xBGR_444` de 512 colores, mapa de fondo paginado 4×(16×16), sprites multiparte alineados con X de 9 bits y capa de texto 8×8.
  - Filtro **CRT** (`F2`), **escalado entero** (`F3`), **pantalla completa** (`F11`) y visor de gráficos (**Atlas**, `Tab`).
- **Controles**:
  - Teclado completo para 1P y 2P + soporte de hasta 2 **Gamepads/Joysticks** con hot-plug.
- **Recompilador estático**:
  - `tools/recomp6309.py` (desensamblador y lifting de bloques básicos 6809/6309 a C nativo, alternable con `F6` cuando se compila localmente con `generated_main.c`).
- **Distribución**:
  - Script todo-en-uno `build_linux.sh` para Linux Mint / Ubuntu.
  - Releases automáticas en GitHub Actions para Windows x64 y Linux x64 al crear tags `v*`.
