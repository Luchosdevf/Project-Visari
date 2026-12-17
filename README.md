# ![Project Visari](docs/assets/project-visari.webp)

**Prueba de concepto inicial (Early Proof of Concept) · Linux x86-64 · Killzone 3 (BCUS98234, versión 1.00)**

Project Visari es una recompilación nativa no oficial de *Killzone 3* para PC.
Usa [ps3recomp](https://github.com/sp00nznet/ps3recomp) para traducir código
PowerPC y programas SPU seleccionados a código nativo. El entorno de ejecución
atiende las llamadas al sistema, interpreta las tareas SPU restantes y traduce
los comandos gráficos de la RSX a Vulkan.

> [!WARNING]
> **En su estado actual, el port no obtiene ninguna mejora de rendimiento
> al utilizar una GPU dedicada en la configuración probada.**
> En Windows 11, la tasa de fotogramas (FPS) fue idéntica con y sin la
> NVIDIA GeForce GTX 1660 SUPER.

Ya se llegó al menú principal, al inicio de la campaña y a **Botzone sin conexión**
en Autopista Corinto (Zona de guerra, ocho bots en dificultad Recluta).
El perfil experimental **6i** alcanzó **20,08 FPS de presentación** durante un
minuto de campaña en ventana a 1280×720, con un Ryzen 5 5600G y gráficos
integrados. El contador puede incluir imágenes repetidas. Consultá los
[resultados y las limitaciones](#rendimiento-y-limitaciones).

El proyecto sigue en fase de investigación. Hay pausas largas, errores gráficos
y posibles cierres inesperados. Todavía no se ha probado el juego completo.

**Necesitás tu propia copia de la versión compatible del juego.** El repositorio
incluye el port, los cambios del SDK, las herramientas de generación y las pruebas.
No distribuye el ejecutable ni los recursos del juego, firmware, claves, código
traducido ni binarios listos para jugar.

**Windows:** el [lanzador experimental para WSL2 y WSLg](docs/windows.md)
compila y ejecuta la versión de Linux dentro de WSL.

## Qué funciona

- **CPU:** 63.608 funciones PPU en 75 unidades de compilación C++, cambio de pila
  nativa entre fibras, resolución de funciones del firmware y colas SPURS adaptadas al juego.
- **SPU:** el proceso automático registra 17 de las 22 imágenes integradas. Las
  otras cinco usan límites de código explícitos. El gestor WWS y el intérprete
  coordinan los módulos cargados en memoria local, las transferencias DMA y las reservas.
- **Gráficos:** procesamiento propio de la cola FIFO de la RSX, traducción de
  shaders a Vulkan, cachés persistentes, reutilización de texturas, dibujos por
  lotes y conversión R16 por cómputo. A 720p, los datos de profundidad R32F en
  orden de bytes *big-endian* llegan a las SPU antes de liberar las etiquetas.
  Esto corrige el desenfoque excesivo. Linux usa FXAA por defecto; `--aa mlaa`
  recupera el filtro original.
- **Audio:** salida de Cell Audio mediante SDL2. Falta comprobar la sincronización
  a lo largo del juego.
- **Mandos:** conexión en caliente, puertos estables, palancas y gatillos
  analógicos y vibración mediante SDL2. Se probó un mando de Xbox 360.
- **Diagnóstico:** capturas aisladas sin ventana, tiempos por etapa de FIFO y
  Vulkan, trazas SPU, muestreo de CPU y correlación con fallos de página en Linux.

## Compilación

En Linux x86-64 se necesitan Clang/Clang++, LLD, Ninja, CMake, Python 3, Git,
SDL2, Cairo, pkg-config, X11, los encabezados y el cargador de Vulkan, un
controlador Vulkan y glslang con su paquete de CMake y `glslangValidator`.
En CachyOS o Arch Linux:

```sh
sudo pacman -S --needed base-devel git clang lld cmake ninja python \
    sdl2-compat cairo pkgconf libx11 vulkan-headers vulkan-icd-loader glslang
```

Instalá el controlador de tu GPU. El equipo de pruebas usa `vulkan-radeon`
(RADV). Para acelerar la verificación completa de texturas, instalá también
`xxhash` (libxxhash ≥ 0.8.0) antes de configurar CMake. `PS3_RSX_XXH3=0`
selecciona el algoritmo de referencia. Los scripts comprueban las versiones
de las herramientas durante la configuración.

Asigná a `DISC` la carpeta que **contiene** `PS3_GAME`. Antes de traducir el
código, el generador comprueba el SHA-256 de `PS3_GAME/USRDIR/EBOOT.elf`,
que ya debe ser legible. Para ejecutar el juego también necesitás la estructura
del disco, con `PARAM.SFO` y `PS3_GAME/USRDIR/data_ps3.psarc` completo en un
solo archivo.

```sh
git clone https://github.com/Luchosdevf/Project-Visari.git
cd Project-Visari
export DISC="/ruta/absoluta/al/disco"
python3 tools/prepare_sdk.py
python3 tools/generate.py "$DISC/PS3_GAME/USRDIR/EBOOT.elf" --jobs 4
CC=clang CXX=clang++ cmake -S . -B build -G Ninja \
    -DCMAKE_BUILD_TYPE:STRING= -DCMAKE_EXE_LINKER_FLAGS=-fuse-ld=lld
cmake --build build --parallel 4
ctest --test-dir build --output-on-failure
```

`prepare_sdk.py` descarga una revisión fija del SDK. Para trabajar sin conexión,
usá en su lugar `python3 tools/prepare_sdk.py --from-git /ruta/a/ps3recomp`.
Los dos pasos de generación requieren directorios de salida nuevos. El tipo de
compilación de CMake se deja vacío para elegir la optimización por unidad.
La [guía de compilación](docs/build.md) detalla la huella del ELF, las rutas de
Vulkan, las opciones de CPU y la solución de problemas.

## Ejecución

La ruta de campaña verificada usa una vista del disco sin los videos Bink.
Creala una sola vez. Usa enlaces a los archivos originales y conserva los subtítulos.

```sh
python3 tools/disc_view.py "$DISC" .local/no-video
./scripts/run.sh .local/no-video
```

Para probar el disco completo, ejecutá `./scripts/run.sh "$DISC"`. Las
cinemáticas pueden impedir el avance. El lanzador usa X11, Vulkan, FXAA y el
FIFO propio por defecto. `./scripts/run.sh --help` muestra las opciones de
FIFO, antialiasing y asignación de mandos SDL2. El control es manual.

Las partidas se guardan en `.local/hdd0` y los shaders en `build/spirv-cache/`.
Mantené las partidas separadas de las pruebas automatizadas. En cada inicio,
el lanzador crea un HDD1 temporal para FIOS y evita así la pantalla negra que
puede aparecer al reutilizar una caché antigua. Si definís `PS3_HDD1_ROOT`,
el lanzador utiliza esa ruta y no la borra.

### Controles y diagnóstico

| Tecla | Función |
| --- | --- |
| **Esc** | Salir durante la preparación de shaders. El indicador cuenta los registros procesados, incluidos los aciertos de caché. |
| **F3** | Mostrar u ocultar el panel de rendimiento. Usá `PS3_K3_HUD=0` para iniciarlo oculto. |
| **F4** | Comparar el radio de profundidad de campo (DoF) al 100 % original, 50 % y 0 %. Conviene mantener la cámara quieta. |

El panel mide los intervalos entre presentaciones Vulkan, el uso de CPU del
proceso sobre el total de procesadores lógicos y la ocupación global de la GPU
cuando Linux la informa. Durante el arranque puede contar varias presentaciones
de una misma imagen. Las pruebas sin ventana y `--precompile-shaders` no abren
estas interfaces. F4 se restablece al iniciar y conserva el desenfoque de
movimiento, el antialiasing, el reescalado y los demás efectos.

### Perfiles experimentales

Después de crear la vista sin videos, ejecutá `./scripts/native.sh 6i` para
probar las [optimizaciones acumulativas de gráficos y SPU](docs/native-renderer.md).
Usá `./scripts/native.sh 6h` para volver al intervalo anterior de consulta del
FIFO o `./scripts/native.sh 0` para la ruta de referencia. Sin argumentos,
`native.sh` selecciona el nivel 5. El lanzador estándar `run.sh` no activa 6i.

Para las mediciones se usaron los valores predeterminados del Ryzen 5 5600G
y se añadió `-DK3_POST_COMPUTE=ON` al configurar CMake. Esta opción experimental
requiere Vulkan y posprocesamiento para Zen 3. Consultá las
[opciones de CPU](docs/build.md#opciones-de-cpu) antes de activarlas.

## Equipo de pruebas

Esta es la máquina de desarrollo. **No representa los requisitos mínimos.**

| Componente | Configuración probada |
| --- | --- |
| Sistema operativo | CachyOS Linux x86-64 |
| CPU | AMD Ryzen 5 5600G, 6 núcleos y 12 hilos (Zen 3) |
| Memoria | 16 GB instalados, compartidos con los gráficos integrados |
| GPU | AMD Radeon Graphics integrada (Cezanne/Vega), PCI `1002:1638` |
| Controlador gráfico | Mesa RADV, dispositivo identificado como `RENOIR`, Vulkan 1.4.363 |
| Herramientas | Clang/LLD 23.1.5, CMake 4.5.1, Ninja 1.13.2, Python 3.14.10 |

## Rendimiento y limitaciones

Las [pruebas interactivas](docs/performance.md#campaña-interactiva-y-botzone)
se midieron con el panel Vulkan a 1280×720 y DoF al 100 %. La prueba 6i usó
FXAA y control manual. Los 1.205 intervalos incluyen una pausa de 1,15 s.
Los recorridos y las versiones difieren, así que las mediciones anteriores
sirven de contexto y no permiten calcular una mejora directa.

| Recorrido | Duración | FPS de presentación | Media / p95 / p99 (ms) | Mayor pausa |
| --- | ---: | ---: | ---: | ---: |
| Campaña (6i) | 60,01 s | **20,08** | 49,80 / 100,88 / 108,58 | 1,15 s |
| Campaña (anterior) | 61,00 s | 11,54 | 86,65 / 168,61 / 220,44 | 1,90 s |
| Botzone (anterior) | 60,06 s | 10,49 | 95,34 / 207,43 / 370,29 | 0,93 s |

### Optimizaciones y resultados

Cada fila corresponde a una prueba independiente. Las mejoras afectan a
distintas partes del procesamiento de un cuadro y no se pueden sumar.

| Cambio | Impacto medido |
| --- | --- |
| Agrupar hasta ocho informes de geometría tras finalizar el trabajo de la GPU | De 8,797 a 9,296 flips de RSX por segundo en campaña |
| Vectorizar la carga FP16, transferir texturas directamente y ejecutar más tareas SPU de forma nativa | De 9,334 a 9,889 flips de RSX por segundo en campaña |
| Fusionar el procesamiento de índices en el renderizador híbrido | Preparación de vértices de 11,90 a 8,37 ms por intervalo |
| Agrupar comprobaciones aritméticas en dos bucles de Skinning (6h) | Entre un 13 % y un 14 % menos de tiempo de CPU por llamada |
| Consultar el FIFO cada 2 ms tras el arranque (6i) | El p95 pasó de 110,11 a 107,23 ms en pruebas comparables sin ventana |

El nivel 6c añadió consultas de visibilidad en Vulkan que eliminaron destellos
sobre el suelo y los personajes en la escena inicial probada. En una prueba
manual posterior algunas prendas aún se veían más oscuras. Ver los
[experimentos del renderizador](docs/native-renderer.md).

### Mediciones sin ventana

Estas capturas con caché precalentada cuentan **cambios de búfer decodificados
por la RSX** (flips), no FPS en pantalla. La muestra 6i incluye 240 intervalos
y las anteriores, 100 cada una. La carga de trabajo varía entre pruebas.

| Recorrido | Flips RSX/s | Media / p95 / p99 (ms) | CPU del hilo FIFO (ms/intervalo) | Comandos GPU (ms/intervalo) |
| --- | ---: | ---: | ---: | ---: |
| Campaña (6i, FXAA) | 11,497 | 86,98 / 107,89 / 112,24 | 43,93 | 17,69 |
| Campaña (anterior) | 7,429 | 134,61 / 160,97 / 167,46 | 71,31 | 20,06 |
| Botzone (anterior) | 6,962 | 143,63 / 163,61 / 167,08 | 62,32 | 13,20 |

La CPU y la GPU trabajan en paralelo. En campaña, AVX2 redujo el empaquetado
de profundidad de 7,05 a 3,76 ms. En otra prueba, la verificación de 43,89 MiB
de texturas por intervalo pasó de 6,13 a 3,71 ms. En Botzone varían los puntos
de aparición, los objetivos y la cantidad de dibujos. Consultá el
[registro de mediciones](docs/performance.md) y el [análisis del posprocesamiento](docs/post-processing.md).

### Limitaciones conocidas

- Los mayores costos están en el procesamiento de comandos, las tareas SPU,
  la publicación tardía del FIFO, la lectura de profundidad y las esperas de la GPU.
- Se registraron pausas de varios segundos. Algunas coincidieron con fallos de
  página o bloqueos de E/S. No se ha identificado una causa única.
- Sigue pendiente un cierre en `malloc` al cambiar de fibra. Las pilas con
  páginas de protección ayudan a diagnosticarlo.
- Una sesión cerrada manualmente registró una llamada PPU indirecta sin resolver
  a `0x00C7339C`. Una prueba de Botzone llegó al despliegue sin registrar flips
  durante la medición. Ninguna observación permite determinar la causa.
- Falta validar la campaña completa, el movimiento sostenido, la recarga de
  puntos de control, la equivalencia visual entre escenas y las cinemáticas.

## Próximos objetivos

1. Reproducir las pausas largas y el fallo de las fibras con los símbolos del ejecutable correspondiente.
2. Traducir los bucles SPU más costosos a código nativo preservando la memoria local, los registros activos, la aritmética de coma flotante y el orden de las transferencias DMA.
3. Reducir el trabajo que bloquea el FIFO y contrastar los resultados con los píxeles, la memoria y la sincronización de referencia.
4. Alcanzar **30 FPS sostenidos a 720p** (33,33 ms por cuadro) antes de evaluar los 60 FPS (16,67 ms).
5. Probar desplazamientos prolongados, control de cámara, recarga de puntos de control y más escenas con el disco completo.

## Estructura del repositorio

| Ruta | Contenido |
| --- | --- |
| `src/` | Ejecución en Linux, fibras, colas y precarga |
| `src/policy/`, `src/hooks/` | Rutinas nativas de CPU y GPU, registros y adaptaciones verificadas |
| `sdk/` | Cambios sobre la revisión fija del SDK, archivos nuevos y licencia original |
| `tools/`, `scripts/` | Generación local, vista del disco y lanzadores |
| `cmake/`, `CMakeLists.txt` | Reglas de compilación del entorno de ejecución, los módulos y el ejecutable |
| `tests/`, `profiling/` | Pruebas diferenciales y herramientas de medición sin ventana |
| `docs/` | [Compilación](docs/build.md), [arquitectura](docs/architecture.md) y [rendimiento](docs/performance.md) |
| [`AGENTS.md`](AGENTS.md) | Mediciones reproducibles, criterios de aceptación y controles de publicación |

## Créditos e independencia

Project Visari es un proyecto independiente y no oficial. No está afiliado a
Sony Interactive Entertainment, Sony ni Guerrilla Games, ni cuenta con su
autorización, patrocinio o respaldo. *Killzone*, *Killzone 3*, sus contenidos
y marcas pertenecen a sus respectivos titulares.

El entorno de ejecución y la estructura de arranque se basan en ps3recomp,
copyright © 2026 Ned Heller / sp00nznet. Consultá la
[licencia MIT original](sdk/LICENSE.ps3recomp) y las [notas de integración del SDK](sdk/README.md).
Esa licencia no cubre el juego.
