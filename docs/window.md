# Ventana nativa de Android en el Reno5 Lite

**Resultado físico del 23 de diciembre de 2026.** Tres ejecuciones independientes en el CPH2205, cada una con ocho imágenes distintas de 1080 × 2400. El lector de Android entregó **24 imágenes y 62 208 000 píxeles RGBA8 sin una sola diferencia**. Se usó el sistema de fábrica ColorOS F.72. El [registro filtrado](../data/rose-window-f72.json) contiene la huella, el contexto y una salida representativa. Las tres salidas fueron idénticas.

**Repetición con el cambio de gestión de lotes.** Después de incorporar [1104 y 1105](pacing.md) se repitió la secuencia en otros tres procesos. Una compilación incremental y dos ejecuciones de la compilación limpia dieron [los mismos resultados](../data/rose-window-recheck-f72.json) con la nueva huella del paquete. Hubo 24 imágenes adicionales y 62 208 000 comparaciones exactas. El ejecutable de referencia se obtiene con `--baseline`.

## Qué se puso a prueba

En la [prueba anterior](results.md) la aplicación leía sus propios píxeles con `glReadPixels`. Aquí la CPU comprueba un búfer entregado por el consumidor de Android tras la presentación de la imagen. El productor y el consumidor comparten proceso. La ventana permanece fuera del panel.

```text
Aplicación de prueba
  GLES 2.0 → EGL de Mesa → Kopper / Zink
                               ↓
  Vulkan de ColorOS → VK_KHR_android_surface → swapchain FIFO
                               ↓
             ANativeWindow → BufferQueue → AImageReader
                                              ↓
                      esperar la señal → AHardwareBuffer
                                              ↓
                         leer cada fila y comparar RGBA8
```

1. [rose_window.h](../demo/rose_window.h) crea un [AImageReader](https://developer.android.com/ndk/reference/group/media#aimagereader_newwithusage) RGBA de tamaño fijo y obtiene su `ANativeWindow`. Esta ventana sólo recibe el contenido de la prueba. No se accede a la cámara, al contenido de la pantalla ni a otras aplicaciones.
2. [rose_egl.c](../demo/rose_egl.c) solicita `EGL_PLATFORM_ANDROID_KHR` y una superficie de ventana de color lineal, con ocho bits por canal. Comprueba que el contexto pertenece a Mesa 22.1.7 y que el renderizador es `zink (PowerVR Rogue GM9446)`.
3. Los shaders dibujan un triángulo que cubre la ventana. El de fragmentos usa precisión alta y coordenadas normalizadas por el ancho y alto reales. Se prueban cuatro orientaciones de una textura de 2 × 2. En la quinta imagen se actualiza la textura mediante `glTexSubImage2D` y se repiten las cuatro orientaciones. Esto permite detectar si se presenta un búfer antiguo al reutilizarlo.
4. Tras `eglSwapBuffers`, [AImageReader_acquireNextImageAsync](https://developer.android.com/ndk/reference/group/media#aimagereader_acquirenextimageasync) obtiene la siguiente imagen en orden. Si la entrega trae un descriptor de sincronización, el consumidor espera a que quede listo antes de leer. Android también admite una entrega ya lista sin descriptor.
5. El consumidor verifica el formato, tamaño, número de capas y uso de salida GPU del [AHardwareBuffer](https://developer.android.com/ndk/reference/group/a-hardware-buffer). Lo bloquea para lectura y compara en el propio búfer los cuatro canales de cada posición visible. Convierte la fila superior de Android a la convención de coordenadas de OpenGL y respeta el paso de fila informado por el sistema.
6. Se libera el acceso de CPU y se devuelve cada imagen al lector. La prueba cierra la superficie y el contexto antes de destruir el lector. El ejecutor comprueba también la salida del proceso y la retirada de sus archivos temporales.

| Medida observada | Valor por proceso |
| --- | ---: |
| Tamaño útil | 1080 × 2400 |
| Paso de fila | 1088 píxeles, 4352 bytes |
| Relleno omitido por fila | 8 píxeles, 32 bytes |
| Imágenes recibidas | 8 |
| Búferes distintos | 6 |
| Señales de adquisición recibidas y esperadas | 8 |
| Comparaciones RGBA8 | 20 736 000 |
| Diferencias | 0 |
| Salida del proceso | 0 |

Sólo se conserva el número de búferes distintos. Los identificadores se usan dentro del proceso para comprobar la reutilización. La cifra de seis se observó en este teléfono. El verificador admite entre dos y siete para que haya más de un búfer y al menos una reutilización en ocho entregas. Es un criterio de este experimento, sin pretensión de evaluar todos los diseños válidos de Android.

## Cómo se consiguió

| Fallo o limitación | Evidencia | Cambio |
| --- | --- | --- |
| EGL no inicializaba la ventana. | Primer intento con `EGL_NOT_INITIALIZED` (`0x3001`). | Habilitar la selección de RGBA en el cargador de imágenes, exponer Kopper en la ruta sin modificadores DRM y encargar a Vulkan la reserva de las imágenes de la ventana. Estas correcciones se probaron juntas. |
| Fallo al iniciar el primer dibujo. | La traza del proceso terminaba en `zink_init_framebuffer`. La siguiente prueba mostró cero adjuntos de color. | Validar al crear la ventana que se puede reservar su búfer posterior, antes de iniciar el dibujo. |
| El sistema de presentación aceptaba la GPU y el formato, pero no se creaba la cadena de imágenes. | La superficie devolvió `supportedCompositeAlpha=0x8`. Se había elegido `0x1`. | Usar [VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR](https://docs.vulkan.org/refpages/latest/refpages/source/VkCompositeAlphaFlagBitsKHR.html) cuando lo admite la superficie y el modo elegido no está disponible. Se conservan las comprobaciones de soporte. |
| El mismo tamaño puede corresponder a distintas imágenes. | En ocho presentaciones se usaron seis búferes distintos. El perfil de F.72 carece de `VK_KHR_imageless_framebuffer`. | Actualizar la referencia del framebuffer tras adquirir la imagen y asociar las vistas con la cadena de imágenes activa. |

**Control negativo.** Se compiló una variante local que conservó la comprobación de compatibilidad y omitió únicamente la selección del modo heredado. En el mismo teléfono, la creación de la ventana falló con `0x3003` (`EGL_BAD_ALLOC`), el proceso devolvió 4 y la carpeta temporal se eliminó. El fallo se detectó antes del primer dibujo. Al volver a seleccionar el modo admitido se verificaron las ocho imágenes. El código de error de EGL por sí solo no indica que se haya agotado la memoria.

**Repetibilidad.** Una ejecución usó el paquete final construido de forma incremental y otras dos usaron la reconstrucción limpia desde los archivos fijados. La huella del paquete de cinco archivos coincidió. Los prototipos con trazas de diagnóstico, las pruebas reducidas y el control negativo no cuentan en el total.

## Archivos que activan esta ruta

- [1101](../patches/1101-kopper-android-surface.patch) añade la superficie de Android a Kopper, comprueba capacidades y formatos, elige el modo de composición alfa y gestiona la creación y limpieza de la cadena.
- [1102](../patches/1102-egl-android-window.patch) conecta la plataforma EGL de Android al cargador privado de Zink, limita sus configuraciones y valida el búfer posterior antes de devolver la ventana.
- [1103](../patches/1103-zink-swapchain-framebuffer.patch) actualiza el framebuffer con la imagen adquirida y reutiliza las vistas de cada cadena.
- [android-window.args](../config/android-window.args) y [build.py](../tools/build.py) aíslan los tres parches en una extracción adicional de Mesa 22.1.7.
- [egl_bundle.py](../tools/egl_bundle.py) comprueba los enlaces con las bibliotecas privadas y sólo permite las dependencias públicas previstas. La ventana añade `libandroid.so` y `libmediandk.so`.
- [run_android.py](../tools/run_android.py) comprueba equipo, huella, presentación, contadores y limpieza. Las [instrucciones de compilación](build.md) incluyen el objetivo `window`.

## Qué falta para que esto acelere BloodRose

Esta variante usa un único productor, una ventana de tamaño fijo, color RGBA8 lineal, intervalo 1 y un consumidor que lee cada imagen. La comprobación de CPU y las esperas hacen que el tiempo de la prueba no sea una medida de FPS. En una prueba posterior se comprobó [la entrega entre procesos](bridge.md) en ColorOS. Falta comprobar escalado, cambio de orientación y suspensión.

El siguiente requisito del port sigue siendo un controlador Vulkan funcional en el kernel de BloodRose. Después hay que repetir la prueba allí, ejercitar una superficie visible en una aplicación aislada y medir la composición y el recorrido por SurfaceFlinger. La capacidad de presentar a un lector en ColorOS no demuestra que se haya acelerado el asistente de Motorola.
