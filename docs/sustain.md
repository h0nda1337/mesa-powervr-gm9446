# La rosa durante 45 segundos

**El lector de Android recibió a tiempo 2 700 de 2 700 cuadros en movimiento al leer píxeles sólo al principio y al final.** Al comprobar también el color cada tres segundos llegaron a tiempo 2 699 de 2 700. Esta diferencia importa cuando se usa el propio ensayo para localizar tirones.

El OPPO CPH2205 ejecutó el [mismo dibujo](scene.md) de 49 200 triángulos a 1080 × 2400 en ColorOS F.72 el 23 de diciembre de 2026. Se usó Mesa 22.1.7 con Zink y Vulkan de la GM9446. La prueba corre sin instalar el APK. Su destino es una ventana privada de `AImageReader`. El reloj se ajustó a 30 Hz. El panel físico y la interfaz de Motorola bajo Linux 6.6.89 quedan fuera de esta medición.

## Mediciones

Cada fila contiene dos dibujos quietos de preparación y 1 350 cuadros móviles. Los percentiles y máximos en milisegundos corresponden únicamente a los móviles. Es el tiempo desde el instante programado hasta recibir la señal del productor. Incluye el retraso al despertar. Los enlaces llevan a los datos de cada ejecución.

| Proceso | Lectura de píxeles | p50 | p95 | p99 | Máximo | Tardíos | Intervalos omitidos |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| [01](../data/sustain/01-endpoints.json) | Extremos | 16,610 | 17,409 | 17,945 | 20,442 | 0 | 0 |
| [02](../data/sustain/02-periodic.json) | Periódica | 16,601 | 17,523 | 27,134 | 33,475 | 1 | 1 |
| [03](../data/sustain/03-periodic.json) | Periódica | 16,632 | 17,519 | 26,852 | 29,492 | 0 | 0 |
| [04](../data/sustain/04-endpoints.json) | Extremos | 16,578 | 17,576 | 18,158 | 21,382 | 0 | 0 |
| [Piloto](../data/sustain/pilot.json) | Periódica | 16,540 | 17,416 | 27,868 | 29,873 | 0 | 0 |

El piloto se hizo primero con una compilación que sólo ofrecía comprobación periódica. Se conserva para explicar la elección del control y queda fuera del total comparativo. Los procesos 01 a 04 usaron **el mismo ejecutable y las mismas bibliotecas**, con lecturas en los extremos, periódicas, periódicas y en los extremos, en ese orden. Se verificaron las cinco bibliotecas arm64 contra las del APK local. La huella del paquete de estos cuatro procesos es `2f08a05c3de8ec18193a9c0f2c4d6a8ce9476646572013ca924f180f39bf82af`.

| Serie combinada | p50 | p95 | p99 | Máximo | A tiempo |
| --- | ---: | ---: | ---: | ---: | ---: |
| Extremos | 16,593 | 17,511 | 18,075 | 21,382 | 2 700 / 2 700 |
| Periódica | 16,613 | 17,519 | 26,852 | 33,475 | 2 699 / 2 700 |

Se calcularon los percentiles sobre las 2 700 filas de cada modo por rango más próximo. En los cuatro procesos finales, los dos dibujos iniciales costaron 120,21–120,91 ms y 58,95–60,03 ms respectivamente, desde la llamada de dibujo hasta la señal. La creación del contexto y la preparación de recursos preceden a esos tiempos. El [ensayo de arranque](scene.md) también mide la primera imagen contando la apertura.

## Cuánto perturba la medición

El [ensayo largo en C](../scene/rose_sustain.h) espera la señal y entrega el búfer en cada cuadro. Cuando se pide comprobar píxeles, también bloquea el búfer para leerlo desde CPU. Calcula dos CRC32 sobre el centro de 600 × 600 y las franjas superior e inferior de 1 080 × 600. Son 6 624 000 bytes útiles por comprobación. La lectura ocurre **después** de registrar la señal y puede retrasar el comienzo del cuadro siguiente. Los tiempos se guardan en memoria y se imprimen al final.

Ambos modos comprueban la pose inicial dos veces y el último cuadro móvil. En modo periódico se comprueban otros 14 cuadros, cada 90 cuadros de movimiento. El control de extremos omite esas 14 lecturas. En el análisis se comparan las mismas posiciones siguientes, cuadros móviles 91, 181, …, 1 261, numerados desde 1. La última columna indica cuántas de estas 14 posiciones se encuentran entre las 14 entregas más lentas de cada proceso.

| Proceso | Retraso de inicio medio en esas posiciones, ms | Tiempo medio hasta la señal en esas posiciones, ms | Tiempo medio del resto, ms | Dentro de las 14 más lentas |
| --- | ---: | ---: | ---: | ---: |
| 01 | 0,218 | 16,781 | 16,658 | 0 de 14 |
| 02 | 11,214 | 28,424 | 16,660 | 14 de 14 |
| 03 | 10,621 | 27,804 | 16,716 | 13 de 14 |
| 04 | 0,132 | 16,548 | 16,667 | 0 de 14 |
| Piloto | 11,015 | 28,461 | 16,611 | 14 de 14 |

Con lectura periódica, 27 de las 28 posiciones estudiadas estuvieron entre las más lentas. Sin esa lectura fueron 0 de 28. Esto indica que medir el color en el mismo hilo introduce retrasos en esta carga. La aplicación no hace esas lecturas. Tampoco se deduce que todos los tirones de otras aplicaciones tengan la misma causa.

El único retraso que agotó un intervalo ocurrió en la ejecución 02. El cuadro móvil 721 empezó 16,456 ms después del instante previsto, volvió de la función de dibujo a los 33,417 ms y recibió la señal a los 33,475 ms. El plazo era de 33,333 ms. El [reloj](../scene/rose_clock.h) contabilizó un intervalo omitido. Se conservaron las 1 350 entregas de movimiento y la serie se prolongó un intervalo.

## Qué contienen las trazas

- `ns` guarda 1 352 filas por ejecución. Las dos primeras tienen como origen el inicio de cada dibujo quieto. El origen de cada una de las demás es el instante previsto de ese cuadro. Las cuatro columnas indican inicio de CPU, retorno de `rose_present`, adquisición de la imagen y señal lista, en nanosegundos desde ese origen.
- `summary.phase_p95_ns` se calcula por diferencias de columnas. Las fases son retraso al despertar, dibujo hasta el retorno de `eglSwapBuffers`, adquisición y espera restante de la señal. No deben sumarse los percentiles. La segunda fase incluye trabajo de CPU y esperas. No representa por sí sola tiempo exclusivo de GPU.
- `checkpoints` contiene índice, CRC32 central, CRC32 exterior y máximo de memoria residente del proceso en KiB. Las primeras imágenes dan `fc4e5a3f` y `efd30b5e`. El exterior se conserva mientras el centro cambia. Cada par de CRC se comprueba sólo donde se leen píxeles. El resto de cuadros aporta tiempos y señales.
- Se recibieron 1 352 señales por proceso con seis búferes distintos y filas de 1 088 píxeles. En los cuatro procesos finales, el máximo de memoria residente registrado creció entre 180 y 240 KiB desde la primera hasta la última comprobación. Es un máximo acumulado de proceso, sin contabilidad independiente de memoria de GPU.
- El [verificador](../tools/sustain.py) contrasta los tiempos, las fases, el número de intervalos omitidos, los puntos de control y el resultado final. El [ejecutor ADB](../tools/run_android.py) sólo escribe la traza solicitada después de comprobar la eliminación del directorio remoto.

## Repetir

Para verificar las mediciones guardadas basta con Python. Las [pruebas](../tests/test_sustain.py) además reproducen el rechazo de marcas de tiempo incoherentes, cuadros ausentes, resultados corruptos y errores de limpieza.

```sh
python3 -B tools/sustain.py data/sustain/*.json
python3 -B -m unittest discover -s tests -p test_sustain.py -v
```

Para repetir el experimento, prepara las [dependencias y el NDK](build.md), construye `scene` en una carpeta nueva y revisa la huella. Usa únicamente un CPH2205 con ColorOS F.72 autorizado en ADB. Conserva la conexión hasta la confirmación de limpieza. Cada ejecución guarda una ruta nueva y utiliza un límite de 75 segundos para incluir la apertura y la impresión del informe.

```sh
python3 -B tools/build.py scene --ndk "$ANDROID_NDK_ROOT" --out out/scene --fetch -j 4
P=out/scene/rose-preview
python3 -B tools/run_android.py "$P" --digest
```

Sustituye `HUELLA` por la que acabas de verificar. En estos ejemplos `--endpoints` omite las lecturas intermedias. La captura opcional de PNG se hace siempre en otro proceso corto.

```sh
python3 -B tools/run_android.py "$P" --sha256 HUELLA --run-on-stock --sustain out/01.json --endpoints
python3 -B tools/run_android.py "$P" --sha256 HUELLA --run-on-stock --sustain out/02.json
python3 -B tools/run_android.py "$P" --sha256 HUELLA --run-on-stock --sustain out/03.json
python3 -B tools/run_android.py "$P" --sha256 HUELLA --run-on-stock --sustain out/04.json --endpoints
python3 -B tools/sustain.py out/0[1-4].json
```

La [repetición corta](../data/scene-recheck-f72.json) con este mismo paquete reprodujo el [PNG original](rose-f72.png) byte por byte. También pasó las comprobaciones de profundidad y recreación de la ventana y entregó a tiempo los 90 cuadros de la secuencia corta.

## Prueba que queda en el panel

La [actividad](../scene/android_main.c) adquiere una ventana de Android en primer plano. Usa los mismos shaders, geometría, control de profundidad y reloj. Su temporizador cubre 45 segundos de reloj de la actividad desde el inicio del dibujo. En la prueba larga se cuentan 1 350 cuadros de movimiento, aparte de la apertura y de los dos dibujos de preparación. La actividad carece de la señal del lector y la composición de pantalla puede modificar los tiempos.

Al observar la prueba visible, hay que comprobar orientación y color, movimiento de pétalos y puntos, ausencia de cuadros negros al regresar del segundo plano y cierre normal. Un proceso que produce píxeles correctos en memoria aún puede tener problemas al mostrar su primera superficie. La siguiente validación exige ver el panel.
