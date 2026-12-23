# Mesa experimental para PowerVR GM9446

**BloodRose · OPPO Reno5 Lite CPH2205 · MediaTek MT6779 · Android arm64**

**La rosa 3D de BloodRose se vio en la pantalla del Reno5 Lite a 30,00 FPS de media.** La [prueba en el panel](docs/panel.md) duró 45 segundos y la versión 0.2 mantuvo la pantalla encendida hasta el cierre. El [fotograma de referencia](docs/rose-f72.png) a 1080 × 2400 se generó aparte con el lector de Android.

<p align="center"><a href="docs/scene.md"><img src="docs/rose-f72.png" width="238" alt="Rosa de BloodRose generada por la GM9446 sobre fondo oscuro con reflejos naranja"></a></p>

El renderizador usa Mesa 22.1.7, Zink y Vulkan de ColorOS F.72. Sigue pendiente acelerar la interfaz de [BloodRose](https://github.com/h0nda1337/bloodrose-cph2205) sobre su kernel Linux 6.6.89.

> **English** · Mesa Zink rendered a 41-petal 3D rose on the physical GM9446 through stock ColorOS Vulkan. The 45-second demo reached 30.00 FPS over the observed display interval. Acceleration on the custom kernel remains unverified. The experimental native PowerVR compiler profile is offline only.

## Qué funciona

| Ruta | Evidencia del 23 de diciembre de 2026 | Alcance |
| --- | --- | --- |
| [Panel físico, APK 0.2](docs/panel.md) | 1 321 presentaciones distintas en 44,00 s de muestra, con una única superficie de 1080 × 2290. | [Datos de las dos versiones](data/panel-f72.json). La espera del sistema se conservó en 30 segundos. |
| [Cadencia durante 45 s](docs/sustain.md) | En dos procesos sin lecturas intermedias, **2 700 de 2 700** cuadros en movimiento a tiempo. Con 14 lecturas intermedias por proceso llegaron a tiempo 2 699 de 2 700. | Reloj de 30 Hz y ventana privada a 1080 × 2400. Se publica el único intervalo omitido y la [comprobación del PNG](data/scene-recheck-f72.json). |
| [Un patrón por tres rutas](docs/compare.md) | Vulkan directo, GLES sobre Zink y GLES de fábrica. **255 imágenes**, 16 711 680 píxeles correctos y 2 789 088 muestras contadas por Vulkan. | [15 procesos físicos](data/compare-f72.json) y una referencia independiente de CPU. Incluye los fallos exploratorios de reutilización de búferes. |
| [Rosa 3D y biblioteca de la app](docs/scene.md) | 24 bits de profundidad. El dibujo inicial se recuperó al recrear la ventana. El peor de los 360 cuadros en movimiento tardó 23,06 ms en la prueba a 30 Hz. | [Siete variantes](data/scene-f72.json). Se midió la entrega al lector, hasta la señal del productor. |
| [Dos procesos](docs/bridge.md) | 3 pares de procesos × 16 imágenes de **1080 × 2400**. El [control sin reflejo](data/rose-bridge-f72.json) falló por los 999 808 píxeles previstos. | Zink → AHardwareBuffer → EGLImage → GLES del sistema. |
| [EGL + ventana Android](docs/window.md) | [Original](data/rose-window-f72.json) y [corregida](data/rose-window-recheck-f72.json), cada una con 3 procesos × 8 imágenes de **1080 × 2400**. **124 416 000 píxeles exactos** entre ambas. | Zink, Kopper y Vulkan WSI. Seis búferes distintos por proceso. |
| [Subida de texturas y tiempos](docs/pacing.md) | Al reemplazar 10,37 MB por cuadro, la mediana bajó de **19,59 a 11,17 ms** y el p95 de **27,17 a 12,678 ms**. | 240 muestras estables por ruta. La espera inicial se mide por separado. |
| EGL + GLES · [inicial](data/rose-egl-f72.json), [reconstrucción](data/rose-egl-rebuild-f72.json) y [regresión](data/rose-egl-regression-f72.json) | 8 procesos × 4 imágenes de 64 × 64. **131 072 píxeles exactos**. | EGL 1.5, OpenGL ES 2.0, GLSL ES 1.00, textura RGBA de 2 × 2. |
| [OpenGL + OSMesa](data/rose-zink-f72.json) | 4 procesos × 2 imágenes de 64 × 64. **32 768 píxeles exactos**. | OpenGL 2.1, 8 triángulos por imagen y dos vías de lectura. |
| [Zink 26.3.3](docs/architecture.md) | Compilación cruzada ARM64. | Faltan dos extensiones obligatorias en el Vulkan del equipo. |
| [PowerVR nativo 26.3.3](docs/architecture.md#powervr-nativo) | Bibliotecas compiladas y un programa de vértices para el BVNC 24.50.208.504. | Compilación fuera del teléfono. Dos parámetros del compilador son provisionales. |

Las pruebas de 64 × 64 comprobaron **163 840 píxeles en 40 imágenes**. La [prueba de ventana](docs/window.md) comprueba otros **20 736 000 píxeles por proceso** en los búferes entregados por Android. Las pruebas de ventana en un proceso, EGL y OpenGL usaron `zink (PowerVR Rogue GM9446)` y terminaron con código 0. Se retiraron los archivos temporales. Estos ensayos previos a la demo se hicieron sin instalar aplicaciones. Las particiones y las bibliotecas del sistema se conservaron en todas las pruebas.

Zink avisa de tres funciones ausentes relacionadas con polígonos sin relleno, bordes de textura y líneas. Las escenas evitan esas funciones. Las comparaciones de píxeles miden exactitud. La cadencia se mide por separado. Siguen pendientes el consumo de batería, la conformidad y la atribución del trabajo de composición del sistema.

## Entrega de texturas

Zink seguía buscando después de encontrar el lote solicitado y conservaba trabajo ya terminado. Tras [corregir la búsqueda y comprobar la señal del lote más antiguo](docs/pacing.md), la serie con subidas completas pasó de 239 a 0 cuadros por encima de 16,67 ms en 240 muestras. El primer dibujo aún tarda más. El ensayo mide hasta que un lector puede consumir la imagen, fuera del panel.

## Cómo se conecta todo

```text
rose-vk → Vulkan de ColorOS → imagen RGBA → búfer de lectura y consulta de cobertura
rose-pattern → GLES en Zink o GLES del sistema → ventana → AImageReader
rose-preview → librose_panel → EGL / GLES de Mesa → Zink → Vulkan → AImageReader
rose-bridge → Zink → Vulkan → ventana → AHardwareBuffer → rose-consumer → GLES → ventana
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
python3 -B tools/vulkan_check.py data/compare-f72.json
python3 -B tools/preview.py data/scene-f72.json --png docs/rose-f72.png
python3 -B tools/sustain.py data/sustain/01-endpoints.json data/sustain/02-periodic.json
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
- [Comparar Vulkan, Zink y GLES con la misma imagen](docs/compare.md)
- [Rosa 3D, mediciones y APK de prueba](docs/scene.md)
- [Duración completa de la demostración y efecto de leer píxeles](docs/sustain.md)
- [Dos procesos y un búfer compartido entre Mesa y GLES](docs/bridge.md)
- [Ventana de Android, entrega de búferes y sincronización](docs/window.md)
- [Tiempos por fase, inicio y control con GLES de fábrica](docs/pacing.md)
- [Resultados, fallos observados y correcciones](docs/results.md)
- [Arquitectura, fuentes y siguientes hitos](docs/architecture.md)
- [Versiones y huellas de los archivos originales](config/sources.json)
- [Licencia del código nuevo](LICENSE) y [atribución de terceros](NOTICE.md)

Se publican parches pequeños sobre dos versiones concretas de Mesa. Las fuentes completas se obtienen de los servidores de los proyectos originales. Los blobs de firmware, los controladores de fabricante y las imágenes de partición quedan fuera del repositorio.
