# Cuánto tarda un cuadro en estar listo en la GM9446

**CPH2205 físico, ColorOS F.72, 1080 × 2400.** Medimos el tiempo desde la selección de la textura hasta que Android entregó la imagen y su señal indicó que estaba lista. El lector de Android vive en el mismo proceso que el productor. Esta prueba se ejecuta sin ventana visible.

## Resultados del 23 de diciembre de 2026

| Ruta | Trabajo por cuadro | Mediana | p95 | Máximo | Sobre 16,67 ms |
| --- | --- | ---: | ---: | ---: | ---: |
| GLES de ColorOS | Usar una de dos texturas | 3,25 ms | 3,625 ms | 4,136 ms | 0/240 |
| Zink antes del cambio | Usar una de dos texturas | 4,95 ms | 5,72 ms | 6,125 ms | 0/240 |
| Zink con 1104 y 1105 | Usar una de dos texturas | 4,315 ms | 4,809 ms | 5,187 ms | 0/240 |
| GLES de ColorOS | Subir 10 368 000 bytes | 12,34 ms | 16,153 ms | 17,631 ms | 3/240 |
| Zink antes del cambio | Subir 10 368 000 bytes | 19,59 ms | 27,17 ms | 45,591 ms | 239/240 |
| Zink con 1104 y 1105 | Subir 10 368 000 bytes | 11,17 ms | 12,678 ms | 13,803 ms | 0/240 |

**Al reemplazar la imagen completa, la mediana de Zink bajó un 43,0 % y el p95 un 53,3 %.** La mediana de la llamada que selecciona y actualiza la textura pasó de 12,496 a 4,370 ms. Reutilizar las texturas precargadas siguió siendo la opción más barata.

**El inicio sigue siendo diferente.** En la versión corregida, la inicialización del contexto y de los recursos tardó una mediana de 201,545 ms en cuatro procesos. Desde ahí hasta el primer cuadro listo, la mediana fue de 28,442 ms cuando se empezó con texturas residentes y 40,258 ms cuando se empezó con la subida. Sólo hubo dos arranques por orden. Adelantar la creación del contexto y el primer uso del shader merece una prueba separada con la animación real. El ensayo actual no reproduce su decodificación ni su composición.

El umbral de referencia es 1/60 de segundo. El contador usa el valor exacto en nanosegundos. Son intervalos de trabajo en serie. Contar los que superan ese umbral ayuda a localizar pausas largas. Para medir cuadros perdidos en el panel harían falta tiempos de presentación de la pantalla. Aquí no intervienen el compositor de Motorola, su animación, SurfaceFlinger ni el kernel de BloodRose.

## Dónde se perdía tiempo

En la variante de subida completa, `glTexSubImage2D` actualiza una textura RGBA8 en cada iteración. Zink usa un búfer temporal para transferir los datos. Una prueba cambiando a memoria con caché de CPU dio 22,259 ms de mediana y 36,004 ms de p95. Se descartó esa variante. El diagnóstico siguiente separó la preparación de ese búfer, la copia y la liberación.

En Mesa 22.1.7, `zink_check_batch_completion` y `zink_wait_on_batch` buscaban la señal de un lote anterior. El bucle avanzaba también cuando el identificador coincidía. Al detenerse en el siguiente lote lo rechazaba por tener otro identificador. La ruta especial del último lote evitaba ese fallo para el más reciente. En F.72 se usa la ruta sin semáforos de línea de tiempo.

- [1104](../patches/1104-zink-batch-lookup.patch) comparte una búsqueda por igualdad bajo el bloqueo existente entre las dos funciones. El [ensayo local en C](../tests/test_batches.py) extrae del parche ambos bucles antiguos y la función nueva. Comprueba una lista vacía, identificadores con huecos, posiciones distintas y el salto de `UINT32_MAX` a 1. Este ensayo sólo comprueba la búsqueda.
- [1105](../patches/1105-zink-window-poll.patch) comprueba si terminó el lote enviado más antiguo antes de reservar otro. Sólo se aplica al objetivo de ventana de la GM9446 sin línea de tiempo, cuando no queda un estado libre y hay más de un lote en la lista. Se respeta la entrega de la cola de envío. La prueba de estado usa la ruta de [vkGetFenceStatus](https://docs.vulkan.org/refpages/latest/refpages/source/vkGetFenceStatus.html). Cuando la señal sigue pendiente se conserva la ruta de reserva. La comprobación no obliga a la GPU a esperar en cada dibujo.

### Diagnóstico físico intermedio

Se instrumentaron por separado la asignación de búferes, el número de lotes que conserva el contexto y la copia de Gallium. El [registro de contadores](../data/batch-diagnostics-f72.json) enumera cinco puntos de muestreo por ejecución. La última solicitud fue la 70. La preparación inicial cargó dos texturas y hubo 68 actualizaciones. Cada solicitud del conjunto medido pidió 10 371 072 bytes alineados para 10 368 000 bytes útiles.

| Variante de diagnóstico | Lotes en la lista al muestrear la solicitud 70 | Aciertos al reutilizar memoria | Tiempo medio de preparación y mapeo |
| --- | ---: | ---: | ---: |
| Original | 135 | 2/70 | 8,523 ms |
| Sólo búsqueda corregida | 3 | 57/70 | 2,063 ms |
| Búsqueda y sondeo | 3 | 65/70 | 1,065 ms |
| Búsqueda y sondeo, subidas primero | 3 | 64/70 | 1,043 ms |

Estos contadores describen recursos retenidos por la aplicación. Un lote en la lista puede haber terminado en la GPU. El número de aciertos pertenece a la caché de objetos de memoria de Zink. No equivale a los seis búferes de salida de Android. Los campos `map`, `copy` y `release` promedian las últimas 60 solicitudes en microsegundos. `slowmap` cuenta preparaciones de más de 3 ms y `peakmap` da el máximo en microsegundos. Los binarios con contadores se excluyeron de la tabla de tiempos principal.

## Cómo se hizo la comparación

1. [rose_pace.c](../demo/rose_pace.c) genera dos imágenes propias de anillos con la paleta BloodRose. Su generación queda fuera de las medidas. El programa compila el mismo shader GLSL ES 1.00, con alta precisión, muestreo por vecino más próximo, una muestra por píxel y sin mezcla ni tramado. El primer `glFinish` separa la preparación de los dibujos.
2. En `resident` se alternan dos texturas ya cargadas. En `upload` se actualiza una tercera con exactamente los mismos datos en el mismo orden. Cada cuadro tiene un desplazamiento horizontal diferente. Cada fase presenta 68 imágenes a un [lector RGBA8](window.md).
3. Las primeras ocho sirven para observar el inicio. Las 60 siguientes forman la muestra estable. La primera imagen y la segunda de cada fase comprueban las dos fuentes. En la última se comprueban el desplazamiento final y la reutilización. En esos tres casos se compara cada píxel RGBA tras la señal. En los otros 65 sólo se verifican la entrega, la sincronización y los metadatos. No se atribuye una comparación de píxeles a todos los cuadros cronometrados.
4. El [ejecutor](../tools/run_android.py) sólo guarda la traza cuando pasan todas las comprobaciones, el proceso sale con éxito y se verifica la limpieza en el Oppo. Cada archivo contiene la huella del paquete y los tiempos relativos, sin identificador del teléfono ni imágenes.
5. Se ejecutaron cuatro procesos por ruta, dos empezando por cada carga. Los ocho procesos de [referencia y control](../data/pace/baseline) alternaron el orden de los dos controladores. En la [serie corregida](../data/pace/fixed) se volvieron a alternar las fases. En cada serie se comprobaron tanto un montaje incremental como una compilación limpia con huellas idénticas para el mismo objetivo. El binario GLES del sistema se enlaza únicamente con las bibliotecas públicas y se ejecuta solo, sin las bibliotecas de Mesa.

Los ensayos son cortos, en una sola unidad, con USB conectado. No se fijaron frecuencias ni se modificó el ahorro de energía. Hay variación entre procesos. Las diferencias pequeñas entre dos controladores no demuestran que uno sea más rápido en aplicaciones reales.

### Leer o repetir el ensayo

Instala las [herramientas de compilación](build.md). Las trazas archivadas se pueden analizar sin conectarse al Oppo.

```sh
python3 -B tools/pace.py data/pace/baseline
python3 -B tools/pace.py data/pace/fixed --detail
python3 -B -m unittest discover -s tests -v
```

Cada registro contiene dos listas de 68 filas. Cada fila guarda cinco duraciones en nanosegundos de `CLOCK_MONOTONIC` en este orden.

| Columna | Operación |
| --- | --- |
| `texture` | Elegir la textura y, en la segunda variante, actualizarla. |
| `draw_swap` | Parámetro de desplazamiento, limpieza, dibujo y retorno de `eglSwapBuffers`. |
| `acquire` | Obtener la siguiente imagen de Android en orden. |
| `wait` | Esperar la señal de adquisición, si existe. |
| `after_ready` | Verificar descripción, leer sólo en los cuadros de control y devolver la imagen. |

`ready` suma las cuatro primeras columnas de cada fila **antes** de calcular estadísticas. `after_ready` queda fuera. Para el p95 se ordenan los tiempos y se toma la posición ⌈0,95 × n⌉, contando desde 1. Las medianas parciales no se deben sumar. La espera puede ocurrir dentro de `eglSwapBuffers` en un controlador y al consumir la imagen en otro. Medir sólo el retorno de la llamada daría una comparación engañosa.

`init_ns` va desde la apertura de EGL hasta inmediatamente antes del primer dibujo, incluida la carga de las dos texturas y la preparación del shader. `first_draw` considera únicamente el primer cuadro de la primera fase por proceso. El calentamiento no se mezcla con las muestras estables. El registro no contiene una marca de tiempo de la GPU.

```sh
# Directorios nuevos y separados
python3 tools/build.py pace --ndk "$ANDROID_NDK_ROOT" --out out/pace --fetch -j 4
python3 tools/build.py pace --ndk "$ANDROID_NDK_ROOT" --out out/before --baseline --fetch -j 4

# Revisar primero las dos huellas sin usar ADB
python3 tools/run_android.py out/pace/rose-pace --digest
python3 tools/run_android.py out/pace/rose-pace-stock --digest

# Sólo con un CPH2205 F.72 autorizado. Sustituir cada huella por la propia
python3 tools/run_android.py out/pace/rose-pace --sha256 HUELLA_MESA --run-on-stock --trace out/mesa-1.json
python3 tools/run_android.py out/pace/rose-pace --sha256 HUELLA_MESA --run-on-stock --upload-first --trace out/mesa-2.json
python3 tools/run_android.py out/pace/rose-pace-stock --sha256 HUELLA_SISTEMA --run-on-stock --trace out/stock-1.json
python3 tools/run_android.py out/pace/rose-pace-stock --sha256 HUELLA_SISTEMA --run-on-stock --upload-first --trace out/stock-2.json
python3 tools/pace.py out/mesa-1.json out/mesa-2.json out/stock-1.json out/stock-2.json
```

El ejecutor se niega a sobrescribir una traza. Compara variantes de Mesa en informes separados. El analizador rechaza huellas distintas del mismo controlador en un solo informe para evitar mezclar variantes. La prueba de fábrica puede devolver un solo búfer en serie porque el lector lo libera antes del dibujo siguiente. En esta GM9446, Zink usó seis. Las verificaciones exigen la entrega completa y el contenido correcto en las dos rutas.
