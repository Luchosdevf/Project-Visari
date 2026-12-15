# Compilación y regeneración del port

Seguí los [pasos de compilación](../README.md#compilación) desde una copia limpia.
El port apunta a Linux x86-64 y al disco estadounidense **BCUS98234 1.00**.
No incluye el juego, bases de claves ni herramientas de descifrado.

## Archivos locales

```text
$DISC/
└── PS3_GAME/
    ├── PARAM.SFO
    └── USRDIR/
        ├── EBOOT.elf
        ├── data_ps3.psarc
        └── MOVIES/
```

El esquema muestra solo las rutas relevantes. Conservá los demás archivos del
disco. Cambiar el nombre de `EBOOT.BIN` a `EBOOT.elf` no sirve: el cargador
necesita un ELF legible. El ejecutable original queda intacto.

| Archivo | Valor esperado |
| --- | --- |
| `EBOOT.elf` | 20.745.952 bytes |
| ELF SHA-256 | `faaa30432b7fec8529c25558ededc0568b6d630ec5c93842ae17b89b6a0bf611` |
| `data_ps3.psarc` | 9.678.449.456 bytes en la copia probada, en un solo archivo |

Verificá los archivos con `sha256sum "$DISC/PS3_GAME/USRDIR/EBOOT.elf"` y
`stat -c %s "$DISC/PS3_GAME/USRDIR/data_ps3.psarc"`. Si el archivo está dividido,
prepará una copia completa fuera del disco original. Para compilar se necesita el ELF;
para ejecutar también se requieren la imagen de memoria original y los datos del juego.

## Generación reproducible

1. `tools/prepare_sdk.py` instala la [revisión fija del SDK](../sdk/README.md)
   en `.local/ps3recomp/`. Necesita Git, Python y `glslangValidator` en `PATH`.
   Un repositorio Git local que contenga esa revisión permite trabajar sin conexión.
2. `tools/generate.py` verifica el archivo, ejecuta el cargador y el traductor
   PPU del SDK, detecta los programas SPU integrados y genera las tareas WWS
   y sus tablas de registro. Solo aplica las adaptaciones tras verificar el
   SHA-256 del archivo generado. La salida queda en `.local/generation.log`.
3. CMake compila el SDK como subproyecto. Ninja genera la tabla de importaciones
   del firmware, los bucles SIMD seleccionados y los encabezados de los shaders
   de cómputo. Después enlaza `build/Killzone3Recomp`. El lanzador y las herramientas
   de medición esperan encontrar los resultados en `build/`.

`generated/` es privado. Contiene código traducido, fragmentos de imágenes,
metadatos y enlaces relativos a las rutinas mantenidas en `src/policy/`.
No edites los archivos generados como solución permanente. Mové `generated/`
a otra ubicación antes de cambiar el ELF, el generador o los hooks. Para cambiar
la revisión o los parches del SDK, apartá también `.local/ps3recomp/`, repetí
la preparación y usá un directorio de compilación nuevo. **No borres `.local/`:
puede contener partidas guardadas.**

### Encabezados fuera de las rutas del sistema

Si el compilador no encuentra `vulkan/vulkan.h`, asigná a `VK_HEADERS` la
carpeta `include` de Vulkan-Headers. Reemplazá el paso de configuración por:

```sh
CC=clang CXX=clang++ cmake -S . -B build -G Ninja \
    -DCMAKE_BUILD_TYPE:STRING= -DCMAKE_EXE_LINKER_FLAGS=-fuse-ld=lld \
    -DPS3RECOMP_VULKAN_INCLUDE_DIR="$VK_HEADERS"
```

El directorio debe contener `vulkan/vulkan.h`, no solo `vulkan.h`. Al ejecutar
siguen siendo necesarios el controlador y el cargador de Vulkan.

### Opciones de CPU

En Linux, Vulkan registra las copias de color junto con el lote de dibujos.
`PS3RECOMP_VK_BATCH_FEEDBACK=0` toma instantáneas síncronas; el valor `2`
agrupa la copia con el productor, pero espera antes de devolverla.

| Opción | Efecto |
| --- | --- |
| `PS3_K3_GFX_LIFTS=1855` | Selección WWS predeterminada en Linux. `PS3_K3_GFX_LIFTS=1823` recupera la anterior. |
| `-DK3_OPT_RSX_PROGRAMS=OFF` | Restaura las opciones anteriores de análisis de shaders si el tipo de compilación está vacío. |
| `PS3_RSX_VECTOR_FP16=0` | Decodifica las texturas FP16 lineales con operaciones escalares. |
| `PS3_RSX_DIRECT_TEXTURE_UPLOAD=0` | Recupera la copia intermedia en CPU para las cargas de texturas normales de Vulkan. |
| `PS3_K3_REPORT_BATCH=1` | Agrupa hasta ocho informes MAIN de visibilidad, espera a la GPU y los publica en orden FIFO. Es el valor predeterminado de Linux con Vulkan. `PS3_K3_REPORT_BATCH=0` espera tras cada informe. Falta verificar todos los consumidores y los tiempos de publicación. |
| `-DK3_ZEN3_PB=OFF` | Con la optimización de geometría activa, restaura las opciones de compilación originales solo para PB.Geometry. |
| `-DK3_PB_SELECTORS=OFF` | Mantiene la optimización Zen 3 y restaura los auxiliares ROTQBY y CWD originales de PB.Geometry. |
| `-DK3_GFX_BYTES=OFF` | Desactiva los movimientos SIMD de bytes en WWS 01104A00. |
| `-DK3_GFX_CC280=OFF` | Restaura los movimientos de bytes y la interpolación de WWS 011CC280. |
| `PS3_K3_SKIN_CONVERT=0` | Usa las conversiones de referencia de Skinning al ejecutar. |

La compilación predeterminada usa SSE4.1 en las unidades SPU. En un Ryzen 5
5600G, CMake selecciona además Zen 3 para ciertas tareas de geometría y
posprocesamiento. Para desactivar ambas especializaciones, configurá
`-DK3_ZEN3_POST=OFF` y `-DK3_ZEN3_GEOMETRY=OFF`. Un binario compilado con
`-march=znver3` requiere una CPU compatible. No se validaron requisitos mínimos
de procesador o memoria.

Dejá `CMAKE_BUILD_TYPE` vacío para reproducir la optimización por archivo.
`K3_SPU_TRACE_GATE` agrupa los diagnósticos inactivos en una comprobación
por instrucción sin perder estadísticas, trazas ni límites de instrucciones.
`-DK3_SPU_TRACE_GATE=OFF` separa las comprobaciones. `K3_SPU_DECODE_ON_USE`
y `K3_SPU_REJOIN_LIMIT` usan `ON` por defecto y admiten `OFF` como referencia.
`K3_OPT_SPU_DRAIN` también usa `ON` en configuraciones nuevas. Para eliminar
una selección en caché, usá `cmake -S . -B build -U K3_OPT_SPU_DRAIN`.
`-DK3_OPT_SPU_DRAIN=OFF` recupera el trampolín sin optimizar. `K3_OPT_PPU_VM`
y `K3_OPT_PPU_VMX` son experimentos independientes. Si falta memoria, reducí
`--parallel` y `--jobs`.

## Ejecución y solución de problemas

- **El arranque no avanza:** revisá la raíz del disco, el tamaño del archivo,
  la revisión del ELF y `PARAM.SFO`. Probá la vista sin videos. Sus enlaces
  requieren que el disco siga disponible en la ruta original.
- **Reinicios o pantalla negra:** si se vuelven a abrir `cache.idx` y `cache.dat`,
  ejecutá `env -u PS3_HDD1_ROOT ./scripts/run.sh .local/no-video`. El lanzador
  crea un HDD1 temporal y lo elimina al salir normalmente. Las partidas de HDD0,
  la caché de shaders y las rutas HDD1 explícitas se guardan por separado.
- **No aparece la ventana:** revisá `DISPLAY`, X11 o XWayland, SDL2 y el dispositivo
  Vulkan. Las pruebas sin ventana también requieren Vulkan.
- **Primer inicio lento:** las cachés de shaders y pipelines se llenan con el uso.
  `./scripts/run.sh --precompile-shaders` solo procesa registros conocidos.
  Con un catálogo vacío no se pueden anticipar los shaders que pedirá el juego.
- **Asignación del mando:** usá `--controller-db /ruta/gamecontrollerdb.txt`
  con entradas SDL2 `platform:Linux`. El uso normal no requiere automatización.
- **Cierre al cambiar de fibra:** `PS3_K3_GUARD_FIBERS=1` añade páginas de
  protección en ambos extremos de la pila de 8 MiB. Todavía no se determinó
  la causa del fallo del asignador de memoria.

## Pruebas

CTest valida los perfiles de páginas de código de Linux y, en la compilación
optimizada, la equivalencia de los bucles de posprocesamiento. Estas comprobaciones
adicionales requieren datos locales generados o el SDK preparado:

```sh
python3 tests/test_gfx_lifts.py "$DISC/PS3_GAME/USRDIR/EBOOT.elf"
python3 tests/test_dof.py
python3 tests/test_trio.py
(
    cd .local/ps3recomp
    CC=clang python3 tools/test_spu_decode_on_use.py
    CC=clang python3 tools/test_spu_interpreter_handoff.py
)
```

Las pruebas especializadas de bucles se compilan para Zen 3. Algunas pruebas
de reproducción y residencia en Vulkan necesitan capturas locales o una
compilación independiente del SDK. Validar una rutina o el renderizador no
certifica una escena completa. Ver la [guía de mediciones](performance.md).
