# Arquitectura y alcance

## Dos rutas que responden preguntas distintas

La primera ruta prueba si [Zink](https://docs.mesa3d.org/drivers/zink.html) puede traducir operaciones de OpenGL a Vulkan en este móvil. Las pruebas físicas de Mesa usan el cargador Vulkan del sistema y el controlador de ColorOS. La segunda explora el [controlador PowerVR de Mesa](https://docs.mesa3d.org/drivers/powervr.html) y su compilador PCO. Esta última todavía se limita al equipo de compilación.

```text
CPH2205 con ColorOS F.72
  rose-window → EGL / GLES → DRI → Kopper → zink_dri ───────┐
  rose-egl    → libEGL_rose + libGLESv2_rose → DRI → zink_dri ┤
  rose-zink   → frontend OSMesa → zink_create_screen ─────────┤
                                                           ↓
                  libvulkan.so del equipo → controlador de ColorOS → GM9446

Linux x86-64
  rose.cl → mesa_clc → rose.spv → pco_clc → fuente C con programa USC
  NDK r27d → biblioteca Vulkan PowerVR arm64 experimental
```

El programa USC no participa en las pruebas de ColorOS. El controlador de fábrica compila los shaders de Vulkan que recibe de Zink. La biblioteca PowerVR compilada en Linux no se instaló en Android.

## Qué declara el equipo

El [perfil reducido de F.72](../data/cph2205-f72.json) procede de `cmd gpu vkjson`. [vk_caps.py](../tools/vk_caps.py) selecciona el dispositivo integrado por proveedor, modelo e identificadores. Las propiedades son declaraciones del controlador.

| Propiedad | Valor observado |
| --- | --- |
| Plataforma | OPPO Reno5 Lite CPH2205, MT6779, arm64-v8a |
| GPU | PowerVR Rogue GM9446, integrada, `0x1010:0x24208504` |
| Vulkan | 1.1.131, versión del controlador 5776728, 52 extensiones de dispositivo |
| Límites | 4 conjuntos de descriptores, textura 2D de hasta 4096 por lado, 8 adjuntos de color |
| Cómputo | 512 invocaciones por grupo, 16 KiB de memoria compartida |
| Muestreo | ASTC LDR anunciado. Máscara de muestras de color y profundidad 7, es decir, 1, 2 y 4 muestras. |

El identificador Vulkan se conserva tal como lo publica el controlador. El BVNC identifica la revisión del núcleo Rogue y se comprueba por separado.

### Por qué hay dos versiones de Zink

El código generado en `src/gallium/drivers/zink/zink_device_info.c` de [Mesa 26.3.3](https://docs.mesa3d.org/relnotes/26.3.3.html) exige cinco extensiones para la versión Vulkan observada. F.72 anuncia `VK_KHR_maintenance1`, `VK_KHR_create_renderpass2` y `VK_KHR_descriptor_update_template`. Faltan **`VK_KHR_dynamic_rendering` y `VK_KHR_maintenance5`**. La biblioteca moderna se compiló como referencia. Las pruebas físicas usan [Mesa 22.1.7](https://docs.mesa3d.org/relnotes/22.1.7.html), cuyo control obligatorio de nombres pide `VK_KHR_maintenance1` y que conserva rutas para framebuffers con adjuntos concretos y sincronización sin semáforos de línea de tiempo.

Pasar ese primer control permite intentar la creación del contexto. En las pruebas Zink advierte de que faltan `fillModeNonSolid`, `VK_EXT_custom_border_color` y `VK_EXT_line_rasterization`. Las escenas se limitan a triángulos rellenos y en las pruebas de textura se usa `GL_CLAMP_TO_EDGE`. Se conserva el aviso para que una regresión en otras escenas no se confunda con un fallo del táctil o del panel.

## Qué cambian los parches de Mesa 22.1.7

El [manifiesto de fuentes](../config/sources.json) fija la secuencia. Los modos de prueba se eligen al configurar Meson y se compilan en directorios independientes.

| Parche | Efecto |
| --- | --- |
| [1001](../patches/1001-zink-offscreen-demo.patch) | Enlaza el frontend OSMesa con una única fábrica de pantallas Zink. Propaga el fallo si la pantalla no se crea. |
| [1002](../patches/1002-zink-ndk-libs.patch) | Usa registro del NDK y variables de entorno del proceso. Evita dependencias privadas de Android en el ejecutable. |
| [1003](../patches/1003-zink-staging-readback.patch) | Ordena la copia de imagen hacia el búfer temporal y hace visibles las escrituras antes de leer desde la CPU. |
| [1004](../patches/1004-zink-framebuffer-owner.patch) | Conserva la identidad de la superficie subyacente durante la vida del framebuffer. |
| [1005](../patches/1005-zink-arm64-framebuffer-handles.patch) | Unifica la representación de `VkFramebuffer` al insertar, consultar y destruir objetos en arm64. |
| [1006](../patches/1006-zink-egl-surfaceless.patch) | Habilita EGL con DRI y pbuffer sin ventana, sin integrar todavía el sistema de ventanas Android. |
| [1007](../patches/1007-egl-ndk-stack.patch) | Selecciona la implementación genérica de trazas para este objetivo del NDK. |
| [1008](../patches/1008-egl-dri-kopper.patch) | Selecciona el frontend DRI y acota las cabeceras de XCB al código que las necesita. |
| [1009](../patches/1009-egl-zink-exports.patch) | Exporta sólo la entrada de Zink en el módulo DRI de la prueba. |
| [1010](../patches/1010-egl-linux-fences.patch) | Usa las funciones Linux de sincronización de Mesa en la compilación sin plataforma Android. El NDK usado no exporta `sync_wait` como símbolo público. |

En EGL, [egl_bundle.py](../tools/egl_bundle.py) valida las dependencias ELF de los cinco archivos. Las dependencias externas directas admitidas para el pbuffer son `libc`, `libdl`, `libm`, `liblog`, `libz` y `libvulkan`. El [objetivo de ventana](window.md) aplica también los parches 1101 a 1103 y admite `libandroid` y `libmediandk`. La selección del módulo Zink y la ruta de las bibliotecas privadas se restringen al proceso de prueba. Las demos fijan `GALLIUM_THREAD=0` para reducir las variables del experimento. Los [resultados](results.md) explican por qué ese ajuste por sí solo fue insuficiente.

En la compilación actual de ventana se agregan [1104](../patches/1104-zink-batch-lookup.patch) y [1105](../patches/1105-zink-window-poll.patch) para recuperar lotes completados. El [informe de medición](pacing.md) incluye la variante anterior, el control con GLES de fábrica y la compilación corregida. El objetivo `pace` utiliza dos binarios independientes construidos a partir del mismo código. El de fábrica se ejecuta sin cargar las bibliotecas privadas.

El objetivo `scene` añade [1106](../patches/1106-android-app-driver-name.patch) sobre ese conjunto en su propio árbol de Mesa. Cambia el nombre que busca el cargador para que funcione con las convenciones del directorio de bibliotecas de Android. La [misma biblioteca de la app](scene.md) se enlaza con el ejecutable de prueba fuera de pantalla.

## PowerVR nativo

El objetivo experimental es **GM9446, BVNC 24.50.208.504**. Se contrastaron las mediciones del proyecto con los archivos públicos de OPPO en la revisión `235dfa346382bc864a73f37d2753cd491a072570` de MT6779.

| Referencia de OPPO | SHA-256 del archivo consultado |
| --- | --- |
| [Configuración 24.V.208.504](https://github.com/oppo-source/android_kernel_oppo_mt6779/blob/235dfa346382bc864a73f37d2753cd491a072570/drivers/gpu/mediatek/gpu_rgx/m1.13ED5776728/hwdefs/rogue/km/configs/rgxconfig_km_24.V.208.504.h) | `8c210080571f7746ea2fb435ff5128887d87fd15a33136233108c87e99eab79b` |
| [Núcleo 24.50.208.504](https://github.com/oppo-source/android_kernel_oppo_mt6779/blob/235dfa346382bc864a73f37d2753cd491a072570/drivers/gpu/mediatek/gpu_rgx/m1.13ED5776728/hwdefs/rogue/km/cores/rgxcore_km_24.50.208.504.h) | `16f67d58804a2248e76c005f51bea67b922167d3afd85700b4a5f2b15f5dbc79` |

El perfil parcial recoge dos clústeres, dos unidades de rasterización, FBCDC 3, formato simplificado de parámetros v2 y líneas de caché SLC de 512 bits. ASTC se tomó del perfil Vulkan. Un campo omitido significa que su valor sigue sin verificar.

1. [0001](../patches/0001-pvr-gm9446-offline.patch) permite buscar el perfil por nombre desde `pvr_device_info_init_public_name`. La consulta en tiempo de ejecución por BVNC en `pvr_device_info_init` devuelve explícitamente `-ENODEV`. Un nombre desconocido en el compilador produce un error.
2. [0002](../patches/0002-pvr-cross-libdrm.patch) añade la dependencia de libdrm necesaria para resolver `xf86drm.h` en la compilación cruzada.
3. [0003](../patches/0003-pco-offline-budgets.patch) resuelve la falta de límites para el asignador de registros exclusivamente en la copia local de `pco_clc`. Usa los valores comunes de Mesa de 64 para `unified_store_depth` y 14 para `usc_slots`, con aviso explícito. **Son valores provisionales sin confirmar en esta GPU.**

[rose.cl](../demo/rose.cl) transforma un par de coordenadas normalizadas al espacio de recorte y emite el color naranja `#E97839`. [usc.py](../tools/usc.py) exige un identificador de destino de 64 bits igual a `0x0018003200d001f8` y una matriz de salida no vacía con el número correcto de palabras. La compilación produjo `vs_bloodrose_0_gm9446[28]`, incluidos los metadatos. La etiqueta del destino no garantiza que el código difiera del perfil común ni que sea ejecutable en la GPU.

### Compatibilidad del kernel

En la versión fijada de Mesa, `src/imagination/vulkan/winsys/pvrsrvkm/pvr_srv_bridge.h` define una interfaz Services 1.17, compilación 6256262. `pvr_srv.c` verifica la versión mayor y la menor. La rama pública de OPPO corresponde a `m1.13ED5776728`. Esa diferencia impide dar por compatible el contrato de usuario y kernel. La interfaz DRM `powervr` es otra ruta. Cada una requiere su propia validación de memoria, firmware, sincronización y envío de trabajo.

El [registro anterior de BloodRose con Linux 6.6.89](https://github.com/h0nda1337/bloodrose-cph2205/blob/4478cc85f62c22d146e6702debb10cdec03e7d59/docs/powervr-2026-12-21.md) documenta dos lecturas coherentes de la identidad de la GPU y cero nodos de renderizado en las pruebas indicadas. Los resultados de este repositorio se obtuvieron sobre ColorOS. El estado del kernel de BloodRose se debe medir por separado.

## Siguientes hitos para BloodRose

1. **Kernel y firmware.** Confirmar un controlador de kernel operativo, memoria y sincronización funcionales e interfaz de usuario compatible. Conservar trazas de inicialización, cierre y recuperación normal.
2. **Vulkan en el port.** Enumerar la GPU física, crear dispositivo y cola y verificar la lectura de una imagen conocida tras completar la cola. Registrar fallos de asignación y tiempos de espera. Descartar un renderizador por software. Usar [`rose-vk`](compare.md) como referencia de cobertura y color. En F.72 completó tres procesos sin enlazar EGL ni Mesa. El ejecutor USB actual sólo acepta F.72.
3. **Repetir estas escenas.** Adaptar la identificación de la plataforma de prueba de forma separada. El ejecutor actual está restringido a F.72. Verificar varios procesos, lecturas exactas y cierre completo en BloodRose.
4. **Ventana visible.** En ColorOS ya se comprobó la entrega a un lector de imágenes de Android y la [importación desde otro proceso](bridge.md). Repetir esa prueba dentro del port y después validar una superficie visible, incluyendo gralloc, adquisición, entrega y cadencia en pantalla.
5. **Interfaz del sistema.** Atribuir el trabajo de las capas a la GPU, distinguir composición por hardware de la composición por GPU y medir latencia, memoria y estabilidad. Comparar con el mismo recorrido de la interfaz usando la ruta de software. El nombre de un renderizador o una animación visualmente fluida por sí solos son insuficientes.
