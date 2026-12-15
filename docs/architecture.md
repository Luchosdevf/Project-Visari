# Arquitectura del entorno de ejecución

## Del disco al ejecutable nativo

Cada función compilada para el equipo corresponde a una dirección de una
revisión concreta del juego. El port sigue cargando el ELF del usuario para
inicializar la memoria emulada. Los datos originales, los descriptores de
programa, los puntos de entrada de las importaciones y las direcciones
virtuales siguen siendo necesarios después de la traducción.

```text
Traducción PPU y memoria emulada
    │  Llamadas, importaciones HLE y operaciones de las colas SPURS
    ▼
Gestor WWS → módulos SPU residentes ⇄ intérprete
    │  DMA, etiquetas, reservas y publicación de comandos
    ▼
Consumidor FIFO de la RSX → preparación de dibujos y texturas → Vulkan
    │                                                           │
    └──────────────── resultados visibles para el juego ◀────────┘
```

### Alcance de la traducción

El cargador PPU identifica 40.477 descriptores de procedimientos y 376
importaciones del firmware. El traductor limita el código ejecutable a
`0xDFBBD4`, antes de la región de datos de solo lectura. Las 63.608 funciones
incluyen destinos de saltos y puntos de entrada intermedios, por lo que no
equivalen a 63.608 rutinas independientes del código fuente original.

El inventario automático de SPU indica `complete=false` para esta revisión.
`build_spu_workloads.py` registra 17 entradas. Para los índices 10 a 14,
`tools/policies.py` procesa por separado cuatro tareas Havok y Edge Inflate.
Detecta funciones dentro de rangos ejecutables delimitados y conserva las
direcciones de memoria local a ambos lados de los huecos. El gestor, esas
cinco tareas y 44 tareas WWS suman 50 unidades de compilación. Que un módulo
se compile no implica que esté activo.

`tools/lift_gfx.py` valida las huellas de once tareas. Su orden define la
máscara `PS3_K3_GFX_LIFTS`, que un constructor evalúa antes de `main`.

| Valor | Selección |
| --- | --- |
| `0` | Ejecuta todo este conjunto con el intérprete. |
| `1855` | Valor predeterminado de Linux: bits 0, 1, 2, 3, 4, 5, 8, 9 y 10. |
| `1823` | Omite 010F2180. |
| `783` | Omite además 01191700 y 0104E880. |
| `263` | Recupera el conjunto anterior, también sin 01031280 ni 01041100. |

Las firmas y los datos de registro se generan a partir de la imagen local.
El despachador debe reconocer la imagen residente actual. No basta con que
la dirección fuera válida antes de una transferencia DMA.

Linux registra `Gfx.Scene.KdTree` por separado. `PS3_K3_KDTREE=0` selecciona
la referencia interpretada. En el posprocesamiento Zen 3, `PS3_K3_UPSAMPLE_FIXED=1`
usa permutaciones precalculadas solo tras verificar todos los bytes selectores.
Si alguno difiere, o con `PS3_K3_UPSAMPLE_FIXED=0`, se usa la ruta dinámica.

### Mantenimiento de adaptaciones locales

`src/hooks/*.hook` guarda las adaptaciones nativas sin incluir la traducción
original en Git. `tools/generate.py` rechaza los archivos cuya huella no coincide.
Una línea `@@ offset count` consume `count` líneas desde la posición `offset`,
contada desde cero en el archivo **original**. Allí se inserta el texto hasta
el marcador siguiente. Los rangos deben estar ordenados y no superponerse.
Por ejemplo, `@@ 3 0` inserta texto después de las tres primeras líneas sin
desplazar las coordenadas de los cambios posteriores.

Los hooks PPU renombran cinco implementaciones de fibras, añaden una llamada
condicional a FXAA y registran escrituras condicionales exitosas. Los hooks SPU
añaden instrumentación y llaman a rutinas nativas en puntos concretos de los
bucles. Siempre que sea posible, modificá `src/policy/`. Al actualizar el SDK,
revisá las diferencias antes de cambiar la huella de un hook. Regenerá en un
directorio nuevo y ejecutá las pruebas diferenciales correspondientes.

## Condiciones que deben preservarse

- `src/ppu_fibers.cpp` conserva la pila emulada, los marcos de llamada nativos
  y el estado de despacho al cambiar de fibra. `src/spurs_queue.cpp` adapta
  la inicialización y las señales de las colas a las estructuras del juego.
- Los bucles SPU nativos usan memoria local privada. Los puntos de vigilancia,
  las sondas o un estado incompatible activan la ruta original. La ruta rápida
  debe conservar registros activos, bytes locales, flujo de control y aritmética
  de coma flotante.
- El intérprete decodifica los operandos en el manejador seleccionado. Un límite
  superior por imagen descarta transferencias de control imposibles. Las
  operaciones de canal y servicio que pueden cambiar la imagen residente
  actualizan el límite. Este no almacena instrucciones ni direcciones válidas.
- El consumidor FIFO mantiene el orden de comandos, GET, etiquetas, referencias,
  transferencias y barreras reales. Un salto a su propia dirección puede estar
  esperando a un productor. `GCM_FIFO_PARK_RESYNC=0` conserva esa espera.
  Al omitirla se perdió la liberación de un semáforo durante una cinemática.
  Usá `--fifo legacy` para comparar.
- Vulkan mantiene dos vías de trabajo en curso y agrupa hasta 32 comandos
  cuando la sincronización lo permite. Las copias de color, los datos de
  profundidad y los informes deben completarse en orden. El cómputo y la
  reutilización de recursos reducen conversiones y asignaciones sin eliminar
  esas dependencias.

## Límites de la prueba de concepto

El reloj de cuadros, la emulación de alto nivel (HLE) y el intérprete siguen
activos durante la partida. Mantener toda la escena en la GPU aún es experimental:
en las pruebas se duplicó la composición en CPU y siguieron siendo necesarias
las transferencias DMA. Acelerar una rutina puede trasladar la espera a otro
productor. Por eso se comprueban tanto la equivalencia local como los tiempos
de cuadro completos antes de adoptar una optimización.
