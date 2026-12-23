# Una rosa 3D en la PowerVR GM9446

**La GPU del Reno5 Lite produjo esta imagen en ColorOS F.72.** La ventana envió los fotogramas a un lector de Android fuera del panel. La aplicación visible y el port con Linux 6.6.89 necesitan sus propias pruebas.

<p align="center"><a href="rose-f72.png"><img src="rose-f72.png" width="290" alt="Rosa tridimensional naranja de BloodRose entre dos órbitas, con los nombres de Mesa, Zink y la PowerVR GM9446"></a></p>

[PNG original a 1080 × 2400](rose-f72.png) · [Mediciones de 28 procesos](../data/scene-f72.json) · [Comprobador](../tools/preview.py) · [Código de la escena](../scene/rose_scene.c)

## Qué se ejecutó en el Oppo

- El cargador de Android y el controlador Vulkan de ColorOS proporcionan acceso a la GM9446. El contexto exige `zink (PowerVR Rogue GM9446)` y `OpenGL ES 2.0 Mesa 22.1.7`.
- El [parche 1106](../patches/1106-android-app-driver-name.patch) permite que la biblioteca EGL de esta variante encuentre `libzink_dri.so` dentro del directorio de bibliotecas de la aplicación. Los demás paquetes siguen usando `zink_dri.so`. No mezcles sus archivos.
- En el paquete final, [rose-preview](../scene/rose_preview.c) carga `librose_panel.so`. Es la biblioteca que contiene el código de la actividad y el renderizador. La prueba la invoca con una ventana de `AImageReader`. Las cinco bibliotecas del APK deben coincidir byte por byte con las del directorio de prueba. El APK excluye `rose-preview`.
- El programa dibuja la rosa sin fotos ni modelos externos. Genera 41 pétalos en ocho anillos, con una malla de 31 × 21 vértices por pétalo. Son 26 691 vértices y 49 200 triángulos indexados. El shader gira la malla en tres ejes y calcula la luz a partir de las normales. La superficie de EGL se creó con un búfer de profundidad de 24 bits. El título y la escala se trazan con triángulos. No se necesitan fuentes instaladas.
- El fondo, las marcas y las letras se dibujan una vez sobre una textura RGBA8. A 1080 × 2400 contiene 10 368 000 bytes de píxeles, sin contar alineación o copias internas. Los círculos luminosos y la malla se vuelven a calcular en cada cuadro. Zink sigue avisando de las tres [funciones que faltan](architecture.md#por-qué-hay-dos-versiones-de-zink).

## Cómo reproducir la medición

Los [pasos comunes de compilación](build.md) preparan el NDK r27d, Meson, Python 3.12 y las demás herramientas. El destino `scene` usa Mesa 22.1.7 desde un árbol separado. Cada salida debe ser nueva.

```sh
python3 -B tools/build.py scene --ndk "$ANDROID_NDK_ROOT" --out out/scene --fetch -j 4
(cd out/scene && sha256sum -c SHA256SUMS)
python3 -B tools/run_android.py out/scene/rose-preview --digest
```

Para repetirlo en F.72 se necesita un único CPH2205 autorizado por USB y una compilación propia de procedencia conocida. Sustituye `HUELLA` por el valor que acabas de verificar. `--capture` es opcional. Guarda sólo el primer fotograma generado por el programa. El destino debe ser un PNG nuevo.

```sh
python3 -B tools/run_android.py out/scene/rose-preview --sha256 HUELLA --run-on-stock --capture rose.png
```

El ejecutor exige código 0, procesa la secuencia, compara la huella del archivo recibido y vuelve a comprobar sus regiones. La salida final se crea después de retirar los archivos del directorio temporal del teléfono. Si se interrumpe la conexión, comprueba si se pudo confirmar la limpieza.

Para verificar los datos publicados sin teléfono ni herramientas de Android usa lo siguiente.

```sh
python3 -B tools/preview.py data/scene-f72.json --png docs/rose-f72.png
python3 -B -m unittest discover -s tests -v
```

## Qué cuenta como una prueba superada

**Movimiento.** Se entregan 61 imágenes. La fase se controla por índice para reproducir las poses. Se comprueban los fotogramas 0, 15, 30, 45 y 60. Corresponden a 0, 1, 2, 3 y de nuevo 0 segundos de simulación. Las cuatro primeras huellas CRC32 del centro de 600 × 600 deben ser diferentes. La quinta debe repetir la primera. Las franjas superior e inferior de 600 filas permanecen iguales. Se cuentan píxeles cálidos del centro, letras claras y errores de opacidad. La lectura ignora las ocho columnas de relleno del paso de 1088 píxeles. Se observaron seis búferes reutilizados.

**Profundidad.** Se fuerza el rechazo y después la aceptación de todos los fragmentos de los pétalos. El fondo permanece. Al destruir EGL y el lector, crear otra ventana y volver a dibujar la primera pose, deben recuperarse tanto la huella central como el recuento inicial.

| Prueba de la revisión final | CRC32 del centro | Píxeles cálidos |
| --- | --- | ---: |
| Oclusión normal, `GL_LEQUAL` | `fc4e5a3f` | 141 301 |
| `GL_NEVER` | `91cd64a2` | 0 |
| `GL_ALWAYS` | `cbe4fb2d` | 141 179 |
| Ventana y contexto nuevos | `fc4e5a3f` | 141 301 |

**Archivo.** El [PNG](rose-f72.png) se codificó directamente desde el búfer del fotograma 0. Contiene únicamente `IHDR`, `IDAT` e `IEND`. La suma SHA-256 observada fue `ffdcd4ee7f6524c4cc40a1ab9f598a0e40243c6320455abe2f5c38e81cb0d71d`. El verificador comprueba los bloques, el tamaño descomprimido, la opacidad y las dos huellas de regiones después de deshacer el filtro PNG.

Las huellas comparan determinadas áreas entre poses. Las pruebas de [colores exactos](results.md) y de [dos procesos](bridge.md) siguen teniendo sus propios recuentos. No se suman los píxeles de la rosa a esas cifras.

## Rendimiento y errores encontrados

En el primer intento el resplandor alcanzaba las franjas que tenían que quedar inmóviles. El comprobador rechazó el cuadro 15. Se limitó la extensión del brillo a 100 unidades de diseño con una caída suave. La comparación de franjas sigue siendo exacta.

Cada fila conserva cuatro procesos distintos, con 60 intervalos por proceso después de la primera entrega. Sólo el primero de cada grupo guardó el PNG. Se midió desde el inicio del dibujo hasta que el búfer se pudo consumir, incluida la espera de la señal del productor. La lectura y compresión en CPU se hacen fuera de ese intervalo y pueden alterar la carga entre cuadros. Se usa el rango entero superior para cada percentil. El presupuesto de 16,67 ms se calcula con 16 666 666 ns.

| Revisión histórica | Cambio medido | Mediana en ms | p95 en ms | Dentro de 16,67 ms |
| --- | --- | ---: | ---: | ---: |
| `full` | Fondo procedural por cuadro | 18,078 | 21,481 | 76/240 |
| `branch` | Limitar el cálculo a las cercanías de los destellos | 17,240 | 21,267 | 96/240 |
| `backplate` | Conservar el fondo y las letras en una textura | 12,780 | 19,268 | 198/240 |
| `sprites` | Dos dibujos pequeños adicionales, variante descartada | 19,485 | 21,802 | 4/240 |
| `varyings` | Interpolar los desplazamientos calculados en los vértices | 12,501 | 16,349 | 229/240 |
| `shared` | Compartir la biblioteca con la actividad y añadir controles | 12,764 | 15,847 | 235/240 |
| `clock` | Versión final con comprobación adicional de cadencia | 12,687 | 16,292 | 231/240 |

Los datos preservan las mediciones y las huellas de las siete compilaciones sucesivas. El árbol de código reproduce la revisión `clock`. Las diferencias pequeñas entre procesos pueden deberse a variaciones de carga o frecuencia. Las dos variantes del fondo almacenado `backplate` y `varyings` dieron el mismo archivo que la revisión final. La versión inicial redondeaba el color y componía las marcas en otro orden.

**Inicio.** El primer cuadro de `clock`, contando la creación de EGL y la preparación de la escena, necesitó de 403 a 530 ms. El segundo tardó unos 58 a 61 ms en la serie sin pausa. Fue el máximo de cada ejecución. No se ha identificado una causa única.

**Cadencia.** Tras recrear la ventana, el [reloj compartido](../scene/rose_clock.h) muestra dos veces la posición inicial antes de avanzar el tiempo de la animación. En el lector, esas dos entregas costaron 119–134 y 60–61 ms, respectivamente, sin la creación del contexto. Después hubo cuatro series de 90 imágenes con objetivo de 30 Hz. Se midió el tiempo desde cada instante programado hasta que el búfer estuvo disponible. Se incluye el retraso al despertar. La aplicación real avanza el reloj cuando vuelve `eglSwapBuffers` y no dispone de la señal de ese lector.

| Proceso | Mediana en ms | p95 en ms | Máximo en ms | Tardíos | Intervalos omitidos |
| --- | ---: | ---: | ---: | ---: | ---: |
| 1 | 16,742 | 18,132 | 19,668 | 0 | 0 |
| 2 | 16,749 | 17,965 | 19,389 | 0 | 0 |
| 3 | 16,808 | 17,869 | 23,056 | 0 | 0 |
| 4 | 16,785 | 18,379 | 21,514 | 0 | 0 |

En estas series, **360 de 360 imágenes en movimiento** quedaron dentro de 33,33 ms. Se ensayaron tres segundos por proceso. La visibilidad, el ritmo del panel y el consumo sostenido requieren una prueba de la aplicación en primer plano.

## Preparar la prueba visible

El [ensayo de duración completa](sustain.md) ya probó 1 350 cuadros en movimiento por ejecución con las cinco bibliotecas del APK. El ejecutable de diagnóstico incorpora `--sustain` desde esa revisión y tiene una huella distinta de la versión `clock` inicial. Se comprobó de nuevo la [escena corta y su captura](../data/scene-recheck-f72.json). El PNG coincide byte por byte con el publicado. Sigue pendiente observar la presentación en el panel.

La [actividad nativa](../scene/android_main.c) utiliza la interfaz [NativeActivity del NDK](https://developer.android.com/ndk/reference/group/native-activity). El [manifiesto](../scene/AndroidManifest.xml) pide orientación vertical y bibliotecas extraídas. No solicita permisos. La compilación local se verificó con AAPT2 de Ubuntu, recursos de plataforma identificados como API 33, OpenJDK 21, zipalign y apksigner 31.0.2. El manifiesto especifica API mínima 31 y objetivo 34.

Ejemplo con herramientas del SDK. `BUILD_TOOLS` apunta a un directorio de build-tools que contiene `aapt2`, `zipalign` y `lib/apksigner.jar`. También se puede indicar un archivo `framework-res.apk` como recurso de plataforma.

```sh
python3 -B tools/pack_panel.py out/scene/rose-preview \
  "$ANDROID_HOME/platforms/android-34/android.jar" \
  "$BUILD_TOOLS/lib/apksigner.jar" out/scene/BloodRose-Mesa.apk \
  --aapt2 "$BUILD_TOOLS/aapt2" --zipalign "$BUILD_TOOLS/zipalign"
```

El [empaquetador](../tools/pack_panel.py) genera una identidad de prueba temporal por compilación. [Alinea el APK](https://developer.android.com/tools/zipalign) antes de [firmarlo y verificarlo](https://developer.android.com/tools/apksigner), comprueba el manifiesto y coteja las cinco bibliotecas arm64. La clave de prueba no se conserva. Un APK reconstruido se firma con otra identidad y no sirve como actualización directa de un APK anterior. El empaquetador no instala ni abre nada.

La actividad apunta a 30 Hz, deja de dibujar sin foco, libera la ventana al perderla y finaliza la demostración a los 45 segundos de reloj desde el inicio del dibujo si permanece activa. Al volver del segundo plano se comprueba también el tiempo transcurrido. No reinicia el teléfono. El criterio de la siguiente prueba es ver la rosa y ambos puntos moviéndose sobre el panel, comprobar la orientación, el regreso desde segundo plano y el cierre normal. Un registro de intercambios satisfactorios sin observación del panel es insuficiente.
