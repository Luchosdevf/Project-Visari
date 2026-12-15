# Renderizador nativo — Prueba de concepto inicial (Early Proof of Concept)

## Perfiles acumulativos de uso manual (base `c749245`)

Tras recompilar en Linux, ejecutá `./scripts/native.sh 5` desde la raíz del proyecto. Por
defecto se usa `.local/no-video`; el segundo argumento opcional indica otra raíz de disco. Se
usan las partidas, los menús y el mando habituales, sin automatizar entradas ni seleccionar
puntos de control. Cerrá el juego antes de cambiar de nivel.

| Nivel | Qué añade al nivel anterior |
| --- | --- |
| 0 | Renderizador de referencia, FXAA predeterminado del lanzador e informes por lotes. |
| 1 | Transformaciones híbridas, compactación U16 y escrituras directas de estado cuando no se ejecutan comandos. Conserva la copia del estado RSX. |
| 2 | Publicación de filas de color completas de 32 bits desde la memoria de transferencia de Vulkan, sin imagen intermedia en CPU. |
| 3 | Reutilización de instantáneas sin cambios del destino de renderizado y hasta 128 ranuras de texturas retiradas dentro del límite de 64 MiB. |
| 4 | Composición directa en memoria mapeada, desenfoques por pares y bucles paralelos compatibles de movimiento y DoF. Requiere `K3_POST_COMPUTE=ON`, posprocesamiento Zen 3 y Vulkan. |
| 5 | Módulos nativos 01140F00 y 010E4380, con tablas de selectores PB si están activas. Máscara 2047. |
| 6 | Un hilo auxiliar comparte la decodificación en bloques de 256 vértices para dibujos preparados de al menos 2048 vértices y 128 KiB de salida. |
| 6b | Vuelve temporalmente al procesamiento en serie si el hilo auxiliar llega tarde o tarda en terminar. |
| 6c | Consultas de oclusión Vulkan para luces representadas por un solo cuadrilátero. |
| 6d | Una sola lectura de los descriptores de textura de fragmentos por dibujo. |
| 6e | Comprobación rápida del inicio de tareas SPU. |
| 6f | Búsqueda directa experimental de funciones SPU. |
| 6g | Espera limitada con PAUSE al disputar bloqueos de reservas. |
| 6h | Comprobaciones aritméticas agrupadas en Skinning y LightProbes. |
| 6i | Espera externa del FIFO de 2 ms después del primer flip. |
| 6k | Sobre 6i: rotaciones SIMD de LightProbes y comprobaciones agrupadas de Skinning con menos correcciones de cero. |

### Geometría 6k (base `83ecb76`)

`./scripts/native.sh 6k` activa `PS3_K3_GEOMETRY_FAST=1`. Comparar con
`./scripts/native.sh 6i`. Ambos usan el mismo intervalo de consulta del FIFO.
6k extiende las comprobaciones agrupadas a 5D48 y 5F38, compara directamente
con cero negativo y omite la corrección solo en temporales que se sobrescriben
antes de la primera escritura y cuyos usos son exclusivamente aritméticos.
LightProbes 4638 rota bytes con selectores SIMD en orden SPU.

Se descartó la consulta vectorial de la tabla de raíz recíproca: 5868 pasó
de 19.45 a 20.44 µs. En la variante final, las medianas de cuatro mediciones
por modo con ocho estados reales de Skinning fueron 19.91 → 19.05 µs para
5868. Coincidieron registros y memoria local. CTest 7/7, incluidas 7,680
comparaciones de geometría en tres modos con casos de cero con signo.

Campaña sin ventana, FXAA, 720p, HDD0 aislado, HDD1 temporal, misma caché
`build/bot-nav/spirv`, `--cpu -n 150`. Orden `visari-geom-6i1/6k2/6k3/6i4`.
Tiempos en ms por intervalo, 300 intervalos por perfil.

| Perfil | Flips/s | Media/p95/p99/máx. | Mínimo del 1 % | CPU 5868 | FIFO total/CPU/enlace | CPU/cola de hilos | GPU/ocupación | Envío/espera GPU/NV0039 | Dibujos por intervalo/presentaciones totales |
| --- | ---: | --- | ---: | ---: | --- | --- | --- | --- | --- |
| 6i | 11.240 | 88.97/107.75/113.60/120.15 | 8.45 | 7.36 | 63.27/45.71/23.14 | 540.09/42.49 | 18.15/26.9% | 3.14/16.75/1.31 | 1308/554 |
| 6k | 11.359 | 88.04/107.05/111.74/117.75 | 8.70 | 6.34 | 62.81/45.42/22.88 | 533.76/40.92 | 18.12/27.0% | 3.13/16.57/1.30 | 1308/526 |

Media por par: 89.04 → 87.88 y 88.90 → 88.20. Los percentiles agrupados
mejoraron, aunque el p95 del primer par subió de 106.56 a 107.93 y el mínimo
del 1 % del segundo bajó de 8.81 a 8.67. Cinco entradas por captura, sin
pérdidas de traza ni CPU, muestras de fallos mayores ni enlaces ≥90 ms.
Cargas 14.75–14.95 MiB, color/profundidad 69.38/25.47 MiB. No se aislaron
las barreras. El máximo de 6k3 incluyó una espera de LightProbes de 23.65 ms.

En ventana, 1,072 intervalos en 60.00 s: 17.87 FPS de presentación, media
55.97, p95 110.80, p99 121.26, máximo 143.43 ms y mínimo del 1 % 7.93 FPS.
El jugador informó la misma fluidez y ningún problema visual. La escena
no se emparejó con la prueba histórica de 6i. Se mantiene 6k opcional;
falta demostrar una mejora interactiva y comparar píxeles de escenas completas.

### Inicio de campaña y frecuencia de consulta del FIFO (base `1c301b0`)

En 6h se registró una pausa de 4,220.7 ms unos 14.6 s después de la primera copia de escena con
FXAA. WAIT_SIGNAL también apareció sin pausas. La causa sigue sin determinarse.
`PS3_K3_HUD_TRACE=1` registra E/S, fallos de página mayores, CPU del proceso y del hilo de
presentación en intervalos de al menos 250 ms, además de las etapas lentas del reloj de cuadros
(`[hud-stall]`, `[frame-stall]`). El tiempo transcurrido incluye demoras de planificación.

Campaña aislada sin videos, caché precalentada `build/bot-nav/spirv`,
`--cpu --launcher-aa -n 240`. HDD1 temporal salvo en `start-disk` y `final-6i`. Tiempos en ms.
Compará solo dentro de cada fila. Los controles omitieron la variable estudiada. La pausa no se
repitió durante los intervalos medidos.

| Prueba | Flips/s | Media/p95/p99/máx. | Mínimo del 1 % | Presentaciones |
| --- | --- | --- | --- | --- |
| `start-disk` → `visari-start-ram` | 11.621 → 11.463 | 86.05/106.49/114.43/116.70 → 87.24/109.63/118.01/121.94 | 8.67 → 8.33 | 379 → 387 |
| `visari-poll` d1/12/13/d4, 4 → 1 ms | 11.260 → 11.466 | 88.81/109.45/115.04/119.48 → 87.22/110.50/117.47/129.96 | 8.58 → 8.20 | 782 → 911 |
| `visari-two` 11/d2/d3/14, 4 → 2 ms | 11.329 → 11.457 | 88.27/110.11/118.21/124.12 → 87.28/107.23/116.61/122.37 | 8.29 → 8.38 | 792 → 867 |
| `visari-prefault` d1/12/13/d4, 2 ms con precarga del ejecutable | 11.513 → 11.445 | 86.86/107.63/113.73/117.20 → 87.37/107.50/113.12/119.26 | 8.65 → 8.60 | 856 → 868 |

Se descartó el HDD1 en RAM aunque eliminó cuatro muestras de escritura bloqueada. También se
descartaron la espera de 1 ms por empeorar los intervalos lentos y la precarga del ejecutable
(313,560 KiB en 16.2–16.3 ms) por reducir el rendimiento. Se mantuvo la espera opcional de 2 ms
(`PS3_K3_FIFO_FAST_POLL=1`) con el mismo reloj y sincronización. FIFO total/CPU/enlace:
61.58/44.81/23.22 → 62.02/45.19/22.77; envío/espera GPU/NV0039: 3.04/16.21/1.32 →
3.05/16.20/1.31; GPU: 17.67/26.85% → 17.76/27.2%. Unos 1,285 dibujos, 14.24–14.26 MiB de cargas
y 64.58 MiB de copias de color. Cuatro muestras de fallos mayores en poll-12 y dos en two-d2.
Sin pérdidas de traza ni CPU.

Una presentación no implica una imagen nueva. `final-6i` con traza del panel: 11.497 flips/s,
media/p95/p99/máximo 86.98/107.89/112.24/113.73, mínimo del 1 % de 8.87 y 429 presentaciones.
La última etapa FIFO incluyó el volcado síncrono de 8,600,378 eventos (4,872 ms fuera de la
medición). La sesión interactiva no hizo ese volcado. CTest 7/7. Repetir el inicio interactivo
antes de adoptar el cambio por defecto.

### Rutinas de geometría (base `839d13c`)

`./scripts/native.sh 6h` activa `PS3_K3_GEOMETRY_BATCH=1` (6g: 0). Las rutinas AVX2 acumulan
cuatro máximos de magnitud independientes hasta la primera escritura local. Conservan el
redondeo hacia cero (RTZ) y la normalización del cero. Ante un resultado excepcional, restauran
las entradas activas de la iteración y vuelven a la rutina verificada antes de escribir. El
tramo final mantiene las comprobaciones, incluidas las lecturas que pueden coincidir con
escrituras previas. 5868 requiere la conversión de Skinning existente.

Reproducción privada sin conexión: ocho estados por bucle de Skinning, dos series ABBA con SIMD
y conversiones activas. CPU del hilo en µs por llamada. Solo agrupar comprobaciones (200
llamadas por estado) redujo 5868 de 22.23 a 20.52. Con permutaciones de una fuente,
desplazamientos vectoriales y conversión sin signo (800 llamadas por estado): 53F8 16.51 →
14.30 y 5868 22.03 → 18.99. Se excluyeron 5D48 (4.45 → 4.46) y 5F38 (sin medir). Para 4638 con
datos sintéticos a cero y 64–512 iteraciones: 5.86 → 5.57, sin tiempos de capturas reales.

`PS3_K3_GEOMETRY_BATCH=1 python3 tests/test_blurs.py k3_wws_skinning k3_wws_01100f00 mlaa`
superó 2,560 comparaciones de geometría, 2,048 de MLAA y 3 millones de conversiones. CTest 7/7.
Estas pruebas no miden tareas completas, esperas FIFO ni FPS.

### Contención de reservas (base `9d1cf5f`)

`./scripts/native.sh 6g` activa `PS3_K3_LOCK_BACKOFF=1` (6f: 0). Tras un intercambio fallido,
cada reintento ejecuta 2, 4 y luego hasta 8 instrucciones PAUSE para reducir el tráfico de
líneas de caché. Se conservan las operaciones de adquisición, liberación y reserva.
`PS3_SPU_LOCK_POLL=1` tiene prioridad.

Campaña aislada sin videos, HDD1 temporal, FXAA, muestreo de CPU y `build/bot-nav/spirv`.
Referencia `reservebase-d1` (100): 10.751 flips/s, media/p95/p99/máximo
93.01/110.98/116.14/117.13 ms, mínimo del 1 % de 8.54. Comparar solo dentro de cada serie. Los
controles omitieron la variable.

- `reserve-11/d2/d3/14` BAAB (100 por captura): se descartó el límite de 32. Rendimiento 10.742 → 10.850 flips/s, tiempos 93.09/110.63/117.16/118.16 → 92.17/111.53/115.78/122.26 ms, mínimo 8.48 → 8.20. CPU de bloqueo 16.18 → 15.43 ms. El peor intervalo incluyó un enlace de geometría de 28.90 ms.
- `reserve8-d1/12/13/d4` ABBA (150 por captura), límite de 8: 11.154 → 11.164 flips/s, tiempos 89.65/108.77/115.07/123.07 → 89.58/108.40/114.90/118.55 ms, mínimo 8.47 → 8.52. CPU de bloqueo 14.29 → 13.66 ms, FIFO total/CPU/enlace 61.90/44.48/24.38 → 61.33/44.07/24.81, envío/espera GPU/NV0039 3.10/16.70/1.28 → 3.11/16.55/1.28, GPU 18.03/26.65% → 17.85/26.5%, unos 1,310 dibujos y 490 → 494 presentaciones. Cargas 14.75–14.89 MiB, color/profundidad 69.38/25.47 MiB.

Se incluyó un fallo mayor en `reserve8-13`, intervalo 34 (83.85 ms). Se confirmaron las cinco
entradas por prueba, sin pérdidas ni esperas FIFO ≥90 ms. Pasaron la reproducción del SDK, los
casos del registro de contextos SPU y CTest 7/7. Sigue siendo experimental por los resultados
mixtos y la mayor espera de enlace. Sin comparación interactiva ni de píxeles. Investigar los
intervalos 5–7 de geometría.

### Despacho de productores FIFO (base `52f50a4`)

Misma configuración aislada, 100 intervalos por captura. Comparar dentro de cada serie.
`launch-d1/12/13/d4` ABBA comparó 6d con `PS3_K3_FAST_LAUNCH=1`. Evita diagnósticos inactivos y
reinicios de pila imposibles al ejecutar módulos o con profundidad cero y PC distinto de cero.
Conserva el conteo de pasos, historial de PC, vigilancia del flujo, interrupciones y
publicaciones FIFO. `directspu-11/d2/d3/14` BAAB comparó 6e con `PS3_SPU_DIRECT_LOOKUP=1` del
SDK. Los controles omitieron la variable.

| Métrica (ms salvo indicación) | 6d → 6e | 6e → 6f |
| --- | --- | --- |
| CPU muestreada de inicio y búsqueda, respectivamente | 12.42 → 8.07 | 11.70 → 5.92 |
| FIFO total/CPU/enlace | 65.53/46.37/25.57 → 65.01/46.09/24.52 | 64.89/46.01/24.86 → 65.27/46.33/24.25 |
| Media/p95/p99/máx. | 94.53/112.06/116.80/120.86 → 92.90/111.37/119.21/124.43 | 93.16/109.36/113.41/116.46 → 92.97/109.69/114.61/125.06 |
| Flips/s y Mínimo del 1 % | 10.579/8.39 → 10.765/8.10 | 10.734/8.64 → 10.757/8.16 |
| Envío/espera GPU/NV0039 | 3.35/18.35/1.26 → 3.28/18.15/1.28 | 3.36/18.21/1.27 → 3.31/18.12/1.27 |
| GPU/ocupación | 19.62/26.95% → 19.57/27.15% | 19.58/27.15% → 19.50/27.25% |
| Dibujos por intervalo / total presentaciones | 1398/329 → 1393/326 | 1397/328 → 1395/331 |

Cinco entradas confirmadas por prueba, 15.20–15.21 MiB de cargas y 95.34 MiB de copias de color
por intervalo. Sin fallos mayores muestreados, pérdidas de traza o CPU ni esperas ≥90 ms. Ambos
máximos incluyeron una espera en 11A50878 sin escritor identificado y otra de geometría en
11A60BB4. Investigar ambas. Los perfiles siguen siendo opcionales por la peor latencia extrema
y la falta de comparación visual e interactiva. Pasaron la reproducción del SDK y CTest 7/7.

### Descriptores de texturas por dibujo (base `b23966c`)

`./scripts/native.sh 6d` activa `PS3_K3_DRAW_TEXTURES=1` (6c: 0). Decodifica una vez los
dieciséis registros de texturas de fragmentos para analizar el pipeline y vincular recursos.
Mantiene actualizados los datos del juego, la búsqueda y la invalidación de recursos. En
`txcheck`, `verify` comparó los descriptores reutilizados con una nueva decodificación durante
12 intervalos sin diferencias. Pasaron CTest 7/7 y la reproducción del SDK.

Campaña con la misma configuración aislada. ABBA, 60 intervalos por captura: `txdesc-01`
(versión anterior), `txpair-11`, `txpair-12`, `txpair-03`. Búsqueda de pipeline 3.82 → 3.60 ms
(2.64 → 2.49 µs por dibujo), vinculación de texturas 25.16 → 25.33 ms. Total 10.219 → 10.250
flips/s; media/p95/p99/máximo 97.86/117.03/127.44/129.47 → 97.56/116.16/122.33/123.70 ms,
mínimo del 1 % 7.78 → 8.13. Presentaciones 191 → 190. FIFO total/CPU/enlace 69.06/47.54/25.62 →
68.65/47.62/25.74 ms, espera GPU 20.54 → 20.21, NV0039 1.26 → 1.26 ms, GPU 21.85 → 21.54 ms,
ocupación 27.2 → 26.6%, unos 1,446 dibujos y 15.65–15.67 MiB de cargas por intervalo. Cinco
entradas confirmadas, sin pérdidas de traza ni CPU ni fallos mayores muestreados. Cambio
opcional por la escasa diferencia global y la falta de comparación de píxeles e interactiva.
Repetir con capturas más largas.

### Visibilidad de las luces (base `ed90e72`)

`./scripts/native.sh 6c` activa `PS3_K3_LIGHT_VISIBILITY=1`. En `nr-tex`, 149 intervalos entre
borrado e informe contenían un solo cuadrilátero con prueba LEQUAL, sin máscara de color ni
escrituras de profundidad. Devolver siempre «visible» permitía destellos de emisores ocultos.
Solo se mide este patrón con un búfer de profundidad real. Cada consulta se consume una vez y
devuelve cero únicamente si terminó sin muestras visibles. Para resultados visibles o
desconocidos se conserva 0xffff. Es visibilidad binaria, no un conteo exacto. Se mantienen el
límite de ocho informes, las marcas temporales y la publicación tras la finalización de la GPU.
Las consultas se reinician en grupos de 32 fuera de los pases de renderizado, con 256 ranuras.

Campaña aislada sin videos, HDD1 temporal, FXAA y `build/bot-nav/spirv`. `light-6b` no alcanzó
el marcador de partida; `light-postref` sí. En una compilación de diagnóstico, `light-control`
y `light-ref` midieron las consultas pero mantuvieron visibles todos los emisores (6b y
6b-postref). Ambos mostraron puntos brillantes en el suelo de la cabina y los personajes.
`light-depth` devolvió cero para emisores ocultos y eliminó esos puntos (60 intervalos por
prueba). Las capturas privadas no están sincronizadas cuadro a cuadro.

`light-6c`: 150 intervalos, una captura cada tres presentaciones, 106 muestras consecutivas
distintas y cero eventos perdidos. Desaparecieron los defectos en el suelo y los torsos de la
vista equivalente. Antes de cerrar la traza, incluido el arranque, 18,389 de 24,576 consultas
indicaron oclusión. No se reprodujo claramente el parpadeo negro del abrigo. Falta revisar
otras escenas y posibles luces visibles ausentes.

Solo diagnóstico: 10.715 flips/s, media/p95/p99 93.33/113.40/120.63 ms, mínimo 8.14, 251
presentaciones. FIFO total/CPU/enlace 60.06/43.32/22.80 ms, envío/espera 3.00/16.28 ms, GPU
17.91 ms/25.5%, 1,310 dibujos. Sin muestras de CPU de los hilos auxiliares ni comparación
interactiva. Pasaron la reproducción de parches y los casos de GCM y dibujo.

### Pruebas manuales y perfiles de diagnóstico

Nivel 6 tras `56f1f49`: salida normal, caídas ocasionales de FPS sin causa identificada ni
errores gráficos informados. Compará `./scripts/native.sh 6b` con `6` en la misma escena. El
nivel 6b omite las siguientes 8 activaciones del hilo auxiliar si no tomó una tarea, 32 si la
espera final fue de al menos 100 µs o 128 si alcanzó 1 ms. Siempre termina antes el dibujo
actual. `[vertex-backoff]` registra una muestra de las decisiones.

Campaña manual (`589bfe2`, 6b): destellos negros intermitentes en los abrigos y brillo aparente
a través de paredes y pisos. El registro muestra inicios tardíos y esperas largas, sin
demostrar causalidad. Comparar el mismo punto de control, cámara y movimiento. Registrar cada
síntoma por separado. No se automatizó esta prueba.

| Argumento de `scripts/native.sh` | Diferencia respecto a 6b |
| --- | --- |
| `5` | Decodificación en serie sin hilo auxiliar ni espera adaptativa. |
| `6b-postref` | Desactiva el cómputo del nivel 4 y conserva FXAA. |
| `6b-snapshot` | Desactiva la reutilización de copias de color y recupera el conjunto original de imágenes. |
| `6b-fullhash` | Verifica la textura completa en la primera consulta de caché de cada cuadro. Puede omitir cambios posteriores dentro del cuadro. |
| `0` | Referencia para problemas que persisten entre perfiles. |

Fallo de inicio (`92eb4bc`, nivel 6): SIGABRT durante `cellPadInit` en `SDL_NumJoysticks` de
SDL2-compat. El volcado no mostraba hilo auxiliar de vértices ni trabajo pendiente y el cursor
de bloques estaba en cero. Se serializaron el acceso a los mandos y el procesamiento de eventos
Vulkan en Linux. No se descarta una corrupción previa de memoria. El nivel 5 sigue siendo el
predeterminado.

Nivel 5 (`634b772`): picos de FPS mayores sin errores visuales observados. Sin mediciones
sostenidas ni percentiles. En 6, el mismo hilo FIFO realiza todas las llamadas Vulkan y puede
terminar sin esperar una tarea que nadie tomó. Comparar con 5 ante tirones o errores de
geometría. No hubo pruebas automatizadas de partida ni diferenciales para ese perfil. Los
tiempos extremos de la máscara 2047 y el costo de composición justifican mantener los niveles
opcionales. Usá el nivel anterior para aislar regresiones. El lanzador normal no los activa. El
diseño sigue siendo híbrido: dibujos, paquetes no compatibles, transferencias visibles, parte
del posprocesamiento y planificación SPU mantienen las rutas existentes.

### Sustituciones híbridas

Linux x86-64, base `a71ee2b`. `scripts/run.sh --renderer hybrid` activa dos sustituciones
síncronas. El valor predeterminado es `legacy`. El recorrido del FIFO se configura aparte:
`--fifo legacy` evita la ruta de paquetes propia.

- Consumir directamente paquetes de transformación alineados en la región MAIN conocida, palabra por palabra en orden big-endian. Conservar el banco de despacho y la copia de comandos. Volver a la referencia ante diagnósticos de lectura, límites de mapeo o métodos no compatibles. No aplazar informes, semáforos ni dibujos.
- Compactar índices U16 de base única durante la lectura. Conservar los cortes de reinicio por posición y la primera aparición de cada vértice. La ruta contigua sin reinicios evita una bifurcación por aparición. `PS3_K3_FUSED_INDEX=0` permite probar solo las transformaciones en modo híbrido.

## Diagnósticos privados

Usá un directorio nuevo en `build/` y una raíz de pruebas aislada sin videos:

```sh
PS3_K3_RENDERER=hybrid python3 profiling/campaign.py build/captures/sample \
  --capture-stream --launcher-aa --qa .local/qa --prime build/bot-nav/spirv \
  --tmp-hdd1 --cpu -n 12
frame=build/captures/sample/frame.vsr
build/visari-replay "$frame" "$frame.tex"
build/visari-indices "$frame.idx"
```

Para la otra ruta agregá `--botzone -n 40`. El lanzador ejecuta ambas comprobaciones. Entre el
cuarto y el quinto flip válido guarda datos ABI locales, incluido contenido privado del juego,
con creación exclusiva y permisos 0600. Conservá los tres archivos juntos y en privado. Usá la
misma compilación del SDK. Estas pruebas incluyen E/S de archivos y desactivan la recopilación
fusionada de índices durante la captura, por lo que no sirven para medir rendimiento.

- `.vsr`: estados inicial y final del despachador sin funciones de retorno y hasta 1,048,576 escrituras normalizadas. Comparar con el SDK tras cada bloque sustituido y con el estado final capturado.
- `.idx`: hasta 64 MiB de referencias tras filtrar reinicios. Comparar prefijos únicos y mapas de apariciones. El rendimiento paralelo solo corresponde a entradas independientes e inmutables. Los dibujos en vivo mantienen su orden.
- `.tex`: hasta 128 MiB de entradas y salidas de cargas compactas 2D o de caras. Recalcular disposiciones y comparar los bytes decodificados. No cubre aciertos de caché, texturas volumétricas ni destinos residentes.

Son reproducciones por componente. Para reproducir cuadros Vulkan completos aún faltan shaders,
vértices, imágenes adjuntas, versiones de recursos, transferencias y publicaciones ordenadas en
memoria emulada. La igualdad del despachador no demuestra igualdad de píxeles.

## Resultados de campaña

720p sin ventana, FXAA del lanzador, discos aislados, caché precalentada y muestreo de CPU.
Cada tramo tiene 100 intervalos. Se cuentan flips, no FPS interactivos.

| Experimento | flips/s | media/p95/p99 ms | Mínimo del 1 % | máx. ms |
|---|---:|---:|---:|---:|
| `nrab` referencia | 10.065 | 99.36/119.33/125.37 | 7.07 | 147.64 |
| `nrab` transformaciones | 10.127 | 98.75/115.51/121.59 | 8.08 | 125.06 |
| `nrfast` + `nrrev` transformaciones | 10.055 | 99.45/118.53/124.78 | 7.77 | 133.01 |
| `nrfast` + `nrrev` transformaciones e índices fusionados | 10.269 | 97.38/115.95/121.54 | 8.09 | 125.02 |

`nrab` ABBA redujo la CPU del FIFO de 53.58 a 52.35 ms. El primer bucle fusionado (`nridx`,
BAAB) apenas cambió el tiempo: 98.10 frente a 98.04 ms. Especializar el tramo contiguo
(`nrfast` ABBA, `nrrev` BAAB) redujo la preparación de vértices de 11.90 a 8.37 ms. La CPU del
FIFO bajó de 53.51 a 49.61 ms mientras la espera de enlace subió de 23.07 a 24.98 ms. El tiempo
de GPU se mantuvo cerca de 19.5 ms. Las mediciones se superponen. El mayor costo restante en
CPU de `nrrev-14` fue texturas y copias de color (25.15 ms, con 5.70 ms de espera).

## Comprobaciones diferenciales (`b32945e`)

La captura comprueba la corrección, no el rendimiento. `nr-tex` cubrió 12 intervalos de campaña
y `nr-tex-bot`, 40 de Botzone con el jugador desplegado. Ambas usaron modo híbrido, FXAA del
lanzador, `build/bot-nav/spirv`, HDD1 temporal y muestras de CPU.

| Captura | Métodos | Paquetes de transformación | U16 referencias / únicas | Niveles / bytes decodificados |
|---|---:|---:|---:|---:|
| `nr-tex` | 133559 | 7974 | 789561 / 383634 | 253 / 21133368 |
| `nr-tex-bot` | 163479 | 7127 | 1256922 / 653094 | 332 / 17898416 |

Las tres comparaciones coincidieron. Las texturas de campaña también coincidieron al reproducir
con `PS3_RSX_VECTOR_FP16=1`. Invertir un bit del último nivel decodificado provocó el rechazo
en el método 133308. Las muestras anteriores `nr-ref`, `nr-bot`, `nr-index` y `nr-bot-index`
cubrían el despachador y, en las últimas dos, la reasignación U16.

CTest 7/7, incluidos reinicios y dibujos contiguos. La regeneración del SDK fue idéntica. Ocho
lecturas sintéticas de Vulkan coincidieron al alternar los índices fusionados. Esto no
demuestra que todas las escenas usen la ruta rápida. Mantener el modo híbrido opcional hasta
comparar publicaciones en memoria e imágenes renderizadas con las mismas entradas grabadas.
