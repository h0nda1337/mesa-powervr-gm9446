# Mesa experimental para PowerVR GM9446

**BloodRose · OPPO Reno5 Lite CPH2205 · MediaTek MT6779 · Android arm64**

**Zink ya entrega imágenes de 1080 × 2400 a una ventana nativa de Android en el Reno5 Lite físico.** Mesa 22.1.7 ejecuta shaders de OpenGL ES mediante el controlador Vulkan de ColorOS F.72. Después de cada `eglSwapBuffers`, un lector de imágenes de Android recibe el búfer y la prueba compara todos los píxeles con el patrón esperado. Esta ventana se mantiene fuera de pantalla. La aceleración de la interfaz de [BloodRose](https://github.com/h0nda1337/bloodrose-cph2205) con su propio kernel sigue pendiente.

> **English** · Experimental Android arm64 builds. Zink renders through stock Vulkan on a physical GM9446 and presents to a private Android BufferQueue at 1080 × 2400. An AImageReader consumer checks each pixel. This is off-display. The native PowerVR compiler profile is offline only. No flashable images or proprietary binaries are included.

## Qué funciona

| Ruta | Evidencia del 23 de diciembre de 2026 | Alcance |
| --- | --- | --- |
| [EGL + ventana Android](docs/window.md) | [Original](data/rose-window-f72.json) y [corregida](data/rose-window-recheck-f72.json), cada una con 3 procesos × 8 imágenes de **1080 × 2400**. **124 416 000 píxeles exactos** entre ambas. | Zink, Kopper y Vulkan WSI. Seis búferes distintos por proceso. |
| [Subida de texturas y tiempos](docs/pacing.md) | Al reemplazar 10,37 MB por cuadro, la mediana bajó de **19,59 a 11,17 ms** y el p95 de **27,17 a 12,678 ms**. | 240 muestras estables por ruta. La espera inicial se mide por separado. |
| EGL + GLES · [inicial](data/rose-egl-f72.json), [reconstrucción](data/rose-egl-rebuild-f72.json) y [regresión](data/rose-egl-regression-f72.json) | 8 procesos × 4 imágenes de 64 × 64. **131 072 píxeles exactos**. | EGL 1.5, OpenGL ES 2.0, GLSL ES 1.00, textura RGBA de 2 × 2. |
| [OpenGL + OSMesa](data/rose-zink-f72.json) | 4 procesos × 2 imágenes de 64 × 64. **32 768 píxeles exactos**. | OpenGL 2.1, 8 triángulos por imagen y dos vías de lectura. |
| [Zink 26.3.3](docs/architecture.md) | Compilación cruzada ARM64. | Faltan dos extensiones obligatorias en el Vulkan del equipo. |
| [PowerVR nativo 26.3.3](docs/architecture.md#powervr-nativo) | Bibliotecas compiladas y un programa de vértices para el BVNC 24.50.208.504. | Compilación fuera del teléfono. Dos parámetros del compilador son provisionales. |

Las pruebas de 64 × 64 comprobaron **163 840 píxeles en 40 imágenes**. La [prueba de ventana](docs/window.md) comprueba otros **20 736 000 píxeles por proceso** en los búferes entregados por Android. Las pruebas de exactitud usaron `zink (PowerVR Rogue GM9446)` y terminaron con código 0. Se retiraron los archivos temporales. No hubo cambios de particiones, instalación de aplicaciones, ventanas visibles ni sustitución de bibliotecas del sistema.

Zink avisa de tres funciones ausentes relacionadas con polígonos sin relleno, bordes de textura y líneas. Las escenas evitan esas funciones. Miden exactitud, sin evaluar FPS, duración de batería, conformidad Khronos ni aceleración de SurfaceFlinger.

## Qué cambió en la última prueba

Zink seguía buscando después de encontrar el lote solicitado y conservaba trabajo ya terminado. Tras [corregir la búsqueda y comprobar la señal del lote más antiguo](docs/pacing.md), la serie con subidas completas pasó de 239 a 0 cuadros por encima de 16,67 ms en 240 muestras. El primer dibujo aún tarda más. El ensayo mide hasta que un lector puede consumir la imagen, fuera del panel.

## Cómo se conecta todo

```text
rose-window → EGL de Mesa → GLES 2 → Zink → Vulkan de ColorOS → ventana → AImageReader
rose-egl    → EGL de Mesa → GLES 2 → Zink → Vulkan de ColorOS → pbuffer
rose-zink   → OSMesa      → GL 2.1 → Zink → Vulkan de ColorOS → búfer de OSMesa

rose.cl     → mesa_clc → SPIR-V → pco_clc → programa USC local
```

Zink traduce los comandos gráficos a Vulkan. En este teléfono el controlador de fábrica aporta Vulkan 1.1.131. En el kernel experimental hará falta un proveedor Vulkan operativo antes de poder reutilizar esa ruta.

## Empezar

Consulta el [perfil Vulkan reducido](data/cph2205-f72.json) y ejecuta las [pruebas locales](tests/test_experiments.py) sin conectar un teléfono.

```sh
python3 tools/vk_caps.py
python3 -B tools/pace.py data/pace/fixed
python3 -B -m unittest discover -s tests -v
```

Para construir la prueba de Android con Linux x86-64, Python 3.12 y el NDK r27d, prepara primero las [dependencias](docs/build.md).

```sh
python3 tools/build.py window --ndk "$ANDROID_NDK_ROOT" --out out/window --fetch -j 4
python3 tools/run_android.py out/window/rose-window --digest
```

La compilación y el cálculo de la huella son locales. La ejecución en el teléfono es un paso explícito que requiere ADB autorizado y el modelo y sistema exactos. Consulta las [instrucciones de ejecución](docs/build.md#ejecutar-en-el-oppo) antes de usarlo.

## Material del proyecto

- [Compilación, herramientas y artefactos](docs/build.md)
- [Ventana de Android, entrega de búferes y sincronización](docs/window.md)
- [Tiempos por fase, inicio y control con GLES de fábrica](docs/pacing.md)
- [Resultados, fallos observados y correcciones](docs/results.md)
- [Arquitectura, fuentes y siguientes hitos](docs/architecture.md)
- [Versiones y huellas de los archivos originales](config/sources.json)
- [Licencia del código nuevo](LICENSE) y [atribución de terceros](NOTICE.md)

Se publican parches pequeños sobre dos versiones concretas de Mesa. Las fuentes completas se obtienen de los servidores de los proyectos originales. Los blobs de firmware, los controladores de fabricante y las imágenes de partición quedan fuera del repositorio.
