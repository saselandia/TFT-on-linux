# Investigación y Arquitectura: Jugar Teamfight Tactics (TFT) en Linux (2026)

Este documento resume el estado técnico real de **Teamfight Tactics en Linux en 2026**, analiza las alternativas existentes y los proyectos de la comunidad, y justifica el diseño técnico de **TFTLinux**.

---

## 1. Estado actual de todas las opciones en Linux (2026)

| Método | Estado 2026 | Latencia | Calidad visual | Motivo / Limitación técnica |
|---|---|---|---|---|
| **Cliente PC via Wine / Proton / Lutris** | ❌ Bloqueado | — | — | **Riot Vanguard (`vgk.sys`)** exige un driver Ring-0 del kernel de Windows. Imposible en Linux. |
| **VM Windows (KVM/QEMU + VFIO GPU Passthrough)** | ❌ Bloqueado | — | — | Vanguard detecta hipervisores, firmas de CPU/TPM/SecureBoot virtualizados y expulsa/sanciona cuentas. |
| **Waydroid (Contenedor Android en Linux)** | ❌ Roto recientemente | Baja | Alta | Riot introdujo **Mobile Vanguard (`libmvg.so`)** + cambios de motor Unreal que provocan `SIGSEGV` en las capas de traducción ARM→x86_64 (`libhoudini`/`libndk`), además del endurecimiento de **Google Play Integrity**. |
| **Cloud Gaming (Boosteroid, etc.)** | ⚠️ Parcial / Pago | Alta (40–90 ms) | Comprimida | Suscripción mensual, colas, compresión de vídeo por Internet, sin control local. |
| **Dual-Boot Windows** | ✅ Funciona | Mínima | Nativa | Obliga a reiniciar y abandonar completamente tu entorno Linux/Hyprland. |
| **Móvil Android real + Protocolo `scrcpy v5.1` + Cliente Nativo TFT (`TFTLinux`)** | ✅ **Óptimo** | **Ultra baja (<10 ms USB)** | **Nativa 16:9 (1080p / 1440p) + HWDec** | TFT se ejecuta nativamente en hardware ARM real (pasa Play Integrity y `libmvg.so` sin trucos), proyectado en una **pantalla virtual 16:9** dedicada con la pantalla física apagada, audio por PipeWire y **controles reales de TFT PC**. |

---

## 2. Revisión de proyectos existentes de la comunidad

Antes de diseñar `TFTLinux`, revisamos en profundidad las herramientas existentes y sus compromisos técnicos:

### 2.1 `Genymobile/scrcpy` (v5.1)
- **Lo mejor**: Excelente servidor Java/Android (`scrcpy-server`), soporte nativo de pantallas virtuales (`--new-display=1920x1080/240`, `--flex-display`), lanzamiento directo de apps (`--start-app`), captura de audio de reproducción (`audio_source=playback` / `output`), y bajísima latencia.
- **Lo que le falta para TFT**:
  - No soporta keymapping para juegos (decisión explícita de upstream).
  - **Clic derecho envía Android `BACK`** en vez de mover a tu Minileyenda (arruina la memoria muscular de TFT PC, sobre todo en el carrusel).
  - Sin atajos `D` (reroll), `F` (XP), `E` (vender bajo cursor), `W` (subir/bajar del banquillo), `1-5` (comprar tienda), `Q`/`R` (scouting) ni `Space` (volver a tu tablero).
  - Sin calibración visual ni HUD de teclas.

### 2.2 `Ankk4/tft-linux` (Python + Bash sobre `scrcpy`)
Proyecto comunitario reciente específicamente orientado a TFT tras la caída de Waydroid.
- **Buenas ideas que aporta**:
  - Opciones de baja latencia para el codificador Android (`priority:int=0,latency:int=1,max-bframes:int=0`) con fallback automático a H.264 plano.
  - Emparejamiento ADB inalámbrico sencillo.
  - Inyección binaria usando `scrcpy-server` en lugar de `adb shell input tap` (que tarda 300–700 ms por toque).
- **Limitaciones estructurales que superamos**:
  1. **Triple salto USB por cada tecla**: `scrcpy` envía tecla por UHID → Android → `adb shell getevent` vuelve a Linux → Python parsea texto → un *segundo* `scrcpy-server` reenvía el toque al móvil.
  2. **Imposible soportar `E` (vender bajo cursor) ni `W` (banquillo/tablero) ni Clic Derecho**: Al ser un script externo, no conoce la posición del cursor dentro de la ventana (especialmente en Wayland/Hyprland) ni puede interceptar el clic derecho antes de que `scrcpy` mande `BACK`.
  3. **Sin Virtual Display (`--new-display`)**: Solo espeja la pantalla física del teléfono (franjas negras en monitores 16:9, bloquea el uso del teléfono).
  4. **Calibración incómoda**: Obliga a tocar físicamente la pantalla del móvil leyendo `getevent` crudo; no funciona con pantallas virtuales ni ofrece feedback visual.
  5. **Sin scouting (`Q`/`R`/`Space`) ni HUD visual**.

### 2.3 `barry-ran/QtScrcpy` (C++ / Qt)
- **Lo bueno**: Tiene sistema de keymaps JSON.
- **Limitaciones**:
  - Basado en un fork antiguo del servidor `scrcpy`: sin `--new-display`, sin `--flex-display`, sin mejoras de captura de audio Android 14–16.
  - Keymapper orientado a shooters (joystick WASD + mouse-look), **incapaz** de hacer gestos relativos al cursor como **`E` para arrastrar la unidad bajo el ratón hasta la zona de venta** o **scouting cíclico de 8 rivales**.
  - Soporte mediocre en Wayland/Hyprland.

### 2.4 `AkiChase/scrcpy-mask` (Rust / Bevy / React)
- **Lo bueno**: Implementación moderna en Rust del protocolo de control `scrcpy`.
- **Limitaciones**:
  - Arquitectura de **ventana transparente superpuesta** sobre otro reproductor: notoriamente problemática en compositores Wayland tiling como **Hyprland** (posicionamiento relativo bloqueado por el modelo de seguridad de Wayland, transparencia/click-through inestable en NVIDIA/Wayland).
  - Genérico para móviles, no especializado en flujos de TFT.

### 2.5 Scripts Python (`pynput` + `adb shell input tap`)
- **Limitaciones críticas**: `pynput` no funciona en Wayland, y cada `adb shell input tap` levanta una VM `app_process` nueva en Android (300–700 ms de latencia, injugable en rolldowns).

---

## 3. Por qué la arquitectura de `TFTLinux` es superior

**TFTLinux** es un **cliente nativo en C++20** (SDL2 nativo en Wayland + FFmpeg 8/9 con decodificación por hardware CUDA/VAAPI/Vulkan + PipeWire Audio + Cairo/Pango HUD) que habla **directamente** el protocolo binario de `scrcpy-server v5.1` en un único proceso:

1. **Un solo proceso, un solo socket `TCP_NODELAY` (< 0,5 ms de latencia de entrada)**:
   - Cada pulsación de teclado (`D`, `F`, `1–5`, `E`, `W`, `Q`, `R`, `Space`, `S`) serializa directamente paquetes `SC_CONTROL_MSG_TYPE_INJECT_TOUCH_EVENT` de 32 bytes sin pasar por `getevent` ni levantar procesos `adb`.
2. **Controles auténticos de TFT PC (imposibles en wrappers externos)**:
   - **`E` — Vender unidad bajo el cursor**: Toma las coordenadas exactas del cursor en el frame de vídeo y ejecuta en un dedo virtual independiente (`pointer_id = 0x7F7F0001`) un arrastre interpolado suavemente desde el cursor hasta la zona de venta (~45 ms).
   - **`W` — Desplegar / Devolver al banquillo**: Detecta si el cursor está en el banquillo o en el tablero y realiza el arrastre correspondiente al instante.
   - **Clic Derecho — Mover Minileyenda / Carrusel**: Interceptado antes de enviar `BACK`; soporta clic y arrastre continuo para guiar la Minileyenda exactamente como en PC (`Alt + Clic Derecho` o `F4` mantiene Android `BACK`).
   - **`Q` / `R` y `Space` — Scouting de rivales**: Cicla los 8 retratos del panel derecho con indicador en HUD y vuelve instantáneamente a tu tablero con `Space`.
3. **Pantalla Virtual 16:9 dedicada (`new_display=1920x1080/240` o `2560x1440/320`)**:
   - Aprovecha tu monitor 16:9 a pantalla completa sin barras negras, lanza TFT automáticamente (`SC_CONTROL_MSG_TYPE_START_APP`), apaga la pantalla física del móvil (ahorro de batería y cero burn-in OLED), con fallback automático a modo espejo (`--mirror`) si el fabricante del móvil restringe pantallas virtuales.
4. **HUD y Calibrador Visual Interactivo dentro de la misma ventana Wayland**:
   - Renderizado vectorial nítido con **Cairo + Pango** directamente como textura RGBA sobre la misma superficie SDL2/Wayland: **100 % compatible con Hyprland**, monitores HiDPI y escalado fraccional.
   - Pulsa **`F9`** en plena partida para arrastrar cualquier marcador (`D`, `F`, `1–5`, `SELL`, `SCOUT 1–8`, etc.) o pasar el ratón y pulsar su tecla para asignarlo en 1 segundo. Todo se guarda en coordenadas normalizadas `[0.0, 1.0]` en JSON.
5. **Decodificación GPU + Audio PipeWire sin fricciones**:
   - Decodificación H.264/H.265/AV1 con auto-detección de aceleración hardware (`CUDA/NVDEC`, `VAAPI`, `Vulkan`) y fallback software multihilo de baja latencia (`AV_CODEC_FLAG_LOW_DELAY`).
   - Audio Opus/AAC/FLAC/PCM a 48 kHz estéreo forzado a `SDL_AUDIODRIVER=pipewire` cuando PipeWire está activo.
6. **Instalación y diagnóstico integrados**:
   - `tft-linux setup`: descarga oficial de `scrcpy-server-v5.1` (y `adb` si no está en el sistema) con verificación criptográfica **SHA-256**.
   - `tft-linux doctor`: diagnóstico integral de Wayland, PipeWire, GPU/FFmpeg, ADB, permisos udev, dispositivos conectados y versión de Android.
   - `tft-linux demo`: simulador interactivo 16:9 de TFT integrado para probar atajos, arrastres `E`/`W`, clic derecho y calibración incluso sin móvil conectado.
