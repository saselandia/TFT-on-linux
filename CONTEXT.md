# CONTEXT.md — Contexto del Proyecto TFTLinux (Handoff para Agentes)

Este archivo contiene el estado técnico completo de **TFTLinux** para que cualquier agente o desarrollador pueda continuar trabajando sin perder contexto.

---

## 1. Resumen del proyecto y objetivo

**TFTLinux** es un cliente nativo de escritorio Linux en **C++20** (SDL2 nativo en Wayland + FFmpeg con decodificación GPU + PipeWire Audio + HUD vectorial Cairo/Pango) diseñado para jugar **Teamfight Tactics (TFT)** con controles auténticos de PC a través de un dispositivo Android real mediante el protocolo binario de **`scrcpy-server v5.1`**.

**Por qué existe (contexto 2026):**
- El cliente de PC de Riot requiere **Riot Vanguard (`vgk.sys`)**, bloqueado en Linux (Wine/Proton) y máquinas virtuales.
- **Waydroid** y emuladores Android x86_64 dejaron de funcionar de forma fiable tras la introducción de **Mobile Vanguard (`libmvg.so`)**, `SIGSEGV` en `libhoudini`/`libndk` y el endurecimiento de Google Play Integrity.
- Ejecutar TFT nativamente en hardware ARM real (el móvil Android del usuario) y proyectarlo en una pantalla virtual 16:9 dedicada en Linux mediante el protocolo directo `scrcpy v5.1` en un único proceso con socket `TCP_NODELAY` ofrece `< 0,5 ms` de latencia de entrada y permite gestos imposibles en wrappers externos (vender bajo cursor con `E`, banquillo/tablero con `W`, clic derecho para mover la Minileyenda, scouting y calibrador visual integrado).

---

## 2. Entorno del usuario (verificado)

- **Sistema operativo:** Gentoo Linux 2.18 (`x86_64`), kernel `7.3.7-3-cachyos-eac`
- **CPU / GPU:** AMD Ryzen 9 7900 / NVIDIA GeForce RTX 4070 Ti SUPER (soporta `cuda`/NVDEC, `drm`, `vulkan` en FFmpeg)
- **Compositor / Audio:** Wayland + **Hyprland** (`DP-3`: 2560×1440@240Hz principal, `DP-2`: 3840×2160@60Hz), **PipeWire**
- **Compilador y dependencias:** GCC 15.3.0, Meson 1.12.1, Ninja 1.13.2, `sdl2`, `libavcodec`, `libavutil`, `libswresample`, `libswscale`, `cairo`, `pangocairo`
- **Dispositivo Android probado:** **Google Pixel 9 con GrapheneOS (Android SDK 37)**
  - **Detalle crítico de GrapheneOS:** el usuario juega en el **perfil secundario `user 10` (`Eric`)**, donde está instalado `com.riotgames.league.teamfighttactics` (NO está en `user 0` `Admin`).
  - La depuración USB en GrapheneOS requiere tener el puerto USB-C permitido al desbloquear y Depuración USB habilitada desde el perfil Propietario.
- **Rutas locales instaladas:**
  - Binario compilado e instalado: `~/.local/bin/tft-linux`
  - Runtime oficial `scrcpy v5.1` (verificado por SHA-256): `~/.local/share/tft-linux/runtime/adb` y `~/.local/share/tft-linux/runtime/scrcpy-server`
  - Perfiles de usuario (si guarda calibración con `F9`): `~/.config/tft-linux/profiles/`
- **Repositorio Git:**
  - Remoto SSH: `git@github.com:saselandia/TFT-on-linux.git` (`https://github.com/saselandia/TFT-on-linux`)
  - Rama activa: `main` (último commit previo a este documento: `eac9f90`)

---

## 3. Arquitectura y mapa de archivos

- `src/main.cpp` — Punto de entrada y dispatch de subcomandos (`play`, `demo`, `setup`, `doctor`, `wireless`, `profiles`).
- `src/cli.hpp` / `src/cli.cpp` — Parseo de argumentos CLI y opciones por defecto (`virtual_display=true`, `virtual_spec="1920x1080/240"`, `--1440p`, `screen_off=false`, `stay_awake=true`, `hwdec="auto"`).
- `src/log.hpp` — Logger thread-safe con niveles (`Debug`..`Error`).
- `src/protocol.hpp` / `src/protocol.cpp` — Serialización/deserialización binaria exacta de `scrcpy v5.1` (`InjectTouchEvent` 32B, `InjectKeycode`, `InjectText`, `InjectScrollEvent`, `SetDisplayPower`, `StartApp`, `ResizeDisplay`, cabeceras de sesión/paquete de 12B, mensajes de dispositivo).
- `src/adb.hpp` / `src/adb.cpp` — Wrapper seguro `fork+execvp` sobre `adb`, descubrimiento de runtime, gestión de túnel `adb forward`, detección de perfil activo (`get_current_user`), resolución del ID real de pantalla virtual en `dumpsys display` (`find_display_id_by_name`) y lanzamiento multiusuario (`launch_app_for_user`).
- `src/server.hpp` / `src/server.cpp` — Push y arranque de `scrcpy-server v5.1`, sockets video/audio/control (`TCP_NODELAY`), hilo de drenado de mensajes del dispositivo e interfaz `ControlSink`.
- `src/video_decoder.hpp` / `src/video_decoder.cpp` — Demuxer y decodificador FFmpeg H.264/H.265/AV1 con HWDec (`cuda`/`vaapi`/`vulkan` + fallback automático a software multihilo `AV_CODEC_FLAG_LOW_DELAY`).
- `src/audio_player.hpp` / `src/audio_player.cpp` — Decodificador Opus/AAC/FLAC/PCM re-muestreado a 48 kHz estéreo con límite de cola de ~90 ms sobre SDL2/PipeWire.
- `src/profile.hpp` / `src/profile.cpp` — Perfiles JSON en coordenadas normalizadas `[0.0, 1.0]`, transformación `ViewportTransform` (letterbox/aspecto exacto ventana ↔ frame) y presets integrados.
- `src/gesture_runner.hpp` / `src/gesture_runner.cpp` — Cola asíncrona de gestos táctiles (`Tap` y `Drag` interpolado con curva *ease-out* para evitar soltar fichas antes de tiempo).
- `src/tft_input.hpp` / `src/tft_input.cpp` — Motor de entrada TFT PC: mapeo de teclas/ratón a gestos táctiles, punteros virtuales separados (`kPointerIdMouse`, `kPointerIdTftTap`, `kPointerIdTftDrag`, `kPointerIdTftRightClick`), modos `Game` / `Typing` / `Calibrating`, efectos visuales y toasts.
- `src/hud_overlay.hpp` / `src/hud_overlay.cpp` — Renderizado vectorial Cairo + Pango en textura ARGB8888 sobre SDL2 (badges de teclas, pips de scouting, ripples, trails de arrastre, barra superior de estado, rejilla y tiradores del calibrador `F9`).
- `src/demo_scene.hpp` / `src/demo_scene.cpp` — Simulador interactivo offline 16:9 (`tft-linux demo`) que implementa `ControlSink` para probar todos los atajos y el calibrador sin teléfono conectado.
- `src/app.cpp` / `src/app.hpp` — Bucles SDL2 Wayland para `demo` y `play` (configura `SDL_VIDEODRIVER=wayland` y `SDL_AUDIODRIVER=pipewire`, lanza la app en hilo separado sin bloquear el vídeo, gestiona `flex_display` y restaura la pantalla al salir).
- `src/setup.hpp` / `src/setup.cpp` — Implementación de `setup` (descarga oficial de `scrcpy v5.1` con verificación SHA-256), `doctor`, `wireless` y `profiles`.
- `profiles/` — Presets JSON: `tft-16x9-virtual.json`, `tft-20x9-phone.json`, `tft-16x10-tablet.json`.
- `packaging/` — `hyprland-tft.conf`, `51-android-tft.rules`, `tft-linux.desktop`.
- `scripts/install-local.sh` — Compila en release e instala binario, perfiles y `.desktop` en `~/.local/`.
- `tests/test_suite.cpp` — Suite unitaria y de integración (protocolo binario, CLI, viewport/JSON, motor TFT y `DemoTftArena`).
- `docs/RESEARCH.md` y `docs/CONTROLS.md` — Investigación 2026 y manual de controles.

---

## 4. Decisiones clave y cambios ya implementados

### Controles actuales (revisar `src/tft_input.cpp` y `profiles/*.json`)
- **Reroll:** **`Space`** (cambiado desde `D` a petición del usuario en el commit `819e870`; la tecla `D` quedó libre).
- **Volver a tu tablero (Home):** **`H`** o **Clic Central** (movido desde `Space` para no colisionar con Reroll).
- **Comprar EXP:** `F`
- **Tienda (slots 1–5):** `1` – `5`
- **Abrir / Cerrar tienda:** `S` o `Tab`
- **Candado tienda / Team Planner / Extra:** `A` / `T` / `G`
- **Vender unidad bajo el cursor:** `E` (arrastre interpolado hasta `sell_zone`)
- **Desplegar / Devolver al banquillo bajo el cursor:** `W` (usa `bench_y_threshold` para decidir dirección)
- **Mover Minileyenda / Carrusel:** **Clic Derecho** (clic o arrastrar; `Alt + Clic Derecho` o `F4` envía Android `BACK`; `F8` alterna el modo)
- **Scouting:** `Q` / `R` ciclan los 8 retratos; `H` vuelve al tablero propio
- **Sistema:** `F1` HUD badges, `F2` barra superior, `F5` pantalla física on/off, `F9` calibrador visual interactivo (arrastrar o hover + tecla), `F11` fullscreen, `F12` modo chat/escritura, `Ctrl+S` guardar perfil, `Ctrl+R` recargar perfil, `Ctrl+Q` salir.

### Fixes críticos ya resueltos tras pruebas reales con Pixel 9 (commits `771ce82` y `eac9f90`)
1. **CUDA NVDEC sin fallback a software (`src/video_decoder.cpp`):** `scrcpy` envía paquetes de configuración SPS/PPS (`ph.is_config`) antes de los keyframes. Enviar esos paquetes sueltos a `avcodec_send_packet` hacía que CUDA devolviera `AVERROR_INVALIDDATA` (`-1094995529`) y degradara a CPU. Ahora se almacenan en `config_blob`, se omiten con `continue` y se anteponen al siguiente keyframe. Verificado funcionando con `Hardware decoding enabled: cuda (cuda)`.
2. **Audio Opus limpio (`src/audio_player.cpp`):** Se omite el paquete `OpusHead` (`ph.is_config` cuando `raw_codec_id == kCodecOpus`) evitando el error `Error parsing the packet header`.
3. **GrapheneOS multiusuario y pantalla virtual (`src/adb.cpp`, `src/app.cpp`):**
   - `scrcpy-server` `START_APP` solo busca apps en `user 0`. En GrapheneOS con perfil secundario (`am get-current-user` = `10`), `app.cpp` ahora detecta el usuario activo y lanza la app vía `am start --user <id> --display <vd_id> -n <component>`.
   - `find_display_id_by_name` en `src/adb.cpp` se corrigió porque `dumpsys display` en SDK 37 lista `mViewports=[...displayId=0..., ...displayId=6...TFT-Linux...]`, lo que provocaba que un regex simple capturase `0` y abriera TFT en la pantalla del móvil en vez de la virtual. Ahora coincide exactamente con `DisplayInfo{"TFT-Linux", displayId N}` / `DisplayViewport` correspondiente (verificado lanzando en `display 7`).
   - El lanzamiento se ejecuta en un hilo separado tras arrancar `VideoDecoder` para no bloquear la apertura de la ventana.
4. **Inactividad y apagado de pantalla (`src/server.cpp`, `src/cli.hpp`):**
   - Añadido `keep_active=true` cuando `opts.virtual_display` está activo para evitar que Android duerma la pantalla virtual por idle.
   - `screen_off` cambiado a `false` por defecto (ahora es opt-in con `--screen-off` o `F5` en partida).

---

## 5. Cómo compilar, testear e instalar

```bash
# Compilar (si no existe build/, ejecutar antes: meson setup build --buildtype=release)
ninja -C build

# Tests unitarios y de integración (debe pasar 1/1)
meson test -C build -v

# Verificación rápida del render y atajos sin móvil
./build/tft-linux demo --headless-verify

# Instalar binario local (~/.local/bin/tft-linux) y perfiles (~/.local/share/tft-linux/profiles)
./scripts/install-local.sh

# Diagnóstico de entorno + dispositivo conectado
tft-linux doctor

# Lanzar sesión real en 1440p pantalla completa
tft-linux play --1440p --fullscreen
```

---

## 6. Posibles siguientes pasos / áreas de mejora

1. **Calibración real en partida TFT:** Verificar con el usuario en una partida real (normal o práctica) que las coordenadas de `profiles/tft-16x9-virtual.json` encajen bien a `2560x1440/320` y ajustar los defaults si el HUD de Riot en Pixel 9 / Android SDK 37 tiene botones desplazados (o guardar su calibración con `F9`).
2. **Comportamiento idle en GrapheneOS:** Confirmar durante una partida completa (25–40 min) si `stay_awake=true` + `keep_active=true` bastan para que GrapheneOS no bloquee la pantalla por inactividad en perfil secundario `user 10` cuando no hay toques recientes en el display físico (en caso necesario, revisar `adb shell svc power stayon usb` o manejo específico de lockscreen/pantalla física).
3. **Teclas personalizables desde JSON:** Actualmente las coordenadas vienen del JSON, pero el mapeo `SDL_Keycode -> acción` en `src/tft_input.cpp` está fijo en código. Se puede leer `pt.key` desde el perfil JSON para que cualquier usuario pueda reasignar teclas sin recompilar.
4. **Reconexión automática y selector de modo:** Añadir reconexión transparente si se desconecta brevemente el USB o cae el Wi-Fi ADB, y un atajo para alternar rápido entre `--virtual` y `--mirror` si el usuario prefiere uno u otro.
