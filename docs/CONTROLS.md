# Guía de Controles y Calibración — TFTLinux

## Controles por defecto (Modo TFT)

| Tecla / Ratón | Acción en TFT | Equivalente en móvil |
|---|---|---|
| **Clic Izquierdo** | Seleccionar, comprar, arrastrar unidades/objetos | Toque y arrastre directo |
| **Clic Derecho** | **Mover Minileyenda / Carrusel** (clic o mantener y arrastrar) | Toque táctil en posición del cursor (intercepta Android `BACK`) |
| **`Espacio`** o **`D`** | **Reroll / Actualizar tienda** (`D` es el valor por defecto de TFT en PC) | Toque instantáneo (<1 ms) en botón Actualizar |
| **`F`** | **Comprar EXP** | Toque instantáneo en botón Comprar EXP |
| **`E`** | **Vender unidad bajo el cursor** | Arrastre suave interpolado desde el cursor hasta la zona de venta |
| **`W`** | **Subir al tablero / Bajar al banquillo** | Detecta si el cursor está en el banquillo o tablero y arrastra al destino |
| **`1` – `5`** | **Comprar carta 1 a 5 de la tienda** | Toque instantáneo en cada ranura de la tienda |
| **`S`** o **`Tab`** | **Abrir / Cerrar tienda** | Toque en el botón de tienda móvil |
| **`Q`** / **`R`** | **Scouting: rival anterior / siguiente** | Cicla los 8 retratos de jugadores en el panel derecho |
| **`H`** o **Clic central** | **Centrar en tu tablero** | Resetea scouting y toca tu retrato/botón casa |
| **`A`** | **Bloquear / Desbloquear tienda** | Toque en candado de tienda |
| **`T`** | **Planificador de equipo (Team Planner)** | Toque en botón Team Planner |
| **`G`** | **Botón extra (Emotes / Aumentos / Ajustes)** | Punto configurable |

## Atajos del sistema y ventana

| Tecla | Acción |
|---|---|
| **`F1`** | Mostrar / Ocultar HUD de atajos y telemetría |
| **`F2`** | Mostrar / Ocultar barra superior de estado (FPS, decodificador, modo) |
| **`F3`** | Panel meta estilo OP.GG (ver [OVERLAY.md](OVERLAY.md)) |
| **`F6`** / **`F7`** | Composición anterior / siguiente en el overlay |
| **`Ctrl+F7`** | Elegir la composición sugerida (la que mejor encaja con lo que has comprado) |
| **`Ctrl+F6`** | Lista de comps del panel F3: según mis unidades ↔ mejores del meta |
| **`F10`** | Guardar el frame crudo del móvil para calibrar el OCR de la tienda |
| **`F4`** o **`Alt + Clic Derecho`** | Enviar botón **Android `BACK`** |
| **`F5`** | Encender / Apagar pantalla física del móvil (`SET_DISPLAY_POWER`) |
| **`F8`** | Alternar comportamiento de Clic Derecho (Mover Minileyenda ↔ Android `BACK`) |
| **`F9`** | **Entrar / Salir del Calibrador Visual Interactivo** (guarda automáticamente al salir) |
| **`F11`** | Alternar **Pantalla Completa** |
| **`F12`** | **Modo Escritura / Chat** (pausa todos los atajos TFT y reenvía teclado normal para login o chat) |
| **`Ctrl + R`** | Recargar perfil JSON desde disco |
| **`Ctrl + Q`** | Salir limpiamente |

## Calibración visual en vivo (`F9`)

La UI móvil de TFT puede variar ligeramente según la resolución (`16:9` en Virtual Display vs `20:9` en espejo físico) y el parche de Riot. Calibrar lleva ~15 segundos:

1. Entra en una partida de práctica / tutorial / normal de TFT.
2. Pulsa **`F9`** para abrir el **Calibrador Visual**.
3. Tienes **dos formas ultrarrápidas** de colocar cada punto:
   - **Arrastrar**: Haz clic izquierdo sobre cualquier nodo del HUD y arrástralo exactamente encima del botón del juego.
   - **Snap al cursor (más rápido)**: Coloca el ratón encima del botón real del juego y pulsa su tecla (`Espacio`/`D` = Reroll, `F`, `E`, `S`, `1`–`5`, `A`, `T`, `G`, `H` = Home, o `Shift+1`..`Shift+8` para los 8 retratos de scouting, `Shift+B` para centro del tablero, `Shift+N` para banquillo). El marcador saltará al instante a tu cursor.
4. Pulsa **`F9`** de nuevo (o `Ctrl + S`) para guardar el perfil en `~/.config/tft-linux/profiles/<perfil>.json`.

Todas las coordenadas se almacenan normalizadas en `[0.0, 1.0]`, por lo que tu calibración seguirá siendo exacta tanto en ventana como en pantalla completa a 1080p, 1440p o 4K.
