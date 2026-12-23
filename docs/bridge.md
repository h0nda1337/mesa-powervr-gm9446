# De una ventana de Mesa a una textura de Android

**El OPPO Reno5 Lite CPH2205 con ColorOS F.72 completó tres pruebas de dos procesos.** En cada ejecución, Mesa entregó 16 imágenes a GLES de fábrica. El consumidor reflejó cada imagen, añadió una marca y produjo una segunda salida. Las 48 imágenes finales suman **124 416 000 píxeles RGBA8 verificados**, sin diferencias. Una de las ejecuciones usó el montaje incremental y las dos siguientes usaron una compilación limpia con la misma huella. [Registro físico del 23 de diciembre de 2026](../data/rose-bridge-f72.json).

```text
Proceso productor                        Proceso consumidor
rose-bridge                              rose-consumer
Mesa EGL + GLES 2                        EGL + GLES de ColorOS
    ↓                                        ↑
Zink → Vulkan → ventana 1                EGLImage → GL_TEXTURE_2D
    ↓                                        ↑
AImageReader 1 → AHardwareBuffer compartido ──┘
                                             ↓
                               reflejo horizontal + rectángulo
                                             ↓
                               ventana 2 → AImageReader 2
                                             ↓
                                 comparación RGBA en CPU
```

## Qué aporta

La [primera prueba de ventana](window.md) acababa leyendo el búfer de Mesa en la CPU. Ahora el primer búfer se crea para muestreo por GPU. El consumidor usa la asignación compartida como textura, sin que el programa copie la imagen entre procesos ni bloquee la primera imagen para leerla en la CPU. La CPU comprueba la salida independiente del consumidor. No se midieron las operaciones internas del controlador y no se afirma ausencia de copias internas.

La escena de [rose_bridge.c](../demo/rose_bridge.c) se crea con dos shaders, sin datos de cámara, capturas, material del firmware ni ficheros de usuario. Son dos ventanas fuera de pantalla. El experimento no mide composición en el panel, latencia interactiva o rendimiento de SurfaceFlinger. El productor usa el proveedor Vulkan instalado por OPPO.

## Secuencia por cuadro

1. El productor abre un par de sockets locales sin nombre y arranca el consumidor antes de crear el contexto Mesa. El consumidor se inicia sin ruta privada de bibliotecas. Su ejecutable sólo enlaza las API públicas del sistema. [egl_bundle.py](../tools/egl_bundle.py) comprueba las dependencias de ambos binarios.
2. Un shader de Zink desplaza dos divisiones entre cuatro colores. Cada cuadro cambia en ambos ejes. La primera ventana alimenta un [lector de imágenes](https://developer.android.com/ndk/reference/group/media#aimagereader_newwithusage) RGBA8 con uso de muestreo. El productor espera la señal de adquisición, comprueba los usos GPU y conserva la imagen mientras el otro proceso la consume.
3. Se envía el identificador de cuadro y se comparte el [AHardwareBuffer mediante el NDK](https://developer.android.com/ndk/reference/group/a-hardware-buffer). Se compara el identificador del búfer en ambos procesos. El registro conserva el resultado de la comparación, sin registrar identificadores.
4. El consumidor crea un [EGLImage a partir del búfer nativo](https://registry.khronos.org/EGL/extensions/ANDROID/EGL_ANDROID_image_native_buffer.txt) y lo conecta a una [textura 2D de OpenGL ES](https://registry.khronos.org/OpenGL/extensions/OES/OES_EGL_image.txt). Su shader corrige la orientación vertical, refleja horizontalmente la imagen y se dibuja un rectángulo de 128 × 64 en un área delimitada.
5. Tras el dibujo, el consumidor usa `glFinish`, presenta su propia ventana y espera la señal de la segunda entrega. [rose_window.h](../demo/rose_window.h) valida el formato y la distribución. Se comparan todos los píxeles útiles, con paso de fila 1088 y ancho visible 1080. El consumidor libera la textura y la imagen importada antes de confirmar el cuadro. El productor devuelve la imagen al lector al recibir dicha confirmación.
6. Se exige salida correcta del proceso hijo y del padre, la serie completa en orden y la retirada de los seis archivos temporales. Los procesos tienen plazos de salida propios. El plazo del ejecutor es de 45 segundos.

| Contador por ejecución | Resultado |
| --- | ---: |
| Imágenes con el mismo identificador en ambos procesos | 16/16 |
| Búferes distintos de entrada | 6 |
| Búferes distintos de salida | 1 |
| Señales de entrada y salida esperadas | 16 y 16 |
| Píxeles finales verificados | 41 472 000 |
| Diferencias | 0 |

La serialización permite al consumidor reutilizar un solo destino. Estas esperas son deliberadas para estudiar el contenido. La prueba no demuestra que se puedan procesar varios cuadros simultáneamente.

## Control de orientación

En otra compilación se mantuvieron idénticos cinco archivos y se modificó exclusivamente el consumidor. Su shader usó `vec2(uv.x, 1.0-uv.y)` en lugar de `vec2(1.0)-uv`. Se conservó la referencia de la CPU.

El primer límite horizontal está en 210. Al quitar el reflejo cambian dos bandas de 210 × 2400, excepto el área tapada por la marca. El valor calculado es **2 × 210 × 2400 − 128 × 64 = 999 808**. El teléfono devolvió exactamente 999 808 diferencias en el cuadro 0. Ambos procesos comunicaron fallo, el padre terminó con código 4 y se confirmó la limpieza. Las [pruebas locales](../tests/test_bridge.py) comprueban también que el ejecutor rechace una identidad distinta, una imagen repetida, un error del hijo y la mezcla de ejecutables.

## Repetir

Usa la [preparación del NDK y Mesa](build.md). La primera parte es local.

```sh
python3 tools/build.py bridge --ndk "$ANDROID_NDK_ROOT" --out out/handoff --fetch -j 4
(cd out/handoff && sha256sum -c SHA256SUMS)
python3 -B tools/run_android.py out/handoff/rose-bridge --digest
python3 -B -m unittest discover -s tests -v
```

Con un único CPH2205 F.72 autorizado por USB, reemplaza el marcador por la huella de la compilación propia. La carpeta contiene `rose-bridge`, `rose-consumer` y las cuatro bibliotecas privadas.

```sh
python3 -B tools/run_android.py out/handoff/rose-bridge --sha256 HUELLA_PROPIA --run-on-stock
```

Deben aparecer 16 líneas de composición exacta, los resultados de ambos programas, `process_exit=0` y `temporary_directory_removed=yes`. La secuencia de mensajes iniciales depende de la planificación de los dos procesos.
