# Posprocesamiento en Linux

## Productores de filas en memoria emulada (base `8e37a72`)

`profiling/post_edges.py CAPTURE 12 --coverage --writers` también rastrea los PUT de SPU ajenos
al posprocesamiento, NV0039, operaciones atómicas y filas de color y profundidad, incluidas
escrituras anteriores al marcador. Al reproducir `fxaa-dma` se clasificaron 287,232 bytes de
DoF antes desconocidos. El modo original reprodujo 25,785,856 bytes sin identificar.

`rep-post` añadió trazas por fila con el mismo rango de direcciones, FXAA y
`SPU_INTERP_STATS=1`. En los GET completos de DoF, 24,523,776 bytes siguieron a una publicación
de color, 22,423,680 a Upsample y 10,728,320 a Motion Blur. Quedaron 1,007,312 sin identificar
y 48,256 mixtos. Motion Blur consumió 17,134,208 bytes cuya última etiqueta fue color y
Upsample, 42,624,000 con etiqueta NV0039. Son lecturas repetidas. El color incluye superficies
R32F. Las etiquetas no demuestran la identidad del productor si hay escrituras superpuestas ni
descartan otros lectores. Conservar la publicación en memoria emulada. Solo diagnóstico: 12
intervalos, 136.60/156.88/156.88 ms, 7.320 flips/s y cero eventos perdidos.

## Atribución de transferencias GET completas (base `27887d2`)

Para capturas breves de dependencias, usá `PS3_FTRACE_MEMORY=12910400:13800000` con
`campaign.py --launcher-aa --tmp-hdd1 --cpu -n 12`. Ejecutá
`python3 profiling/post_edges.py build/captures/fxaa-dma 12 --coverage`. El primer intento
rechazó `-n 12` antes del arranque; ahora se admite. La referencia `chain-dma` sigue indicando
10,812,544 bytes de Motion Blur a DoF, incluidos 10,804,480 en GET de firma única.

En `fxaa-dma`, de los 59,688,768 bytes de GET de DoF observados dentro del rango, las
transferencias completas etiquetadas Motion Blur sumaron 10,729,472 (17.98%), Upsample
22,446,656 (37.61%) y las desconocidas 25,785,856 (43.20%). Los GET mixtos cubrieron 40,192
bytes. Son accesos repetidos, no bytes únicos. La etiqueta indica la última firma de productor
completado observada al iniciar GET. No identifica la tarea ni garantiza exclusividad o
ausencia de escrituras superpuestas. Conservar la publicación por CPU e identificar los
escritores sin etiqueta antes de transferir los datos directamente entre tareas residentes.

Solo diagnóstico por el costo de la traza de memoria: 12 intervalos, 7.453 flips/s,
media/p95/p99 134.17/154.85/154.85 ms, máximo 154.85, mínimo del 1 % 6.46 y 22 presentaciones.
FIFO total/CPU/enlace 98.48/65.44/31.33 ms (LightProbes 15.62 y Skinning 15.37 ms de espera),
CPU/cola de hilos 823.14/128.52 ms, GPU 21.61 ms y 20.7% de ocupación, 1,299 dibujos,
envío/espera GPU/NV0039 7.41/29.88/1.53 ms. Sin pérdidas de traza, muestras de fallos mayores
ni esperas ≥90 ms.

## Antialiasing del lanzador y evaluación del FIFO (base `a67e20a`)

El lanzador Linux solicita FXAA de Vulkan por defecto y vuelve al MLAA original si no puede
iniciar FXAA. `--aa mlaa` selecciona explícitamente el original. `profiling/campaign.py`
mantiene MLAA como control histórico. `--launcher-aa` elimina la selección heredada y exige una
copia de escena realmente filtrada, igual que una captura con `PS3_K3_AA=fxaa`. Esto no
garantiza paridad visual entre los filtros ni valida cada cuadro.

Campaña aislada precalentada, 40 intervalos sin ventana por ejecución con muestras de CPU.
Salvo indicación, las series se ejecutaron en orden directo e inverso. No se conservaron
cambios en Motion Blur, radio de DoF, DMA ni sincronización del juego.

- `fastpost-a/b/c`: control FXAA, permutaciones constantes verificadas en Motion Blur 5700 y DoF 5668 o lectura directa de bytes para calcular la longitud de los programas de fragmentos. Media/p95/p99: 120.88/138.33/145.44, 126.31/145.93/158.36 y 122.32/142.84/146.67 ms. Las permutaciones pasaron 2,560 comprobaciones GPR/LS y 7 millones de valores de coma flotante. La CPU de movimiento/DoF bajó de 19.37/16.31 a 18.64/16.18 ms, pero la CPU total de los hilos subió de 713.67 a 754.24 ms. Se retiraron. Una muestra de fallo mayor en a2 y cuatro en c1. La lectura directa pasó ocho escenas Vulkan sin mostrar un beneficio sostenido.
- `fastfifo-a/b/c` (una pasada): nativo, índice de pipelines, índice con lectura directa. Medias 119.88/119.62/120.42 ms. Se retiró la lectura directa.
- `texsnap-a/b/c`: nativo, índice de pipelines, índice con instantánea de la decodificación de texturas por dibujo. Búsqueda de pipeline 7.73 → 7.50 → 6.98 ms; media/p95/p99 120.30/139.67/149.29, 121.72/142.67/150.26 y 120.30/137.57/157.69 ms. `texsolo` BAAB aisló la instantánea: 121.32/141.89/151.76 → 122.93/140.71/146.09 ms. CPU de hilos 719.15 → 753.52 ms. Ambas rutas coincidieron en ocho escenas Vulkan. Se retiró la instantánea y quedó desactivado el índice.
- `launcher-fxaa` tras recompilar sin los experimentos: 8.260 flips/s, 121.06/139.12/148.67 ms, máximo 148.67, mínimo del 1 % 6.73. FIFO total/CPU/enlace 94.30/65.00/23.42 ms; envío/espera GPU/NV0039 6.88/28.60/1.69 ms; 1,305 dibujos, GPU 21.11 ms con 23.8% de ocupación. CPU/cola 712.86/64.41 ms, sin muestras de fallos mayores, pérdidas de traza ni esperas ≥90 ms. Se registraron 2,560 tareas de movimiento, 3,840 de DoF y ninguna de MLAA. El intervalo más largo incluyó 42.09 ms de espera de enlace de Skinning. CTest 3/3.

## Selección de antialiasing y cuadrículas de posprocesamiento (base `6667982`)

Usá `./scripts/run.sh --aa fxaa .local/no-video` para la ruta de rendimiento Vulkan. Conservá
`--aa mlaa` como referencia de fidelidad. FXAA aplica otro filtro a la escena de 1280×720 antes
del panel. No reproduce MLAA píxel por píxel. No se probaron resoluciones internas mayores.

`aaquick-mlaa/fxaa/fxaa2/mlaa2` usó capturas aisladas de campaña precalentada con
`--tmp-hdd1 --cpu -n 40`, ajustando `PS3_K3_AA` y quitando la variable en la última referencia.
Ambos registros FXAA confirmaron el filtrado. Cada prueba MLAA registró 400 tareas MLAA frente
a cero con FXAA. Las cuatro registraron 2,560 tareas de movimiento y 3,840 de DoF. Sin
pérdidas, muestras de fallos mayores ni esperas ≥90 ms. Cada fila agrupa 80 intervalos sin
ventana. El mínimo del 1 % y el p99 dependen de un solo intervalo.

| Modo | Flips/s / mínimo | Media/p95/p99/máx. ms | Unlock | CPU/cola de hilos | FIFO total/CPU/enlace | Gráficos/ocupación | Dibujos | Envío/espera GPU/NV0039 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| MLAA | 7.824/6.48 | 127.81/148.65/154.41/154.41 | 12.32 | 772.52/71.97 | 94.04/63.79/30.01 | 20.89/23.1% | 1306 | 7.12/29.40/1.28 |
| FXAA | 8.376/6.84 | 119.39/139.52/146.14/146.14 | 1.43 | 707.92/62.41 | 90.37/62.45/25.68 | 20.83/23.9% | 1304 | 6.76/27.58/1.48 |

Priorizar movimiento y DoF sobre más cómputo MLAA. `grid-check` probó la reutilización
asíncrona de entradas idénticas sin aciertos al llegar a 8,192 consultas MLAA, 2,048 de
movimiento y 2,048 de DoF. Se retiró la caché. Con `K3_POST_COMPUTE=ON`,
`PS3_K3_POST_VK=verify PS3_K3_POST_GRID=1` verifica una cuadrícula de 16 tareas por bucle
compatible y conserva la publicación nativa. `grid-verified` confirmó todos los registros y
bytes LS en 48 estados (7938: 178 elementos, 5258: 1,484, 5830: 1,276). Son invocaciones
independientes, no cuadros completos. Motion Blur usa productos exactos de bytes en los
elementos interiores con selectores verificados. DoF normaliza un producto dividido de 24×24
bits.

Ejecutá `python3 tests/compute_replay.py --grid build/vk-loops` con y sin `--copies`. Ocho
estados capturados por despacho, 100 repeticiones tras el calentamiento, orden
residente/copias/copias/residente. Medias en µs:

| Bucle | Nativo en las pruebas de copia | GPU residente + sincronización | GPU + sincronización + rangos usados |
| --- | ---: | ---: | ---: |
| 7938 | 39.55 | 72.10 | 90.65 |
| 5258 | 161.70 | 139.30 | 165.50 |
| 5830 | 177.25 | 166.50 | 203.30 |

El tiempo de CPU excluye el reinicio del caso de prueba. El tiempo con copias incluye carga de
GPR, inicialización de registros de salida, lecturas LS y copias visibles para el juego. Se
excluyen el registro de comandos y la validación. La ventaja de la GPU con movimiento y DoF
residentes desapareció al incluir las transferencias. Reservar las cuadrículas para
reproducción diferencial hasta que las entradas y los consumidores posteriores puedan
permanecer en la GPU.

## Salida directa de escena y entrada mapeada (base `bfd3776`)

La ruta experimental de reescalado y mezcla a 1280×720 sigue necesitando la publicación
original SPU para otros lectores. No sustituye MLAA, Motion Blur ni DoF. Un despacho cubre los
96 bloques. `PS3_K3_SCENE_DIRECT=1` escribe la composición en la imagen muestreada mediante una
vista de almacenamiento sin transformación, evitando una copia de 3,686,400 bytes en GPU.
`PS3_K3_SCENE_MAPPED=1` rota además un búfer coherente del productor con una ranura de lote
liberada tras la señal de GPU. Ahorra una copia de 4,768,128 bytes en CPU tras inicializar. Si
se rechaza una instantánea, el productor conserva su búfer. Se mantienen la recopilación
original de entradas, la comparación de todos los bytes, los PUT del juego y Unlock. Ambas
opciones están desactivadas por defecto.

```sh
PS3_K3_SCENE_COMPUTE=verify PS3_K3_SCENE_DIRECT=1 PS3_K3_SCENE_MAPPED=1 \
  python3 profiling/campaign.py build/captures/scene-check \
  --qa .local/qa --prime build/bot-nav/spirv --tmp-hdd1 --cpu -n 40
```

Usá `PS3_K3_SCENE_COMPUTE=1` para medir y `=0` para la ruta nativa.
`python3 tests/test_vk_residency.py build --scene` verificó 24 imágenes sintéticas en tres
rutas y dos órdenes de bytes. `directscene-verify` y `mappedscene-verify` registraron al menos
64 lecturas exactas de escena cada una. CTest 3/3. Se descartó `directscene-ref` porque volver
a enlazar invalidó los mapas de CPU. Las pruebas iniciales `directscene-native/a/b`
(nativa/búfer/directa, 40 intervalos) promediaron 127.29/127.35/129.19 ms. La salida directa
por sí sola no mejoró los tiempos.

`mappedscene-b/a/a2/b2` comparó salida directa sin entrada mapeada (a) y con ella (b), 40
intervalos precalentados sin ventana por captura y mismo ejecutable. Tiempos en ms por flip.
Escena mide la preparación en FIFO, no la duración del shader en GPU.

| Modo | Flips/s / mínimo | Media/p95/p99/máx. | Escena / Upsample CPU | Unlock | CPU/cola de hilos | FIFO total/CPU/enlace | Gráficos/ocupación | Dibujos | Envío/espera GPU/NV0039 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| a | 7.787/6.10 | 128.42/147.08/164.05/164.05 | 0.568/11.86 | 13.03 | 770.46/78.60 | 93.77/64.15/30.56 | 21.08/23.2% | 1308 | 7.07/29.09/1.25 |
| b | 7.825/6.64 | 127.79/142.83/150.68/150.68 | 0.215/11.44 | 12.17 | 765.13/69.54 | 94.64/64.75/29.28 | 21.30/23.1% | 1305 | 7.11/29.37/1.34 |

Sin pérdidas, fallos mayores muestreados ni esperas ≥90 ms en los pares. Bajó la preparación en
ambos, pero subieron ligeramente el trabajo gráfico y las esperas de GPU. No se demuestra una
ventaja sobre la ejecución nativa.

## Evaluación rápida y filas repetidas (base `a49ac85`)

`python3 tests/compute_replay.py --quick build/vk-loops horizontal_blur vertical_blur` compara
un estado capturado por bucle disponible con Vulkan y la ejecución nativa sin arrancar el
juego. Informa los bucles ausentes. Los tiempos incluyen sincronización, pero no copias en CPU.
No valida reutilización entre tareas, estados de varias filas ni regularidad de cuadros. Quitá
`--quick` para la reproducción completa. Antes de pruebas largas en orden inverso o Botzone,
evaluá la integración en 40 intervalos de campaña precalentada.

Con cómputo habilitado, `PS3_K3_BLUR_REPEAT=verify` compara ventanas interiores de entrada
idénticas con las filas nativas de salida. `=1` copia las filas repetidas tras ocho
comprobaciones por punto de llamada. Las primeras cinco y las últimas cuatro filas se ejecutan
de forma nativa. Desactivado por defecto. Para la referencia, quitá `PS3_K3_POST_VK` y
`PS3_K3_BLUR_REPEAT`. `blurrepeat-check` y `blurrepeat-bot` (40 intervalos cada uno) no
informaron diferencias en seis puntos de campaña y los ocho de Botzone.

Campaña precalentada con discos aislados, muestreo de CPU y misma caché inicial de shaders.
Cada serie se ejecutó en ambos órdenes. H/V indica ms de CPU de los hilos por flip en
desenfoque horizontal y vertical.

| Serie / modo | Intervalos | Flips/s / mínimo | Media/p95/p99/máx. ms | H/V | Unlock |
| --- | ---: | ---: | ---: | ---: | ---: |
| blurflat-a nativo | 200 | 7.530/5.93 | 132.79/157.71/165.16/169.50 | 2.34/3.24 | 23.93 |
| blurflat-b repetición | 200 | 7.573/5.85 | 132.05/161.31/168.44/172.53 | 2.08/2.66 | 22.96 |
| blurflat-c repetición + por pares | 200 | 7.567/5.72 | 132.16/161.98/171.45/175.69 | 2.76/2.40 | 23.64 |
| blurgroup-a nativo | 300 | 7.690/5.80 | 130.03/154.86/168.91/176.19 | 2.34/3.20 | 30.21 |
| blurgroup-b repetición | 300 | 7.622/5.66 | 131.20/159.09/168.57/185.49 | 2.13/2.69 | 29.68 |
| blurgroup-c repetición + pares de dos | 300 | 7.611/5.53 | 131.38/159.34/170.50/186.19 | 2.58/2.73 | 30.31 |
| blurgroup-d repetición + pares de cuatro | 300 | 7.648/5.79 | 130.76/160.10/171.68/173.90 | 2.44/2.92 | 30.41 |

La agrupación demoró la publicación. En las pruebas de cuatro solo se reutilizaron 195 y 215
resultados de las primeras 2,048 solicitudes. Se eliminó tras `blurgroup-test` (40 intervalos
de Botzone) y la comparación de campaña. Repetir filas ahorró CPU local sin mejorar
consistentemente el tiempo de cuadro.

`blurplay` usó los modos A/B/C de `blurflat` en Botzone sin conexión, 100 intervalos por
ejecución, ABCCBA. Las seis imágenes mostraron despliegue, pero cambiaron las vistas y los
dibujos variaron de 1,016 a 1,571 por flip. Sirve para comprobar cobertura, no para adoptar el
cambio.

| Modo | Flips/s / mínimo | Media/p95/p99/máx. ms | H/V CPU | CPU/cola de hilos | FIFO total/CPU/enlace | Gráficos/ocupación | Envío/espera GPU/NV0039 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| a | 7.428/1.60 | 134.62/151.82/188.95/1054.57 | 2.12/3.01 | 689.38/12.24 | 51.99/40.95/77.70 | 9.93/12.7% | 2.59/10.94/1.27 |
| b | 7.374/3.32 | 135.60/159.81/199.28/366.20 | 1.83/2.30 | 722.33/13.03 | 58.43/47.04/72.30 | 10.18/13.3% | 2.73/11.21/1.32 |
| c | 7.400/1.64 | 135.13/150.21/181.36/928.60 | 1.95/1.77 | 661.57/10.53 | 48.19/37.56/82.09 | 9.62/13.4% | 2.42/10.60/1.25 |

Los intervalos más largos de a1 y c2 incluyeron 957.84 y 851.98 ms de espera de enlace sin
escritor identificado ni aumento de fallos mayores. La reproducción rápida de ocho bucles de
desenfoque pasó en 1.96 s. Pasaron otras ocho pruebas de MLAA, movimiento y DoF. Faltaban
movimiento 5370 y DoF 5390. Los 16 despachos síncronos individuales tardaron más que la ruta
nativa incluso sin copias.

## Desenfoque asíncrono por pares

Usá `PS3_K3_POST_VK=verify-blur PS3_K3_BLUR_CHAIN=1` para comparar o
`PS3_K3_POST_VK=blur PS3_K3_BLUR_CHAIN=1` para publicar. No restrinjas el efecto: requiere
ambas direcciones. Desactivado por defecto. Una tarea horizontal envía dos despachos en un
búfer de comandos con una barrera de cómputo entre ellos y una de 12 ranuras privadas. La tarea
vertical lee directamente el resultado horizontal. La SPU también publica ese resultado por
separado para otros posibles lectores.

La primera tarea vertical aporta la disposición, las constantes y la especialización. Las
siguientes consultan la señal de GPU sin esperar, comparan la entrada central completa y los
parámetros relevantes y consumen solo filas interiores. Cuatro filas de cada extremo permanecen
en CPU para muestras vecinas, lecturas anticipadas y reconstrucción de registros. Una ranura
ausente o desactualizada activa la ruta nativa. La verificación compara los registros finales y
todo el bloque de salida con la ruta nativa y conserva esta última. Una discrepancia desactiva
el hook. Una prueba previa que ejecutaba filas en CPU y GPU en paralelo para la misma tarea
solo evitó 4,264 de 112,448 filas.

`blurchain-check3` encontró coincidencias en 997 de las primeras 2,048 solicitudes verticales
recibidas en campaña y `blurchain-bot` en 8,839 de 16,384 en Botzone, sin discrepancias
informadas. Se incluye el calentamiento. El sistema ocupado puede rechazar solicitudes antes de
contarlas. `blurpair` usó campaña ABBA, dos ejecuciones de 100 intervalos por modo y la misma
configuración aislada y precalentada:

| Variante | Flips/s / mínimo | Media/p95/p99/máx. ms | H/V CPU | Unlock | CPU/cola de hilos | FIFO total/CPU/enlace | Gráficos/ocupación | Dibujos | Envío/espera GPU/NV0039 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| a nativo | 7.477/5.83 | 133.74/159.83/168.47/174.21 | 2.38/3.26 | 24.06 | 804.53/53.26 | 96.24/69.46/33.72 | 20.14/23.2% | 1520 | 7.44/26.79/1.34 |
| b por pares | 7.476/5.78 | 133.76/160.63/170.83/173.14 | 3.30/2.70 | 25.54 | 804.96/51.57 | 95.97/69.31/34.08 | 20.18/25.1% | 1520 | 7.55/26.72/1.27 |

Sin pérdidas ni esperas ≥90 ms. El ahorro en la tarea vertical fue menor que el costo adicional
en el productor horizontal.

## Desenfoque horizontal y vertical por bloques completos

Con `K3_ZEN3_POST` y `K3_POST_COMPUTE` activos, `PS3_K3_POST_VK=verify-blur` compara cada
bloque aceptado con la CPU. `PS3_K3_POST_VK=blur` publica tras ocho coincidencias por punto de
llamada. `PS3_K3_POST_EFFECT=vertical_blur` o `horizontal_blur` limita la prueba. Los demás
efectos mantienen sus rutas nativas.

Los ocho bucles aplanan la cuadrícula de filas por iteraciones. La CPU carga una instantánea de
registros, tablas de constantes y un rango de entrada con relleno. El shader reconstruye los
argumentos de fila y ejecuta el prólogo traducido. Solo el último elemento exporta registros.
La CPU avanza los punteros externos y el contador en los cuatro elementos. La función original
comprueba la salida. Se rechazan entradas y salidas superpuestas, rangos que rebasan el final
de LS y disposiciones incompatibles. Si la cola está ocupada, todo el bloque se procesa en CPU.
La verificación compara los 2 KiB de registros y 256 KiB de LS con la ejecución nativa fila por
fila. Cada dirección conserva sus límites DMA. No se presupone residencia entre tareas.

### Campaña sin ventana, Ryzen 5600G y RADV RENOIR

Pruebas aisladas precalentadas con `--tmp-hdd1 -n 100 --cpu`. Cada fila agrupa dos ejecuciones.
El primer prototipo (`blurrows`, ABBA) cargaba un banco de registros por fila: 134.05 → 136.07
ms. La versión con prólogo en el shader usó ABBA en `blurgrid` y BAAB en `blurvertical`. `a`
indica CPU; `b`, GPU cuando es posible. Las ocho rutas publicaron en cada ejecución B
combinada. Sin pérdidas ni esperas ≥90 ms. Tiempos en ms por flip. Las marcas gráficas excluyen
la cola privada. La ocupación corresponde a toda la GPU.

| Ruta | Flips/s / mínimo | Media/p95/p99/máx. | CPU/cola de hilos | Unlock | FIFO total/CPU/enlace | Gráficos/ocupación | Dibujos | Envío/espera GPU/NV0039 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| blurgrid-a | 7.448/5.63 | 134.27/163.17/174.66/180.68 | 797.75/52.00 | 24.28 | 96.08/69.49/34.67 | 20.04/23.2% | 1521 | 7.49/26.77/1.32 |
| blurgrid-b | 7.368/5.67 | 135.72/159.17/173.04/177.25 | 791.65/46.57 | 28.72 | 97.16/70.58/34.77 | 20.07/24.5% | 1521 | 7.59/26.78/1.40 |
| blurvertical-a | 7.569/5.59 | 132.12/160.75/170.91/182.66 | 786.20/49.07 | 23.69 | 95.58/69.08/32.36 | 19.97/23.5% | 1520 | 7.49/26.63/1.29 |
| blurvertical-b | 7.515/5.87 | 133.06/157.67/164.89/171.98 | 781.24/48.96 | 26.90 | 94.93/68.50/34.27 | 19.98/24.4% | 1519 | 7.46/26.81/1.28 |

Solo en vertical, la CPU del efecto bajó de 3.31 a 3.14 ms pero la espera de Unlock creció 3.21
ms. Mantener desactivado. `blurgrid-bot` (40 intervalos) verificó las ocho rutas sin
discrepancias, con máximo de 396.25 ms y una espera ≥250 ms. La reproducción independiente
superó 64 comparaciones de filas individuales.

## Fusión de Upsample y composición de capas

Con `K3_ZEN3_POST` y `K3_POST_COMPUTE` activos, configurá `PS3_K3_CHAIN=1` y
`PS3_K3_UPSAMPLE_VK=verify` para comprobar la ruta RGBA8 de 160×60. `PS3_K3_UPSAMPLE_VK=1`
publica tras ocho coincidencias por tipo de mezcla. Dejá desactivados los demás experimentos de
cómputo. La ruta nativa sigue siendo la predeterminada.

Un despacho aplica el filtro 2× con relleno y la suma saturada o ponderada por alfa. La mezcla
consume directamente el valor filtrado en registros. La CPU aún necesita ambos resultados
porque la función traducida puede volver al planificador entre operaciones. Antes de usar una
mezcla en caché, comprobar contexto, disposición, operación y todos los bytes de ambas
entradas. Mantener la versión traducida del último par de filas y del final de la mezcla para
preservar registros. Si hay contención, volver a la tarea nativa. Se usa una señal de GPU por
bloque aceptado; todavía no hay un grafo de cuadro residente.

`chain-check` registró al menos 2,048 comparaciones alfa y 512 aditivas sin diferencias.
`chain-bot` publicó ambas variantes (40 intervalos, 7.129 flips/s, media/p95/p99
140.28/164.86/171.76 ms, mínimo 5.82). Campaña ABBA, 100 intervalos por ejecución, mismo
binario y ruta aislada precalentada:

| Modo | Flips/s / mínimo | Media/p95/p99/máx. ms | Upsample CPU / Unlock | CPU/cola de hilos | FIFO total/CPU/enlace | Gráficos ms / ocupación | Dibujos | Envío/espera GPU/NV0039 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| chain-a CPU | 7.369/5.59 | 135.71/161.22/175.36/179.48 | 11.31/22.77 | 797.24/63.90 | 100.48/72.48/31.49 | 20.42/23.8% | 1523 | 7.68/27.74/1.36 |
| chain-b fusionado | 7.337/5.58 | 136.29/168.36/174.77/181.84 | 13.05/24.65 | 806.25/60.08 | 100.84/73.21/31.70 | 20.38/24.1% | 1521 | 7.64/27.55/1.45 |

Sin esperas ≥90 ms ni pérdidas. La diferencia media queda dentro de la variación entre
ejecuciones. Ambas pruebas fusionadas aumentaron la CPU de Upsample y la espera de Unlock.

Para analizar dependencias entre tareas, usá `PS3_FTRACE_MEMORY=12910400:13800000` en otra
captura de 40 intervalos y ejecutá
`python3 profiling/post_edges.py build/captures/chain-dma 12`. En esos 12 intervalos, los bytes
de GET posteriores a PUT etiquetados incluyeron 42,201,600 MLAA → Upsample, 22,358,720 Upsample
→ DoF, 10,812,544 Motion Blur → DoF, 11,624,832 horizontal → vertical y 2,905,408 vertical →
horizontal. Son accesos repetidos con reutilización de direcciones. No determinan superficies
únicas, orden dentro del cuadro, propiedad de escrituras simultáneas ni ausencia de lectores
PPU. Sigue siendo necesario publicar en memoria emulada.

## Bucles experimentales de posprocesamiento en Vulkan

Compilá con `-DK3_ZEN3_POST=ON -DK3_POST_COMPUTE=ON`. Tanto el cómputo adicional como la opción
de ejecución están desactivados por defecto. Usá los mismos archivos privados y discos aislados
que en la [guía de rendimiento](performance.md).

```sh
PS3_K3_POST_VK=verify PS3_K3_MLAA_KERNEL=3 python3 profiling/campaign.py \
  build/captures/check-post --qa .local/qa --prime build/bot-nav/spirv --tmp-hdd1 -n 100 --cpu
```

`verify` compara hasta ocho envíos completados por hook con la ruta nativa y conserva la salida
de CPU. Revisá los registros `[post-vk]`, incluido `mismatch`. La ausencia de registros no
demuestra cobertura. `PS3_K3_POST_VK=1` permite publicar desde GPU tras ocho comprobaciones
exitosas por hook. Una diferencia desactiva ese hook. `PS3_K3_POST_MIN` fija el mínimo de
iteraciones (128 o 1 para probar todas las rutinas paralelas). `PS3_K3_POST_EFFECT` selecciona
opcionalmente `mlaa`, `motion_blur`, `depth_of_field`, `horizontal_blur`, `vertical_blur` o
`upsample`. Se vuelve a CPU ante contención, disposiciones desconocidas, cambios en selectores,
falta de colas dedicadas o ausencia de shaderInt64.

El generador produce 20 módulos SPIR-V privados desde la traducción local. Trece bucles son
paralelos: MLAA 7938, movimiento 5258, DoF 5830, ambos de Upsample y cuatro por dirección de
desenfoque. Los demás son secuenciales y solo verifican resultados. Son partes de tareas, no
una cadena completa de efectos. Las rutinas de 64 elementos reconstruyen las entradas de
registros siguiendo las dependencias hacia atrás. Búferes separados evitan conflictos entre
escrituras MLAA y lecturas anticipadas. Solo la última invocación publica registros. La CPU
comprueba rangos afines de LS y copia los tramos de entrada y salida. DMA, notificaciones,
etiquetas y Unlock siguen a cargo del responsable original. El hilo emisor aún espera a la GPU
en cada bucle aceptado.

La selección dinámica de bytes falló las comparaciones en RADV. Especializar los vectores
selectores completos y comprobarlos antes de reutilizarlos superó 144 comparaciones GPR/LS de
18 bucles y verificaciones en vivo de 19 bucles de Botzone (`vkspan-bot`, 40 intervalos,
132.34/142.83/146.16 ms, 7.556 flips/s, mínimo 6.84). No se observó una entrada real de
movimiento 5370. Reproducí con
`python3 tests/compute_replay.py DIR mlaa motion_blur depth_of_field horizontal_blur vertical_blur`
y por separado `python3 tests/compute_replay.py OTHER_DIR upsample` porque DoF y Upsample
comparten el prefijo 5668. Esto verifica el estado de las rutinas, no cuadros completos.

### Decisión para campaña

Ryzen 5600G y RADV RENOIR, ruta aislada precalentada sin ventana. `vkspan` en orden
a1/b1/c1/c2/b2/a2; `vkmotion` b1/a1/a2/b2. Cada fila agrupa 2 × 100 intervalos. Tiempos en ms
por intervalo. La CPU suma hilos simultáneos. Las marcas GPU cubren los búferes gráficos
instrumentados, no la cola de cómputo independiente.

| Variante | Flips/s / mínimo | Media/p95/p99/máx. | CPU/cola de hilos | Unlock | FIFO total/CPU/enlace | GPU/ocupación | Dibujos | Envío/espera GPU/NV0039 | Esperas ≥90 ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| vkspan-a CPU | 7.574/5.93 | 132.02/157.91/165.95/171.24 | 780.63/48.82 | 22.65 | 97.17/70.79/31.14 | 20.04/23.5% | 1522 | 7.48/26.52/1.29 | 0 |
| vkspan-b ≥128 | 7.262/5.80 | 137.70/164.44/171.00/173.26 | 791.85/44.91 | 29.71 | 98.12/70.98/35.65 | 19.83/25.9% | 1520 | 7.62/27.22/1.31 | 0 |
| vkspan-c ≥1 | 4.444/3.68 | 225.00/246.47/260.19/272.19 | 902.24/21.89 | 133.08 | 87.57/64.19/133.07 | 19.68/39.8% | 1522 | 6.89/24.17/1.20 | 200 |
| vkmotion-a CPU | 7.575/5.36 | 132.01/159.86/169.06/195.22 | 784.40/51.53 | 23.59 | 97.55/71.12/30.99 | 20.14/23.6% | 1518 | 7.45/26.69/1.32 | 0 |
| vkmotion-b solo movimiento | 7.485/5.74 | 133.60/162.03/169.15/174.53 | 787.38/48.35 | 24.27 | 97.58/71.09/31.98 | 19.98/23.9% | 1523 | 7.53/26.60/1.27 | 0 |

Sin pérdidas de traza ni CPU ni esperas ≥250 ms. Fallos mayores por fila: 3, 48, 47, 0, 12. Las
13 rutas paralelas publicaron en ambas pruebas C. Se mantuvo desactivado porque aumentaron el
costo de CPU y la espera de Unlock. Incluso la prueba sintética independiente de 96 bloques de
Upsample tomó 146.75 µs con AVX2 frente a 255.65 µs en GPU con sincronización y 420.63 µs con
copias. Investigar lotes entre productores y consumidores antes de quitar las esperas por
bucle. Es obligatorio preservar LS.

## Diagnóstico del desenfoque persistente

El renderizador publica la pasada R32F de 320×180 derivada de la profundidad (desplazamiento
MAIN `0x01A1C000` en la captura de campaña) antes de liberar la etiqueta RSX. Antes solo se
aceptaba RGBA8. Las SPU leían datos obsoletos y la capa de efectos de 640×360 ocultaba la
escena de 1280×720. R32F requiere invertir los bytes de cada escalar independientemente de la
distribución de canales ARGB.

En dos pruebas de diagnóstico, en las instantáneas verificadas 60 y 140, los píxeles de origen
a media resolución con alfa ≥253 pasaron del 100% en ambas muestras al 28.1% y 9.9%
respectivamente. Fueron ejecuciones distintas, sin sincronización píxel a píxel. Una campaña a
720p con DoF y MLAA originales confirmó que se veían los detalles (40 intervalos, 7.505 flips
RSX/s, media 133.24 ms, p95 155.21 ms, p99 167.92 ms, sin pérdidas). Es una prueba de
corrección, no de velocidad.

F4 alterna el radio del muestreo de 36 puntos de DoF. El ajuste se lee una vez por tarea.
Esperá un cuadro completo tras cambiarlo. Compará geometría distante y bordes cercanos en la
misma escena estática, no el texto del panel. El valor inicial es 100%. Al 50% se desplaza el
radio un bit a la derecha. Al 0% se seleccionan los píxeles originales mediante la ruta de
radio cero. Solo cambia el radio extraído, no el alfa almacenado, la composición posterior ni
DMA. Si no hay diferencias, revisá los búferes intermedios, Motion Blur y el reescalado antes
de atribuir el problema a DoF.

Ocho filas archivadas de campaña tenían el mismo byte de radio de entrada (75) en las 1,248
muestras. Son muestras contiguas del inicio, no evidencia de profundidad constante en una
escena multijugador completa. `python3 tests/test_dof.py <fixture-dir>/5248-*.ls` compara el
muestreo traducido y SIMD en los tres ajustes y contrasta el radio cero con los píxeles
originales.

## Latencia extrema de Unlock tras optimizar el vaciado SPU

`c86d8df`, 5600G, campaña sin videos precalentada, HDD0 aislado, captura y HDD1 en tmpfs,
`--prime build/bot-nav/spirv --tmp-hdd1 --cpu -n 100`. Cada fila agrupa dos ejecuciones con
`campaign_table.py --pool`. Unlock mide la espera FIFO atribuida por intervalo y no la duración
de la tarea. Orden a1,b1,b2,a2 salvo `ebpost` (b1,a1,a2,b2). Sin pérdidas de traza o CPU,
fallos mayores ni esperas FIFO ≥90 ms. Sin volumen de transferencias.

| Prefijo de captura | Unlock ms | Media/p95/p99/máx. ms | Flips/s / Mínimo del 1 % | FIFO CPU ms | GPU ms | Dibujos |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| unlock-a | 25.61 | 132.05/156.37/165.93/175.36 | 7.573 / 5.86 | 68.20 | 20.01 | 1523.3 |
| unlock-b | 23.91 | 131.73/156.50/164.24/168.92 | 7.592 / 5.97 | 69.29 | 20.01 | 1520.6 |
| jmpost-a | 26.13 | 132.60/159.05/165.20/167.48 | 7.541 / 6.00 | 68.60 | 20.00 | 1521.3 |
| jmpost-b | 24.81 | 135.32/161.36/170.60/173.13 | 7.390 / 5.81 | 71.26 | 20.03 | 1519.6 |
| ebpost-a | 25.44 | 132.57/158.32/173.53/184.24 | 7.543 / 5.59 | 68.72 | 19.95 | 1520.7 |
| ebpost-b | 25.51 | 133.45/157.52/164.61/169.27 | 7.494 / 5.94 | 70.04 | 19.99 | 1520.6 |

`unlock` solo varió `PS3_K3_POST_WAKE=0/1`. La mediana entre completar PUT y reanudar bajó de
2.056/2.080 a 0.019/0.018 ms. Los dos p99 individuales subieron aunque mejoró el agrupado.
Mantener opcional por el pequeño cambio global y el costo extra en CPU del FIFO. No se
modificaron PUT ni la barrera.

`jmpost` comparó SSE4.1 con `-march=znver3` en las seis tareas WWS de posprocesamiento de
`tests/test_gfx_lifts.py`. `ebpost` solo cambió 0117EB00 y redujo la CPU de esa tarea de
10.50/10.41 a 7.49/7.71 ms por intervalo (1,200 tareas por prueba). Ambos experimentos
ralentizaron el cuadro completo y se revirtieron. `ebpost-default` recuperó la compilación
original (100 intervalos, 135.31/161.02/169.65 ms, 7.391 flips/s, mínimo 5.55, Unlock 26.89
ms). CTest 3/3; 22,752 comparaciones de 711 funciones hoja, sin verificar escenas completas.

`python3 profiling/post_dependency.py 100 build/captures/unlock-a1` ordena esperas completas
identificadas y desglosa las etapas del 10% más largo. En a1/a2 transcurrieron 48.272/44.531 ms
de 50.113/46.820 ms antes de la selección. Según el último despacho, incluidos los huecos,
Upsample ocupó 8.237/8.595 ms y MotionBlur 6.701/6.401 ms. Medir ejecución real y planificación
antes de atribuir ese tiempo a las rutinas.

### Motion Blur y Upsample en las esperas más lentas

En `552bb23`, `post_dependency.py` mide la unión de tramos registrados por efecto antes de la
selección en el 10% más lento de los enlaces identificados. Los efectos pueden superponerse. En
`unlock-a1/a2`, Motion Blur cubrió 5.803/5.846 ms y Upsample 5.498/5.519 ms por enlace lento.
Quedaron 16.155/15.150 ms sin tareas instrumentadas, lo que incluye trabajo sin medir y no
implica inactividad. Rastrear `01181E80` y `01188280`: juntos fueron el último despacho durante
4.240/4.317 ms de esos huecos.

Misma ruta y opciones, 100 intervalos por ejecución en orden a1/b1/b2/a2 por experimento.
Intervalos agrupados. CPU indica el tiempo acumulado del efecto por intervalo. Sin pérdidas,
fallos mayores ni esperas FIFO ≥90 ms. Sin volumen de transferencias.

| Prefijo | CPU / Unlock ms | Media/p95/p99/máx. ms | Flips/s / Mínimo del 1 % | FIFO CPU / GPU ms | Dibujos | Envío/espera GPU/NV0039 ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| motion-conv-a | 18.79 / 24.71 | 132.76/156.94/170.79/178.56 | 7.532 / 5.64 | 68.32 / 19.91 | 1521.6 | 7.33/27.16/1.32 |
| motion-conv-b | 17.62 / 24.83 | 133.78/160.90/175.92/187.44 | 7.475 / 5.41 | 69.75 / 19.97 | 1522.0 | 7.44/27.33/1.35 |
| upfix-a | 11.97 / 25.30 | 134.75/161.12/169.32/170.25 | 7.421 / 5.88 | 70.63 / 19.94 | 1521.5 | 7.57/27.83/1.38 |
| upfix-b | 10.89 / 24.39 | 133.40/157.84/170.72/180.65 | 7.496 / 5.62 | 69.36 / 19.85 | 1523.0 | 7.50/27.34/1.29 |

`motion-conv` aisló las conversiones AVX2 existentes solo en Motion Blur 5258/5700 (6,400
tareas por prueba). Ambas medias empeoraron. Se retiró el selector temporal y se recompiló.
CTest 3/3 antes y después. `test_blurs.py motion_blur` superó 7 millones de comparaciones de
coma flotante y 1,536 de GPR/LS. `upfix-a1` recuperó los valores originales. `upfix-b` solo
fijó `PS3_K3_UPSAMPLE_FIXED=1` (17,900 tareas por prueba). Coincidieron los 16 estados
capturados, pero empeoró el mínimo del 1 % agrupado y b1 alcanzó 180.65 ms. En esa etapa se
dejó opcional.

### Medición directa de 01181E80 y 01188280

En `361f221` se registraron tramos de ambas tareas identificados por pila y enlace.
`post2-inventory` (100 intervalos) registró 800 y 600 ejecuciones con 4.14 y 2.44 ms acumulados
de CPU por intervalo. Los 2,374 fallos mayores invalidan 136.93/164.15/171.83 ms como
referencia precalentada. El 10% de esperas Unlock más lentas aún tenía 13.57 ms por enlace sin
tareas de posprocesamiento instrumentadas.

`-DK3_ZEN3_POST_81E80=ON` requiere `K3_ZEN3_POST=ON` y habilita los bucles experimentales por
fila 4C68 y 54C8. La comprobación inicial traducida maneja filas vacías. Solo los saltos de
retorno al bucle sin operaciones de canal usan las rutinas de LS privada. Las claves de
comparación entera con signo llevan a cero los valores con exponente cero y conservan el
exponente 255. `PS3_K3_POST_81E80=0` selecciona los bucles traducidos en el mismo objeto Zen 3.
Para restaurar el objeto SSE4.1 usá `cmake -S . -B build -U K3_ZEN3_POST_81E80`.

Misma campaña aislada precalentada. `row81`: a1,b1,b2,a2, 100 intervalos por ejecución, opción
0 frente a 1 en la compilación Zen 3. `rowbuild`: b1,a1,a2,b2, 150 por ejecución, SSE4.1 frente
a Zen 3 con rutinas nativas, sin forzar opciones de ejecución. Percentiles agrupados por
variante. CPU de la tarea y espera Unlock en ms por intervalo. La cobertura mide la unión de
tramos por enlace identificado en ms.

| Prefijo | CPU / cobertura / Unlock | Media/p95/p99/máx. ms | Flips/s / mínimo | FIFO CPU / GPU ms | Dibujos | Envío/espera GPU/NV0039 ms | Fallos mayores 1/2 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| row81-a | 2.85 / 0.955 / 25.20 | 136.72/163.20/178.89/188.47 | 7.314 / 5.44 | 71.64 / 20.20 | 1521.9 | 7.58/27.30/1.42 | 2/10 |
| row81-b | 1.04 / 0.390 / 24.59 | 135.50/159.53/172.86/175.14 | 7.380 / 5.73 | 72.07 / 20.25 | 1518.8 | 7.50/27.29/1.41 | 64/3 |
| rowbuild-a | 4.04 / 1.391 / 30.02 | 132.08/161.08/172.09/210.07 | 7.571 / 5.30 | 67.69 / 18.70 | 1423.1 | 6.76/24.52/1.44 | 9/3 |
| rowbuild-b | 1.05 / 0.431 / 30.02 | 132.87/160.21/170.28/176.32 | 7.526 / 5.76 | 68.82 / 18.64 | 1425.7 | 6.69/24.15/1.37 | 21/16 |

Se mantuvo desactivado: la CPU de la tarea bajó en cada par, pero ambas comparaciones entre
compilaciones perdieron rendimiento. El peor intervalo de `rowbuild-a1` (n.º 56) tuvo 33.13 ms
de espera Unlock y ningún fallo mayor. `row81-restored` (150, predeterminado):
130.34/158.62/166.01 ms, 7.672 flips/s, mínimo 5.87, Unlock 29.88 ms y cero fallos mayores. Sin
pérdidas de traza o CPU ni esperas FIFO ≥90 ms. Sin volumen de transferencias. Correlacionar
los huecos de despacho de Upsample con planificación y DMA.

CTest 3/3, 22,752 comparaciones de funciones hoja, 9 millones de elementos y 1,024 filas
sintéticas (GPR, LS, MXCSR). Para reproducción privada, asigná un directorio nuevo a
`PS3_K3_CAPTURE_KERNELS` con la opción activa y ejecutá
`K3_REPLAY_ROWS=/path/to/fixtures python3 tests/test_blurs.py k3_wws_01181e80`. `row81-replay`
(40 intervalos, 7.710 flips/s, 129.70/147.04/152.32 ms) confirmó ocho capturas 54C8 frente a
las filas traducidas. No se capturaron muestras reales 4C68. Esto no confirma paridad de
cuadros completos.

## ¿Qué libera Gfx.Post.Unlock?

Ejecutá `python3 profiling/post_dependency.py 100 build/captures/warm-integrated-resume` sobre
una [captura de campaña](performance.md). En esta traza de BCUS98234 1.00 se asociaron 97
esperas con `Unlock` (`4226AC02`). Para cada entrada en cola se comprueba la ranura anterior de
8 bytes durante la misma operación de encolado, se relaciona el decremento confirmado con el
contador de la barrera y se sigue la selección, entrada, PUT real al enlace FIFO detenido y
reanudación del consumidor.

| Tramo | Mediana |
| --- | ---: |
| Desde la detención de RSX hasta la reanudación | 28.441 ms |
| Desde la detención hasta la selección del hilo | 26.570 ms |
| Desde el contador a cero hasta retirar la barrera | 3 µs |
| Desde el retiro de la barrera hasta la selección del hilo | 1 µs |
| Selección a entrada / entrada a PUT | 10 / 10 µs |
| Duración de PUT | inferior a la precisión del registro |
| Desde el final de PUT hasta la reanudación del consumidor | 1.991 ms |

La barrera adyacente usó `1484E460` en 97/97 coincidencias. El último despacho observado en el
hilo que escribió cero fue Upsample en 96 casos y WWS `01204800` en uno. El retorno de la
rutina en el hilo que decrementó el contador, dentro de su último despacho `jm_post`, confirmó
los 96 casos de Upsample. La mediana entre el retorno y el cero fue 6 µs. El último retorno
observado de Upsample precedió a Unlock en una mediana de 21 µs. Son observaciones, no
direcciones fijas para saltar operaciones.

El FIFO debe esperar al productor, incluidas las escrituras finales visibles para el juego. La
demora de reactivación tras publicar difiere del costo del PUT. El reloj de referencia duerme 4
ms entre vaciados. En pares anteriores de 40 intervalos, `PS3_K3_POST_WAKE=1` redujo la mediana
tras PUT de 2,012 a 16 µs (40 y 38 esperas identificadas), pero el rendimiento solo pasó de
5.438 a 5.446 flips/s. La señal sigue siendo opcional.

En el pico trabajaron cinco hilos simultáneamente en posprocesamiento. Antes de la selección
quedaron 11.981 ms por enlace sin tareas instrumentadas activas. Incluye trabajo sin
clasificar, no mide núcleos ociosos. Upsample ocupó 4.133 ms y DoF 2.902 ms por enlace. CPU
acumulada por intervalo en toda la ventana: MLAA 40.15 ms, movimiento 19.14, DoF 16.87,
Upsample 12.03, viñeta 4.11 y desenfoque horizontal 2.31. La traza identifica además desenfoque
vertical y transposición. No sumar CPU de hilos, tiempos transcurridos ni medianas
independientes.

## Límites de la ejecución nativa

El [estudio de Guerrilla sobre
SPU](https://guerrilla-games.com/media/News/Files/GDC09-vanderLeeuw-KZ2SPUsCaseStudy.pdf)
describe los búferes RSX de baja resolución en XDR y el posprocesamiento SPU de Killzone 2. Las
[notas de
renderizado](https://www.guerrilla-games.com/media/News/Files/GDC09_Valient_Rendering_Technology_Of_Killzone_2_Extended_Presenter_Notes.pdf)
explican por qué construir listas de dibujo fuera de orden aún requiere barreras antes de
reutilizar bloques. Son referencias arquitectónicas, no pruebas sobre un contador concreto de
Killzone 3.

El código público de Project Helghast sí apunta a Killzone 3: [registro de
tareas](https://github.com/undecuple/project-helghast/blob/150d0d907b31aea3c371322e8b19276875c65969/port/spu/kz3_native_jobs.c),
[rutinas por
fila](https://github.com/undecuple/project-helghast/blob/150d0d907b31aea3c371322e8b19276875c65969/port/spu/kz3_native_post.c)
y
[DoF](https://github.com/undecuple/project-helghast/blob/150d0d907b31aea3c371322e8b19276875c65969/port/spu/kz3_native_dof.c).
Sus límites de tareas y reproducción diferencial sirven de referencia. Visari deriva los bucles
de su propia revisión y comprueba todos los registros y la memoria local, incluidos los
temporales. Los lotes AVX2 de DoF y la mezcla saturada se ejecutan en el hilo responsable sin
copiar el cuadro ni crear un grupo anidado de hilos.

La ruta experimental residente en Vulkan reúne 96 bloques. Requiere 4,768,128 bytes de entrada
frente a 3,686,400 de la escena compuesta. Sigue publicando el resultado de CPU mediante MFC y
despacha tras Unlock. Capturas anteriores de 40 intervalos midieron 39.27 ms de espera Unlock
con mezcla AVX2 y 39.53 ms al añadir cómputo de escena. No conviene trasladar más trabajo entre
CPU y GPU sin identificar antes los lectores del juego.

### Verificación de la vida útil de las transferencias DMA

En una captura de diagnóstico aparte, configurá `PS3_FTRACE_MEMORY=12910400:13800000` y ejecutá
`python3 profiling/post_memory.py <capture> 12`. El rango es específico de la escena observada.
La instrumentación añade trabajo y no sirve como referencia de rendimiento. Se distinguen
lecturas de origen NV0039 de escrituras de destino, se procesan primero las lecturas de filas
superpuestas y se registran por separado las confirmaciones de líneas atómicas.

El nuevo análisis de `event-copymap` encontró 135,804 PUT etiquetados Upsample en 12
intervalos. Para el destino 1280×720, los 44,236,800 bytes pasaron primero por una consulta de
textura y luego por una sobrescritura NV0039 registrada. Mediana desde el PUT final de escena
hasta Unlock: 40.95 µs. La observación no cubre lecturas PPU, copias cuyo destino esté fuera
del rango ni eventos sin instrumentar. La firma residente en LS también puede diferir de la del
consumidor de un búfer precargado. Conservar las publicaciones y notificaciones de reservas.

## Permutaciones de bytes de una sola fuente

Experimento `a07c1be` (revertido en `fe75bbf`): si ambos operandos SPU de `SHUFB` son el mismo
registro, el bit 4 del selector no puede cambiar la fuente. `up_shuffle_one` usa un `PSHUFB`
para los datos, ajusta el orden de bytes de cada palabra y añade los bytes especiales de
selección derivados de un vector de ceros. Extiende la especialización MLAA a los bucles de
máscara dinámica de Upsample, DoF y movimiento. No cambia permutaciones de dos fuentes,
máscaras fijas, DMA ni el planificador.

```sh
python3 tests/test_trio.py
python3 tests/test_blurs.py motion_blur depth_of_field mlaa
python3 tests/test_dof.py
python3 tests/test_upsample_replay.py /path/to/private/fixtures
```

Las pruebas cubren los 256 selectores, ambos ajustes de conversión de DoF y movimiento, 6,144
comparaciones de registros y memoria local de Upsample y 1,024 filas completas de muestreo. La
reproducción comprueba ocho estados capturados por bucle. El tiempo excluye copia y
verificación. En una prueba antes/después, el lote genérico `5368` tardó 4.94/4.55 µs y `5668`,
2.33/2.12 µs. Estos lotes miden aritmética local, no rendimiento por cuadro.

| Captura precalentada | Flips/s | Media / p95 / p99 ms | Mínimo del 1 % | FIFO CPU / enlaces (ms) | GPU ms / ocupación | Dibujos |
| --- | ---: | --- | ---: | --- | --- | ---: |
| `post-reference40` | 7.359 | 135.88 / 149.87 / 159.37 | 6.27 | 70.194 / 30.061 | 20.844 / 22.2% | 1,305.2 |
| `post-shuffle40-resume` | 7.386 | 135.40 / 151.59 / 176.46 | 5.67 | 70.927 / 28.734 | 21.011 / 22.4% | 1,305.2 |

Ambas ejecuciones tuvieron 7,160 tareas de Upsample, 3,840 de DoF y 2,560 de movimiento, sin
pérdidas de traza ni CPU. La CPU acumulada por intervalo pasó respectivamente de
12.42/18.93/20.53 a 12.55/18.79/20.31 ms. La diferencia media de 0.48 ms no es concluyente. El
intervalo más lento de la variante incluyó una espera LightProbes de 35.38 ms. No se puede
atribuir el peor p99 solo a la permutación. Conservar la ruta original.

## Localización del trabajo de posprocesamiento restante

`profiling/post_dependency.py` divide el tiempo sin tareas de posprocesamiento registradas en
cada límite de despacho. En `warm-integrated-resume` el tramo mayor siguió a `43C3F002` (2.555
ms por enlace). En dos capturas más breves ocupó 2.246 y 2.484 ms por enlace. Es una pista, no
una medición de ejecución. De las muestras de CPU en funciones identificadas de este módulo en
`post-reference40`, 215 de 217 correspondieron a `5610`. El efecto visual de la tarea no se
identificó de forma independiente.

El hook registra la entrada en `4030` y ambos retornos restaurados y comprueba la firma, pila y
enlace del juego mediante los auxiliares de traza WWS. `post-body40` registró 40 tareas
completas (2.83 ms de CPU por intervalo, 2.168 ms transcurridos por enlace asociado). Esta
compilación es anterior a la especialización Zen 3 de la unidad. Para aislar el bucle usá el
control con el mismo binario indicado abajo.

Dentro de `5610`, el bucle `5A60` realiza por iteración 209 lecturas de memoria local, 240
multiplicaciones o multiplicaciones con suma enteras, 48 conversiones de coma flotante a entero
y cinco escrituras vectoriales. La prueba inicial en `711C` puede omitirlo por completo. La
ruta nativa empieza solo al volver al inicio del bucle, verifica que LS sea privada, mantiene
el orden de acceso y restaura MXCSR. Conserva el trampolín separado y todas las operaciones de
canal fuera del bucle.

`python3 tests/test_blurs.py k3_wws_01184580` verifica un millón de conversiones con signo
frente a `spu_cflts`, incluidos desbordamientos y exponente 255. Después compara todos los
registros y bytes LS de 512 filas sintéticas con selectores aleatorios, escrituras que cruzan
el límite de memoria e iteraciones variables. Una prueba midió 42.866 ms de CPU del hilo en la
traducción y 27.497 ms en la ruta nativa, excluyendo copias de estado y comparación. Es una
prueba sintética, no una mejora medida en campaña.

### Comparación con el mismo binario

Con `K3_ZEN3_POST=ON`, usá `PS3_K3_POST_5A60=0` para el bucle traducido o `1` para el nativo.
Ambos modos usan el mismo destino de compilación. Usá carpetas de captura distintas y una caché
SPIR-V privada fija:

```sh
for mode in 0 1; do
    capture="build/captures/post-5a60-ab$mode"
    PS3_K3_POST_5A60=$mode python3 profiling/campaign.py "$capture" \
        --qa .local/qa --prime "$PRIME" -n 40 --cpu --tmp-hdd1 || break
    python3 profiling/post_dependency.py 40 "$capture"
done
python3 profiling/campaign_table.py build/captures/post-5a60-ab{0,1}
```

| Métrica, 40 intervalos con caché precalentada | `post-5a60-ab0` | `post-5a60-ab1` |
| --- | ---: | ---: |
| Tareas completas | 40 | 40 |
| CPU de la tarea media / mediana / p95 (ms) | 2.841 / 2.682 / 4.036 | 1.500 / 1.273 / 2.346 |
| Tiempo de la tarea por enlace identificado (ms) | 2.505 | 1.234 |
| Mediana de espera (37 coincidencias por modo, ms) | 20.327 | 20.317 |
| Mediana desde el final de PUT hasta la reanudación (ms) | 2.320 | 2.452 |
| RSX flips/s / Mínimo del 1 % | 7.298 / 6.19 | 7.510 / 6.42 |
| Media / p95 / p99 (ms) | 137.02 / 152.35 / 161.66 | 133.15 / 150.09 / 155.87 |
| FIFO total / CPU del hilo / esperas de enlace (ms) | 101.741 / 70.164 / 31.624 | 98.324 / 68.733 / 31.150 |
| Comando GPU buffers (ms) / ocupación | 20.879 / 22.1% | 20.949 / 20.8% |
| Dibujos por intervalo | 1,304.2 | 1,306.5 |
| Envío / espera de GPU / NV0039 (ms) | 6.997 / 30.863 / 1.478 | 7.147 / 29.059 / 1.376 |
| Fin de presentación (ms) / presentaciones del sistema | 0.758 / 68 | 0.772 / 68 |
| Enlaces ≥90 ms / eventos de traza perdidos / muestras de CPU perdidas | 0 / 0 / 0 | 0 / 0 / 0 |

Los mismos cinco hilos compartieron las tareas, una por intervalo en promedio. El muestreo de
CPU confirmó ejecución dentro de `up_5A60` solo con la opción activa. El control registró un
fallo mayor en un mapeo del dispositivo gráfico en el intervalo 39, que no fue el más lento. La
variante activa no tuvo fallos mayores. La reducción del 47% en CPU de la tarea es más clara
que el cambio de frecuencia de cuadros: la mediana de espera Unlock apenas varió y las esperas
de GPU fluctuaron.

### Prueba prolongada y decisión

El par de 100 intervalos invirtió el orden (primero nativo). Las cuatro capturas usaron la
compilación `5664dfb68a4631f390ba3e9815d1fde9880bfadc`, pilas protegidas, la misma caché SPIR-V
precalentada y HDD1 temporal. Cada captura larga registró exactamente una ejecución de
`01184580` por intervalo, repartidas entre cinco hilos.

| Métrica, 100 intervalos con caché precalentada | `post-5a60-long0` | `post-5a60-long1` |
| --- | ---: | ---: |
| CPU de la tarea media / mediana / p95 (ms) | 2.510 / 2.136 / 4.101 | 1.516 / 1.354 / 2.214 |
| Tiempo de la tarea por enlace identificado (ms) | 2.236 | 1.368 |
| Mediana de espera (96 coincidencias por modo, ms) | 28.435 | 28.449 |
| Mediana desde el final de PUT hasta la reanudación (ms) | 1.470 | 1.871 |
| Espera de Unlock por intervalo (ms) | 27.98 | 26.92 |
| RSX flips/s / Mínimo del 1 % | 7.224 / 5.61 | 7.300 / 5.70 |
| Media / p95 / p99 (ms) | 138.42 / 164.85 / 176.00 | 136.99 / 159.66 / 171.83 |
| FIFO total / CPU del hilo / esperas de enlace (ms) | 101.188 / 74.581 / 33.285 | 100.944 / 74.190 / 32.233 |
| Comando GPU buffers (ms) / ocupación | 20.163 / 21.0% | 20.222 / 21.1% |
| Dibujos por intervalo | 1,519.3 | 1,522.3 |
| Envío / espera de GPU / NV0039 (ms) | 7.106 / 27.144 / 1.373 | 7.146 / 26.938 / 1.348 |
| Fin de presentación (ms) / presentaciones del sistema | 0.817 / 176 | 0.800 / 173 |
| Enlaces ≥90 ms / eventos de traza perdidos / muestras de CPU perdidas | 0 / 0 / 0 | 0 / 0 / 0 |
| Muestras de fallos mayores | 0 | 3 |

La tarea nativa consumió **un 39.6% menos de CPU** y ocupó en promedio 0.868 ms menos por
enlace identificado. En este par el intervalo completo mejoró 1.43 ms. La mediana del tiempo
detenido apenas cambió. El promedio del escritor incluye todos los intervalos y no equivale a
la mediana de las esperas identificadas. Las mediciones respaldan la aritmética más rápida,
pero no justifican omitir la barrera ni afirmar una ganancia fija de FPS en todas las escenas.

Linux selecciona la ruta nativa en compilaciones de posprocesamiento Zen 3. Usá
`PS3_K3_POST_5A60=0` para comparar con el original o `-DK3_ZEN3_POST=OFF` para excluir la
especialización al compilar.
