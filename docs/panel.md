# BloodRose Mesa en la pantalla del Reno5 Lite

**La rosa animada se vio en el panel físico a 30,00 FPS de media.** El 23 de diciembre de 2026 se probaron las versiones 0.1 y 0.2 en el OPPO CPH2205 con ColorOS F.72. La persona que observó el teléfono confirmó movimiento fluido en la primera prueba y que la segunda permaneció encendida hasta el cierre automático.

| Medición | Versión 0.1 | Versión 0.2 |
| --- | ---: | ---: |
| Duración desde la primera superficie hasta el cierre | 45,029 s | 45,005 s |
| Superficies creadas | 2 | 1 |
| Intercambios de búferes registrados por la app | 1 017 | 1 347 |
| Pantalla | Entró en reposo y volvió | Permaneció encendida |
| Cierre | Temporizador | Temporizador |

Las dos pruebas utilizaron el renderizador Zink de Mesa 22.1.7 sobre Vulkan de la PowerVR GM9446. La actividad informó de **1080 × 2290** píxeles útiles, 24 bits de profundidad y 49 200 triángulos. El panel físico mide 1080 × 2400. La [imagen de referencia](rose-f72.png) de esa resolución procede del [lector fuera de pantalla](scene.md). La diferencia de 110 píxeles corresponde al espacio que la ventana no recibió. No se forzó el modo inmersivo.

## Mantener la pantalla encendida

La versión 0.1 respetaba el tiempo de apagado de 30 s de ColorOS. El dispositivo informó de reposo por inactividad. Al regresar, la actividad creó otra superficie. En 0.2, [`update_screen`](../scene/android_main.c) usa [`ANativeActivity_setWindowFlags`](https://developer.android.com/ndk/reference/group/native-activity#anativeactivity_setwindowflags) para pedir [`KEEP_SCREEN_ON`](https://developer.android.com/develop/background-work/background-tasks/awake/screen-on) mientras la escena está activa, tiene foco y no ha terminado. Al perder el foco, pausar, liberar la superficie o terminar se retira la solicitud. Esta operación se limita a la ventana. El tiempo de apagado del usuario se leyó antes y después en 30 000 ms.

En la segunda prueba, el registro confirmó la activación de la opción, la primera entrega a los 96 ms de crear la superficie y la retirada de la opción al terminar. Los 96 ms excluyen la carga de la aplicación. La [versión 0.2](../scene/AndroidManifest.xml) conserva la configuración de permisos y las mismas cuatro bibliotecas gráficas privadas. Cambió `librose_panel.so`. Se verificó la firma de prueba y se cotejó el SHA-256 del APK instalado con el local. Las dos versiones se firmaron con identidades de prueba distintas y se sustituyó únicamente la demo.

## Presentación en el panel

Los [datos de ambas pruebas](../data/panel-f72.json) contienen eventos relativos e intervalos entre presentaciones. Para la primera se conservan tres muestras separadas, la última afectada por el apagado. Para la segunda se leyeron 20 muestras superpuestas de `dumpsys SurfaceFlinger --latency` de la capa de la actividad. Se usó la segunda columna según [`FrameTracker::dumpStats` de AOSP](https://android.googlesource.com/platform/frameworks/native/%2B/refs/heads/main/services/surfaceflinger/FrameTracker.cpp#169), descartando registros pendientes, nulos o repetidos. Se guardaron las diferencias, sin tiempos absolutos ni identificadores del dispositivo.

| Versión 0.2 | Resultado |
| --- | ---: |
| Presentaciones distintas en el tramo observado | 1 321 |
| Intervalos medidos | 1 320 |
| Tiempo cubierto | 43,996518156 s |
| Cadencia media | 30,0024 FPS |
| Mediana y p95 de intervalo | 33,081 y 33,241 ms |
| Intervalos mayores de 42 ms | 29 |
| Intervalo máximo | 49,785 ms |

El promedio divide los 1 320 intervalos por su duración acumulada. El p95 usa el rango más próximo. El registro de la aplicación señaló cero intervalos omitidos por su reloj. SurfaceFlinger sí registró cierta variación entre presentaciones. Los intercambios de la actividad incluyen las dos poses de preparación y cubren más tiempo que la muestra del compositor. Las dos cantidades describen etapas distintas.

Para repetir el análisis sin conectar el Oppo, desde la raíz del proyecto ejecuta `python3 -B -m unittest discover -s tests -p test_panel.py -v`. Para construir la demo, consulta la [guía del APK](scene.md#preparar-la-prueba-visible). La validación física corresponde al controlador de ColorOS. Sigue pendiente llevar Vulkan al kernel Linux 6.6.89 de BloodRose y validar allí la interfaz de Motorola.
