# Proyecto: GameComXrd — emulador standalone de Tiger Game.com
*Emulador de Tiger Game.com, ~~"sex edition"~~*

Emulador de escritorio para Windows (y Linux más adelante) de la Tiger Game.com, con el core
RTL de **MiSTer-devel/GameCom_MiSTer** transpilado con Verilator y un frontend Qt 6 construido
a partir del código de **Xfusion** (mismo autor, GPL-3).

Todo el proyecto vive en este repositorio. **Xfusion no se modifica**: se lee y se copia lo que
haga falta, y este proyecto evoluciona por su cuenta.

---

## 1. Decisión de arquitectura

### 1.1 Piezas

```text
GameComXrd/
├── rtl/            RTL de MiSTer (copia upstream, sin tocar)
├── sim/            gamecom_sim.sv (glue de placa) + harness Verilator
├── core/           GameComCore: driver C++ del modelo (sin Qt)
├── app/            Frontend Qt 6 (adaptado de Xfusion)
├── tests/          Pruebas del core y de la app
└── bios/           boot.rom local (ignorado por git)
```

### 1.2 Por qué enlace nativo y no un core libretro

Xfusion es un host libretro, pero su tabla de sistemas (`SystemInfo`, `enum class System`) es
estática: un core nuevo no aparece en la biblioteca ni en los ajustes sin modificar Xfusion. Como
ese proyecto no se toca, el host libretro no aporta nada aquí y sí añade restricciones (tamaño de
serialización fijo, ABI, sin acceso directo al modelo).

Enlace nativo, como `snes9xrd` con Snes9x:

| | Enlace nativo | Core libretro en este repo |
|---|---|---|
| Reuso de Xfusion | Todo el frontend, menos `LibretroCore` | Todo el frontend, incluido `LibretroCore` |
| Pantalla táctil, cheats, RTC, 2 slots | Acceso directo | Hay que exponerlos por la API libretro |
| Estados y rewind | `VerilatedSave` directo | `retro_serialize` con tamaño fijo |
| Dependencias | Qt 6 + SDL3 | Qt 6 + SDL3 + `libretro.h` |
| Uso en RetroArch | No | Sí |

Se descarta libretro **para el MVP** por YAGNI: no hay segundo host que lo consuma. Queda
**pospuesto, no descartado**: el driver `core/` se mantiene separado de Qt precisamente para
envolverlo como core libretro después del MVP (decisión del 2026-12-01).

### 1.3 Licencias

- RTL: GPL-2.0-**or later** (`LICENSE` del repo, cabeceras de `GameCom.sv`).
- Frontend copiado: GPL-3.0-or-later (Xfusion).
- Combinación: **el proyecto pasa a GPL-3.0-or-later**. Hay que cambiar `LICENSE` y añadir
  `THIRD_PARTY_NOTICES.md` con la procedencia de `rtl/` y del código portado.
- No se copia nada de `snes9xrd` (licencia Snes9x, incompatible). Solo ideas, como ya fija el
  ADR-0009 de Xfusion.

---

## 2. Insumos verificados

### 2.1 BIOS

`E:\asdf\GameCom\gamecom.zip` es el set estándar de MAME:

| Archivo | Tamaño | Uso |
|---|---|---|
| `gamecom/external.bin` | 262 144 B | **`bios/boot.rom`**, tal cual |
| `gamecom/internal.bin` | 4096 B | No se usa: idéntico al ROM ya embebido en `rtl/sm8521_boot_rom.v` |

Mapa de `external.bin` comprobado:

| Rango | Contenido |
|---|---|
| `0x0000–0x0FFF` | Bloque de arranque (4 KB con datos) |
| `0x1000–0x1FFF` | `0xFF` |
| `0x2000–0xBFFF` | Código del kernel |
| `0xC000–0x3FFFF` | `BITMAP2.BIN`, 0 diferencias |

Coincide con `EXT_BIOS_SIZE = 262144` de `GameCom.sv`, así que se carga sin transformar.

**Aviso:** material con copyright. `bios/` y `*.rom` van al `.gitignore`; el repo no los
distribuye.

### 2.2 ROMs

- `E:\asdf\GameCom\Roms\*.bin` de 2 MB: formato correcto. Los datos empiezan en `0x40000` y la
  cabecera `TigerDMGC` está en `0x40005`, justo lo que decodifica `rtl/gamecom_cart_cfg.v`.
  El padding inicial de 256 KB es intencionado: el core direcciona el cartucho desde `0x40000`.
- `gcomfixed.zip`: 8 de sus 10 ROMs son byte a byte idénticas a las de `Roms`. Solo aporta
  `Game.com Internet .bin` e `indy.bin`.
- `MAIN0.HEX` / `MAIN0S.HEX`: **no** son este BIOS (difieren desde `0x4097`). No se usan.
- Casos raros: `Lights Out.bin` (32 KB) y `Tiger Casino.bin` (1,75 MB) no empiezan en `0x40000`.
  Se estudian en la Fase 2; no bloquean.

### 2.3 Toolchain

MSYS2 en `C:\msys64` con CLANG64 ya tiene `cmake`, `ninja`, `clang`, `qt6-static` 6.11.2 y
`sdl3` 3.4.16, que es lo que usa Xfusion. Falta un paquete:

```bash
pacman -S mingw-w64-clang-x86_64-verilator   # 5.050
```

---

## 3. Hechos del hardware que condicionan el diseño

Verificados en el RTL, no en documentación:

| Dato | Valor real | Implicación |
|---|---|---|
| Relojes | `clk_sys` 20 MHz; `phi0` 5 MHz (`clk_sys/4`); `clk_vid` 60 MHz | Tres dominios; el video nativo usa `phi0` |
| Frame nativo | 320 × 207 × `phi0` | **75,47 Hz**, no 60 |
| Modo "60 Hz" | `clk_vid/10` = 6 MHz, 381 × 262 | 60,1 Hz, pero triplica los ciclos a simular |
| Ciclos por frame | ~265 000 de `clk_sys` (nativo) | El objetivo es 20 M ciclos/s para tiempo real |
| Video | `shade[2:0]` con **5 plumas** (0–4) y modo de 4 colores | No son 4 grises; paletas en `GameCom.sv` |
| Pantalla táctil | Matriz de **12 × 10 celdas** (`touch_x/y_i` de 4 bits) | El mouse se convierte a celda, no a 200×160 |
| Botones | 12: Up, Down, Left, Right, Menu, Sound, A, B, C, D, Pause, **Power** | Power es obligatorio para salir de STOP |
| Audio | `audio_pcm_o` mono, 16 bits sin signo, a 5 MHz | Hay que decimar con promedio, no tomar 1 de cada N |
| NVRAM | 8 KB, ventana `E000–FFFF` | `uint8_t nvram[8192]` |
| Cartuchos | 2 slots, `cart_addr` de 21 bits, bit de slot en la dirección de SDRAM | Slot 2 opcional |
| RTC | `rtc_i[64]` toggle + BCD año/mes/día/hora/min/seg | Se alimenta del reloj del host |
| UART | 9600 baudios, `uart_rxd/cts/dsr` | Módem del cartucho Internet, opcional |
| Cheats | `cheat_code_i` de 129 bits ya soportado en el RTL | Regalo, Fase 7 |

---

## 4. Correcciones respecto al plan anterior

| Plan anterior | Realidad |
|---|---|
| Compilar solo `rtl/gamecom.v` | El módulo es `GameCom` (`--top-module GameCom` → `VGameCom`), y hay que incluir `sm8521_decode/gp_store/sound/timers.v`, que `sm8521.v` instancia y no están en `files.qip` |
| Reemplazar `altsyncram` / `lpm_rom` | Ya no hay: `cache_ram`/`cache_ram_dp` tienen rama de Verilog puro fuera de `ALTERA_RESERVED_QIS` |
| BIOS, cartucho y NVRAM "en C++" | El glue de placa está en `GameCom.sv` (decode BIOS/cart, máscara de espejo por slot, NVRAM, `rom_read_ready`) y hay que reescribirlo en `sim/gamecom_sim.sv` |
| CPU ~10 MHz y <1 ms por frame | 5 MHz efectivos y ~265 k ciclos de `clk_sys` por frame; el tiempo real hay que medirlo |
| Video de 4 grises | 5 plumas más modo de 4 colores |
| Touch 0..199 × 0..159 | Celdas de 12 × 10 |
| Audio `audio_l` / `audio_r` | Mono, 5 MHz, con etapa de salida modelada en `gamecom_audio_output.v` |
| `gamecom_touch.v` en el core | Es input de MiSTer; el core recibe celdas ya resueltas |
| RetroAchievements con `rcheevos` | rcheevos no tiene consola Game.com. Se elimina del alcance |
| Save states con `VerilatedSerialize` | Correcto, pero requiere `--savable`; el archivo queda atado a la versión del modelo |

---

## 5. Arquitectura detallada

### 5.1 Corte del RTL y glue

**Se compila:** `rtl/gamecom.v`, `sm8521*.v`, `gamecom_video.v`, `gamecom_audio_output.v`,
`gamecom_input.v`, `gamecom_keys.v`, `gamecom_status.v`, `gamecom_cart_cfg.v`,
`gamecom_slot_policy.v`, `gamecom_touch.v`, `gamecom_cheat_*.sv`, `Mem/cache_ram.v`.

**No se compila:** `GameCom.sv` (framework MiSTer), `sys/`, `pll*`, `Mem/sdram.sv`,
`Mem/ddram.v`, `Mem/bram.vhd`, `Savestates/*`, `save_slot.sv`.

`sim/gamecom_sim.sv` reproduce solo el pegamento que hacía falta de `GameCom.sv`:

- BIOS externa: `cache_ram` de 18 bits, cargada desde el host.
- Cartucho: memoria conductual de 2 MB por slot; sin SDRAM ni refresh.
- Decode `cart_addr < 0x40000` → BIOS, si no → slot seleccionado por `P3[7:6]`, con máscara de
  espejo según el tamaño real de la ROM.
- NVRAM: `cache_ram_dp` de 13 bits con puerto del host y puerto del core.
- `rom_read_ready` fijo en 1 (el RTL lo documenta como ayuda de MiSTer).
- RTC y UART expuestos al host.
- Reset, `stop_disable`, `warm_boot` y `video_60hz` como entradas del host.

Relojes desde C++: un paso de 3 `clk_vid` por `clk_sys` (60/20 MHz), con `phi0`/`phi1` generados
por el divisor de 2 bits que ya está en `GameCom.sv`, replicado en el glue.

### 5.2 Driver `core/GameComCore`

API mínima, sin Qt:

```cpp
bool loadBios(const std::filesystem::path&);      // 256 KB
bool loadCart(int slot, const std::vector<uint8_t>&);
void reset();                                     // frío / caliente
void runFrame();                                  // hasta el siguiente vsync
const uint8_t* framebuffer() const;               // 200x160, 3 bits por píxel
void setButtons(uint16_t mask);
void touch(int cellX, int cellY, bool pressed);
void setRtc(std::chrono::system_clock::time_point);
size_t audioPull(int16_t* dst, size_t maxFrames); // 48 kHz, mono
std::vector<uint8_t>& nvram();
bool saveState(std::ostream&);
bool loadState(std::istream&);
```

- Decimación de audio: acumulador y promedio sobre los ~104 muestras de `phi0` por muestra de
  48 kHz.
- Framebuffer: se captura en `ce_pix` con `hblank`/`vblank` a cero, igual que hace
  `gamecom_video.v` para el búfer de 60 Hz.
- `--savable` en Verilator para estados y rewind.

### 5.3 Frontend `app/` (copiado de Xfusion)

Se copia y se adapta. Nunca se modifica el original.

**Se copia casi tal cual:** `AppPaths`, `AppSettings`, `Theme`, `Icons`, `BindingIcons`,
`OsdOverlay`, `DisplayLayout`, `VideoFilters`, `StateFile`, `GameSaves`,
`Library`, `LibraryPage`, `GameHeader`, `RomInfo`, `ZipRead`, `Patch`, `InputBinding`,
`InputConfig`, `InputManager`, `Shortcuts`, `PadButton`, `ControllerDiagram`, `ScopedPage`,
`FormAlign`, `StatePreviewDialog`, `SettingsDialog` y sus páginas (`General`, `Display`, `Sound`,
`Emulation`, `Controllers`, `Shortcuts`, `Files`), `MainWindow` y sus parciales,
`VideoWidget`, `AudioOutput`.

**Se adapta:**

| Archivo | Cambio |
|---|---|
| `SystemInfo` | Un solo sistema y un `InputGroup` nuevo de 12 botones (con Sound y Power) |
| `Bios` | `boot.rom` en vez de BIOS de Sega CD |
| `GameHeader` | Detección por `TigerDMGC` en `0x40005` y por tamaño |
| `EmuThread` | Conduce `GameComCore` en vez de un core libretro |
| `MainWindow` | Sin discos, sin gestión de cores, sin menú de región |
| `VideoWidget` | 200×160, 5 plumas, paleta y rejilla LCD opcional |
| `AudioOutput` | Mono 48 kHz |

**Se descarta:** `LibretroCore`, `CoreProfile`, `CoreRules`, `CoreInstaller`, `CoreManifest`,
`CoreProbe`, `CoresDialog`, `Achievements*`, `ChdDisc`, `DiscInfo`, `PasswordDigestor`,
`Slang*`, `PresetRenderer`, `ShaderParametersDialog`, `gpu-filters/`, `shaders/`, y los
`third_party/` de `rcheevos`, `libchdr` y `slang-shaders`. Los filtros de CPU (`xbrz`, `hqx`,
`snes_ntsc`) se copian en la Fase 7.

**Datos del usuario** (junto al ejecutable, como Xfusion):

```text
gamecomxrd.exe
bios\boot.rom
saves\Game.com\<juego>.sav      NVRAM de 8 KB
states\Game.com\<juego>.NNN.state
screenshots\Game.com\
config\settings.json, input.json, library.json
patches\Game.com\
```

---

## 6. Fases

**Alcance del MVP: Fases 0 a 6.** Arranca el BIOS, corre juegos con video, audio, teclado, mando
y pantalla táctil, guarda NVRAM y estados, y tiene biblioteca y ajustes. Quedan fuera del MVP el
rewind, los filtros y shaders, el core libretro y los extras de la Fase 7.

### Fase 0 — Entorno y lint

- [x] Instalar Verilator 5.050 en MSYS2 CLANG64.
- [x] `verilator --lint-only -DSYNTHESIS --top-module GameCom` sobre la lista de §5.1.
- [x] Esqueleto CMake con `find_package(verilator)`, Qt 6 y SDL3.
- [x] `.gitignore`: `bios/`, `*.rom`, `build/`, `*.state`, `*.sav`.

**Salida:** lint sin errores y un `cmake -B build` que configura.

### Fase 1 — Glue de placa, arranque del BIOS y benchmark

- [x] `sim/gamecom_sim.sv` completo (ROM en el host con latencia de un flanco, NVRAM, beat de 2 ticks).
- [x] Harness CLI: carga `bios/boot.rom`, corre N frames, vuelca PNG crudo y estadísticas.
- [x] **Medir velocidad** (0,34x tiempo real; ver `docs/ARCHITECTURE.md`, pendiente de optimizar) (ciclos/s y factor de tiempo real).
- [x] Comparada la pantalla con la de `GAMECOM.EXE` (1998): logo, menu del BIOS y primera pantalla de Sonic Jam identicos pixel a pixel (`docs/REFERENCE.md`, `tools/reference_compare.ps1`).

**Salida:** el BIOS arranca (logo de STOP o menú) y hay un número de rendimiento. Si no llega a
tiempo real, se ajusta aquí (ver §7) antes de escribir UI.

### Fase 2 — Juegos y periféricos

- [x] Carga de cartucho con espejo por tamaño y detección de relleno por cabecera, tamaño y espejo.
- [x] Botones, touch por script y volcado de audio a WAV.
- [ ] Probar 5–8 ROMs de `Roms/` (Sonic Jam, Frogger, Resident Evil 2, Castlevania, Mortal
      Kombat, Duke Nukem, Williams, Lights Out).
- [x] NVRAM persistente entre ejecuciones.

**Salida:** los juegos de prueba corren y guardan partida.

### Fase 3 — Driver `GameComCore`

- [x] API de §5.2, audio a 48 kHz, framebuffer y estados con `--savable`.
- [x] Pruebas unitarias: decimación, mapa de BIOS/cart, NVRAM, ida y vuelta de estado.
- [x] El harness de la Fase 1 pasa a usar el driver.

**Salida:** mismo resultado por CLI que antes, más estados y audio.

### Fase 4 — Frontend mínimo

- [x] Copiar el esqueleto de Xfusion y `main.cpp`.
- [x] Ventana, `VideoWidget` (200×160, paletas, escalado entero), `AudioOutput`, `EmuThread`.
- [x] Controles con teclado y mando; mouse a celdas de 12 × 10.
- [x] Pausa, reinicio, pantalla completa y salir.

**Salida:** jugar con teclado y mouse, sin bloqueos.

### Fase 5 — Persistencia

- [x] NVRAM con autoguardado y al cerrar.
- [x] Estados con ranuras, miniatura y deshacer.
- [x] Capturas de pantalla.
- [x] Avisos de error de lectura/escritura.

**Salida:** partidas y estados sobreviven al reinicio. El rewind queda fuera del MVP (§10).

### Fase 6 — Biblioteca y ajustes

- [x] Biblioteca con escaneo, búsqueda, filtros y tiempo jugado.
- [x] Ajustes globales de video y sonido; páginas de controles y atajos.

**Salida:** uso diario sin tocar archivos a mano.

### Fase 7 — Despues del MVP

- [x] Opcion "Saltar la animacion del BIOS" (Ajustes > General): estado de arranque por juego guardado en `bootcache/`.
- [x] Pantallas de juego identicas en Sonic Jam, Resident Evil 2, Frogger y Tiger Casino; las imagenes chip quedan inconclusas porque el kernel antiguo no las arranca (`docs/REFERENCE.md`).
- [ ] Comparar con el emulador antiguo el audio y el RTC (hoy solo pantalla).
- [ ] Rendimiento: hoy ~0,4x de tiempo real. Intentado de nuevo (2026-12-17): `phi1` en el flanco de bajada con ROM refrescada tras cada eval y lecturas de RAM asincronas dio el CRC dorado correcto pero 0,34x (mas lento que el 0,39x actual), asi que se descarto. Pendiente: partir `phi1` de la CPU al flanco de bajada (un beat = un tick; se midio 0,54x pero rompia la latencia de ROM; la lectura de ROM debe refrescarse tras cada eval, no una vez por tick), recortar el trabajo incondicional por tick de `sm8521.v`, regenerar `tools/gamecom.profdata`.
- [ ] Filtros de CPU (scanlines, LCD, xBRZ/HQx) y shaders GPU o presets `.slangp`.
- [ ] Rewind.
- [ ] Core libretro que envuelva `core/GameComCore` para RetroArch.
- [ ] Cheats con el motor del RTL.
- [ ] RTC del host.
- [ ] Slot 2 (el Game.com original tenia dos).

### Fase 7b - Nucleo nativo rapido (avance rapido real)

- [x] Decision (2026-12-18): el RTL solo llega a 0,2-0,4x; para jugar a velocidad real y avanzar rapido hay que escribir un segundo nucleo (`docs/FAST_CORE.md`).
- [x] CPU nativa completa y mapa de memoria; estado identico al RTL en las primeras 18 433 instrucciones del BIOS (`tests/fast_trace`, `tools/compare_traces.ps1`).
- [ ] Interrupciones, temporizadores, watchdog y reloj (el BIOS se detiene en el primer HALT).
- [ ] LCDC, DMA y generacion del cuadro; comparar CRC de pantalla con el RTL.
- [ ] Sonido, teclas/touch/UART, NVRAM, estados y seleccion en la interfaz.

### Fase 8 — Cartuchos Internet (Tiger Web Link, Game.com Internet)

- [x] `core/Serial`: linea 8N1 sobre los pines de la UART (1920 ticks por bit a 9600) y modem Hayes (AT, CONNECT, +++, DTR), con pruebas.
- [x] CTS/DSR activos en bajo cuando hay modem; sin el, el cartucho dice "modem no response".
- [x] `ModemBridge` (app): agenda `numero=host:puerto` y un socket TCP por llamada; pruebas contra un servidor local.
- [x] Ajustes > Emulacion > Cartuchos Internet (activar, velocidad, agenda) y `docs/INTERNET.md`.
- [x] Comprobado: la terminal del cartucho envia `ATZ`, recibe el eco y `OK`.
- [ ] Llamada completa de extremo a extremo contra un servidor real con la secuencia de marcado del cartucho (marcado manual, ATDT, CONNECT, datos).
- [ ] Eco de los primeros caracteres en la terminal del cartucho (sale `o.tz` en vez de `atz`): revisar el muestreo de RX de la UART.
- [ ] Telnet (negociacion IAC) opcional y modo "servidor" (RING entrante).
- [ ] Segundo cartucho (slot 2) junto al Internet.

### Fase 9 — Estabilizacion y paquete

- [ ] Pruebas de reapertura, rutas no ASCII y carpeta sin escritura.
- [ ] Paquete portable con `LICENSE` y `THIRD_PARTY_NOTICES.md`.
- [x] Documentacion de compatibilidad (`docs/COMPATIBILITY.md`); falta la de limitaciones.
---

## 7. Riesgos

| Riesgo | Mitigación |
|---|---|
| Verilator no alcanza 20 M ciclos/s | Medirlo en Fase 1; si falla, `clk_vid = clk_sys` y lectura nativa (`video_60hz_i = 0`), que quita el dominio de 60 MHz |
| 75,47 Hz contra un monitor de 60 Hz | Ritmo por cola de audio (como Xfusion, ADR-0005) y presentar el último frame |
| Latencia de ROM distinta a la SDRAM real | El modo por defecto del core ya asume lectura lista; el arranque del BIOS lo valida |
| El BIOS depende de algo del framework MiSTer | El glue es explícito; cualquier diferencia se ve en Fase 1 |
| Copiar Xfusion arrastra dependencias | Se copia por archivos, no el árbol entero; sin `rcheevos`, `libchdr` ni `slang` |
| BIOS y ROMs con copyright | Fuera de git; el paquete no los incluye |
| Estados atados a la versión del modelo | Guardar versión y build; avisar al cargar con otra |
| Rewind caro | Fuera del MVP; en la Fase 7, medir el tamaño real del estado y reducir historia si hace falta |

---

## 8. Pruebas

- Unitarias del driver: mapa de memoria, NVRAM, audio, estados.
- Integración: arranque del BIOS y una lista fija de ROMs, comparando un hash del framebuffer
  en un frame concreto.
- UI: reapertura repetida, foco, cambio de mando, rutas no ASCII.
- Matriz de compatibilidad por juego, con lo que se va probando.

---

## 9. Fuera de alcance

- Modificar Xfusion o `snes9xrd`.
- Copiar código de `snes9xrd`.
- RetroAchievements (no existe la consola en rcheevos).
- Netplay, rollback y grabación de movies.
- Empaquetar BIOS, ROMs o firmware.

---

## 10. Decisiones tomadas (2026-12-01)

1. **Nombre:** `GameComXrd`, con el subtítulo ~~"sex edition"~~ tachado, como en los otros
   emuladores.
2. **Filtros y shaders:** a la Fase 7, después del MVP.
3. **Rewind:** aplazado. El MVP se queda con estados.
4. **Core libretro:** sí, más adelante, envolviendo el driver `core/` sin tocar el frontend.

Pendiente menor: si el paquete se publica o se queda local (afecta a la firma y a los avisos de
terceros).
