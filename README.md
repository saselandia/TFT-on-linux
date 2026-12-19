# TFTLinux

> **Cliente nativo de escritorio Linux (Wayland / Hyprland) para jugar Teamfight Tactics con controles reales de PC mediante tu móvil Android y el protocolo `scrcpy v5.1`.**

En 2026, Riot Vanguard (`vgk.sys`) bloquea el cliente de PC en Linux/VMs y **Mobile Vanguard (`libmvg.so`)** ha roto Waydroid y los emuladores Android x86_64. La vía fiable, sin riesgo de emulación y con latencia mínima es ejecutar TFT nativamente en hardware ARM real (tu móvil Android) proyectado en tu monitor Linux.

**TFTLinux** lleva este enfoque al nivel de un cliente nativo de escritorio: en lugar de un script externo sobre `scrcpy`, implementa directamente el protocolo binario de `scrcpy-server v5.1` en C++20 (SDL2 nativo en Wayland + FFmpeg con decodificación GPU CUDA/VAAPI/Vulkan + audio PipeWire + HUD vectorial Cairo/Pango), logrando **< 0,5 ms de latencia de entrada** y controles que los wrappers externos no pueden ofrecer.

---


> **Nuevo:** overlay meta open-source estilo OP.GG con lector de tienda por OCR, iconos de CommunityDragon y panel `F3`. Ver [docs/OVERLAY.md](docs/OVERLAY.md).

## Por qué supera a las soluciones existentes

| Característica | `scrcpy` puro | `Ankk4/tft-linux` | `QtScrcpy` / `scrcpy-mask` | **TFTLinux** |
|---|---|---|---|---|
| **Protocolo `scrcpy v5.1` + Virtual Display 16:9** | ✅ | ❌ (solo espejo) | ❌ / ⚠️ | ✅ (`1920x1080/240` o `--1440p` + fallback espejo) |
| **Latencia de atajos (`D`, `F`, `1-5`)** | ❌ | ⚠️ 3 saltos USB (`uhid→getevent→2º server`) | ✅ | ✅ **1 solo socket `TCP_NODELAY` (< 0,5 ms)** |
| **`E` — Vender unidad bajo el cursor** | ❌ | ❌ (imposible sin posición ratón) | ❌ | ✅ **Arrastre táctil interpolado desde el cursor** |
| **`W` — Subir/bajar del banquillo bajo cursor** | ❌ | ❌ | ❌ | ✅ **Detección automática tablero ↔ banquillo** |
| **Clic Derecho = Mover Minileyenda / Carrusel** | ❌ (manda `BACK`) | ❌ (manda `BACK`) | ⚠️ | ✅ **Clic y arrastre continuo (`Alt+RMB` = Back)** |
| **Scouting (`Q` / `R` + `H` casa)** | ❌ | ❌ | ❌ | ✅ **Cicla 8 rivales con indicador en HUD** |
| **Calibrador visual en vivo dentro de Wayland** | ❌ | ❌ (tocar móvil con `getevent`) | ⚠️ (roto en Hyprland) | ✅ **`F9`: arrastrar o hover+tecla en la misma ventana** |
| **Decodificación GPU + Audio PipeWire** | ✅ (v5+) | ⚠️ | ❌ / ⚠️ | ✅ **CUDA/VAAPI/Vulkan + `SDL_AUDIODRIVER=pipewire`** |
| **Arena Demo interactiva sin móvil** | ❌ | ❌ | ❌ | ✅ (`tft-linux demo`) |

Consulta el análisis técnico completo en [docs/RESEARCH.md](docs/RESEARCH.md) y el manual de atajos en [docs/CONTROLS.md](docs/CONTROLS.md).

---

## Instalar con Flatpak (cualquier distro, lo más fácil)

El Flatpak trae todo dentro: `adb` y `scrcpy-server v5.1` oficiales, FFmpeg con H.264/H.265 (VAAPI) y Tesseract con español/inglés para el overlay. No hace falta compilar ni ejecutar `setup`.

1. Descarga `tft-linux.flatpak` de la página de [Releases](https://github.com/saselandia/TFT-on-linux/releases) (o del artefacto de la última ejecución de *Actions → Flatpak*).
2. Instálalo (la primera vez descarga el runtime `org.freedesktop.Platform 25.08` de Flathub):
   ```bash
   flatpak remote-add --user --if-not-exists flathub https://dl.flathub.org/repo/flathub.flatpakrepo
   flatpak install --user ./tft-linux.flatpak
   ```
3. Si el móvil no aparece por USB, instala las reglas udev que vienen dentro:
   ```bash
   flatpak run --command=cat io.github.saselandia.TFTLinux /app/share/tft-linux/51-android-tft.rules \
     | sudo tee /etc/udev/rules.d/51-android-tft.rules
   sudo udevadm control --reload-rules && sudo udevadm trigger
   ```
4. Ábrelo desde el menú de aplicaciones (*TFTLinux*) o desde la terminal:
   ```bash
   flatpak run io.github.saselandia.TFTLinux doctor
   flatpak run io.github.saselandia.TFTLinux play --1440p --fullscreen
   ```
   Para escribir solo `tft-linux`: `alias tft-linux='flatpak run io.github.saselandia.TFTLinux'`.

Para construirlo tú mismo: ver la cabecera de [`packaging/flatpak/io.github.saselandia.TFTLinux.yml`](packaging/flatpak/io.github.saselandia.TFTLinux.yml).

---

## Instalación rápida (Gentoo / Hyprland / Linux)

### 1. Compilar
Dependencias de compilación (en tu Gentoo ya suelen estar instaladas): `meson`, `ninja`, `sdl2`, `ffmpeg` (`libavcodec`, `libavutil`, `libswresample`, `libswscale`), `cairo`, `pangocairo`.

```bash
meson setup build --buildtype=release
ninja -C build
meson test -C build        # Ejecuta la suite de tests unitarios e integración
./scripts/install-local.sh # Opcional: instala en ~/.local/bin/tft-linux
```

### 2. Instalar runtime (`scrcpy-server v5.1` + `adb`)
Puedes instalar `adb` de tu distro (en Gentoo: `sudo emerge -av dev-util/android-tools`) **o** dejar que `TFTLinux` descargue y verifique por **SHA-256** los binarios oficiales de `Genymobile/scrcpy v5.1` en `~/.local/share/tft-linux/runtime/`:

```bash
./build/tft-linux setup --with-adb
```

Si tu teléfono no aparece al conectarlo por USB, instala las reglas udev incluidas:
```bash
sudo cp packaging/51-android-tft.rules /etc/udev/rules.d/51-android-tft.rules
sudo udevadm control --reload-rules && sudo udevadm trigger
```

### 3. Comprobar entorno y probar sin móvil
```bash
./build/tft-linux doctor   # Diagnostica Wayland, PipeWire, GPU HWDec, ADB, móvil y TFT
./build/tft-linux demo     # Abre la Arena interactiva 16:9 para probar controles y calibrador F9
```

---

## Cómo jugar

1. En tu móvil Android: activa **Opciones de desarrollador** → **Depuración USB** (en Xiaomi/HONOR/OPPO activa también *Depuración USB (Ajustes de seguridad)*).
2. Conéctalo por USB en modo **Transferencia de archivos** y acepta el aviso RSA en el móvil.
3. Lanza TFT directamente en una **pantalla virtual 16:9** con la pantalla física del móvil apagada y audio en tu PC:

```bash
# 1080p Virtual Display (recomendado, 60 fps, pantalla física apagada, audio PipeWire)
tft-linux play

# 1440p Virtual Display a pantalla completa (ideal para monitores 2560x1440)
tft-linux play --1440p --fullscreen

# Modo espejo físico (si tu móvil tiene Android < 10 o bloquea pantallas virtuales)
tft-linux play --mirror

# Jugar en TFT PBE
tft-linux play --pbe
```

### Jugar sin cables (Wi-Fi ADB)
```bash
# Con el móvil conectado por USB una sola vez:
tft-linux wireless
# Desenchufa el USB y juega por Wi-Fi (H.265 consume menos ancho de banda):
tft-linux play --wireless --codec h265 --bitrate 10M
```

---

## Controles principales (Modo TFT)

| Tecla / Ratón | Acción |
|---|---|
| **Clic Izquierdo** | Seleccionar, comprar, arrastrar unidades/objetos |
| **Clic Derecho** | **Mover Minileyenda / Carrusel** (clic o mantener y arrastrar) |
| **`Espacio`** o **`D`** / **`F`** | **Reroll** / **Comprar EXP** |
| **`1` – `5`** | Comprar cartas 1 a 5 de la tienda |
| **`E`** | **Vender unidad bajo el cursor** (arrastre táctil suavizado a la zona de venta) |
| **`W`** | **Subir al tablero / Bajar al banquillo** la unidad bajo el cursor |
| **`Q` / `R`** | **Scouting**: rival anterior / siguiente (8 retratos) |
| **`H`** | Volver instantáneamente a **tu tablero** |
| **`S` / `Tab`** | Abrir / Cerrar tienda |
| **`A`** / **`T`** / **`G`** | Bloquear tienda / Team Planner / Extra |
| **`F1`** / **`F2`** | Mostrar/Ocultar badges del HUD / barra superior |
| **`F5`** | Encender/Apagar pantalla física del móvil |
| **`F8`** | Alternar Clic Derecho (Minileyenda ↔ Android `BACK`) |
| **`F9`** | **Calibrador Visual Interactivo** (arrastra nodos o pasa el ratón + pulsa su tecla; `F9` guarda) |
| **`F11`** | Pantalla completa |
| **`F12`** | **Modo Chat / Escritura** (pausa atajos TFT para escribir en login o chat) |
| **`Alt + Clic Derecho` / `F4`** | Android `BACK` |

---

## Integración con Hyprland

Añade a tu `~/.config/hypr/hyprland.conf`:
```ini
source = /path/to/TFTlinux/packaging/hyprland-tft.conf
```
Incluye `idleinhibit focus`, `immediate`, `keepaspectratio` y un ejemplo de atajo `SUPER+SHIFT+T` para lanzar TFT a 1440p pantalla completa.
