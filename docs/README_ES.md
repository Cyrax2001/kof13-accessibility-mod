# KOF XIII Accessibility Mod (v1.2)

Mod de accesibilidad completa para **The King of Fighters XIII (Steam Edition)** y **THE KING OF FIGHTERS XIII GLOBAL MATCH**, diseñado para jugadores ciegos y con baja visión.

Funciona como un único archivo universal autocontenido (`dinput8.dll`) que detecta automáticamente tu edición al arrancar y añade lectura de pantalla para todos los menús y modos de juego, señales sonoras estéreo de baja latencia en combate, autodetección del rol del jugador y audiodescripción completa — todo traducido de fábrica a los **9 idiomas oficiales** del juego.

## Principios de diseño

- **Cero trampas y cero ventajas injustas:** no añade macros, no automatiza entradas ni expone información oculta. Tanto en partidas locales como online se mantienen intactas las reglas oficiales del juego.
- **Instalación limpia y reversible:** no modifica ningún archivo original del juego; basta con borrar `dinput8.dll` para desinstalarlo por completo.

---

## Características principales

### 1. Lectura de pantalla integral (NVDA, JAWS, Tolk y SAPI5)
- **Menús, retadores y recompensas:** pantalla de título, menú principal (incluyendo avisos de recompensas desbloqueadas repetibles con `F6`), todos los submenús (Arcade con avisos de *¡Llega un nuevo retador!*, Versus, Historia, Misión, Práctica, Tutorial, Online, Galería, Datos de jugador, Personalización, Repeticiones, Opciones —incluidas pantalla 4K e *Input Delay* en Global Match— y Configuración de botones).
- **Selección completa:** selección de mando, selección de personaje (los 38 luchadores incluidos DLC/EX), selección de color, selección de ventaja (Handicap) en lenguaje natural, orden de equipo y selección de escenario (los 23 escenarios con sus nombres reales y anuncio del escenario elegido al usar *Aleatorio*).
- **Entrenamiento, Pruebas y Lista de comandos:** lectura completa de movimientos en modo descriptivo o notación numérica (`F7`), leyenda de iconos, menú de práctica en dos páginas (incluyendo aviso al ocultar con `Backspace`), combos de Pruebas (Trials), misiones en combate directas sin prefijos, aviso de *Cancels* (*Drive / Hyper Drive / Super / MAX Cancel*) en Práctica y Pruebas, y anuncio hablado de combos de 2 o más golpes en Práctica (golpes y daño total cuando el panel de Pantalla está activo) y en Pruebas (solo golpes).
- **Modo Historia y Galería:** diálogos de novela visual con nombre de hablante, subtítulos de los 21 videos WMV, vista previa de ilustraciones, galería de sonido/BGM y resultados de combate.
- **Personalización, Récords y Online:** editor de colores con nombrador dinámico RGB en el idioma activo, los 183 iconos de perfil verificados visualmente, mensajes de perfil, récords de jugador y personaje, clasificaciones, repeticiones y todas las pantallas online (menú, crear sala, filtros de búsqueda, lista de salas, sala de espera, emparejamiento, avisos de retador online, marcadores y resultados) con soporte limpio para J1/J2 y *rollback*.

### 2. Audio estéreo espacial en combate (sin voz durante la pelea)
Durante el combate el lector de pantalla permanece en silencio; toda la información táctica se entrega mediante un sintetizador estéreo de baja latencia (`winmm.dll`):
- **Detección automática de rol:**
  - **1 jugador local (J1 o anfitrión online):** el radar sigue al rival (J2) y los proyectiles se calculan respecto a J1.
  - **1 jugador local en J2 (Versus J2 o invitado online):** el radar sigue automáticamente a J1 y los proyectiles se invierten respecto a J2.
  - **2 jugadores locales o espectador / repetición:** el tick del radar se desactiva automáticamente y los proyectiles suenan simétricos respecto al centro entre ambos luchadores.
- **Radar del rival:** pulso periódico paneado a izquierda/derecha según la posición en pantalla, más rápido cuanto más cerca está el rival y con tono distinto según postura (**agachado**, **de pie** o **en el aire**). Con **`Shift+F5`** puedes alternar entre 3 timbres (*Brillante*, *Cristalino* y *Madera suave*).
- **Paredes del escenario:** pad armónico vivo (acorde Maj9 con coro suave) que entra paneado al oído de la pared a la que te acercas, va floreciendo hacia el centro conforme llegas a la esquina y remata con un destello cristalino de arpa al tocar el tope (configurable desde `F2`–`F5`).
- **Proyectiles (J1 y J2):** zumbido continuo paneado según su posición en pantalla y con tono más agudo si viene hacia ti.
- **Guardia y postura defensiva:** aviso sutil al mantener o soltar defensa hacia atrás, chasquido claro al bloquear golpes y alerta distinta en *Guard Crush*.
- **Impactos:** timbres diferenciados para golpes en suelo, aire, agarres/lanzamientos, aturdimiento (*Stun*) y *Counter*.
- **Barras de estado (J1 a la izquierda, J2 a la derecha):** avisos al cruzar 50 %, 25 % y vida crítica, barras de Poder (subida 1–5 y glissando descendente 4–0) y Hyper Drive (subida al 50 % y 100 % y glissando descendente al 75 %, 50 %, 25 % y 0 %), reproducidos en cola secuencial por jugador con prioridad para la Barra de Poder.

### 3. Audiodescripción integrada (`Shift+F8` / `F6`)
- **38 retratos** de Selección de Personaje al pausar el cursor (~360 ms).
- **23 escenarios** de Selección de Escenario al pausar el cursor (~360 ms).
- **21 videos pre-renderizados (WMV):** openings, escenas del Modo Historia y todos los finales Arcade, sincronizados sin interrumpir los subtítulos ni adelantar spoilers.

### 4. Soporte nativo para los 9 idiomas de KOF XIII
El mod incluye todos los textos, comandos, colores, 183 iconos y toda la audiodescripción embebidos en **9 idiomas**, sincronizados automáticamente con el idioma elegido en el juego:
- `ja` — Japonés (日本語)
- `en` — Inglés (English)
- `de` — Alemán (Deutsch)
- `it` — Italiano (Italiano)
- `es` — Español
- `fr` — Francés (Français)
- `zh_cn` — Chino simplificado (简体中文)
- `zh_tw` — Chino tradicional (繁體中文)
- `ko` — Coreano (한국어)

---

## Instalación

1. Descarga `KOF13_Accessibility_Mod_v1.2.0.zip` desde la [página de Releases de GitHub](https://github.com/Cyrax2001/kof13-accessibility-mod/releases/latest).
2. Abre la carpeta de instalación de tu juego en Steam:
   - **Steam Edition:** `C:\Program Files (x86)\Steam\steamapps\common\King of Fighters XIII` (junto a `kofxiii.exe`)
   - **Global Match:** `C:\Program Files (x86)\Steam\steamapps\common\THE KING OF FIGHTERS XIII GLOBAL MATCH` (junto a `game.exe`)
3. Extrae todos los archivos DLL del ZIP (**`dinput8.dll`**, **`Tolk.dll`**, **`nvdaControllerClient32.dll`**, **`SAAPI32.dll`** y **`dolapi32.dll`**) dentro de esa carpeta.
   - El soporte directo para **NVDA, JAWS, System Access, Dolphin SuperNova, Window-Eyes y ZoomText** (más respaldo automático por **SAPI5**) viene ya incluido y listo sin descargas adicionales.
4. Inicia el juego normalmente. Al arrancar escucharás el aviso de carga del mod y se creará automáticamente `kof13_a11y.ini`.

### Desinstalación
Elimina `dinput8.dll`, `Tolk.dll`, `nvdaControllerClient32.dll`, `SAAPI32.dll` y `dolapi32.dll` (y opcionalmente `kof13_a11y.ini` y `kof13_a11y.log`) de la carpeta del juego. No se modifica ningún archivo original de KOF XIII.

---

## Atajos de teclado en juego

- **`F1`**: Leer resumen rápido de atajos.
- **`F2`**: Cambiar categoría de audio de combate (*Radar del rival*, *Vida*, *Barra de poder*, *Hyper Drive*, *Proyectiles*, *Bloqueo*, *Golpes*, *Paredes del escenario*).
- **`F3` / `F4`**: Bajar o subir 10 % el volumen de la categoría seleccionada (de 0 % silenciado hasta 200 %).
- **`F5`**: Escuchar una muestra sonora de la categoría seleccionada.
- **`Shift + F5`**: Cambiar el sonido del tick del radar (*Brillante*, *Cristalino*, *Madera suave*).
- **`F6`**: Leer contexto actual (lista de comandos completa, combo de prueba, objetivo de misión, desglose de puntuación, o repetir nombre y audiodescripción del personaje/escenario actual).
- **`Shift + F6`**: Activar o desactivar los anuncios de combate en pantalla (*Ronda*, *Stage*, *K.O.*, *Perfect*, *Victoria/Derrota*, *Game Over*).
- **`F7`**: Alternar entre notación descriptiva (*cuarto de círculo adelante + Puño débil*) y notación numérica (*2 3 6 + A*).
- **`F8`**: Activar o desactivar descripciones largas de los menús.
- **`Shift + F8`**: Activar o desactivar la Audiodescripción (personajes, escenarios y videos).
- **`F9`**: Activar o desactivar el modo diagnóstico de traducciones.
- **`F11`**: Repetir el último texto hablado.
- **`F12`**: Silenciar o reactivar la voz del mod.
- **`Ctrl + Shift + F12`**: Guardar volcado de diagnóstico en `kof13_a11y.log`.

---

## Configuración (`kof13_a11y.ini`)

- `[General]`
  - `Enabled=1`: Activa (`1`) o desactiva (`0`) el mod.
  - `Language=auto`: `auto` sigue el idioma del juego en tiempo real, o fuerza uno: `ja`, `en`, `de`, `it`, `es`, `fr`, `zh_cn`, `zh_tw`, `ko`.
  - `Backend=auto`: `auto`, `tolk`, `nvda`, `jaws` o `sapi`.
  - `ReadDescriptions=1`, `BattleAnnouncements=1`, `NumpadNotation=0`, `EnableBraille=1`, `DebounceMs=80`.
- `[CombatAudio]`
  - `Enabled=1`, `P2RadarTick=1`, `HudBarCues=1`, `TickWave=0` (`0..2`).
  - `Volume`, `RadarVolume`, `HealthVolume`, `PowerVolume`, `DriveVolume`, `ProjectileVolume`, `BlockVolume`, `HitVolume`, `WallVolume` (`0..200`).
- `[AudioDescription]`
  - `Enabled=1`, `CharacterSelect=1`, `StageSelect=1`, `Movies=1`.
- `[Debug]`
  - `EnableLog=1`, `LogLevel=0` (`0` mínimo recomendado, `1` estándar para reportar incidencias).
