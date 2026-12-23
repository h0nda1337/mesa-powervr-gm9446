# Mesa experimental para PowerVR GM9446

**BloodRose · OPPO Reno5 Lite CPH2205 · MediaTek MT6779 · Android arm64**

En el Reno5 Lite físico, Mesa 22.1.7 dibujó mediante Zink sobre el controlador Vulkan de ColorOS F.72. La prueba con EGL 1.5 y OpenGL ES 2.0 ejecutó shaders, muestreó una textura y verificó su contenido píxel por píxel. La aceleración de la interfaz de [BloodRose](https://github.com/h0nda1337/bloodrose-cph2205) con su propio kernel sigue pendiente.

> **English** · Experimental patch set and reproducible Android builds. Two off-screen demos passed on a physical GM9446 using the stock Vulkan driver. The native PowerVR compiler profile is offline only. This repository contains no flashable images or proprietary binaries.

## Qué funciona

| Ruta | Evidencia del 23 de diciembre de 2026 | Alcance |
| --- | --- | --- |
| EGL + GLES · [primera compilación](data/rose-egl-f72.json) y [reconstrucción limpia](data/rose-egl-rebuild-f72.json) | 7 procesos entre las dos compilaciones × 4 imágenes de 64 × 64. **114 688 píxeles exactos**. | EGL 1.5, OpenGL ES 2.0, GLSL ES 1.00, textura RGBA de 2 × 2. |
| [OpenGL + OSMesa](data/rose-zink-f72.json) | 4 procesos × 2 imágenes de 64 × 64. **32 768 píxeles exactos**. | OpenGL 2.1, 8 triángulos por imagen y dos vías de lectura. |
| [Zink 26.3.3](docs/architecture.md) | Compilación cruzada ARM64. | Faltan dos extensiones obligatorias en el Vulkan del equipo. |
| [PowerVR nativo 26.3.3](docs/architecture.md#powervr-nativo) | Bibliotecas compiladas y un programa de vértices para el BVNC 24.50.208.504. | Compilación fuera del teléfono. Dos parámetros del compilador son provisionales. |

Los once procesos de validación usaron `zink (PowerVR Rogue GM9446)` y terminaron con código 0. Se comprobaron **147 456 píxeles en 36 imágenes**, contando cada posición una sola vez por imagen. Se retiraron los archivos temporales. No hubo cambios de particiones, instalación de aplicaciones, ventanas visibles ni sustitución de bibliotecas del sistema.

Zink avisa de tres funciones ausentes relacionadas con polígonos sin relleno, bordes de textura y líneas. Las dos escenas evitan esas funciones. Miden exactitud, sin evaluar FPS, duración de batería, conformidad Khronos ni aceleración de SurfaceFlinger.

## Cómo se conecta todo

```text
rose-egl   → EGL de Mesa → OpenGL ES 2.0 ─┐
                                          ├→ Gallium Zink → Vulkan de ColorOS → GM9446
rose-zink  → OSMesa      → OpenGL 2.1 ────┘

rose.cl    → mesa_clc → SPIR-V → pco_clc → programa USC local
```

Zink traduce los comandos gráficos a Vulkan. En este teléfono el controlador de fábrica aporta Vulkan 1.1.131. En el kernel experimental hará falta un proveedor Vulkan operativo antes de poder reutilizar esa ruta.

## Empezar

Consulta el [perfil Vulkan reducido](data/cph2205-f72.json) y ejecuta las [pruebas locales](tests/test_experiments.py) sin conectar un teléfono.

```sh
python3 tools/vk_caps.py
python3 -B -m unittest discover -s tests -v
```

Para construir la prueba de Android con Linux x86-64, Python 3.12 y el NDK r27d, prepara primero las [dependencias](docs/build.md).

```sh
python3 tools/build.py egl --ndk "$ANDROID_NDK_ROOT" --out out/egl --fetch -j 4
python3 tools/run_android.py out/egl/rose-egl --digest
```

La compilación y el cálculo de la huella son locales. La ejecución en el teléfono es un paso explícito que requiere ADB autorizado y el modelo y sistema exactos. Consulta las [instrucciones de ejecución](docs/build.md#ejecutar-en-el-oppo) antes de usarlo.

## Material del proyecto

- [Compilación, herramientas y artefactos](docs/build.md)
- [Resultados, fallos observados y correcciones](docs/results.md)
- [Arquitectura, fuentes y siguientes hitos](docs/architecture.md)
- [Versiones y huellas de los archivos originales](config/sources.json)
- [Licencia del código nuevo](LICENSE) y [atribución de terceros](NOTICE.md)

Se publican parches pequeños sobre dos versiones concretas de Mesa. Las fuentes completas se obtienen de los servidores de los proyectos originales. Los blobs de firmware, los controladores de fabricante y las imágenes de partición quedan fuera del repositorio.
