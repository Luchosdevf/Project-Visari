# Mediciones de campaña y Botzone

Consultá las [mediciones del renderizador nativo](native-renderer.md) para `nrab`, `nridx`,
`nrfast`, `nrrev` y las reproducciones privadas de comandos, índices y texturas.

Los registros técnicos conservan el punto decimal y la coma de millares de las herramientas.
Salvo indicación, los tiempos son milisegundos por intervalo entre flips de RSX. Las columnas
de CPU y esperas se superponen. El mínimo del 1 % se calcula a partir del tiempo medio del 1 %
de intervalos más lentos.

## Análisis de dibujos, atribución de pasos y pausas de fibras (base `263bb15`)

Linux, tipo de compilación CMake vacío, FXAA del lanzador, campaña aislada sin videos, HDD1
temporal y caché inicial `build/bot-nav/spirv` salvo indicación. No se midió la tasa
interactiva en esta serie. Generar 30 cuadros distintos por segundo exige un presupuesto de
33.33 ms.

### Dibujos y sincronización

`drawopt-a/b` ABBA, 100 intervalos por captura. A: análisis de shaders original sin optimizar
(`-DK3_OPT_RSX_PROGRAMS=OFF`). B: `-O2` solo para los dos descompiladores. El cálculo de
tamaños y el análisis de entradas se ejecutan incluso con aciertos de caché del pipeline.

| Modo | Flips/s / mínimo | Media/p95/p99/máx. | CPU/cola de hilos | FIFO total/CPU/enlace | Envío/espera GPU/NV0039 | GPU/ocupación | Dibujos |
| --- | --- | --- | --- | --- | --- | --- | --- |
| A | 9.925/7.95 | 100.76/117.59/125.42/125.92 | 613.85/49.50 | 78.64/59.60/18.65 | 3.38/18.07/1.60 | 19.46/26.9% | 1521 |
| B | 10.079/7.97 | 99.21/117.93/124.17/126.55 | 606.65/49.23 | 72.96/54.07/22.61 | 3.35/17.97/1.55 | 19.40/26.9% | 1520 |

Búsqueda de pipeline 8.06 → 3.62; obtención y disposición de vértices 13.70 → 12.38.
Transferencia intermedia 18.71–18.73 MiB. Sin muestras de fallos de página mayores ni pérdidas
de eventos. La mayor espera de enlace absorbió buena parte del ahorro de CPU. Se mantuvo B por
reducir la CPU del FIFO, aunque no mejoraron el p95 ni el máximo. Coincidieron ocho lecturas de
Vulkan entre compilaciones independientes con cachés aisladas.

`drawlarge` BAAB (100 por captura) encoló una carga de 1–4 MiB por vía y lote. Se eliminaron
cuatro envíos síncronos, pero las esperas pasaron a otras descargas de la cola. Espera de GPU
17.94 → 18.00; media/p95/p99 99.12/117.72/121.69 → 99.96/118.72/123.80. Se retiró.
`drawrecover`: 99.25/117.93/126.76.

`profiling/post_edges.py build/captures/rep-post 12 --coverage --gaps` cuenta bytes sin
etiquetar, incluidos los GET parciales. DoF leyó 612,928 y 286,560 bytes sin escritura
registrada en las regiones de 64 KiB de 130B0000 y 130A0000. Conservar la publicación en
memoria emulada: la traza no cubre todos los lectores y escritores.

### Intérprete

`drawinterp-11`: `SPU_INTERP_STATS=1`, luego
`python3 profiling/interp_inventory.py CAPTURE ELF --frames 40`. El evento 46 toma una muestra
cada 256 pasos. Proporciones durante la partida: 010F2180 21.9%, 01140F00 16.4%, 010E4380 11.4%
y 011EC280 4.7%. La última encabezó el registro completo. Son firmas candidatas, no porcentajes
de CPU. Otra comprobación confirmó los bytes de instrucciones de las cuatro. Se desactivó el
muestreo de pasos al medir tiempos.

- `drawspu`: 1823/1855/1887/1951/2047 y orden inverso (40 por captura), medias 99.18/97.55/99.09/98.97/97.11. `drawlong` BAAB y `drawrev` ABBA (100 por captura), 1823 → 2047: 99.61/117.89/122.50 → 98.80/119.33/125.53, mínimo 8.02 → 7.74. Se descartó el conjunto por empeorar los intervalos más lentos.
- `drawsingle` BAAB y `drawconfirm` ABBA (100 por captura, mismo binario en cada serie, sin traza de fibras). Se conservaron tres muestras de fallos mayores en `drawconfirm-1823-0`. Sin esperas FIFO ≥90 ms ni eventos perdidos.

| Máscara | Flips/s / mínimo | Media/p95/p99/máx. | CPU/cola de hilos | Intérprete | FIFO total/CPU/enlace | Envío/espera GPU/NV0039 | GPU/ocupación | Dibujos |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| 1823 | 10.122/8.03 | 98.80/117.04/121.25/126.67 | 605.96/46.60 | 38.85 | 72.03/53.09/23.09 | 3.37/18.00/1.59 | 19.35/26.8% | 1520 |
| 1855 | 10.232/8.07 | 97.74/117.21/122.13/126.08 | 596.37/45.90 | 26.84 | 72.25/53.46/22.15 | 3.38/18.05/1.58 | 19.43/27.2% | 1520 |

Se eligió 1855 (añade 010F2180) por el menor consumo de CPU de los hilos y la menor media en
los cuatro pares. El p95 y el p99 subieron ligeramente. Transferencias intermedias 18.72–18.86
MiB. `drawfinal-default` sin opciones forzadas: 98.50/115.36/118.33 y una muestra de fallo
mayor. `drawfinal-light` sin muestreo de CPU ni perfil detallado de RSX: 96.09/112.28/114.56,
sin conteos de dibujos ni presentaciones. Pasaron CTest 4/4, 33,792 comparaciones de funciones
hoja SPU y la reproducción del SDK fijado.

### Imágenes distintas y Botzone

Usá `PS3RECOMP_VK_COMPARE_RGB=1` con el perfilado RSX y
`profiling/campaign_table.py --pool CAPTURE`. El evento 10 compara lecturas RGB consecutivas
completadas sin considerar alfa. Medir por separado por el costo de CPU. `drawrgb-11`:
cambiaron 40 de 64 presentaciones (10.040/s). Un píxel distinto no demuestra que la simulación
haya avanzado.

Usá `PS3_K3_TRACE_FIBERS=1` y `profiling/fiber_waits.py CAPTURE N`. El evento 47 abarca la
suspensión completa de una fibra, incluido el tiempo de otras fibras. La vigilancia opcional de
memoria identifica escrituras superpuestas. El evento 38 cubre la línea atómica completa y el
39 solo un intento. Ninguno prueba una reactivación.

- `bot-drawfiber` (100, 1855, 11600000:11C00000) llegó al despliegue. Intervalo 18: 487.53, incluidos 369.04 de compilación de shaders. La caché sumó 392 archivos. El intervalo 23 incluyó una espera FIFO de 263.97. 5DE04 intentó publicar 1.31 antes de reanudar. `bot-counter` (100, 14700000:14780000) registró una suspensión de 240.73 en 14E2E98C fuera del rango vigilado, superpuesta con 203.88 de una espera en 11A90828. En `bot-counter-wide` (60, 1823, 14000000:15000000) la mayor suspensión completa fue de 25.24.
- Las pruebas posteriores partieron de `bot-drawfiber/spirv`. Se rechazó `bot-fiber-seed` (100, 1,213,762 eventos perdidos). `bot-fiber-short` y `bot-fiber-repeat` (60 cada una, vigilancia amplia) registraron máximos de 43.30 y 27.30. Algunas suspensiones breves terminaron a menos de 0.16 de intentos de escritura PPU desde 003348D4. No hay evidencia equivalente para las largas.
- `bot-drawfinal` (100, RGB y fibras, sin vigilancia de memoria) llegó al despliegue: 100/170 cambios, 8.599/s, 116.29/135.28/161.25, máximo 366.10, mínimo 2.73. Una suspensión de 241.04 en 14B111EC coincidió con 207.04 de una espera FIFO de 284.19. Las distintas apariciones y cantidades de dibujos impiden comparar cachés. Identificar al productor del contador durante una pausa larga antes de cambiar la planificación.

## Carga FP16 y despacho WWS (base `b1f5708`)

Campaña con caché precalentada, FXAA, HDD0 aislado, HDD1 temporal, misma caché inicial
`build/bot-nav/spirv` y muestreo de CPU. `phase2-end` ABBA, 100 intervalos por captura, un solo
binario. A: `PS3_RSX_VECTOR_FP16=0 PS3_RSX_DIRECT_TEXTURE_UPLOAD=0 PS3_K3_GFX_LIFTS=783`. B:
valores predeterminados.

| Modo | RSX flips/s / mínimo | Media/p95/p99/máx. | CPU/cola de hilos | Intérprete | FIFO total/CPU/enlace | Envío/espera GPU/NV0039 | GPU/ocupación | Dibujos |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| A | 9.334/7.26 | 107.13/126.02/134.20/141.29 | 658.05/49.13 | 62.70 | 83.42/63.97/20.07 | 3.46/18.42/1.57 | 19.66/25.7% | 1520 |
| B | 9.889/7.74 | 101.12/119.24/124.51/132.32 | 618.35/48.00 | 37.25 | 77.89/59.05/19.85 | 3.43/17.89/1.47 | 19.45/26.7% | 1520 |

Decodificación y carga de texturas 11.06 → 6.97, decodificación en CPU 3.61 → 0.95, copia
intermedia 1.23 → 0.11. Volúmenes: 18.71–18.73 MiB de transferencia intermedia, 95.34 MiB de
color y 25.69 MiB de profundidad. Presentaciones 337 → 325. Sin eventos perdidos, fallos
mayores muestreados ni esperas ≥90 ms. El peor intervalo B incluyó un enlace de LightProbes de
29.65 ms. Se miden flips sin ventana, no FPS de presentación.

### Evaluación y decisiones

- `vkcost` 01233210 (40 por captura): control, reutilización de descriptores, eliminación de estados duplicados y borrados por lotes promediaron 105.76/105.83/107.00/106.69. Una muestra de fallo mayor en 0-0. Los borrados redujeron los búferes de comandos GPU de unos 129 a 116, pero aumentó la espera de enlace. Las tres opciones siguen siendo experimentales.
- `texmap-local/main` (12 por captura, rangos C0000000:D0000000 y 11600000:12000000): 2,603 direcciones distintas de bloques de 512 bytes en la segunda traza, incluido el calentamiento. `texlimit` BAAB, 100 por captura, limitó las texturas MAIN 0xBA de 512 bytes a 256 ranuras LRU. Media/p95/p99 107.91/126.62/133.13 → 107.31/126.65/131.84. 15 muestras de fallos mayores en 02 y dos en 11. Transferencias 18.71 → 18.66 MiB, pero decodificación y carga 11.82 → 12.11. Se retiró.
- `texfp` 00/10/11/11/10/00, 100 por captura (FP16, carga directa). Media/p95/p99 106.39/128.17/134.62 → 104.71/123.45/132.43 → 104.13/121.43/128.18. Decodificación y carga 12.06 → 8.84 → 7.10. Se activaron ambas. Se intercambian bytes dentro de cada componente sin convertir a coma flotante. Se conserva la ruta anterior para formatos incompatibles y volcados de texturas. Pasaron CTest 4/4 con 2,560 casos de paso entre filas, ocho lecturas Vulkan con y sin carga directa, pruebas de residencia y escena y reproducción del SDK.
- `texlift` 783/799/1807 y orden inverso, 100 por captura. Referencia, 01191700, 0104E880: 106.94/128.26/140.93, 104.53/122.99/129.03, 101.49/121.79/124.69. Se conservó una demora de planificación de 72 ms en 783-5. `liftmatch` 1807/1823/783 y orden inverso, 100 por captura. 783 → 1807 → 1823: 103.80/123.67/132.56 → 101.94/119.73/127.24 → 101.97/120.41/127.08. Intérprete 62.44 → 51.08 → 37.22; CPU total de los hilos 637.60 → 632.70 → 625.09. Se eligieron ambos módulos por su menor costo de CPU. 33,792 comparaciones diferenciales de funciones hoja, incluidas 9 y 34 entradas respectivamente. No acreditan equivalencia del módulo completo.
- `limit` 8/16/4/escena y orden inverso, 40 por captura. Envíos de informes 46.39, 36.74 y 65.06; medias 100.23, 100.76 y 101.39. Se mantuvieron ocho y se retiró el ajuste experimental: dieciséis empeoró ambos pares y los intervalos lentos. La composición directa mapeada con ocho informes redujo la transferencia de 18.98 a 15.46 MiB en la ejecución 3 pero promedió 102.01 ms. Sigue siendo opcional. `phase2-check` (40, vigilancia de informes y verificación) confirmó 6,164 publicaciones en cola sin accesos pendientes observados, 16 estados de Motion Blur, 16 de DoF y al menos 64 cuadros mapeados. Se conserva la publicación en memoria emulada.

### Botzone

`bot-texlift-watch` (60, máscara 1823, `PPU_WWATCH=11800000`, `PPU_WWATCH_LEN=0x400000`,
`PPU_WWATCH_MAX=2`, `PS3_FTRACE_MEMORY=11800000:11c00000`) llegó al despliegue. De 49 esperas
ajenas a SPU, 45 coincidieron con intentos únicos de continuación de PPU 5DE04. En esperas de
255.65 y 150.19 ms los intentos ocurrieron solo 2.63 y 3.80 ms antes de reanudar. Sin fallos
mayores en esos intervalos; cinco muestras en otros.

`profiling/cpu_samples.py` muestra símbolos concurrentes en esperas completas ≥90 ms. Con los
símbolos ELF correspondientes se hallaron 166 y 53 muestras del sondeo de fibras PPU en
000C3864, simultáneas a operaciones aritméticas SPU. Rastrear el productor antes de cambiar la
planificación. `bot-phase2-default` (60, sin vigilancia) llegó al despliegue: 8.962 flips/s,
111.58/129.00/166.56 ms, mínimo 6.00, 1,885 dibujos, sin fallos mayores ni esperas ≥90 ms. Una
sola prueba no confirma una solución.

## Productores FIFO con informes por lotes limitados (base `00443b4`)

Campaña FXAA precalentada, HDD0 aislado, HDD1 temporal,
`--launcher-aa --prime build/bot-nav/spirv --cpu`, 100 intervalos por prueba. En
`repq-native-14`, 67 de 69 esperas de geometría identificadas expusieron 6.43 ms de producción,
3.54 ms en cola y solo 0.13 ms en el escritor final por intervalo. Unlock esperó una mediana de
13.27 ms antes de la selección frente a 9 µs desde la entrada hasta PUT. Priorizar el trabajo
previo a las escrituras.

`K3_PB_SELECTORS` sustituye rotaciones variables de bytes y máscaras de inserción de palabras
alineadas por tablas constantes en PB.Geometry. No cambia el despacho, DMA, etiquetas ni
sincronización. `fifo-pb` BAAB con el experimento Skinning compilado pero inactivo; luego
`fifo-isolate` ABBA sin ese experimento. A desactivado, B activado. Comparar dentro de cada
serie.

| Serie | PB CPU A → B | Media/p95/p99 A → B | Mínimo A → B | Flips/s A → B |
| --- | --- | --- | --- | --- |
| fifo-pb | 20.76 → 14.71 | 113.28/135.78/140.16 → 107.25/127.98/139.37 | 7.07 → 6.48 | 8.827 → 9.324 |
| fifo-isolate | 19.75 → 14.51 | 108.73/127.16/135.94 → 108.65/129.72/137.54 | 6.74 → 7.14 | 9.197 → 9.204 |

En 400 intervalos por modo: CPU/cola de hilos 675.41/64.59 → 660.77/54.84, CPU de selección PB
20.26 → 14.61, FIFO total/CPU/enlace 85.66/65.43/21.78 → 83.32/63.69/21.42, envío/espera
GPU/NV0039 3.63/18.83/1.65 → 3.51/18.53/1.59. Enlaces Skinning 7.17 → 6.11 y LightProbes 5.27 →
4.82, pero Unlock 8.97 → 9.87. GPU 19.97/25.0% → 19.78/24.9%, 1520 dibujos, transferencia
intermedia 18.71 → 18.72 MiB y color/profundidad estables en 95.34/25.69 MiB.

Media/p95/p99/máximo 111.01/133.20/140.16/151.48 → 107.95/129.17/139.37/168.87, mínimo 6.90 →
6.79. Se incluyeron 14 muestras de fallos mayores en `fifo-pb-13`. El peor cuadro esperó
páginas de la biblioteca de shaders. Sin pérdidas de traza ni CPU. Sin fallos mayores en la
serie aislada. Se activó en el 5600G por reducir consistentemente la CPU, sin asegurar la misma
mejora global. Pasaron 16 selectores de rotación, 2,048 casos CWD, 33,792 comparaciones de
funciones hoja y CTest 3/3. `fifo-pbwake-d1/d4` con configuración predeterminada: 14.41/14.28
ms de CPU PB.

- `fifo-skin` ABBA, selectores SHUFB fijos verificados en 53F8/5868/5D48: coincidieron ocho estados por bucle y 2,048 comparaciones aleatorias GPR/LS. CPU Skinning 33.82 → 31.19; media/p95/p99 113.21/140.50/153.99 → 108.68/129.22/136.91. El control 04 incluyó un cuadro de 222.38 ms y un fallo mayor en otro intervalo. `fifo-cross-10-0` falló antes del marcador sin causa conocida. Repetición 10/00/11/11/00/10 (selectores fijos, reactivación tras el posprocesamiento): 00 → 10 redujo la CPU de 33.51 a 31.39 pero los tiempos pasaron de 107.58/126.09/130.31 a 108.48/127.01/134.28. 11 dio 108.22/126.41/131.83. Se retiraron los selectores experimentales.
- Con selectores PB, `fifo-pbwake` ABBA y `fifo-pbrev` BAAB compararon los valores originales con `PS3_K3_POST_WAKE=1`. Mediana de demora tras PUT en la primera serie 1.90–2.19 → 0.022 ms. Media 106.73 → 105.68 y luego 107.04 → 107.34. Media/p95/p99/máximo combinados 106.89/125.61/134.21/147.73 → 106.51/125.63/132.11/138.10, 9.355 → 9.389 flips/s, mínimo 7.19 → 7.37. Una muestra de fallo mayor en `fifo-pbrev-d2`. Unlock 9.34 → 8.25 pero espera total de enlace 19.73 → 20.18. Mantener opcional e investigar tareas previas a Unlock, especialmente Upsample.

## Informes predeterminados de Vulkan en Linux (base `02acd7a`)

Se activó el agrupamiento limitado por los resultados BAAB con 783 y la prueba manual (15–20
FPS de presentación informados por el usuario). `repq-default-d1`: campaña aislada FXAA
precalentada con vigilancia `rep-full`, sin forzar la opción, 40 intervalos. 46.20 envíos de
informes frente a 178.82 en `repq-check0`. Las 6,164 publicaciones coincidieron en orden sin
accesos pendientes observados. Vigilar lectores sin instrumentar.

Solo diagnóstico: 9.091 flips RSX/s, mínimo 7.13, media/p95/p99/máximo
109.99/130.54/140.21/140.21 ms, CPU de hilos 663.65, FIFO total/CPU/enlace 77.34/56.01/29.04,
envío/espera GPU/NV0039 3.23/19.99/1.49, GPU 20.43 (23.4%), 1,298 dibujos, 129.73 MiB de color
y 26.04 MiB de profundidad por intervalo. 67 presentaciones, sin muestras de fallos mayores.
CTest 3/3.

## Consumidores WWS nativos e informes agrupados (base `3078a69`)

Misma campaña FXAA aislada. `phase-final` ABBA, 100 intervalos por captura, mismo ELF. A
restaura `PS3_K3_GFX_LIFTS=263 PS3RECOMP_VK_BATCH_FEEDBACK=0`; B usa los valores
predeterminados. Se mide el efecto combinado con el agrupamiento de informes **desactivado**.

| Modo | Flips/s / mínimo | Media/p95/p99/máx. | CPU del intérprete | CPU/cola de hilos | FIFO total/CPU/enlace | GPU/ocupación | Dibujos | Envío/espera GPU/NV0039 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| A | 8.350/6.55 | 119.76/141.53/146.73/157.10 | 97.35 | 700.73/57.54 | 96.38/69.80/20.38 | 20.46/24.9% | 1520 | 7.45/26.56/1.66 |
| B | 8.963/7.03 | 111.57/132.57/137.56/144.29 | 67.00 | 662.17/50.46 | 91.81/68.51/16.27 | 20.48/26.2% | 1523 | 6.35/23.14/1.65 |

Color 95.34 MiB y profundidad 25.69 MiB en ambos casos, transferencia intermedia 18.70 → 18.73
MiB. Presentaciones 310 → 329, sin muestras perdidas, fallos mayores ni esperas ≥90 ms. El peor
intervalo B incluyó un enlace LightProbes de 38.71 ms. Se cuentan flips sin ventana.

`select` 0123443210, 40 por captura, copias de color activas. Medias: referencia 114.86, flujo
directo de transformaciones 115.39, malla residente 118.84 pese a reutilizar unos 8 MiB,
máscara 775 113.01 y máscara 271 111.66. Las transformaciones y mallas quedan opcionales.
`lift-main`: 271/775/263/263/775/271, 100 por captura.

| Máscara | Añadido respecto a 263 | CPU del intérprete | Media/p95/p99/máx. | Flips/s / mínimo |
| --- | --- | --- | --- | --- |
| 263 | ninguno | 97.46 | 117.05/137.98/145.45/157.62 | 8.544/6.44 |
| 271 | 01031280 | 82.22 | 111.80/131.34/138.10/139.27 | 8.945/7.19 |
| 775 | 01041100 | 82.19 | 116.05/136.76/144.46/153.73 | 8.617/6.64 |

Se incluyó una demora de planificación atípica de 165.44 ms con 775. `lift-both` ABBA, 100 por
captura, 271 → 783: intérprete 82.63 → 66.55, CPU de hilos 693.66 → 665.90, media/p95/p99
113.37/133.20/138.52 → 111.51/128.46/132.09, 8.821 → 8.968 flips/s. Se activaron ambas
traducciones nativas. Las 33,792 comparaciones diferenciales abarcaron 1,056 entradas,
incluidas 26 de 01031280 y 37 de 01041100. No demuestran equivalencia de imagen completa.

### Límite de `PS3_K3_REPORT_BATCH=1`

Agrupar como máximo ocho informes MAIN de geometría de tipo 1, mapeados y alineados,
procedentes de paquetes individuales 0x41800. Esperar a ambas vías Vulkan antes de publicar.
Excluir los espacios del reloj PPU observados, otros contextos y límites de semáforos, control,
transferencias y vaciado. Se conserva el valor prudente de ZPASS. Las marcas temporales se
generan al completar el trabajo y no al emitirlo. Seleccionar rangos no descarta otros
lectores. Para reproducir la referencia anterior al cambio predeterminado, usar
`PS3_K3_REPORT_BATCH=0`.

`repq-check0/1`: 40 intervalos vigilados y 7,925 informes por captura. El orden varió incluso
entre controles independientes. Comparar cada evento en cola con su publicación en la misma
ejecución. `repq-order` (263) y `repq-final-order` (783), 100 por captura con `rep-full`:
19,565 de 23,929 informes en cola, desplazamientos FIFO, tipos y destinos en orden, sin
superposiciones pendientes observadas. Latencia mediana/máxima 61.86/790.66 y 63.15/1493.94 µs.
Primeras lecturas DMA observadas tras publicar: 72.10 y 57.60 ms. No cubre accesos sin
instrumentar.

`repq-long` ABBA y `repq-reverse` BAAB, máscara 263, 100 por captura y 400 por modo. Los envíos
bajaron de unos 219 a 50 por intervalo. Dos muestras de fallos mayores en reverse-11.
`repq-native` BAAB con 783, 100 por captura.

| Máscara / lote | Media/p95/p99/máx. | Flips/s / mínimo | FIFO total/CPU/enlace | Envío/espera GPU/NV0039 | GPU / dibujos |
| --- | --- | --- | --- | --- | --- |
| 263 / 0 | 117.28/139.41/145.22/151.35 | 8.527/6.74 | 91.22/67.74/22.55 | 6.22/23.34/1.61 | 20.29/1521 |
| 263 / 1 | 113.18/137.19/147.39/167.96 | 8.836/6.43 | 79.33/60.45/30.85 | 3.40/18.00/1.55 | 19.33/1519 |
| 783 / 0 | 113.67/134.84/142.09/143.79 | 8.797/6.99 | 93.05/69.30/17.23 | 6.37/23.43/1.67 | 20.64/1521 |
| 783 / 1 | 107.57/124.60/129.59/137.07 | 9.296/7.40 | 81.42/61.99/22.88 | 3.42/18.46/1.56 | 19.71/1520 |

El agrupamiento aumentó las esperas de enlace en ambas configuraciones y empeoró los intervalos
extremos de 263. Las seis capturas `rbot` de Botzone (60 cada una; 263/0, 783/0, 783/1 y orden
inverso) llegaron al despliegue. Distintos objetivos, posiciones y 944–1761 dibujos por
intervalo impiden agrupar resultados. Peores intervalos de 354–822 ms, todos con un productor
FIFO lento sin identificar. Cuatro muestras de fallos mayores en la ejecución 0 y una en la 2.
Investigar esos escritores.

Pasaron la aplicación limpia de parches, CTest 3/3, el caso FIFO con ASan y seis variantes de
residencia Vulkan, incluida la finalización en dos vías. Con ASan en la unidad Vulkan,
LeakSanitizer señaló una asignación de 128 bytes en un módulo descargado. Las seis variantes
pasaron manteniendo cargados el cargador y RADV. Esto no explica el cierre interactivo
anterior. `phase-grid` (12, solo verificación) confirmó 16 estados de Motion Blur, 16 de DoF y
al menos 32 cuadros directos mapeados. Mantener la publicación por CPU mientras falte
identificar productores, lectores y solapamientos de memoria.

## Copias de color de Vulkan e inventario de informes (base `8e37a72`)

Campaña FXAA aislada y precalentada,
`--launcher-aa --qa .local/qa --prime build/bot-nav/spirv --tmp-hdd1 --cpu`. `fbtrial` probó
`PS3RECOMP_VK_BATCH_FEEDBACK` en orden 012210, 40 intervalos por ejecución. Medias de 0/1/2:
114.74/113.62/118.63 ms. El modo 2 acumuló hasta 94.66 ms de espera de planificación. Sin
fallos mayores muestreados. Se repitió con `fbmain` en orden 1001, 100 por captura, tras
recompilar sin diagnósticos activos.

| Modo | Flips/s / mínimo | Media/p95/p99/máx. | CPU/cola de hilos | FIFO total/CPU/enlace | GPU/ocupación | Dibujos | Envío/espera GPU/NV0039 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 0 | 8.491/6.71 | 117.78/139.59/146.28/149.78 | 694.07/49.02 | 95.76/69.56/18.94 | 20.35/25.8% | 1519 | 7.21/26.37/1.72 |
| 1 | 8.617/6.76 | 116.05/140.29/145.10/149.50 | 686.97/49.51 | 89.97/67.06/22.65 | 20.25/25.5% | 1520 | 6.12/22.77/1.59 |
| fbdefault-d1 | 8.405/6.81 | 118.98/140.89/145.97/146.83 | 698.38/53.99 | 93.90/70.59/21.82 | 20.37/25.3% | 1520 | 6.33/23.08/1.69 |

El modo 1 registra instantáneas ordenadas dentro del lote. Mismos 95.34 MiB de color y 25.69
MiB de profundidad por intervalo, tiempo de copia de color 9.00 → 0.85 ms, lotes GPU
cronometrados 359 → 307. Parte del ahorro se trasladó a los enlaces. El p95 empeoró ligeramente
y la ejecución predeterminada no repitió la mejora media. Se activó por reducir de forma
repetible los envíos y esperas de GPU. Sin pérdidas, fallos mayores muestreados ni esperas ≥90
ms. Coincidieron ocho escenas Vulkan en frío y en caliente. Pasaron seis variantes de
residencia, las pruebas GCM de flips, transformaciones e informes y CTest. El fallo interactivo
anterior de tcache se detectó durante el envío de un borrado de color. Las pruebas sin ventana
no determinaron el origen.

Diagnósticos `rep-watch` (12), `rep-map` (40) y `rep-full` (40). En el último:
`PS3_FTRACE_MEMORY=11614000:11650400 PPU_RWATCH=11614000,0x3c400`, luego
`python3 profiling/report_edges.py 40 CAPTURE`. Se registraron 7,925 informes MAIN tipo 1 en
440 ranuras. Primeras lecturas escalares (63 publicaciones, LR 64874) limitadas a marcas
temporales, mínimo 771.62 µs. Los GET de DMA (5,936 publicaciones, firma 43ce2202) leyeron
informes completos de 16 bytes, mínimo 74.35 ms. No se descartan punteros directos, accesos
vectoriales, escrituras simultáneas ni lectores anteriores.

`profiling/interp_inventory.py CAPTURE ELF` contrasta muestras de 16 bytes con la entrada
fijada. En `rep-post` predominó 011EC280 durante la ejecución completa, incluido el arranque.
Esto no determina su porcentaje de CPU durante la partida.

## Diagnósticos del intérprete SPU (base `0053475`)

`K3_SPU_TRACE_GATE` comprueba una vez por invocación si hay diagnósticos activos. Permite
omitir comprobaciones individuales manteniendo el conteo de instrucciones, el límite de
ejecución y el retorno a código nativo. A desactivado, B activado. Campaña FXAA aislada, HDD1
temporal, caché `build/bot-nav/spirv`, muestreo de CPU y sin trazas del intérprete.
`tracegate-a1/b2/b3/a4` (40 intervalos por captura): CPU del intérprete 110.03 → 90.99 ms y
media 117.53 → 114.77 ms.

`tracewide-b1/a2/a3/b4` invirtió el orden (100 por captura). Se agruparon los intervalos por
modo. `tracegate-default` eliminó la opción forzada de CMake.

| Modo | Flips/s / Mínimo del 1 % | Media/p95/p99/máx. | CPU del intérprete | CPU/cola de hilos | FIFO total/CPU/enlace | GPU/ocupación | Dibujos/intervalo | Envío/espera GPU/NV0039 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| A | 8.322/5.91 | 120.16/145.70/160.63/176.57 | 113.80 | 728.53/49.81 | 93.79/68.11/23.48 | 20.11/25.3% | 1521 | 7.29/25.77/1.53 |
| B | 8.508/6.30 | 117.54/141.82/155.92/161.41 | 94.90 | 692.27/51.29 | 94.96/68.86/19.48 | 20.20/25.7% | 1520 | 7.25/26.28/1.60 |
| Por defecto | 8.582/6.38 | 116.52/138.89/151.62/156.71 | 94.64 | 682.67/48.43 | 94.52/68.40/18.86 | 20.19/26.0% | 1519 | 7.21/26.34/1.61 |

En las pruebas largas y predeterminadas no hubo pérdidas, fallos mayores muestreados ni esperas
FIFO ≥90 ms. Sin datos de bytes transferidos. El mayor intervalo A incluyó una espera Skinning
de 29.02 ms. Las esperas de GPU y planificación subieron ligeramente, pero bajaron la CPU del
intérprete y la media en los cuatro pares. Pasaron la reproducción limpia del SDK, tres
configuraciones de retorno con límites de pasos, 33,792 comparaciones en 1,056 entradas y CTest
3/3.

Se descartaron antes dos experimentos SIMD de movimiento de bytes e interpolación FI. La CPU de
selección de PB.Geometry bajó de 20.22 a 15.43 ms, pero la media subió en `pbbytes` (ABBA, 40
por captura, 117.45 → 120.01 ms; cinco fallos mayores muestreados en a1) y `pbwide` (BAAB, 100
por captura, 120.62 → 122.29 ms). Se conservaron las 99 pruebas PB adicionales. WWS 01039000
(`geo39`, ABBA, 40 por captura) apenas cambió la CPU de la tarea (6.76 → 6.68 ms) y aumentó la
media de 118.62 a 119.19 ms. Ambas tareas conservaron sus implementaciones.

## SIMD para WWS 011CC280 (base `d2cf6a6`)

Se reutilizaron los movimientos de bytes de geometría y la interpolación entera FI en 011CC280
(`4376BE02`), con 01104A00 y Skinning activos. La traducción verificada contiene 560 rotaciones
variables y 77 operaciones FI. A: `-DK3_GFX_CC280=OFF`; B: ON. Se recompiló entre modos.
Campaña FXAA aislada, misma caché precalentada, muestreo de CPU y HDD1 temporal.
`ccbyte-a1/b2/b3/a4` (40 intervalos y 400 llamadas por prueba) redujo la CPU de la tarea de
10.00 a 9.03 ms por cuadro, pero no la media/p95/p99: 121.08/141.64/147.93 →
121.34/143.78/148.52 ms, 8.259 → 8.241 flips/s, mínimo 6.76 → 6.73. Se mantuvo b2 con esperas
de GPU de 30.16 ms y cola de hilos de 87.03 ms.

`cclong-b1/a2/a3/b4` invirtió el orden, 100 intervalos y 1,000 llamadas por prueba.
`cc280-default` quitó la opción forzada de CMake.

| Modo | Flips/s / mínimo | Media/p95/p99/máx. | CPU de la tarea | CPU/cola de hilos | FIFO total/CPU/enlace | GPU ms/ocupación | Dibujos/presentaciones total | Envío/espera GPU/NV0039 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| A | 8.013/5.85 | 124.80/154.07/159.07/178.25 | 11.58 | 757.90/54.01 | 96.49/70.77/25.32 | 20.30/24.5% | 1519/310 | 7.19/25.84/1.58 |
| B | 8.244/6.18 | 121.30/150.17/159.23/163.97 | 10.07 | 717.20/55.25 | 94.50/68.40/23.69 | 20.17/25.0% | 1520/316 | 7.28/26.02/1.55 |
| Por defecto | 8.446/6.67 | 118.40/146.27/149.14/149.99 | 10.07 | 706.42/44.36 | 93.30/67.92/22.08 | 20.17/25.6% | 1521/157 | 7.11/25.71/1.53 |

Dibujos por intervalo y presentaciones totales. Esperas de geometría identificadas: 217/236 A,
192/204 B, 100/105 por defecto. El peor intervalo A incluyó 57.21 ms de espera Skinning. Sin
pérdidas, fallos mayores muestreados ni esperas ≥90 ms. Sin datos de volumen transferido. La
CPU de la tarea bajó en los cuatro pares. La mejora global varió, el p99 largo apenas cambió y
aumentaron ligeramente la cola y las esperas de GPU. Se activó en el 5600G por el ahorro local
repetible.

Se regeneró y verificó la huella anterior al hook. CTest 3/3. Las pruebas diferenciales aplican
los cambios a ambos módulos de geometría: 30,624 comparaciones en 957 entradas, 33 de 011CC280.
Otra prueba confirmó un millón de vectores FI, ROTQBY, SHLQBY y ROTQMBY contra el SDK con todos
los desplazamientos del byte bajo. La rutina 5CB8 tiene bifurcaciones y queda fuera de las
pruebas de funciones hoja. Requiere comparar estados en llamadas y retornos.

## Movimiento de bytes en geometría (base `2d39b49`)

Con las conversiones Skinning activas, se habilitaron los auxiliares SIMD solo en WWS 01104A00,
con 2,310 rotaciones variables de bytes. `-DK3_GFX_BYTES=OFF` recupera la referencia. Se
regeneró el módulo desde la entrada verificada, se comprobó la huella y se aplicó el hook.
`tests/test_gfx_lifts.py` aplica los cambios solo a las funciones hoja afectadas tras ejecutar
el intérprete: 30,624 comparaciones en 957 funciones. CTest 3/3.

Campaña FXAA aislada, misma caché precalentada y muestreo de CPU. `gfxbytes-a1/b2/b3/a4` (40
por captura): 8.260 → 8.280 flips/s, media/p95/p99 121.07/139.22/149.02 → 120.78/143.92/146.44
ms, mínimo 6.71 → 6.83. La CPU de la tarea bajó de 15.93 a 11.94 ms, pero subió el p95.
`gfxlong-b1/a2/a3/b4` invirtió el orden (100 intervalos y 400 llamadas por ejecución).

| Modo | Flips/s / mínimo | Media/p95/p99/máx. ms | CPU de la tarea / cola asociada | CPU/cola de hilos | FIFO total/CPU/enlace | GPU ms/ocupación | Dibujos | Envío/espera GPU/NV0039 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| A | 7.892/5.48 | 126.71/155.29/167.11/183.48 | 18.73/5.34 | 747.87/58.97 | 98.16/71.74/25.48 | 20.22/24.2% | 1520 | 7.21/26.36/1.63 |
| B | 8.108/6.12 | 123.33/148.89/157.30/168.78 | 13.37/4.55 | 735.23/49.26 | 95.85/70.20/24.42 | 20.08/24.6% | 1520 | 7.15/25.71/1.54 |
| `gfxbytes-default` (100) | 8.099/5.81 | 123.48/148.99/160.05/172.09 | 13.60/4.61 | 731.83/53.72 | 94.83/69.36/25.40 | 20.07/24.7% | 1521 | 7.12/25.69/1.49 |

Esperas identificadas: 210/223 A, 189/207 B y 100/110 sin forzar la opción. Sin fallos mayores
muestreados, pérdidas ni esperas ≥90 ms. Sin datos de bytes transferidos. La CPU bajó en los
cuatro pares. Se activó para geometría nativa en el 5600G. La mayor pausa del control afecta la
comparación de extremos. No sumar mejoras de series independientes.

## Conversiones de Skinning (base `160d992`)

En Linux, `PS3_K3_SKIN_CONVERT=0` conserva el bucle SIMD original. Con geometría nativa, 5868
usa conversiones con y sin signo redondeadas hacia cero y una conversión Q31 con saturación. Se
mantiene la selección y publicación de tareas. Se descartó una especialización de difusión que
mejoró 53F8 pero ralentizó 5868 (unos 34 → 37 µs). Solo conversiones en 5868: ocho estados
privados, 200 llamadas cronometradas por estado y dos series ABBA, 34.23 → 28.17 µs.
Coincidieron todos los bytes GPR/LS. `tests/test_blurs.py k3_wws_skinning` superó 3 millones de
conversiones y 2,048 comprobaciones de estado completo. CTest 3/3.

Campaña FXAA aislada con caché precalentada y muestras de CPU. `skinq-a1/b2/b3/a4` (40 por
captura): 8.306 → 8.400 flips/s, 120.40/140.23/147.31 → 119.05/138.47/140.54 ms, mínimo 6.79 →
7.12. CPU de Skinning 23.15 → 21.79 ms. La media del primer par empeoró 0.33 ms.
`skinfull-b1/a2/a3/b4` invirtió el orden con 100 intervalos por prueba. La tabla incluye ambos
pares.

| Modo | Flips/s / mínimo | Media/p95/p99/máx. ms | Skinning llamadas / CPU ms por cuadro | CPU/cola de hilos | FIFO total/CPU/enlace | GPU ms/ocupación | Dibujos | Envío/espera GPU/NV0039 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| A | 8.128/6.02 | 123.04/147.16/161.59/166.57 | 42,517 / 34.60 | 747.55/52.57 | 95.66/69.70/24.26 | 20.26/24.9% | 1521 | 7.17/25.92/1.54 |
| B | 8.197/6.36 | 122.00/147.97/154.01/159.90 | 42,514 / 32.68 | 727.82/50.13 | 95.58/69.97/23.52 | 20.17/25.0% | 1522 | 7.19/25.80/1.54 |
| `skin-default` (100) | 8.111/6.41 | 123.29/149.05/155.84/156.00 | 21,260 / 31.92 | 727.65/47.52 | 94.01/68.83/25.69 | 20.04/24.6% | 1519 | 7.04/25.50/1.49 |

La CPU de Skinning bajó en todos los pares y sin forzar la opción. La diferencia global fue
menos consistente y subió el p95 largo. Sin pérdidas, fallos mayores muestreados ni esperas ≥90
ms. Sin volumen de transferencias. Siguiente paso: permutaciones de bytes en WWS 01104A00.

## Cola y reactivación de geometría (base `d55e5c4`)

`profiling/geometry_dependency.py` cruza los tramos previos a PB y en cola con la ejecución
medida en los hilos productor y receptor. Separa PUT de la latencia de reactivación posterior.
El tiempo simultáneo de otros hilos no se suma al cuadro. Se rechazan tramos superpuestos en un
mismo hilo para evitar doble conteo. El tiempo no cubierto puede incluir tareas sin
instrumentación, planificación o sincronización.

Campaña aislada FXAA, muestreo de CPU, misma caché precalentada y HDD1 temporal. A
predeterminado, B un cambio. Cada serie breve agrupa 80 intervalos por modo (40 por captura,
p99 igual al máximo por captura); `geomlong`, 200 por modo. Sufijos `-a1/-b2/-b3/-a4` o
`-b1/-a2/-a3/-b4`.

| Serie / orden | Flips/s A → B | Media/p95/p99 ms A → B | Mínimo A → B | Hilos CPU A → B ms | Enlace A → B ms |
| --- | --- | --- | --- | --- | --- |
| wwsmgr ABBA | 8.421 → 8.260 | 118.75/138.41/143.28 → 121.07/138.38/142.02 | 6.98 → 7.04 | 702.35 → 712.92 | 26.19 → 28.19 |
| geomwake BAAB | 8.024 → 8.128 | 124.62/145.89/150.00 → 123.04/142.45/150.87 | 6.67 → 6.63 | 757.47 → 728.61 | 28.02 → 27.22 |
| geomlong ABBA | 7.995 → 7.953 | 125.08/149.94/157.83 → 125.74/153.42/159.35 | 6.07 → 6.20 | 740.49 → 742.97 | 26.94 → 26.67 |
| wws120 ABBA | 8.368 → 8.297 | 119.50/137.74/145.29 → 120.53/138.50/151.38 | 6.88 → 6.61 | 717.39 → 719.58 | 28.16 → 26.57 |
| fxeb BAAB | 8.419 → 8.277 | 118.77/135.71/144.53 → 120.81/139.17/152.48 | 6.92 → 6.56 | 703.69 → 726.56 | 26.53 → 26.83 |

Se retiraron los cuatro candidatos. Especializar `pm_wwsjob`, `01204800` y `0117EB00` para Zen
3 no mejoró los cuadros completos. El último redujo la CPU de 12.35 a 9.70 ms pero perdió ambos
pares, igual que en la prueba MLAA. La reactivación selectiva solo señalaba la dirección
detenida coincidente tras un PUT de geometría exitoso. En `geomlong` la reactivación bajó de
2.24 a 0.09 ms, pero las esperas de geometría subieron de 233 a 264 (214 → 245 identificadas) y
la cola asociada de 5.86 a 7.09 ms. Máximo 168.29 → 163.20 ms. FIFO total/CPU 95.25/70.04 →
95.57/70.09, envío/espera GPU/NV0039 7.13/25.54/1.48 → 7.12/25.61/1.55 ms, GPU 20.03/24.3% →
20.02/24.2%, 1521 dibujos en ambos. Sin volumen transferido. En los controles, 4.61 de 5.86 ms
de cola coincidieron con trabajo del receptor, principalmente Skinning (1.64) y 01104A00
(1.19). Investigar esas tareas antes de considerar la cola tiempo ocioso.

Se recompilaron los valores originales. CTest 3/3. `tests/test_gfx_lifts.py` incluye 01204800:
30,624 comparaciones de 957 funciones hoja con instrucciones SPU. `wws-recovery` (40): 8.402
flips/s, 119.02/132.64/156.93 ms, mínimo 6.37, FIFO total/CPU/enlace 90.25/61.97/25.66,
CPU/cola 694.90/62.34, envío/espera GPU/NV0039 6.82/28.17/1.72 ms, GPU 20.95 ms/23.8%, 1,302
dibujos. Sin muestras de fallos mayores, pérdidas ni esperas ≥90 ms en estas series.

## Productor PB.Geometry (base `09527dc`)

`python3 profiling/geometry_dependency.py 100 build/captures/pbg-default` divide las esperas de
enlace identificadas en la selección PB y la publicación del descriptor. El evento 31 abarca
hasta la siguiente selección; el 32 mide solo la tarea. Se requiere un intervalo que cubra al
hilo que encola. Las capturas antiguas sin tiempos PB muestran tiempo sin resolver. El primer
análisis de `pbg-a1` buscaba el evento 32 y se corrigió sin repetir la ejecución. El escritor
final no siempre causa toda la espera.

`-DK3_ZEN3_PB=OFF` (A) frente a `ON` (B), cambiando solo el destino del compilador para el
productor. Se conservaron los auxiliares AVX2 y la contracción de coma flotante desactivada.
Campaña aislada FXAA, muestreo de CPU, HDD1 temporal y misma caché precalentada.
`pbg-a1/b1/b2/a2` (40 por captura): 8.212 → 8.478 flips/s, media/p95/p99 121.78/137.19/142.33 →
117.95/134.85/146.51 ms, mínimo 7.03 → 6.83. Cada p99 era un máximo. BAAB largo
(`pbg-b3/a3/a4/b4`, 100 por captura) cubrió más dibujos. Comparar solo dentro de la serie.

| Modo | Flips/s / mínimo | Media/p95/p99/máx. ms | FIFO total/CPU/enlace | CPU/cola de hilos | GPU ms/ocupación | Dibujos | Envío/espera GPU/NV0039 | Presentaciones |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| A | 7.960/6.03 | 125.63/149.87/159.59/166.49 | 96.75/71.06/25.81 | 743.04/51.37 | 20.10/24.3% | 1521 | 7.18/25.73/1.63 | 315 |
| B | 8.103/6.49 | 123.41/146.65/150.88/157.20 | 95.99/69.58/24.44 | 734.67/56.57 | 20.19/24.7% | 1522 | 7.29/26.12/1.65 | 312 |
| Por defecto, 100 | 8.169/6.25 | 122.42/151.96/158.22/159.93 | 94.35/68.33/24.64 | 721.91/51.61 | 20.06/24.7% | 1519 | 7.17/25.99/1.62 | 165 |

Se identificaron 203/213 esperas de geometría en A y 196/202 en B. Productor/cola/tarea final
10.41/5.63/0.18 → 9.70/5.32/0.15 ms por cuadro. CPU de selección PB 21.29 → 20.55 ms por
intervalo completo. Subieron la cola y la espera de GPU. Mejoraron las cuatro medias pero
variaron los extremos. Sin pérdidas, muestras de fallos mayores ni esperas ≥90 ms. Coincidieron
todos los bytes GPR y LS de 1,721 fragmentos lineales con 32 estados aleatorios cada uno. No
cubre canales, flujo de control ni equivalencia visual completa. CTest 3/3. Se activó en
geometría nativa del 5600G. `pbg-default` quitó la opción forzada. Aislar la demora previa a la
selección y la acumulación en cola sin cambiar el orden de publicación.

Las mediciones interactivas cuentan presentaciones del sistema, incluidas las repetidas. Las
tablas sin ventana cuentan **flips decodificados de RSX** en Vulkan instrumentado sobre el
[equipo de pruebas](../README.md#equipo-de-pruebas). No miden latencia de X11, refrescos del
monitor ni entradas del jugador. Las diferencias entre observaciones individuales no
representan márgenes de error.

## Campaña interactiva y Botzone

### Campaña en ventana, nivel 6i (`ee5853a`)

Ejecutá `PS3_K3_HUD_TRACE=1 ./scripts/native.sh 6i >build/window-6i.log 2>&1`. Equipo: Ryzen 5
5600G con Vega integrada, RADV, Vulkan a 1280×720, FXAA, DoF al 100 %, geometría y
posprocesamiento Zen 3, `K3_POST_COMPUTE=ON`, fibras protegidas y vista sin videos. Los 11,104
registros de shaders se recuperaron de la caché en disco. La medición empieza en la primera
marca del panel después de que el jugador confirma el control del personaje y termina en la
primera presentación al alcanzar 60 segundos. Se excluye el intervalo que terminó en la marca
inicial porque comenzó antes de la muestra.

| Captura | Intervalos | Duración | FPS de presentación | Media / p95 / p99 (ms) | Mínimo del 1 % | Máximo (ms) | Más de 250 ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `window-6i` | 1,205 | 60.014 s | 20.08 | 49.80 / 100.88 / 108.58 | 5.17 FPS | 1148.15 | 1 |

La suma de intervalos coincidió con la diferencia del reloj monotónico con un error inferior a
0.01 ms. Los 13 intervalos más lentos incluyen la pausa que terminó a los 4.82 segundos. El
reloj registró 1,146 ms en presentación, con 0.81 ms de CPU del hilo de presentación y sin
fallos mayores. Esto localiza la demora sin identificar su causa. La pausa de campaña de 4.22 s
de 6h no se repitió en este minuto. No se midieron imágenes únicas, pasos de simulación ni
Botzone. Ver las [comparaciones por perfil](native-renderer.md) para pruebas sin ventana y
rutinas aisladas.

### Muestras históricas

Ambas usaron la misma compilación (`301824c` con el registro del panel de `1402963`), control
manual, vista sin videos, Vulkan en ventana a 1280×720, DoF al 100 % y fibras protegidas. Se
midió desde la confirmación del control hasta la primera presentación tras 60 segundos. Se
incluyó completo el último intervalo de campaña de 1.90 s.

| Captura | Intervalos | Duración | FPS de presentación | Media / p95 / p99 (ms) | Mínimo del 1 % | Máximo (ms) | Más de 250 ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `campaign-live` | 704 | 61.004 s | 11.54 | 86.65 / 168.61 / 220.44 | 2.06 FPS | 1902.21 | 4 |
| `bot-live` | 630 | 60.064 s | 10.49 | 95.34 / 207.43 / 370.29 | 1.66 FPS | 927.11 | 16 |

Ejecutá
`PS3_K3_HUD_TRACE=1 PS3_K3_GUARD_FIBERS=1 ./scripts/run.sh .local/no-video 2>build/hud.log`. Al
redirigir stderr, el lanzador registra las presentaciones por defecto. F3 oculta el panel sin
cortar la traza. `PS3_K3_HUD_TRACE=0` desactiva el registro y `PS3_VERBOSE=1` añade esperas
individuales y mensajes repetidos del manejador GCM.

Seleccioná intervalos consecutivos `[hud]` durante la partida con el tiempo monotónico `t` en
segundos y `ms` desde la llamada anterior. Verificá huecos y cambios de DoF. Dividí la cantidad
de intervalos por la duración total en segundos. Usá percentiles por rango más próximo e
invertí la media en segundos del 1 % más lento, redondeando la cantidad hacia arriba (ocho en
campaña y siete en Botzone).

Son presentaciones del sistema, no flips únicos ni barridos de pantalla. El registro puede
añadir trabajo. En esas muestras no se midieron etapas CPU, GPU ni FIFO. Los informes
anteriores de unos 5.5 FPS en campaña y un pico de 15 FPS en Botzone no siguieron este
protocolo.

## Cómo reproducir una captura

Usá una vista sin videos independiente y una copia de HDD0 que llegue a campaña con los menús
esperados. Una partida nueva, otro idioma, un aviso o distintos tiempos de carga pueden
invalidar la ruta. No se distribuyen partidas ni cachés de shaders.

```sh
python3 tools/disc_view.py "$DISC" .local/qa/disc
cp -a /path/to/private-hdd0-template .local/qa/hdd0
python3 profiling/campaign.py build/captures/cold --qa .local/qa --cold -n 40
python3 profiling/campaign.py build/captures/warm --qa .local/qa \
    --prime build/captures/cold/spirv -n 40
python3 profiling/campaign_table.py build/captures/cold build/captures/warm
```

Elegí un nombre nuevo para cada captura. El script copia HDD0, crea un HDD1 aislado y fuerza
Vulkan sin ventana. `--tmp-hdd1` usa `/dev/shm`. Las entradas programadas del mando se limitan
a estas pruebas. `--cold` inicia vacías las cachés de shaders de la aplicación y Mesa y
desactiva la precarga, pero no vacía la caché del sistema. En caliente usá el mismo directorio
`--prime` con datos, configuración, escena y plantilla de disco. Se registran el modo, la
identidad del binario y la traza.

`--cpu` solicita muestras por hilo mediante `perf_event_open` y direcciones de fallos de página
mayores. Depende de los permisos de Linux. `K3_SAMPLE_TEXT=1` registra también mapeos
ejecutables que adquirieron páginas presentes. Son candidatas, no prueba de ejecución ni E/S.
Resolvé símbolos solo con el ejecutable de la captura. `profiling/vk_sync.py`,
`campaign_brief.py` y `worker_window.py` reciben el número de intervalos seguido de los
directorios de captura.

En campaña se empieza con el primer flip posterior a la octava transferencia NV0039. Botzone
también espera el despliegue. N+1 flips distintos producen N intervalos. El sistema de pruebas
termina el proceso tras escribir la traza; no es una salida normal. Descartá trazas incompletas
o rutas inesperadas. Conservá las pausas. Con 40 o 100 intervalos, el mínimo del 1 % representa
**una sola muestra**. Empezá con 40 y repetí los cambios prometedores con 100 o más.

## Botzone sin conexión y empaquetado de profundidad

Ejecutá
`python3 profiling/campaign.py build/captures/bots --qa .local/qa --botzone --tmp-hdd1 --cpu -n 100`
con el perfil preparado. Verificá `route.ppm` a mano: Autopista Corinto, Zona de guerra, ocho
bots Recluta y despliegue antes de la ventana de traza a los 175 s. Las confirmaciones de
botones no prueban el despliegue. Varían la aparición y los objetivos.

Al comparar `PS3_RSX_VECTOR_Z16=0` con AVX2, ahora activo en CPU compatibles, el empaquetado
bajó de 4.290 a 1.992 ms en Botzone y de 7.049 a 3.764 ms en campaña (100 intervalos cada uno).
Botzone pasó de 135.63/161.32/170.14 a 133.60/148.32/152.03 ms, con distintos dibujos (1004
frente a 1098). Otra prueba AVX2 de 40 intervalos incluyó uno de 638.68 ms. Campaña pasó de
139.35/166.80/180.95 a 136.70/160.84/165.09 ms. La conversión vectorial coincidió con la
escalar en 2,068,480 píxeles.

## Verificación completa de texturas

Con libxxhash, el motor usa XXH3-64 para detectar cambios en la textura completa en memoria.
`PS3_RSX_XXH3=0` selecciona FNV por palabras. Se conservan la verificación parcial, la
frecuencia, los rangos y las reglas de carga. Ocho casos Vulkan coincidieron byte por byte en
frío y en caliente. Pruebas sin ventana con caché precalentada, 100 intervalos por captura y
cero eventos perdidos:

| Ruta / hash | MiB verificados/cuadro | Verificación (ms) | Media/p95/p99 ms | RSX flips/s | Mínimo del 1 % | Dibujos/cuadro |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Campaña FNV | 43.89 | 6.129 | 136.02/162.64/170.37 | 7.352 | 5.79 | 1522.0 |
| Campaña XXH3 | 43.89 | 3.705 | 134.61/160.97/167.46 | 7.429 | 5.83 | 1520.7 |
| Botzone XXH3 | 48.37 | 3.969 | 143.63/163.61/167.08 | 6.962 | 5.74 | 1886.6 |
| Botzone FNV | 41.80 | 5.868 | 128.05/147.49/161.58 | 7.809 | 5.94 | 924.5 |

En Botzone cambiaron los objetivos y las vistas. Solo resulta comparable el costo por MiB. El
primer intento FNV llegó al despliegue pero no registró flips. La tabla usa la repetición.

## Profundidad mapeada con empaquetado Z16

`f9b9c93`, campaña precalentada, 100 intervalos por ejecución con muestreo de CPU. Se evaluó si
empaquetar desde memoria Vulkan mapeada ahorraba una copia en la ruta crítica.
`PS3_RSX_MAPPED_DEPTH=0` (A) frente a `1` (B); 25.69 MiB leídos y 16.36 MiB empaquetados por
intervalo.

| Captura | Lectura / empaquetado | Media / p95 / p99 | Flips/s / Mínimo del 1 % | FIFO CPU / espera de enlace | Comandos GPU |
| --- | ---: | ---: | ---: | ---: | ---: |
| depth-map-a1 | 6.27 / 3.79 | 136.68 / 159.43 / 174.46 | 7.316 / 5.59 | 72.65 / 32.50 | 20.26 |
| depth-map-b1 | 3.22 / 4.16 | 145.01 / 198.23 / 220.05 | 6.896 / 4.38 | 73.32 / 34.89 | 20.56 |
| depth-map-b2 | 2.91 / 3.87 | 136.22 / 161.34 / 175.97 | 7.341 / 5.58 | 70.85 / 34.98 | 19.81 |
| depth-map-a2 | 6.18 / 3.74 | 136.57 / 161.49 / 169.54 | 7.322 / 5.68 | 72.50 / 32.59 | 20.28 |

Los ocho casos Vulkan coincidieron en frío y en caliente. Sin pérdidas. Aunque la lectura fue
más rápida, en ambos pares aumentó la espera de enlace y en el primero empeoraron los
intervalos lentos. Se dejó desactivado. Investigar la ejecución SPU antes de atribuir el
intervalo a esa copia.

## Optimización del intérprete y lectura vectorial

Misma configuración `f9b9c93`, sin profundidad mapeada. Cada serie empieza con la última
referencia anterior. Todas cubren 100 intervalos de campaña precalentada con muestras de CPU y
sin pérdidas.

Primero se cambió solo `spu_interp.c` de SSE4.1 a `-march=znver3`, sin contracción de coma
flotante. Coincidieron 2,097,152 pares de operandos y 40,448 pares de instrucciones. Pasaron
las pruebas de transferencia de control. La CPU acumulada estimada del intérprete subió en
ambos pares. Se retiró el experimento manteniendo las opciones Zen 3 de posprocesamiento y
geometría.

| Captura | CPU del intérprete ms | Media / p95 / p99 ms | Flips/s / Mínimo del 1 % |
| --- | ---: | ---: | ---: |
| depth-map-a2 | 131.06 | 136.57 / 161.49 / 169.54 | 7.322 / 5.68 |
| zen-interp-b1 | 145.02 | 137.12 / 163.10 / 178.41 | 7.293 / 5.38 |
| zen-interp-b2 | 146.64 | 136.99 / 163.33 / 167.24 | 7.300 / 5.73 |
| zen-interp-a2 | 129.65 | 137.09 / 161.94 / 168.13 | 7.295 / 5.63 |

`PS3_RSX_VECTOR_READBACK=1` (B) activa el empaquetado Z24S8 AVX2 de doble precisión del SDK y
la conversión directa de filas ARGB completas. `0` (A) restaura Z24S8 escalar y conversión de
color en el mismo búfer seguida de copia. Z16 siguió activo. Se empaquetaron 16.36 MiB por
intervalo en campaña.

| Captura | Empaquetado (ms) | Media / p95 / p99 ms | Flips/s / Mínimo del 1 % | FIFO CPU / espera de enlace ms | Comando GPU ms |
| --- | ---: | ---: | ---: | ---: | ---: |
| zen-interp-a2 | 3.812 | 137.09 / 161.94 / 168.13 | 7.295 / 5.63 | 72.76 / 32.96 | 20.16 |
| vec-rb-b1 | 2.295 | 134.94 / 159.10 / 168.28 | 7.411 / 5.68 | 70.36 / 34.06 | 20.03 |
| vec-rb-b2 | 2.223 | 137.16 / 163.53 / 166.45 | 7.291 / 5.73 | 72.00 / 34.78 | 19.86 |
| vec-rb-a2 | 3.829 | 137.87 / 161.14 / 170.64 | 7.253 / 5.80 | 72.45 / 34.75 | 20.07 |
| vec-rb-default | 2.285 | 136.35 / 162.29 / 166.88 | 7.334 / 5.69 | 67.32 / 38.96 | 19.79 |

Se activó en equipos AVX2: mejoraron el empaquetado y la media en ambos pares, con resultados
mixtos en los extremos. Ocho escenas Vulkan coincidieron byte por byte en frío y en caliente.
CTest `readback` compara ambos formatos de profundidad y la conversión de color para anchos de
1 a 1280, incluidos destinos desalineados y protecciones al final del búfer.

`vec-rb-bot` confirmó el despliegue en Botzone. 100 intervalos: 6.511 flips/s,
153.58/166.94/171.71 ms, mínimo 5.73, 1,579.2 dibujos, 1.394 ms para empaquetar 10.33 MiB, CPU
FIFO 50.93 ms, espera de enlace 86.39 ms y comandos GPU 10.53 ms. Sin un control con la misma
aparición no se deduce una mejora. Investigar los 42.11 ms de espera sin atribuir antes de
seguir ajustando el intérprete.

## Atribución de enlaces en Botzone y despacho SPU

En `86187c0`, `bot-pub-watch` añadió `PPU_WWATCH=11800000`, `PPU_WWATCH_LEN=0x300000`,
`PPU_WWATCH_MAX=2` y `PS3_FTRACE_MEMORY=11800000:11b00000` a la ruta precalentada de Botzone de
100 intervalos con muestreo de CPU.
`python3 profiling/fifo_parks.py 100 build/captures/bot-pub-watch` correlaciona esperas sin
etiqueta SPU con intentos únicos de escritura de continuación en la misma dirección desde LR
`5DE04`. Coincidieron 95/99, equivalentes a 14.350 de 15.407 ms por intervalo. Las otras cuatro
direcciones estaban fuera del rango vigilado. Mediana entre intento y reanudación: 1.969 ms
(suma de 1.797 ms por intervalo). Un intento no prueba que se completara la escritura. Esto no
atribuye retroactivamente los 42.11 ms de `vec-rb-bot`. Mantener planificación y barreras FIFO.
Diagnóstico: 6.987 flips/s, 143.12/157.10/160.86 ms y mínimo 5.81. No comparar con pruebas sin
instrumentación.

El mismo perfil atribuyó 18.12 ms de CPU acumulada por intervalo a `spu_task_launch_check`. Se
probó `K3_OPT_SPU_DRAIN` por separado: `spu_drain.c` y `spu_lockstep.c` con `-O2` (B) frente al
tipo de compilación vacío (A). Sin lotes Vulkan adicionales ni vigilancia de memoria. Misma
campaña sin videos, caché precalentada, HDD0 copiado, HDD1 en tmpfs y `--cpu -n 100`.

| Captura | Comprobación de inicio CPU ms | Media / p95 / p99 ms | Flips/s / Mínimo del 1 % | FIFO CPU / enlace (ms) | Comandos GPU ms | Dibujos |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| drain-a1 | 18.45 | 135.18 / 159.55 / 176.29 | 7.398 / 5.44 | 68.91 / 35.69 | 20.09 | 1521.1 |
| drain-b1 | 11.31 | 132.84 / 154.20 / 163.81 | 7.528 / 6.05 | 69.26 / 32.48 | 19.92 | 1520.7 |
| drain-b2 | 11.08 | 133.21 / 157.94 / 162.65 | 7.507 / 5.95 | 68.38 / 34.50 | 20.06 | 1521.2 |
| drain-a2 | 18.13 | 136.44 / 162.94 / 175.76 | 7.329 / 5.67 | 69.01 / 36.80 | 20.10 | 1519.5 |
| drain-default | 11.02 | 132.18 / 156.97 / 162.57 | 7.565 / 5.76 | 68.34 / 33.46 | 20.06 | 1519.3 |
| drain-bot | 10.80 | 142.37 / 164.30 / 174.95 | 7.024 / 5.52 | 58.59 / 64.49 | 13.03 | 1864.8 |

Se activó por defecto al mejorar media y extremos en ambos pares de campaña. La CPU suma los
hilos. En seis capturas no hubo pérdidas, fallos mayores ni esperas FIFO ≥90 ms. CTest 3/3 y 32
casos de transferencia de control del SDK con `-O2`. Las últimas dos pruebas usaron el valor
predeterminado tras quitar la opción de caché. Botzone solo confirmó el despliegue porque
cambió el objetivo. El intérprete aún consumía 231.75 ms de CPU acumulada por intervalo.
Identificar las imágenes interpretadas más costosas antes de traducir más tareas.

## Tareas nativas de escena tras optimizar el vaciado SPU

En `909467f`, `interp-bot-inventory` (100 intervalos de Botzone, `SPU_INTERP_STATS=1`)
identificó KdTree y WWS 01191700. Los 1,402 y 319 bloques muestreados respectivamente
coincidieron con el ELF local. Son páginas frecuentes, no cuotas de CPU. Pasaron 22,176
comparaciones de 693 funciones hoja, sin verificar escenas completas.

Campaña aislada con caché precalentada, `--prime build/bot-nav/spirv --tmp-hdd1 --cpu`, sin
estadísticas del intérprete. `kd-` solo varió `PS3_K3_KDTREE` (A=0, B=1); `wws16-` solo
`PS3_K3_GFX_LIFTS` (A=263, B=279). Ambas usaron a1/b1/b2/a2 con 100 intervalos por ejecución.
KdTree añadió b3/a3/a4/b4 con 150. Agrupar intervalos sin filtrar por variante, incluidos los
atípicos:

```sh
python3 profiling/campaign_table.py --pool build/captures/kd-a[1-4]
python3 profiling/campaign_table.py --pool build/captures/kd-b[1-4]
```

Igualar rutas y duración de las ventanas. La tabla indica tiempos por etapa y ejecución. La
agrupación lee también `frame.ftrace` o su archivo `.zst` (requiere `zstd`). Sin pérdidas de
traza ni CPU ni esperas FIFO ≥90 ms en campaña. Sin datos de volumen transferido.

| Variante | N | Flips/s | Media / p95 / p99 / máx. ms | Mínimo del 1 % |
| --- | ---: | ---: | ---: | ---: |
| kd-a | 500 | 7.595 | 131.66 / 158.66 / 169.71 / 176.83 | 5.81 |
| kd-b | 500 | 7.712 | 129.66 / 154.42 / 170.33 / 199.29 | 5.57 |
| wws16-a | 200 | 7.540 | 132.63 / 157.22 / 166.14 / 173.09 | 5.85 |
| wws16-b | 200 | 7.549 | 132.47 / 158.85 / 164.18 / 169.84 | 5.91 |

KdTree mejoró las cuatro medias, con 1,756/1,756 ejecuciones nativas medidas. El peor intervalo
(`kd-b4` n.º 59) coincidió con 13 fallos mayores, incluidos mapeos RADV, sin espera de enlace
registrada. En `kd-b1` también empeoraron los extremos sin fallos mayores. En Botzone,
`kd-bot-b1` y después `kd-bot-a1` ejecutaron 800 tareas cada uno en 100 intervalos. CPU del
intérprete 233.24 → 161.74 ms por intervalo, más 24.45 ms de CPU nativa. Las medias de 148.42
frente a 136.06 ms incluyen dos esperas de referencia de 520 y 365 ms. No se deduce una mejora
sostenida.

WWS 01191700 redujo la CPU acumulada del intérprete de 130.58 a 110.33 ms con aproximadamente
una tarea por intervalo, pero subió el p95 en ambos pares. En esta fase se mantuvieron ambas
tareas opcionales. Investigar las esperas de `Gfx.Post.Unlock` en los intervalos lentos de
campaña por separado de la residencia del controlador.

## Costo de los hilos y desplazamiento de esperas

Desde `0f28c2d` se reevaluaron cambios que reducen CPU incluso sin aumentar el rendimiento
global. `host_stalls.py` suma el tiempo de ejecución y la demora de planificación de Linux
schedstat para los hilos del juego entre flips y prorratea los extremos. Puede omitir tareas
breves. Ninguna suma equivale al tiempo transcurrido. `campaign_table.py` muestra ambos valores
o `-` en registros antiguos.

Campaña aislada precalentada,
`--qa .local/qa --prime build/bot-nav/spirv --tmp-hdd1 --cpu -n 150`, captura en tmpfs. Cada
prefijo `eff-` usó a1/b1/b2/a2 salvo `bundle` (b1/a1/a2/b2). `tree` añadió b3/a3/a4/b4. Ejecutá
`python3 profiling/campaign_table.py --pool build/captures/eff-bundle-a[12]` y repetí con
`b[12]`. Percentiles agrupados.

| Prefijo | CPU/cola | Unlock | FIFO total/CPU/enlace | Envío/espera GPU/NV0039 | GPU / dibujos | Media/p95/p99/máx. | Flips/s / mínimo |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| tree-a | 779.64/47.29 | 31.12 | 90.94/66.99/36.50 | 6.63/24.15/1.45 | 18.47/1425 | 131.38/157.72/174.01/188.51 | 7.611/5.63 |
| tree-b | 773.69/48.81 | 29.65 | 91.66/67.59/35.20 | 6.70/24.25/1.43 | 18.59/1422 | 130.59/156.50/167.01/185.16 | 7.657/5.73 |
| poll-a | 773.40/43.97 | 30.77 | 91.04/67.20/35.45 | 6.66/24.10/1.45 | 18.51/1425 | 130.66/156.89/165.78/172.50 | 7.654/5.86 |
| poll-b | 815.08/48.08 | 31.61 | 92.33/68.44/36.60 | 6.74/24.05/1.50 | 18.49/1425 | 132.96/156.53/162.78/179.07 | 7.521/5.75 |
| up-a | 767.30/43.86 | 28.69 | 91.34/67.74/35.06 | 6.62/23.84/1.30 | 18.48/1426 | 130.19/156.82/168.91/173.28 | 7.681/5.82 |
| up-b | 763.88/44.43 | 28.49 | 90.70/67.24/34.95 | 6.64/23.73/1.29 | 18.37/1425 | 129.46/156.59/165.87/174.46 | 7.725/5.85 |
| wws-a | 787.87/44.34 | 29.13 | 90.81/67.46/36.64 | 6.51/23.54/1.31 | 18.36/1424 | 131.27/160.12/166.16/178.06 | 7.618/5.71 |
| wws-b | 769.54/45.97 | 28.25 | 90.53/66.90/36.14 | 6.57/23.83/1.27 | 18.45/1426 | 130.54/156.70/164.36/183.50 | 7.660/5.84 |
| bundle-a | 814.70/48.05 | 31.39 | 90.93/67.43/38.31 | 6.56/23.68/1.27 | 18.33/1424 | 133.24/161.25/170.06/174.46 | 7.505/5.78 |
| bundle-b | 777.36/43.77 | 29.29 | 90.57/67.25/36.53 | 6.59/23.63/1.33 | 18.42/1425 | 130.97/161.46/168.38/178.73 | 7.635/5.76 |

- `tree`: activar `PS3_K3_KDTREE` en Linux. La CPU bajó en tres de cuatro pares y en los cuatro anteriores `kd`. Se incluyó b1, que consumió 820.24 ms de CPU y perdió rendimiento. `poll` comparó aparte `PS3_SPU_LOCK_POLL=1` con 0 sobre la configuración previa. Se descartó.
- `up`: activar `PS3_K3_UPSAMPLE_FIXED` junto con KdTree. Con 26,850 tareas por ejecución, la CPU de Upsample pasó de 12.09/11.88 a 10.96/10.96. Se verificaron 6,144 comparaciones GPR/LS con selectores alterados, 16 estados capturados y 22,752 comparaciones de funciones hoja WWS. `wws` probó 279 frente a 263 sobre ambos cambios. Se mantuvo 263: subió la CPU del primer par y las esperas de GPU de ambos.
- `bundle`: ambos ajustes a 0 frente a ambos sin definir. La CPU bajó 5.95 y 68.75 ms. La referencia alta de a2 explica gran parte del ahorro agrupado. En promedio bajaron la cola, los enlaces FIFO y las esperas de GPU. Subieron el tiempo GPU 0.09 ms y NV0039 0.06 ms. Sin mejora consistente en los extremos. Sin fallos mayores en up, wws ni bundle; tree y poll tuvieron 29 y 6 respectivamente. Sin pérdidas de traza o CPU ni esperas FIFO ≥90 ms. Sin tamaños de transferencia.
- `eff-defaultbot-b1`: despliegue sin conexión verificado con ambas opciones predeterminadas, 100 intervalos a 7.350 flips/s, 136.06/156.74/163.34 ms, mínimo 5.50 y un fallo mayor. No se deduce una mejora en Botzone. Investigar la variación entre hilos antes de activar otras rutinas, especialmente `01181E80`: el nuevo análisis de `rowbuild` muestra más CPU acumulada en ambos pares pese al menor costo de la rutina.

## Mediciones seleccionadas

### Transferencia de control del intérprete SPU con cachés precalentadas

Pruebas comparables con pilas de fibras protegidas, HDD1 temporal, `PS3_RSX_VERTEX_BATCH=1`,
`PS3RECOMP_VK_REUSE_READBACK=1` y `PS3_SPU_IMAGE_CACHE=1`. Eran opciones explícitas y ahora son
predeterminadas en Linux. El valor `0` recupera cada referencia. Ambas compilaciones
decodificaron operandos al usarlos. Solo varió `K3_SPU_REJOIN_LIMIT`.

| Métrica | `warm-zen-inline` (desactivado) | `warm-zen-bound` (activado) |
| --- | ---: | ---: |
| Intervalos | 100 | 100 |
| RSX flips/s | 6.843 | 7.052 |
| Media / p95 / p99 (ms) | 146.14 / 174.59 / 180.86 | 141.80 / 164.48 / 177.11 |
| Mínimo del 1 % (flips/s) | 5.39 | 5.52 |
| FIFO total / CPU del hilo (ms) | 103.346 / 76.142 | 106.188 / 78.473 |
| Espera de enlace FIFO del juego (ms) | 39.223 | 31.672 |
| Búferes de comandos Vulkan (ms) | 20.092 | 20.240 |
| Ocupación global de la GPU | 21.6% | 22.7% |
| Dibujos por intervalo | 1,517.2 | 1,521.4 |
| Envío de CPU / espera de GPU (ms) | 7.300 / 26.879 | 7.628 / 27.715 |
| Transferencias NV0039 (ms) | 1.386 | 1.428 |
| Fin de presentación (ms) / presentaciones del sistema (total) | 0.752 / 168 | 0.807 / 175 |
| Esperas de enlace ≥90 / ≥250 / ≥1,000 ms | 0 / 0 / 0 | 0 / 0 / 0 |
| Eventos de traza / muestras de CPU perdidos | 0 / 0 | 0 / 0 |

La media mejoró 4.34 ms. La CPU acumulada muestreada de `spu_lookup` bajó de 30.14 a 11.02 ms
por intervalo. La CPU del hilo FIFO aumentó, por lo que no explica la mejora. La espera de
geometría bajó de 13.22 a 3.59 ms y la de desbloqueo del posprocesamiento subió de 25.96 a
28.09 ms.

La segunda captura dedicó 46.659 ms a texturas y copias de color, movió 25.69 MiB de
profundidad por intervalo y empleó 7.111 ms en empaquetarla para el juego. Las esperas y
transferencias se superponen con otras tareas. **No sumar estos tiempos.** Las marcas Vulkan
cubren los búferes de comandos medidos. La ocupación de GPU procede de sysfs para todo el
dispositivo, no de los shaders individuales.

### Pruebas de integración anteriores a los experimentos de posprocesamiento

| Captura | Intervalos | Flips/s | Media / p95 / p99 (ms) | Mínimo del 1 % | FIFO CPU (ms) | Dibujos/intervalo |
| --- | ---: | ---: | --- | ---: | ---: | ---: |
| `warm-visari` | 100 | 6.616 | 151.14 / 177.79 / 188.03 | 5.27 | 96.246 | 1,520.0 |
| `warm-staging` (+ reutilización de lecturas) | 100 | 6.759 | 147.95 / 178.33 / 187.27 | 5.34 | 90.027 | 1,522.6 |
| `warm-vertices` (+ vértices por lotes) | 100 | 6.932 | 144.27 / 173.96 / 181.46 | 5.39 | 77.146 | 1,517.9 |
| `warm-images` (+ caché de imágenes SPU) | 100 | 7.031 | 142.23 / 166.35 / 172.69 | 5.67 | 77.942 | 1,520.9 |
| `warm-integrated-resume` (valores predeterminados) | 100 | 7.153 | 139.80 / 162.31 / 176.99 | 5.65 | 76.180 | 1,519.7 |
| `cold-integrated` (exportación limpia) | 40 | 6.005 | 166.52 / 329.31 / 596.87 | 1.68 | 110.225 | 1,306.3 |

La reutilización redujo el procesamiento de profundidad de 10.712 a 6.001 ms. Los lotes
redujeron la preparación de vértices de 25.427 a 12.941 ms. La ejecución integrada precalentada
reutilizó 37.33 MiB de almacenamiento de lectura por intervalo. Esto no mide bytes evitados en
el bus. Las dos últimas filas en caliente usan la misma configuración; la diferencia no es otra
optimización. La prueba breve en frío solo comprueba el arranque y la entrada en campaña. Ver
el experimento posterior de [posprocesamiento](post-processing.md).

### Comparación anterior con caché vacía

| Captura | N | Flips/s | Media / p95 / p99 (ms) | Mínimo del 1 % | Dibujos/intervalo |
| --- | ---: | ---: | --- | ---: | ---: |
| `cold-gfx-reference` | 60 | 4.021 | 248.71 / 441.51 / 755.13 | 1.32 | 1,571.8 |
| `cold-gfx-default` | 60 | 4.415 | 226.52 / 428.16 / 694.60 | 1.44 | 1,569.3 |

Se combinaron tres módulos gráficos con el procesamiento por lotes y los desplazamientos de
profundidad de campo. No se aisló una técnica ni se reprodujo `warm-zen-bound` en frío.

### Experimentos breves y pausas

Dos ejecuciones de 40 intervalos con el mismo binario dieron 136.99 y 137.26 ms. La segunda
aceptó una sugerencia de precarga de 864 KiB de código. Ninguna registró fallos mayores durante
la medición, por lo que no se demostró que la precarga evitara pausas. Otras rutinas MLAA
redujeron la CPU muestreada de 19.61 a 12.86 ms, pero la media fue de 138.05 ms.

Una captura anterior incluyó un intervalo de 3,691.73 ms con 3,541.75 ms de espera de enlace
FIFO. Otras mostraron hilos bloqueados en el sistema de archivos y la carga de páginas. Mover
HDD1 a tmpfs redujo las operaciones bloqueadas sin mejorar el promedio del par de 100
intervalos (6.171 frente a 6.120 flips/s). No se conoce una causa única vinculada al
almacenamiento ni una solución universal.

Comparar dentro de pares equivalentes. Cambiar la cantidad de intervalos cambia la mezcla de
escenas: la ruta breve suele emitir unos 1,300 dibujos por intervalo frente a unos 1,520 en la
larga. Los objetivos siguen siendo 33.33 ms para 30 FPS y 16.67 ms para 60 FPS.
