# ddragon-port

Port nativo en C11 + SDL3 y prototipo de recompilador estático HD6309/MC6809 para **Double Dragon** (arcade 1987, Technōs Japan).

> **Aviso legal:** Este repositorio contiene únicamente código fuente original (runtime, decodificador gráfico, núcleos de CPU, audio, ventana SDL3 y herramienta de recompilación). **No incluye ROMs ni datos protegidos**: debés aportar tu propio ROM set de MAME (`ddragon.zip`, World set 1).

---

## Características

- **Ejecución nativa de la placa arcade completa**:
  - **Main CPU**: Hitachi `HD6309` / `MC6809` (`0x8000–0xFFFF` fija + 6 bancos de 16 KB en `0x4000–0x7FFF`).
  - **Sub-CPU**: Hitachi `HD63701` / `M6801` (`63701.bin`) comunicado mediante `com_ram` (`0x2000`/`0x8000`), `NMI` (`0x380F`) e `IRQ` por Puerto 6 (`0x0017`).
  - **Sound CPU**: Motorola `MC6809` (`21j-0-1`) + sintetizador FM **Yamaha `YM2151` (OPM)** + doble **OKI `MSM5205` ADPCM** (`21j-6` / `21j-7`) a 55.930 Hz estéreo vía SDL3 Audio.
- **Video fiel al hardware (`256×224` visible, 57,44 Hz)**:
  - Paleta `xBGR_444` de 512 colores (`0x1000–0x13FF`).
  - Capa de fondo paginada (4 × 16×16 tiles de 16×16 px), sprites hardware multiparte (16×16 / 16×32 / 32×16) y capa de texto 8×8.
  - Filtro **CRT** (`F2`), **escalado entero** pixel-perfect (`F3`) y **pantalla completa** (`F11`).
- **Controles completos (Teclado + hasta 2 Gamepads con hot-plug)** para 1P y 2P.
- **Recompilador estático 6809/6309 -> C (`tools/recomp6309.py`)**:
  - Descubre bloques básicos desde los vectores hardware (`RESET`, `NMI`, `IRQ`, `FIRQ`, `SWI`), traduce instrucciones a C nativo (`build/generated/generated_main.c`) y se compila dentro del ejecutable (`F6` alterna en vivo entre `RECOMP-C` e `INTERP`).
- **Visor interactivo de gráficos (`Tab`)** y herramienta CLI `ddragon_inspect` para inspeccionar `ddragon.zip`, probar booteo y exportar hojas BMP.

---

## Estructura del proyecto

```text
ddragon-port/
├── CMakeLists.txt           # Compilación multiplataforma (Windows / Linux) con SDL3 estático
├── build_linux.sh           # Script todo-en-uno para compilar en Linux Mint / Ubuntu
├── ports/
│   └── sdl/main.c           # Ventana SDL3, audio, gamepads, CRT, escalado entero y Atlas
├── runtime/
│   ├── include/ddragon/     # Cabeceras públicas del runtime
│   ├── include/tmnt/        # Cabecera ym2151.h (BSD-3-Clause)
│   └── src/
│       ├── inflate.c        # Descompresor RFC 1951 DEFLATE (sin dependencias externas)
│       ├── rom_set.c        # Lector ZIP y mapeo de chips MAME (21j-0 .. 21j-k, 63701.bin)
│       ├── gfx.c            # Decodificador bitplanes 4bpp (chars 8x8, tiles y sprites 16x16)
│       ├── cpu6309.c        # Núcleo MC6809 / HD6309
│       ├── cpu63701.c       # Núcleo HD63701 / M6801 (sub-CPU)
│       ├── sound.c          # Placa de sonido MC6809 + YM2151 + dual MSM5205 ADPCM
│       ├── ym2151.c         # Sintetizador Yamaha YM2151 (BSD-3-Clause)
│       ├── machine.c        # Mapa de memoria, bankswitching e interleaving multi-CPU
│       └── video.c          # Renderizador de fondo, sprites y capa de texto
└── tools/
    ├── ddragon_inspect.c    # Inspector CLI de ROM, boot-test, frames y exportador BMP
    └── recomp6309.py        # Desensamblador y recompilador estático 6809/6309 -> C
```

---

## Compilación

Requisitos: **CMake 3.20+**, **Ninja**, **Python 3.10+** y compilador C11/C++17 (MSVC en Windows o GCC/Clang en Linux). CMake descarga y compila **SDL 3.4.20** de forma estática automáticamente.

### Linux Mint / Ubuntu (1 comando)
Colocá tu `ddragon.zip` dentro de la carpeta del proyecto (o pasá su ruta como argumento) y corré:
```bash
bash build_linux.sh
```
O especificando la ruta de la ROM:
```bash
bash build_linux.sh ~/Descargas/ddragon.zip
```
El ejecutable queda en `./build/bin/DoubleDragon`.

### Windows (MSVC + Ninja)
Desde un *Developer Command Prompt for VS* (x64):
```powershell
# (Opcional) Generar bloques C recompilados desde tu ddragon.zip:
python tools\recomp6309.py ddragon.zip -o build\generated

cmake -S . -B build/cmake -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/cmake
```
Colocá `ddragon.zip` junto a `build\bin\DoubleDragon.exe` (o arrastralo sobre la ventana) y ejecutalo.

---

## Controles

### Teclado
| Acción | Jugador 1 | Jugador 2 |
| :--- | :--- | :--- |
| Moverse | Flechas | `W` `A` `S` `D` |
| Golpe (Punch) | `Z` | `J` |
| Salto (Jump) | `X` | `K` |
| Patada (Kick) | `C` | `L` |
| Ficha (Coin) | `5` | `6` |
| Start | `1` o `Enter` | `2` |

### Gamepad / Joystick (1P y 2P, hot-plug)
- **Cruceta / Stick izquierdo**: moverse
- **A (Sur)**: Golpe — **B (Este)**: Salto — **X (Oeste)**: Patada
- **Start**: Start — **Back / Select**: Ficha (Coin)

### Atajos de ventana
- **`F2`**: Activar/desactivar filtro CRT (scanlines)
- **`F3`**: Alternar escalado entero (`INT`) vs ajuste a ventana (`FIT`)
- **`F5`**: Reiniciar máquina (`RESET`)
- **`F6`**: Alternar en vivo entre recompilador C nativo (`RECOMP-C`) e intérprete (`INTERP`)
- **`F11`**: Pantalla completa
- **`Tab`**: Alternar entre juego en vivo y visor de gráficos (`1` Chars, `2` Tiles, `3` Sprites, `P` paleta)
- **`Esc`**: Salir

---

## Herramientas CLI

```bash
# Inspeccionar ddragon.zip, vectores y exportar hojas BMP de gráficos
./build/bin/ddragon_inspect ddragon.zip --dump-bmp build/dump

# Simular 2500 frames headless y guardar captura del framebuffer
./build/bin/ddragon_inspect ddragon.zip --frames 2500 --save-frame frame.bmp

# Generar código C recompilado estáticamente y desensamblado en build/generated/
python3 tools/recomp6309.py ddragon.zip -o build/generated
```

---

## Licencia

Distribuido bajo licencia **BSD 3-Clause** (ver `LICENSE`).
`runtime/src/ym2151.c` y `runtime/include/tmnt/ym2151.h` conservan su licencia original BSD 3-Clause (autor: Sebastian Toyos, siguiendo el comportamiento de ymfm).
*Double Dragon* es marca registrada de su respectivo propietario; este proyecto no está afiliado ni respaldado por Technōs Japan ni Arc System Works.
