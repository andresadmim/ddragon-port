#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$SCRIPT_DIR"

ROM_ARG="${1:-}"

echo "============================================================"
echo "  Double Dragon Native Port — Instalador para Linux Mint"
echo "============================================================"

# 1. Instalar dependencias de compilacion y SDL3
echo ""
echo "[1/5] Instalando dependencias del sistema..."
sudo apt-get update
sudo apt-get install -y \
    build-essential cmake ninja-build python3 \
    libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxfixes-dev \
    libxi-dev libxss-dev libxtst-dev libwayland-dev libxkbcommon-dev \
    libdrm-dev libgbm-dev libgl1-mesa-dev \
    libasound2-dev libpulse-dev libpipewire-0.3-dev \
    libudev-dev libdbus-1-dev

# 2. Ubicar ddragon.zip
echo ""
echo "[2/5] Buscando ddragon.zip..."
mkdir -p build/bin
ROM_PATH=""
if [ -n "$ROM_ARG" ] && [ -f "$ROM_ARG" ]; then
    ROM_PATH="$ROM_ARG"
elif [ -f "build/bin/ddragon.zip" ]; then
    ROM_PATH="build/bin/ddragon.zip"
elif [ -f "ddragon.zip" ]; then
    ROM_PATH="ddragon.zip"
fi

if [ -n "$ROM_PATH" ]; then
    if [ "$(realpath "$ROM_PATH")" != "$(realpath -m "build/bin/ddragon.zip")" ]; then
        cp -f "$ROM_PATH" "build/bin/ddragon.zip"
    fi
    echo "  ROM encontrada: build/bin/ddragon.zip"
else
    echo "  Aviso: no se encontro ddragon.zip todavia."
    echo "  Podes copiarlo despues en ./build/bin/ddragon.zip o arrastrarlo a la ventana."
fi

# 3. Generar codigo C recompilado estaticamente (RECOMP-C) si esta la ROM
echo ""
echo "[3/5] Recompilador estatico 6309 -> C..."
if [ -f "build/bin/ddragon.zip" ]; then
    python3 tools/recomp6309.py build/bin/ddragon.zip -o build/generated
else
    echo "  Saltado (sin ddragon.zip; se compila con interprete base)."
fi

# 4. Configurar y compilar con CMake + Ninja + SDL3 estatico
echo ""
echo "[4/5] Configurando y compilando DoubleDragon (Release)..."
cmake -S . -B build/cmake-linux -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/cmake-linux --target ddragon_port ddragon_inspect

# 5. Listo + lanzar opcionalmente
echo ""
echo "[5/5] Compilacion terminada!"
echo "  Ejecutable: $SCRIPT_DIR/build/bin/DoubleDragon"
echo ""
echo "Controles:"
echo "  5: Ficha | 1/Enter: Start 1P | Flechas: Mover | Z: Golpe | X: Salto | C: Patada"
echo "  Gamepad: A: Golpe | B: Salto | X: Patada | Start: Start | Back: Ficha"
echo "  F2: CRT | F3: Escalado Entero | F6: RECOMP-C/Interp | F11: Pantalla Completa | Esc: Salir"
echo ""

if [ -t 0 ]; then
    read -r -p "¿Queres abrir DoubleDragon ahora? [S/n]: " resp
    if [[ -z "$resp" || "$resp" =~ ^[SsYy]$ ]]; then
        exec "$SCRIPT_DIR/build/bin/DoubleDragon"
    fi
fi
