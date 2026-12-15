# Desarrollo en Windows con WSL2 y WSLg

El lanzador experimental ejecuta la compilación de Linux x86-64 en WSL2.
WSLg muestra la ventana SDL2/X11 en el escritorio de Windows. Git Bash por
sí solo no ejecuta el ELF. No hay un ejecutable nativo de Windows. Necesitás
tu propia copia legible del [disco BCUS98234 1.00](build.md#archivos-locales).
No compartas el disco, el código generado, las partidas ni la caché de shaders.

## 1. Preparar Windows

Usá Windows x86-64 con WSL2 y WSLg actualizados y un controlador gráfico
compatible con WSL. Para una instalación nueva, abrí PowerShell como administrador:

```powershell
wsl --install -d Ubuntu-24.04
wsl --update
```

Reiniciá si se solicita y configurá la cuenta de Ubuntu. `wsl -l -v` debe
mostrar la versión **2** de la distribución. Si ya tenés Ubuntu instalado,
omití la instalación y abrilo con `wsl -d Ubuntu-24.04`.

## 2. Preparar el entorno Linux

En la **terminal de Ubuntu**:

```bash
sudo apt update
sudo apt install git build-essential clang lld cmake ninja-build python3 \
    pkg-config libsdl2-dev libcairo2-dev libx11-dev libvulkan-dev \
    mesa-vulkan-drivers vulkan-tools glslang-dev glslang-tools spirv-tools libxxhash-dev
cd ~
git clone https://github.com/Luchosdevf/Project-Visari.git
cd Project-Visari
vulkaninfo --summary
```

Conservá el repositorio en `~/Project-Visari`, dentro del sistema de archivos
de Linux. El generador usa enlaces simbólicos, rutas que distinguen mayúsculas
y permisos de ejecución. El disco puede permanecer en una unidad de Windows.
Para trabajar con VS Code, instalá la extensión WSL y ejecutá `code .` desde Ubuntu.

## 3. Compilar y ejecutar desde Windows

En **PowerShell sin privilegios de administrador**, copiá el lanzador y
reemplazá la ruta del ejemplo por la carpeta que contiene `PS3_GAME`.
Se admiten espacios. Omití la barra invertida final.

```powershell
$homeWSL = (wsl.exe -d Ubuntu-24.04 --exec printenv HOME).Trim().Replace('/', '\')
Copy-Item "\\wsl.localhost\Ubuntu-24.04$homeWSL\Project-Visari\scripts\visari.cmd" "$HOME\visari.cmd"
& "$HOME\visari.cmd" build "D:\Games\Killzone 3"
& "$HOME\visari.cmd" check
& "$HOME\visari.cmd" run
```

- `build` prepara el SDK y las traducciones privadas la primera vez, crea
  `.local/wsl-disc` sin videos, configura Clang y LLD sin especializaciones
  Zen 3, compila el juego y el programa de pruebas del SDK y ejecuta CTest.
- `check` abre una ventana Vulkan breve y comprueba la cadena de presentación,
  el dibujo con shaders y el píxel resultante.
- `run` repite esa comprobación antes de iniciar el juego. Una vez configurado,
  también podés abrir `visari.cmd` con doble clic. La distribución predeterminada
  es `Ubuntu-24.04`; para cambiarla, definí `VISARI_DISTRO`.

Desde **Ubuntu**, en `~/Project-Visari`, podés prescindir del `.cmd`:

```bash
bash scripts/wsl.sh build "/mnt/d/Games/Killzone 3"
bash scripts/wsl.sh check
bash scripts/wsl.sh run
```

Tras modificar C o C++, repetí `bash scripts/wsl.sh build`. Si falta memoria,
usá `VISARI_JOBS=1 bash scripts/wsl.sh build`. Para cambios en los hooks, el
generador o el SDK, seguí los [pasos de regeneración](build.md#generación-reproducible).
Si movés el disco, apartá solo `.local/wsl-disc` antes de compilar con la ruta
nueva. Conservá las partidas de `.local/hdd0`.

## Solución de problemas

- **No aparece la ventana:** comprobá `echo "$DISPLAY"` en Ubuntu. WSLg suele
  configurarlo automáticamente. Actualizá WSL y el controlador gráfico de
  Windows. Ejecutá `vulkaninfo --summary` dentro de la distribución. Si solo
  aparece un dispositivo de CPU como llvmpipe, el rendimiento puede ser muy
  bajo. WSLg no garantiza aceleración Vulkan. Revisá la línea `using device`.
  Si hay varios dispositivos, probá `PS3RECOMP_VK_DEVICE=1 bash scripts/wsl.sh run`
  con el índice correspondiente.
- **Mandos:** Linux puede no detectar los mandos de Windows. Con la ventana
  activa y sin mando SDL, usá Enter para Start, las flechas para navegar,
  Z para Cruz y X para Círculo. El teclado no emula la palanca derecha.
  F3 muestra u oculta el panel. Puede faltar el dato de ocupación de la GPU.
- **Colaboración:** trabajá en una rama independiente, mantené los archivos
  privados fuera de Git y seguí [AGENTS.md](../AGENTS.md). No compares
  directamente los tiempos de WSL con los de Linux nativo.

## Alcance de las pruebas

En CachyOS, una compilación portátil nueva sin las dos opciones Zen 3 superó
`readback`, `text_pages`, la prueba de ventana SDL2/Vulkan con shaders y una
captura aislada de campaña de 40 intervalos sin ventana. Esto valida únicamente
la parte de Linux. Falta comprobar los comandos de Windows, la presentación
con WSLg, el audio, los mandos y el rendimiento en un equipo con Windows.
