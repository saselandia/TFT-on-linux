# Overlay meta estilo OP.GG (Fase 1)

Overlay **nativo, pasivo y open-source**: lee los frames ya decodificados en memoria (no inyecta nada en el juego ni en el móvil) y dibuja con el mismo Cairo/Pango del HUD.

## 1. Datos del set (CommunityDragon)

```bash
tft-linux data update     # descarga el set en vivo (es_es + nombres en_us) e iconos
tft-linux data status     # muestra set, comps cargadas y avisos
```

- Fuente: `https://raw.communitydragon.org/latest/cdragon/tft/<lang>.json`. El set en vivo se detecta solo (el `TFTSet<N>` más alto cuyos campeones usan el prefijo `TFT<N>_`, para saltarse sets revival). Se puede forzar con `--set TFTSet17`.
- Se guarda un `set.json` compacto y los iconos (campeones, rasgos y objetos) en `~/.local/share/tft-linux/data/`. Los JSON en bruto se cachean 12 h en `~/.cache/tft-linux/cdragon/` (`--force` vuelve a descargar).
- Los recursos de Riot **no** se suben al repositorio: cada usuario los descarga.

## 2. Composiciones (JSON locales, sin scraping)

Se buscan en `~/.config/tft-linux/comps/`, `./data/comps/`, `~/.local/share/tft-linux/comps/` y `/usr/{local/,}share/tft-linux/comps/`. Un archivo de usuario con el mismo nombre que uno incluido lo sustituye. Formato (ver `data/comps/ejemplos-set17.json`, que son **plantillas de ejemplo, no meta**):

```json
{ "comps": [ {
  "name": "Mi comp", "tier": "A", "set": "TFTSet17", "notes": "Plan de juego",
  "early": ["Cho'Gath"],
  "units": [ { "name": "Jhin", "carry": true, "items": ["Filo infinito"], "position": "Esquina trasera" }, "Karma" ],
  "traits": [ { "name": "Estrella oscura", "count": 6 } ]
} ] }
```

Los nombres pueden ir en español, inglés o `apiName` (sin importar tildes ni mayúsculas). `data status` avisa de unidades desconocidas.

## 3. Lector de tienda (Tesseract spa+eng)

- Cada ~120 ms se calcula una firma de 16×4 bloques de la franja del nombre de cada carta (plano Y del frame, sin conversión). Solo cuando una franja **cambia y se estabiliza**, o tras `Espacio`/`D`/`1–5`/`S`/`Tab`/`A`, se manda ese recorte a un hilo que ejecuta Tesseract (PSM 7, LSTM, sin diccionarios) y luego hace *fuzzy matching* contra los nombres del set.
- El matching ignora tildes y símbolos, y compara contra la mejor ventana del texto leído (la moneda o el coste alrededor del nombre no estorban). Los nombres de 3 letras (Zed, Jax, Vex) exigen coincidencia exacta.
- Compilar sin OCR: `meson setup build -Docr=disabled` (el resto del overlay sigue funcionando).

## 4. En partida

| Tecla | Acción |
|---|---|
| `F3` | Mostrar/ocultar el panel lateral (comp, rasgos, unidades, objetos BiS, posicionamiento, notas y lectura de la tienda) |
| `F6` / `F7` | Comp anterior / siguiente |
| `F10` | Guardar el frame **crudo** del móvil (sin HUD) en `~/.cache/tft-linux/captures/` |

Bordes en las cartas de la tienda: **dorado** si la unidad está en la comp activa y **naranja con ★ CARRY** si es un carry. Con el panel abierto, las demás cartas muestran el nombre leído.

## 5. Calibrar los recortes

Por defecto, cada carta (`shop_card_N`) y su franja de nombre (`shop_name_N`) se derivan del punto `shop_N` del perfil. En el calibrador `F9` se ven como rectángulos discontinuos (dorado = carta, azul = nombre). Para ajustarlos con una captura real:

```bash
# en partida, con la tienda abierta: F10  (o: grim -o DP-3 cap.png a pantalla completa con F1 oculto)
tft-linux vision --image ~/.cache/tft-linux/captures/frame-XXXX.png --dump /tmp/ocr
```

Imprime lo que lee el OCR en cada carta y guarda `annotated.png` y los recortes `shop_N_crop.png`/`shop_N_ocr.png`. Si un rectángulo no cae sobre el nombre, sobrescríbelo en tu perfil (`~/.config/tft-linux/profiles/<perfil>.json`):

```json
"regions": { "shop_name_1": { "x": 0.17, "y": 0.915, "w": 0.115, "h": 0.038 } }
```

## Siguiente (Fase 2)

Oro, nivel, ronda y rasgos por OCR; seguimiento de banquillo y tablero (compras con `1–5`, ventas con `E`) para marcar parejas, 2★ y 3★.

## Tamaño de la interfaz de TFT

La densidad de la pantalla virtual decide lo grande que se ve la interfaz de TFT (tienda, botones). Con `--dpi` se reduce, por ejemplo `tft-linux play --1440p --dpi 240` (por defecto son 320). Si la cambias, vuelve a calibrar los botones con `F9` y los recortes del OCR, porque la tienda cambia de posición y de tamaño. Lo más cómodo es guardar un perfil aparte para cada densidad.

### Tienda más pequeña: `--compact`

TFT Mobile no hace caso a la densidad (`--dpi`) y escala toda la interfaz con la resolución. Pero si la pantalla es **exactamente** 16:9 (1920x1080, 2560x1440…) cree que es un móvil y pone la tienda gigante. Con un tamaño apenas descuadrado usa una interfaz más pequeña, sin cambiar el tamaño de las unidades (truco documentado para Waydroid con `wm size 1920x1085`).

```bash
tft-linux play --compact --fullscreen   # 2560x1448 + perfil tft-mobile-compact
```

La tienda sigue arriba: su posición la decide el juego.
