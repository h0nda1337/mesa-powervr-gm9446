# Validación física del 23 de diciembre de 2026

Este informe recoge la validación de 64 × 64. Consulta por separado la [entrega a una ventana de Android de 1080 × 2400](window.md).

## Qué se midió

Se usó un único OPPO Reno5 Lite CPH2205 con ColorOS `CPH2205_11_F.72`, su kernel de fábrica y el controlador Vulkan 5776728. Cada ejecución arrancó un proceso nuevo en un directorio temporal distinto. Cada registro publicado contiene una salida representativa de las ejecuciones con la misma salida filtrada. El informe omite identificadores personales y rutas de la máquina.

| Evidencia | Procesos | Imágenes por proceso | Píxeles comprobados | Diferencias |
| --- | ---: | ---: | ---: | ---: |
| [OpenGL 2.1 mediante OSMesa](../data/rose-zink-f72.json) | 4 | 2 | 32 768 | 0 |
| [EGL 1.5 y OpenGL ES 2.0](../data/rose-egl-f72.json) | 3 | 4 | 49 152 | 0 |
| [EGL tras reconstruir con el script publicado](../data/rose-egl-rebuild-f72.json) | 4 | 4 | 65 536 | 0 |
| [Regresión del pbuffer tras añadir la ventana](../data/rose-egl-regression-f72.json) | 1 | 4 | 16 384 | 0 |
| **Total de validación a 64 × 64** | **12** | **40 imágenes en total** | **163 840** | **0** |

La unidad de comparación es un píxel RGBA8 completo. Hay 4 096 posiciones por imagen y se exige igualdad de los cuatro canales. La doble lectura de OpenGL se cuenta una sola vez. Se repiten los mismos patrones para comprobar la consistencia entre procesos. Todas las ejecuciones de validación terminaron con `process_exit=0` y `temporary_directory_removed=yes`. Los intentos de desarrollo fallidos se documentan aparte.

### OpenGL 2.1

[rose_zink.c](../demo/rose_zink.c) aporta la única fábrica de pantallas del frontend OSMesa y llama directamente a `zink_create_screen`. El programa rechaza un proveedor distinto de `0x1010`, dispositivo distinto de `0x24208504`, ausencia de `PIPE_CAP_UMA` o nombre inesperado. No se enlaza el objetivo de renderizado por software de OSMesa.

Cada imagen comienza en verde y se dibujan ocho triángulos, dos por cuadrante. Se usan los colores BloodRose `#030100`, `#803219`, `#E97839` y `#F2E6DF`, con alfa 255. La segunda imagen cambia la asignación de colores. Se comprueban tanto `glReadPixels` como el búfer frontal que recibe OSMesa. Los contadores `mismatches`, `max_delta` y `front_errors` deben valer cero en cada imagen.

### EGL y OpenGL ES 2.0

[rose_egl.c](../demo/rose_egl.c) solicita `EGL_PLATFORM_SURFACELESS_MESA`, un pbuffer RGBA8 y un contexto GLES 2. La ejecución informó de EGL 1.5, proveedor Mesa Project y `OpenGL ES 2.0 Mesa 22.1.7` sobre `zink (PowerVR Rogue GM9446)`. Se compilan y enlazan dos shaders GLSL ES 1.00, se carga un triángulo en un VBO y se muestrea una textura RGBA de 2 × 2 con filtrado por vecino más cercano.

Las cuatro imágenes prueban el patrón original, el reflejo horizontal, el vertical y ambos juntos. El fragment shader calcula coordenadas desde `gl_FragCoord`. La referencia de CPU calcula el cuadrante con enteros y usa `cuadrante XOR índice_de_imagen` para elegir el téxel esperado. Se desactiva el tramado y se rellena la memoria de lectura con `0x55` antes de leer. Ni el verde de borrado ni el valor inicial son resultados válidos.

### Qué falló antes de llegar a esos resultados

| Intento de desarrollo | Observación en el Oppo | Decisión |
| --- | --- | --- |
| Primera escena | 96 píxeles erróneos en la primera imagen. | Registrar canales, filas y distribución de los errores. |
| Lectura ampliada | 240 y 64 diferencias. Algunas muestras de las últimas filas contenían ceros. | Comprobar por separado la entrega al frontend y la lectura explícita. |
| Sin hilo de Gallium | 112 y 80 diferencias en la lectura y 0 y 16 en el búfer frontal. | Mantener fija esa variable y revisar la visibilidad de memoria. |
| Con [1003](../patches/1003-zink-staging-readback.patch) | Cero diferencias en las dos imágenes. El proceso todavía terminó con 139 durante el cierre. | Comprobar la terminación del proceso aunque ya haya impreso un resultado de dibujo correcto. |
| Con [1004](../patches/1004-zink-framebuffer-owner.patch) | Lectura exacta y salida 139 de nuevo. | Revisar el manejo del objeto Vulkan de framebuffer en arm64. |
| Con [1005](../patches/1005-zink-arm64-framebuffer-handles.patch) | Lectura exacta y salida 0. | Repetir con validación estricta del resultado, código de salida y limpieza. |

**Visibilidad de memoria.** El parche 1003 añade una barrera hacia `VK_ACCESS_HOST_READ_BIT` en `VK_PIPELINE_STAGE_HOST_BIT` después de copiar la imagen al búfer temporal. Tras esperar la señal y mapearlo, invalida el rango de la asignación temporal si la memoria no es coherente. Se modificaron ambas cosas en la misma prueba. El experimento no aísla el efecto de cada una. Véanse los [ejemplos de sincronización de Vulkan](https://docs.vulkan.org/guide/latest/synchronization_examples.html).

**Cierre.** La ruta con adjuntos concretos conservaba una referencia al envoltorio del contexto donde la limpieza comparaba la superficie subyacente. El parche 1004 alinea esa identidad. Quedaba otra diferencia en `zink_framebuffer.c`. La tabla elegía la representación del identificador según macros de Windows o x86-64 en dos puntos, mientras que el camino de destrucción usaba la representación de Vulkan. El parche 1005 usa `VK_USE_64_BIT_PTR_DEFINES` también al insertar y buscar. Con el conjunto de parches desapareció el error de cierre observado. Se desconoce el comportamiento en otras arquitecturas.

## Reconstrucción en Linux

Se extrajeron los archivos originales fijados por SHA-256 y se aplicaron los parches en un directorio nuevo. En el [primer hito](https://github.com/h0nda1337/mesa-powervr-gm9446/commit/3823a101173b10b04e3af8dd84abea1e8d8d1695) la ejecución de `tools/build.py all` terminó correctamente y los diez artefactos ARM64 pasaron la comprobación. La ruta PowerVR generó además un programa USC de 28 palabras con metadatos para el BVNC esperado. Estos pasos de compilación se ejecutaron en Linux x86-64 bajo WSL 2. Ninguno simula la GPU.

El ejecutable OpenGL reconstruido coincidió byte por byte con el validado. El primer paquete EGL y la reconstrucción completa dieron huellas distintas. Las dos bibliotecas que cambiaron, `libEGL_rose.so` y `zink_dri.so`, contenían, entre otras diferencias, rutas de fuente relativas distintas. Las otras tres piezas coincidieron. Se repitió la validación física tres veces con el paquete de la reconstrucción. La salida de las dos compilaciones coincide salvo la huella. El objetivo es reproducir el resultado funcional. Una compilación con otras herramientas, rutas u opciones puede generar una huella diferente.

Una cuarta ejecución de OpenGL y otra del paquete EGL reconstruido verificaron el control del dispositivo y del contexto del ejecutor. Estas dos ejecuciones ya están incluidas en la tabla. Tras incorporar el objetivo de ventana, se reconstruyó el pbuffer con la demo compartida y se repitió la prueba en el teléfono. Sólo cambió la huella del ejecutable dentro del paquete. Las cuatro bibliotecas coincidieron byte por byte con la reconstrucción previa.

## Escena con geometría y profundidad

La [rosa 3D de prueba](scene.md) utiliza el mismo renderizador que la actividad nativa. Su [archivo de salida](rose-f72.png) procede del búfer del lector de imágenes de Android. Las huellas regionales y los controles de profundidad son pruebas independientes de las comparaciones de color exacto. El presupuesto de 30 Hz se verificó durante 360 fotogramas en movimiento después de preparar dos dibujos por proceso. La [prueba visible](panel.md) confirmó la presentación en ColorOS.

## Comparación de un patrón entre tres rutas

En [15 procesos del Oppo](compare.md) se compararon 17 imágenes por proceso. Vulkan directo, Zink y GLES de fábrica reprodujeron 16 711 680 píxeles RGBA exactos en total. La primera versión del control de fábrica conservaba píxeles anteriores al reutilizar enseguida el mismo búfer de 256 × 256. El ensayo final mantuvo cinco imágenes adquiridas mientras leía la sexta. La [serie de exploración](../data/compare-f72.json) conserva las discrepancias por separado. Las cifras de esta comparación excluyen la referencia de software, las mediciones de tiempo y las escenas anteriores.

## Límites

La prueba establece que pequeñas operaciones OpenGL y GLES funcionaron fuera de pantalla mediante Zink y el Vulkan de la GM9446 en F.72. La referencia en CPU comprueba los píxeles leídos. No hay capturas de pantalla, medidas de consumo, contadores de ocupación de la GPU, ni prueba de compatibilidad general. La [prueba del panel](panel.md) mide la presentación mediante SurfaceFlinger. La [secuencia de validación pendiente](architecture.md#siguientes-hitos-para-bloodrose) distingue estos resultados de la aceleración de Android en el kernel de BloodRose.
