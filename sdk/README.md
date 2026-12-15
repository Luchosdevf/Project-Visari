# Integración de ps3recomp

Base: [`sp00nznet/ps3recomp`, revisión `a6d76c895f77eb30b90a806c830544e61821b77f`](https://github.com/sp00nznet/ps3recomp/tree/a6d76c895f77eb30b90a806c830544e61821b77f).
La [licencia MIT](LICENSE.ps3recomp) cubre el código original del SDK,
incluida la estructura adaptada del proyecto. Este repositorio no otorga
ninguna licencia sobre los datos del juego.

`tools/prepare_sdk.py` descarga esa revisión en un repositorio temporal,
extrae la versión exacta, aplica los parches con `git apply --index`, copia
los archivos adicionales y regenera las tablas del decodificador SPU y dos
encabezados de shaders de cómputo. `.local/ps3recomp/` solo aparece cuando
todos los pasos terminan correctamente. `--from-git` usa la revisión elegida,
sin incorporar cambios locales pendientes.

| Archivo o directorio | Función |
| --- | --- |
| `patches/runtime.patch` | HLE, memoria emulada, hilos, E/S, mandos y trazas |
| `patches/spu.patch` | SPURS, intérprete, traductor, DMA, módulos y coherencia |
| `patches/zzz-trace-gate.patch` | Agrupación de diagnósticos inactivos y pruebas de las dos rutas de despacho |
| `patches/zzzz-report-trace.patch` | Trazas de informes MAIN, cargas escalares vigiladas, copias RSX y filas leídas; prueba del formato de informes |
| `patches/zzzzz-report-batch.patch` | Lotes limitados de informes MAIN con confirmación explícita de Vulkan |
| `patches/zzzzzz-fp16-rows.patch` | Intercambio de bytes SSSE3 en filas de texturas FP16 lineales con paso entre filas |
| `patches/zzzzzzz-interp-samples.patch` | Muestras temporales de pasos SPU e identificadores de eventos de fibras PPU |
| `patches/zzzzzzz-present-rgb.patch` | Comparación RGB opcional tras completar las lecturas de Vulkan |
| `patches/video.patch` | GCM, procesamiento de comandos RSX, vértices, texturas y Vulkan |
| `patches/video_r32f.patch` | Publicación de profundidad escalar en memoria emulada antes de liberar las etiquetas |
| `patches/visari-session.patch` | Inicialización de fuentes según la revisión, sondeos opcionales del disco y diagnóstico de manejadores GCM |
| `patches/window-hud.patch` | Panel de rendimiento, tiempos de presentación y controles de diagnóstico |
| `patches/xxh3.patch` | Verificación completa opcional de cambios en texturas con libxxhash |
| `patches/zz-post-compute.patch` | Cola de cómputo independiente opcional y soporte de shaderInt64 para posprocesamiento |
| `patches/tests.patch` | Pruebas de regresión del SDK |
| `overlay/` | Encabezados, fuentes de shaders de cómputo y pruebas ausentes en la versión base |

Mantené las extensiones en `overlay/` con las rutas relativas del SDK original.
Para exportar cambios en archivos existentes, ejecutá `git diff --full-index HEAD -- <rutas>`
en la copia privada. Excluí las tablas de decodificación generadas y los
encabezados de shaders compilados. Comprobá los parches sobre una base limpia
antes de sustituir la copia local. Nunca agregues a Git todo el árbol del SDK.
