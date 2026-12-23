# La misma imagen en Vulkan, Zink y GLES de fábrica

**OPPO Reno5 Lite CPH2205, ColorOS F.72, PowerVR Rogue GM9446.** El 23 de diciembre de 2026 las tres rutas reprodujeron el mismo patrón. Las 255 imágenes de la serie final coincidieron píxel por píxel con la referencia. Son ensayos en memoria o en una ventana privada de Android. El siguiente paso visible es la [rosa en el panel](scene.md).

| Ejecución | Procesos | Imágenes | Píxeles RGBA verificados | Muestras contadas por la consulta Vulkan |
| --- | ---: | ---: | ---: | ---: |
| Vulkan directo | 3 | 51 | 3 342 336 | 2 789 088 |
| GLES 2 → Mesa 22.1.7 → Zink → Vulkan de F.72 | 6 | 102 | 6 684 672 | Sin consulta |
| GLES de ColorOS | 6 | 102 | 6 684 672 | Sin consulta |
| **Total en el Oppo** | **15** | **255** | **16 711 680** | **2 789 088** |
| Lavapipe en Linux, separado del total | 1 | 17 | 1 114 112 | 929 696 |

Los [datos normalizados](../data/compare-f72.json) identifican los paquetes por SHA-256, conservan las líneas de resultado de cada proceso y registran su salida y limpieza. Dos procesos deterministas pueden tener líneas idénticas. La serie de exploración está separada en `stock_controls`. La referencia de CPU está en `host`. Los datos son resultados de laboratorio reproducibles y no constituyen una certificación de conformidad.

## Qué se comprueba

[`rose-vk`](../demo/rose_vk.c) selecciona la GPU integrada por nombre, fabricante `0x1010` e identificador `0x24208504`. En el móvil se leyó Vulkan 1.1.131 y versión de controlador `5776728`. Este programa usa el cargador Vulkan de Android y zlib, sin enlazar EGL, GLES ni Mesa. Permite separar el funcionamiento de Vulkan de la traducción de comandos en Zink. El [generador](../tools/build_vk.py) comprueba las dependencias del ELF y compila y valida ambos shaders para Vulkan 1.1 con el NDK r27d.

1. El [shader de vértices](../demo/check.vert) dibuja un triángulo que cubre la imagen. En los cuadros `n = 0…15` se recorta un margen horizontal de `n` píxeles por lado y uno vertical de `(3 × n) mod 16` por lado. El cuadro 16 sólo limpia la imagen. Se trabaja en RGBA8 de 256 × 256, una sola muestra por píxel.
2. El [shader de fragmentos](../demo/check.frag) desplaza las celdas de 32 × 16 e intercala cuatro colores con XOR. El fondo vale `#030100`. El patrón usa `#461A0B`, `#803219`, `#E97839` y `#F2E6DF`. El alfa siempre vale 255.
3. Vulkan cuenta las muestras mediante una [consulta de oclusión precisa](https://docs.vulkan.org/spec/latest/chapters/queries.html). Se esperan 65 536 muestras al principio, 929 696 a lo largo de cada proceso y cero para la última imagen. El recuento comprueba cobertura. Una imagen del color equivocado podría dar la misma cifra.
4. Se pasa de escritura de color a transferencia, se [copia la imagen a un búfer](https://docs.vulkan.org/refpages/latest/refpages/source/vkCmdCopyImageToBuffer.html) y se sincroniza la lectura en CPU. Se esperan hasta tres segundos por la señal de cada envío. Para memoria no coherente hay una [invalidación explícita](https://docs.vulkan.org/refpages/latest/refpages/source/vkInvalidateMappedMemoryRanges.html). En las tres ejecuciones del Oppo se observó memoria coherente. Queda por probar el otro camino en hardware.
5. El [programa GLES](../demo/rose_pattern.c) usa el mismo patrón con un shader GLSL ES 1.00. Invierte el origen vertical de `gl_FragCoord` y calcula los dos bits del color con aritmética de flotantes. Se desactiva el tramado. El lector comprueba la imagen que realmente llegó después de `eglSwapBuffers`.
6. El [lector de píxeles en C](../demo/check_image.h) recorre cada fila útil sin incluir relleno. Compara los cuatro canales de cada píxel con colores calculados en CPU. Además cuenta las discrepancias frente a un reflejo horizontal y obtiene un CRC32 de la imagen. El [verificador en Python](../tools/vulkan_check.py) reconstruye de manera independiente los recuentos y el CRC32, y exige el orden, el dispositivo, el resultado y la salida correctos.

### Cómo se detecta un falso acierto

La primera imagen arroja 65 536 diferencias al compararla con el reflejo, la última arroja cero y la serie completa suma 738 840. Los CRC32 de los extremos son `e4652bd0` y `b294a95b`. Se conservan los 17 valores de cada proceso. Para aceptar la imagen se exigen cero errores en los píxeles originales y el valor exacto del control reflejado.

En una copia temporal de la prueba de Linux se cambió únicamente el rojo de `(233, 120, 57)` a `(234, 120, 57)` en el shader. El primer cuadro conservó las 65 536 muestras, pero cambiaron 16 384 píxeles, el CRC32 pasó a `d78706ea` y el programa terminó con código 4 en `readback`. La compilación original pasó con Lavapipe y la capa de validación de Khronos con comprobación de sincronización. Ambas ejecuciones de control se hicieron en Linux.

## Por qué se retienen imágenes en el control de ColorOS

Al devolver enseguida la primera imagen al lector del GLES de fábrica, el segundo cuadro podía contener píxeles del anterior. La imagen ya se había adquirido y se había esperado su señal. Estos son resultados seleccionados del [registro de ensayos](../data/compare-f72.json). Las pruebas se detuvieron en la primera discrepancia de cada proceso. El primer cuadro se numera 0.

| Variante exploratoria del GLES de fábrica | Resultado observado |
| --- | --- |
| Devolución inmediata | 8 880 y 10 723 píxeles distintos en el cuadro 1. |
| `glFinish` o desactivar el recorte tras dibujar | 3 669 y 12 173 discrepancias, respectivamente. |
| Lectura adicional antes del intercambio | 2 624 discrepancias antes y 322 en el lector. |
| Espera adicional de 20 ms | Se usó un solo búfer. Los 26 341 píxeles erróneos coincidían con la imagen anterior en las mismas posiciones. |
| Retener una imagen | Dos búferes. 63 diferencias en el cuadro 3. |
| Cambiar a lectura poco frecuente | 2 985 errores con un búfer y 16 con dos. |
| Retener dos imágenes | Tres búferes. Pasaron 2 de 4 procesos. Los otros fallaron por 14 y 16 píxeles en los cuadros 7 y 13. |
| Retener cinco imágenes | Seis búferes. Pasaron los 4 procesos exploratorios. |

La causa exacta sigue abierta. El patrón de fallos depende del momento de reutilización. No todos los errores coincidían con el cuadro inmediatamente anterior. Las pruebas tampoco aíslan por sí solas una capa concreta del controlador.

La serie final aplica el cambio **sólo al control GLES de fábrica para este patrón pequeño**. El [lector](../demo/rose_window.h) conserva cinco referencias `AImage` mientras adquiere la sexta y después devuelve la más antigua. El bloqueo de CPU y el descriptor de sincronización se liberan en la misma iteración. Al terminar se devuelven las imágenes retenidas antes de borrar el lector. Véanse las operaciones sobre [AImageReader](https://developer.android.com/ndk/reference/group/media) y [AHardwareBuffer](https://developer.android.com/ndk/reference/group/a-hardware-buffer) del NDK.

Se alternó el orden de las dos variantes GLES. En las doce ejecuciones finales se vieron seis identificadores de búfer, 17 señales y un paso de fila de 256 píxeles por proceso. Zink usó la cola estándar del proyecto. No se cambió la retención de imágenes en la rosa 3D ni en el ensayo de tiempos. Este resultado mide exactitud en un conjunto de pruebas acotado. Evita extrapolarlo a latencia o a todo el sistema.

## Reproducir los resultados

Desde la raíz del repositorio se puede comprobar la evidencia publicada sin teléfono ni SDK.

```sh
python3 -B tools/vulkan_check.py data/compare-f72.json
python3 -B -m unittest discover -s tests -p test_compare.py -v
```

La salida debe indicar `processes=15`, `frames=255`, `pixels=16711680`, `vulkan_samples=2789088` y `reference_frames=17`. Las [pruebas](../tests/test_compare.py) también alteran campos de las trazas y verifican el rechazo de resultados incompletos, de un dispositivo diferente o de una sustitución por software.

### Sólo Vulkan

En Linux x86-64, con el [NDK r27d](build.md#ndk-y-fuentes) extraído, usa una ruta de salida nueva. Para construir únicamente el binario Android se puede omitir la descarga de Mesa.

```sh
mkdir -p out/direct
python3 -B tools/build_vk.py "$ANDROID_NDK_ROOT" out/direct/rose-vk
python3 -B tools/run_android.py out/direct/rose-vk --digest
```

Para la referencia de software se necesita compilador C nativo, cabeceras y cargador Vulkan, zlib y Lavapipe. El nombre del archivo ICD varía con la distribución. Ajusta la ruta al de Lavapipe que tengas instalado. La opción `--host-cpu` genera un ejecutable independiente que sólo admite un dispositivo de tipo CPU.

```sh
python3 -B tools/build_vk.py "$ANDROID_NDK_ROOT" out/direct/rose-vk-cpu --host-cpu
VK_DRIVER_FILES=/usr/share/vulkan/icd.d/lvp_icd.json \
  VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation \
  VK_LAYER_ENABLES=VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT \
  out/direct/rose-vk-cpu
```

Este ejemplo presupone que está instalada la capa de validación. La salida de software debe terminar en `result=cpu_reference_ok`. El ejecutor de Android comprueba por separado los marcadores y dependencias del programa físico y rechaza el de CPU.

### Las tres rutas

Prepara las [dependencias de compilación](build.md). El objetivo `compare` también construye `rose-window/` como referencia de ventana de alta resolución. Al usar `all` los mismos tres paquetes están en la raíz de su directorio de salida.

```sh
python3 -B tools/build.py compare --ndk "$ANDROID_NDK_ROOT" --out out/compare --fetch -j 4
(cd out/compare && sha256sum -c SHA256SUMS)
python3 -B tools/run_android.py out/compare/rose-vk --digest
python3 -B tools/run_android.py out/compare/rose-pattern --digest
python3 -B tools/run_android.py out/compare/rose-pattern-stock --digest
```

Para [ejecutar en F.72](build.md#ejecutar-en-el-oppo), revisa las tres huellas y sustituye cada marcador por la huella del paquete correspondiente. El ejecutor valida la identidad del dispositivo, el binario, su contenido transferido y el resultado recibido. Comprueba también `temporary_directory_removed=yes` al finalizar cada comando.

```sh
python3 -B tools/run_android.py out/compare/rose-vk --sha256 HUELLA_VK --run-on-stock
python3 -B tools/run_android.py out/compare/rose-pattern --sha256 HUELLA_ZINK --run-on-stock
python3 -B tools/run_android.py out/compare/rose-pattern-stock --sha256 HUELLA_GLES --run-on-stock
```

Cada orden realiza un proceso. Para repetir el tamaño de muestra publicado se necesitan tres procesos Vulkan y seis de cada variante GLES. El programa no instala ninguna aplicación ni cambia la configuración gráfica de Android.

## Utilidad para BloodRose

`rose-vk` proporciona una referencia para distinguir tres problemas. Si falla la selección del dispositivo o la creación de la cola, hay que comprobar el proveedor Vulkan. Si el recuento de muestras es correcto pero cambia el color, se puede investigar la imagen, la transferencia y los shaders. Si Vulkan directo pasa y falla sólo una ventana EGL, se puede comparar la entrega al lector con las otras dos rutas.

Son resultados de **ColorOS F.72**. Para usar este criterio en el kernel experimental hace falta un proveedor Vulkan funcional y una validación independiente del entorno. La prueba no demuestra aceleración en Linux 6.6.89, en SurfaceFlinger o en el asistente de Motorola. El [estado del controlador nativo y el plan del port](architecture.md) se mantienen separados.
