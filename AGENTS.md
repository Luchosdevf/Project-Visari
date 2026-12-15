# Guía de desarrollo de Project Visari

Solo Linux x86-64. Versión objetivo: Killzone 3 BCUS98234 1.00. Mantené la
documentación pública en español y describí el estado como **prueba de concepto
inicial (Early Proof of Concept)**. Consultá el [alcance](README.md), la
[preparación](docs/build.md) y los [límites de la traducción](docs/architecture.md).

## Antes de cambiar el código

- Revisá `git status -sb`, la revisión actual, las opciones locales de compilación
  y las sesiones activas. Preservá los cambios del usuario, las partidas y el disco
  original. No detengas ni reinicies sesiones interactivas ni les envíes entradas.
- Leé el [registro de mediciones](docs/performance.md) y las
  [notas de posprocesamiento](docs/post-processing.md) antes de repetir trabajo.
  Indicá el cuello de botella, el cambio propuesto, la referencia y los criterios de rechazo.
- Mantené el código en `src/`, `src/policy/` y `src/hooks/`. Regenerá a partir
  de entradas verificadas. No edites traducciones generadas como solución
  permanente. Los cambios del SDK van en `sdk/patches/` o `sdk/overlay/`
  (ver [sdk/README.md](sdk/README.md)). Aplicá los parches en orden de nombre
  de archivo. Probalos sobre una copia limpia de la revisión fija, además del SDK local.

## Ciclo de medición y optimización

1. **Compilar y medir la referencia.** Seguí el README para la generación inicial.
   Para cambios incrementales ejecutá `cmake --build build --parallel 4` y
   `ctest --test-dir build --output-on-failure`. Si se interrumpe el enlace,
   comprobá `readelf -d build/Killzone3Recomp` antes de ejecutar. Usá la vista
   sin videos y control manual en las pruebas interactivas. Conservá MLAA
   original y DoF al 100 % como referencia. F3 alterna el panel y F4 sirve para diagnóstico.
2. **Medir el rendimiento.** Usá la ruta aislada de abajo. Separá los FPS de
   presentación interactivos, los flips de RSX por segundo y las presentaciones
   del sistema. Registrá media, p95, p99, mínimo del 1 %, pausas máximas,
   muestras de CPU, tiempo de CPU y total del FIFO, esperas de enlaces y
   barreras, transferencias, dibujos, tiempo de comandos GPU y ocupación si
   está disponible. Indicá los datos que falten. No sumes esperas superpuestas,
   tiempos de CPU de hilos paralelos ni tiempos simultáneos de CPU y GPU.
3. **Localizar el trabajo limitante.** Revisá `profile.txt`, `stalls.txt`,
   `faults.txt`, `cpu.txt` si existe y `runtime.log`. Correlacioná los intervalos
   lentos con productores FIFO, tareas WWS, residencia, fallos de página y
   planificación del sistema. Una función costosa puede estar fuera de la ruta crítica.
4. **Cambiar una sola variable.** Priorizá C/C++ nativo y la reducción de
   despachos, asignaciones y copias. Usá SIMD con comprobaciones o cómputo
   Vulkan cuando las mediciones lo justifiquen. Conservá una referencia
   seleccionable. Evitá ajustes ajenos, bajar la resolución, omitir efectos o
   cambiar la sincronización sin evidencia.
5. **Recompilar y repetir.** Mantené la misma revisión del disco, plantilla
   HDD0, caché inicial de shaders, controlador, opciones, instrumentación, ruta
   y cantidad de intervalos. Ejecutá en serie, con una carpeta nueva por
   captura. Invertí el orden A/B al repetir y separá las pruebas en frío de
   las que usan caché precalentada.
6. **Comparar.** Primero verificá eventos perdidos, fallos de página mayores,
   entradas reconocidas, escena, dibujos y transferencias. Compará tiempos
   globales y por etapa normalizados por carga. Conservá los valores atípicos
   y los intentos fallidos. Un pico de FPS no demuestra una mejora sostenida.
7. **Adoptar solo cambios validados.** Exigí mejoras repetibles, equivalencia
   diferencial, ausencia de regresiones observadas y una ejecución sin forzar
   la opción. Probá restos escalares, alineación, valores excepcionales, datos
   reales y escenas afectadas. Compará píxeles y memoria visible para el juego cuando corresponda.
8. **Mantener opcionales los resultados inconclusos.** Documentá la opción,
   su valor predeterminado, el comando de referencia, el resultado y las dudas
   pendientes. `K3_OPT_PPU_VM` y `K3_OPT_PPU_VMX` están desactivadas por defecto.
   FXAA y `PS3_K3_SCENE_COMPUTE=1` son experimentos, no referencias de fidelidad.
9. **Revertir regresiones.** Si baja el rendimiento, se alteran píxeles, aparecen
   errores o empeora la estabilidad, revertí solo el cambio responsable.
   Recompilá y verificá la recuperación. Conservá el trabajo ajeno.
10. **Registrar cada prueba.** Añadí una nota breve en español a `docs/performance.md`
    o al registro del subsistema. Incluí revisión, hipótesis, ruta, configuración,
    identificadores de capturas, intervalos, métricas comparadas, fallos, evidencia
    de corrección, decisión y siguiente pregunta. Mantené privadas las trazas
    sin procesar y las rutas específicas del equipo.

## Capturas aisladas

Prepará `.local/qa/disc` con `python3 tools/disc_view.py "$DISC" .local/qa/disc`
y una copia independiente de un HDD0 funcional en `.local/qa/hdd0`. Nunca
dirijas escrituras de prueba a las partidas interactivas. Automatizá entradas
solo en pruebas sin ventana. El lanzador copia HDD0 y crea un HDD1 nuevo.
Revisá el espacio libre en disco y en `/dev/shm`. Usá el mismo `--prime`
con datos en ambas ejecuciones.

```sh
# Ejemplo: comparar la verificación completa de texturas original y acelerada.
PS3_RSX_XXH3=0 python3 profiling/campaign.py build/captures/ref \
    --qa .local/qa --prime build/spirv-cache --tmp-hdd1 --cpu -n 100
PS3_RSX_XXH3=1 python3 profiling/campaign.py build/captures/trial \
    --qa .local/qa --prime build/spirv-cache --tmp-hdd1 --cpu -n 100
python3 profiling/campaign_table.py build/captures/ref build/captures/trial
```

El ejemplo requiere libxxhash al configurar. `--cpu` utiliza eventos perf de
Linux. Revisá permisos y muestras perdidas. Para Botzone sin conexión, agregá
`--botzone` a ambos comandos con nombres de captura nuevos. Verificá el
despliegue en `route.ppm`: pueden variar la aparición, el objetivo y la cámara.
Descartá los intervalos que correspondan a menús, cargas o bloqueos.

## Corrección y publicación

- Preservá el estado activo PPU y SPU, los bytes de LS, la aritmética de coma
  flotante, la visibilidad DMA, las reservas, las etiquetas, el orden de dibujo
  y la finalización real de la GPU. Conservá `GCM_FIFO_PARK_RESYNC=0`: omitir
  un salto a su propia dirección impidió liberar un semáforo. No omitas PUT
  ni `Gfx.Post.Unlock`. Respetá el orden de bytes y el paso entre filas de R32F.
- Hacé cambios acotados y reversibles. Revisá `git diff --cached --check`,
  `git diff --cached --stat` y el contenido preparado. Inspeccioná todo el
  historial saliente, incluidos binarios y enlaces simbólicos. `.gitignore`
  no protege archivos ya registrados.
- Nunca publiques archivos del juego, traducciones de su código, firmware,
  claves, partidas, capturas, shaders binarios, datos de prueba privados,
  credenciales, volcados de fallos ni compilaciones locales. Conservá los
  avisos de los proyectos originales. Publicá únicamente referencias con
  autorización explícita. Nunca subas ramas privadas de desarrollo ni hagas
  una réplica completa del repositorio de trabajo.
