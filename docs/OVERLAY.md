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

Se buscan en `~/.config/tft-linux/comps/`, `./data/comps/`, `~/.local/share/tft-linux/comps/` y `/usr/{local/,}share/tft-linux/comps/`. Un archivo de usuario con el mismo nombre que uno incluido lo sustituye. Formato (ver `data/comps/set19-meta.json`: comps del Set 19 resumidas de MetaTFT y PivotTFT, que hay que revisar en cada parche):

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
| `Ctrl+F7` | Elegir la comp sugerida (la que mejor encaja con lo que has comprado) |
| `Ctrl+F6` | Lista de comps: mis unidades → tienda → meta (también con clic en las pestañas) |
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
tft-linux play --compact --fullscreen   # 1280x724 + perfil tft-mobile-compact
```

La tienda sigue arriba: su posición la decide el juego.

### 720p por defecto (móvil más fresco)

Desde el 20-dic la pantalla virtual es de 720p por defecto (`1280x720/160`, y `1280x724/160` con `--compact`). El móvil dibuja y codifica la cuarta parte de píxeles que a 1440p, así que se calienta y gasta menos batería, y el PC lo escala a la ventana manteniendo la proporción. Los perfiles usan coordenadas relativas, así que siguen valiendo. El OCR lee bien los nombres a 720p; para las líneas de rasgos de las cartas, que salen muy pequeñas, se binariza con un umbral más bajo. Si quieres más nitidez: `--1080p`, `--1440p` o `--virtual 2560x1448/320` con `--profile tft-mobile-compact`.

## Fase 2: contadores, campeones aprendidos y copias

**Campeones aprendidos.** El set de TFT Mobile tiene campeones que CommunityDragon todavía no publica. Si el OCR lee un nombre limpio dos veces y no está en `set.json`, lo añade como campeón y lo guarda junto a su coste en `~/.local/share/tft-linux/data/learned.json`. Desde ese momento se puede usar en las comps y se resalta igual que los demás. Si se aprende un nombre mal leído, basta con borrarlo de ese archivo.

**Contadores del HUD.** El perfil `tft-mobile-compact` define las regiones `gold`, `level`, `xp`, `round` y `streak`. Se leen con un OCR que solo acepta dígitos, y únicamente cuando su contenido cambia (como mucho cada 0,5 s). El panel F3 muestra la ronda, el oro con el interés que da y cuánto falta para el siguiente punto, el nivel con la XP y la racha. Para calibrar otro perfil, añade esas regiones y compruébalo con `tft-linux vision --image captura.png --profile ...`.

**Copias compradas.** Se cuenta una compra cuando una carta que se había leído como campeón X pasa a ser un hueco vacío (banner oscuro). Si tres o más huecos se vacían en menos de un segundo, se trata como una transición de pantalla y no se cuenta. En la tienda, cada carta muestra `×N` con las copias que tienes. Si comprarla completa un 2★ (3 copias) o un 3★ (9), la carta brilla en turquesa o dorado. El contador se pone a cero al empezar otra partida (la ronda vuelve a 1-x o baja el nivel).


**Rasgos de las cartas.** Las 2 o 3 líneas de rasgos que vienen en cada carta de la tienda se leen dos veces por campeón. Esos rasgos sustituyen a los de CommunityDragon, porque el set de móvil es distinto, y se guardan en `learned.json`. Las variantes que da el OCR ("Pentakili", "Arcanologo") se agrupan por parecido y se muestra la forma que más se ha leído; en caso de empate, la que lleva tilde.

**Sinergias estimadas.** El panel suma los rasgos de los campeones distintos que has comprado y, si conoce los umbrales del rasgo, muestra cuántos te faltan para el siguiente. Es una estimación a partir de lo que compras, no la lectura del tablero.

**Ventas (E).** Al pulsar E se mira cuánto oro sube en los 3 segundos siguientes. Una unidad de 1★ se vende por su coste; una de 2★, por 3·coste − 1 (si cuesta 1, por 3). Si solo hay una unidad tuya que encaje con esa subida, se restan sus copias; si encajan varias (por ejemplo, dos campeones de coste 1), no se toca el contador. Las ventas arrastrando con el ratón todavía no se detectan.

## Fase 3: fases de la partida, orbes y meta actualizado

**Fase de la ronda.** Se saca del contador de ronda: 1-1 y x-4 son carrusel; 1-2 a 1-4 y x-7, PvE; 2-1, 3-2 y 4-2, elección de aumento. El panel F3 da un consejo para cada fase. En el carrusel te recuerda el primer objeto de cada carry de la comp activa; en PvE, cuántos orbes hay marcados; en aumentos, que elijas uno que encaje con tu comp.

**Orbes.** Una vez por segundo se toma una copia de 480 px del frame y se buscan discos azules saturados con el "?" cian dentro; solo se mira la zona del tablero. Cada orbe detectado se marca con un anillo azul que parpadea. Los orbes grises son translúcidos y todavía no se detectan. Probado con frames reales de una partida: marcó los dos orbes azules del tablero y no dio falsos positivos en las capturas anteriores.

**Meta.** Las comps son JSON del repositorio público. Al arrancar, si la copia local tiene más de 24 horas, se descarga en segundo plano la nueva versión de `data/comps/set19-meta.json` desde la rama `main`; solo se usa si es un JSON de comps válido, y se aplica en el siguiente arranque. Para forzarlo: `tft-linux data comps`. Para usar otra fuente: `TFT_LINUX_COMPS_URL=https://.../mis-comps.json`. Para desactivarlo: `TFT_LINUX_NO_META_UPDATE=1`. No se hace scraping de webs de tier lists.

**Tiers de aumentos.** En las rondas de aumento (2-1, 3-2 y 4-2), cada 2 segundos se pasa un OCR de texto disperso por la zona central de la pantalla. Los nombres que encuentra se comparan con `data/augments/set19-augments.json` y cada aumento reconocido muestra encima una etiqueta "TIER S/A/B/C". Origen de los datos: los tiers son de PivotTFT (parche 19.1), con S y A completos y B y C parciales; los nombres en español, de MetaTFT. Solo S y A tienen nombre en español, así que un aumento B o C cuyo nombre esté traducido en el cliente no muestra etiqueta. Para comprobarlo sobre una captura: `tft-linux vision --image captura.png`, que también lista los aumentos.

**Comps sugeridas.** El panel F3 ordena las comps según lo que llevas comprado en la partida: cada unidad de la comp que tienes suma (los carries cuentan doble y un 2★ un poco más), las que salen ahora en la tienda suman un poco y el tier solo desempata. Muestra las 3 mejores con `tienes/total`, si tienes el carry y cuántas hay en la tienda. `Ctrl+F7` cambia a la primera. Encima hay tres pestañas: **Mis unidades**, **Tienda** (solo lo que sale ahora en la tienda, para montar una comp con lo que te ofrece) y **Meta** (las comps por tier, sin mirar lo que tienes); se cambian con un clic o con `Ctrl+F6`. Un clic en cualquier comp de la lista la hace la activa. Los clics sobre el panel no llegan al móvil. Solo cuentan las unidades compradas en la tienda: las del carrusel, los orbes y lo que ya está en la banca no se detectan todavía. La comp resaltada no cambia sola: si otra encaja claramente mejor (3+ unidades y más que la activa) sale un aviso una sola vez.

**Panel (20-dic).** El panel empieza a la derecha de la columna de objetos de TFT, para que los objetos se vean y se puedan arrastrar. Un clic en el título lo pliega a una línea con la comp activa, y otro clic lo despliega. Debajo de cada unidad de la comp salen los iconos de sus objetos; al pasar el ratón por un objeto se ve con qué dos componentes se hace (hace falta haber ejecutado `tft-linux data update` después de esta versión). La sección **COMPRA AHORA** enseña qué cartas de la tienda son de la comp activa y en qué hueco están.
