# Compilar y ejecutar

La compilación funciona sin teléfono. El código para el CPH2205 se compila en Linux x86-64 y usa la ABI arm64-v8a con nivel de API 31. La prueba física se hizo en ColorOS F.72. Los directorios de salida se crean desde cero, sin modificar el árbol de BloodRose.

## Preparar Linux

Se usó Ubuntu 24.04 en WSL 2 con Python 3.12, GCC 13.3, Ninja 1.11.1 y Meson 1.10.0. En WSL conviene que la caché y las carpetas de compilación estén en el sistema de archivos de Linux.

Ejemplo para una instalación de Ubuntu con los paquetes de desarrollo disponibles.

```sh
sudo apt-get install build-essential git pkg-config cmake ninja-build python3-venv \
  bison flex curl unzip xz-utils zlib1g-dev glslang-tools
python3 -m venv .venv
. .venv/bin/activate
python -m pip install 'meson==1.10.0' 'setuptools<81' mako packaging ply pyparsing pycparser pyyaml
```

Mesa 22.1.7 usa `distutils.version` al comprobar Mako. Setuptools proporciona esa interfaz en Python 3.12. La receta de Ubuntu es una guía de instalación. La compilación original usó varios paquetes extraídos en un prefijo privado y evitó una instalación global.

Para los objetivos `pvr` y `all` también se requieren las bibliotecas nativas y herramientas de generación de shaders. Los nombres de paquetes dependen de la distribución.

```sh
sudo apt-get install libdrm-dev libexpat1-dev libudev-dev libpciaccess-dev \
  libvulkan-dev libzstd-dev libelf-dev libffi-dev libedit-dev libz3-dev libxml2-dev \
  llvm-19 llvm-19-dev libclang-19-dev libclang-cpp19-dev libclang-common-19-dev \
  libllvmspirvlib-19-dev spirv-headers spirv-tools libclc-19-dev libclc-19
export PATH="/usr/lib/llvm-19/bin:$PATH"
llvm-config --version
```

En el equipo de compilación se detectaron LLVM 19.1.1, llvmspirvlib 19.1.0.0 y SPIRV-Tools 2025.1.1. Comprueba que Clang, LLVM, el traductor de SPIR-V y libclc sean compatibles entre sí.

## NDK y fuentes

Descarga el [NDK r27d de Android para Linux](https://dl.google.com/android/repository/android-ndk-r27d-linux.zip). El paquete se identifica como revisión `27.3.13750724`. La suma siguiente corresponde al archivo que se usó en este proyecto. Consulta también la [lista oficial de versiones del NDK](https://github.com/android/ndk/wiki/Unsupported-Downloads).

```sh
printf '%s  %s\n' 601246087a682d1944e1e16dd85bc6e49560fe8b6d61255be2829178c8ed15d9 android-ndk-r27d-linux.zip | sha256sum -c -
unzip -q android-ndk-r27d-linux.zip
export ANDROID_NDK_ROOT="$PWD/android-ndk-r27d"
```

Ejecuta los comandos siguientes desde la raíz del repositorio. El archivo [sources.json](../config/sources.json) fija las URL, las huellas SHA-256 y el orden de los parches. Con `--fetch` sólo se descargan los tarballs que falten. Sin esa opción, coloca los originales en `cache/` o indica otro directorio con `--cache`. El script rechaza una huella incorrecta, un NDK de otra revisión o un directorio de salida que ya contiene archivos.

```sh
python tools/build.py window --ndk "$ANDROID_NDK_ROOT" --out out/window --fetch -j 4
python tools/build.py compare --ndk "$ANDROID_NDK_ROOT" --out out/compare --fetch -j 4
python tools/build.py scene --ndk "$ANDROID_NDK_ROOT" --out out/scene --fetch -j 4
python tools/build.py pace --ndk "$ANDROID_NDK_ROOT" --out out/pace --fetch -j 4
python tools/build.py bridge --ndk "$ANDROID_NDK_ROOT" --out out/handoff --fetch -j 4
python tools/build.py egl --ndk "$ANDROID_NDK_ROOT" --out out/egl --fetch -j 4
python tools/build.py zink --ndk "$ANDROID_NDK_ROOT" --out out/gl --fetch -j 4
```

También puedes construir todas las rutas con una sola orden. Usa una carpeta nueva.

```sh
python tools/build.py all --ndk "$ANDROID_NDK_ROOT" --out out/full --fetch -j 4
(cd out/full && sha256sum -c SHA256SUMS)
```

| Objetivo | Artefactos relativos a `--out` | Uso |
| --- | --- | --- |
| `compare` | `rose-vk`, `rose-pattern/`, `rose-pattern-stock` y `rose-window/` | [Comparación de tres rutas](compare.md) con un único patrón y un control sin dibujo. El NDK aporta `glslc` y `spirv-val`. |
| `scene` | `rose-preview/` | [Escena de 49 200 triángulos](scene.md). Cinco bibliotecas para la actividad y un ejecutable de prueba. El empaquetado del APK es opcional y separado. |
| `window` | `rose-window/` | Cinco archivos para la [prueba de ventana de Android](window.md) a 1080 × 2400. |
| `bridge` | `rose-bridge/`, `rose-window/` | [Paso de un búfer gráfico entre dos procesos](bridge.md). La carpeta de prueba incluye el consumidor GLES del sistema. |
| `pace` | `rose-pace/`, `rose-pace-stock`, `rose-window/` | [Medición por fases y control de fábrica](pacing.md). El ejecutable de fábrica va separado de las bibliotecas de Mesa. |
| `egl` | `rose-egl/` | Cinco archivos que forman una prueba privada de EGL y OpenGL ES. |
| `zink` | `android-legacy/src/gallium/rose-zink` | Un ejecutable OpenGL 2.1 con el frontend OSMesa. |
| `zink-modern` | `android-zink/src/gallium/targets/dri/libgallium_dri.so`, `android-zink/src/egl/libEGL.so`, `android-zink/src/mesa/glapi/es2api/libGLESv2.so` | Referencia de compilación de Mesa 26.3.3. Incompatible con dos requisitos de Zink en F.72. |
| `pvr` | `host-build/`, `rose-usc/`, `android-pvr/src/imagination/vulkan/libvulkan_powervr_mesa.so` | Herramientas nativas, programa USC y biblioteca experimental con inicialización GM9446 bloqueada. |

La instalación de libdrm se limita al prefijo privado `android-prefix/` de cada compilación. Los argumentos exactos de Meson están en [config](../config). El generador extrae un segundo árbol en `window-src/` para los parches de ventana. Así se conserva la configuración original del pbuffer. Los objetivos modernos usan cabeceras y bibliotecas auxiliares de compilación de Android. Nunca copies esos auxiliares al teléfono. El ejecutor admite las pruebas de Mesa 22.1.7, los controles GLES de fábrica y el [ejecutable Vulkan directo](compare.md).

Las compilaciones normales de ventana incluyen los cambios 1104 y 1105 para recuperar los lotes terminados. Para reproducir la referencia con las mismas fuentes, añade `--baseline` a `pace` o `window` y elige otro directorio vacío. La referencia conserva muchos recursos durante la secuencia. Limita su uso al ensayo corto documentado.

## Consultar Vulkan

```sh
python tools/vk_caps.py
adb shell cmd gpu vkjson | python tools/vk_caps.py -
```

La primera línea lee la muestra publicada. La segunda requiere un solo dispositivo autorizado y obtiene la información de Android en ese momento. El filtro busca la GM9446 por proveedor y dispositivo. `--export` emite una selección sin UUID, número de serie, cuentas ni rutas locales. Revisa siempre el contenido antes de compartirlo. El análisis de extensiones no crea un dispositivo Vulkan.

## Ejecutar en el Oppo

Usa tus propios binarios. La huella identifica una compilación concreta, sin acreditar su origen. Usa ADB en el equipo donde se vea el único teléfono autorizado. Si compilas en WSL y usas ADB en Windows, copia el ejecutable o el directorio completo al equipo que lo vaya a ejecutar. Python sólo necesita la biblioteca estándar para esta etapa.

Ejemplo de Bash para las carpetas separadas creadas arriba. Para `all` cambia los tres prefijos a `out/full`. Puedes ejecutar sólo el objetivo que quieras comprobar.

```sh
WINDOW_DIR=out/window/rose-window
EGL_DIR=out/egl/rose-egl
GL_BIN=out/gl/android-legacy/src/gallium/rose-zink
python tools/run_android.py "$WINDOW_DIR" --digest
python tools/run_android.py "$EGL_DIR" --digest
python tools/run_android.py "$GL_BIN" --digest
```

Tras revisar cada huella y su procedencia, sustituye los marcadores por el valor respectivo.

```sh
python tools/run_android.py "$WINDOW_DIR" --sha256 HUELLAWINDOW --run-on-stock
python tools/run_android.py "$EGL_DIR" --sha256 HUELLAGLES --run-on-stock
python tools/run_android.py "$GL_BIN" --sha256 HUELLAOPENGL --run-on-stock
```

Para un directorio, la huella es el SHA-256 de las líneas de sus componentes, ordenadas por nombre. Hay seis en `rose-bridge` y en `rose-preview` y cinco en las demás carpetas. Cada línea contiene el SHA-256 del archivo, dos espacios, su nombre y un salto LF. Para un ejecutable suelto se calcula directamente sobre sus bytes. Conserva `rose-window/` y `rose-egl/` separados. Las bibliotecas llevan nombres iguales y están compiladas para rutas diferentes.

El programa de ejecución comprueba `CPH2205`, `CPH2205_11_F.72`, `arm64-v8a` y arranque completo. Crea una carpeta única en `/data/local/tmp`, copia exclusivamente los archivos previstos y comprueba sus huellas también en el teléfono. Ejecuta el programa como usuario de ADB con un límite de 45 segundos. Sólo el [ensayo largo de la rosa](sustain.md) con `--sustain` amplía el límite a 75 segundos para incluir la preparación de la escena y la salida del informe. No solicita permisos de administrador. La ruta de bibliotecas se fija sólo para el proceso privado de Mesa y se conserva el cargador Vulkan del teléfono.

El bloque de limpieza retira cada archivo y luego la carpeta vacía, incluso tras un error del proceso. Si se pierde la conexión puede quedar la carpeta temporal indicada por el programa. El éxito requiere salida 0, comprobar todas las imágenes en las pruebas de exactitud o la serie y sus cuadros de control en `pace` y `temporary_directory_removed=yes`. Un mensaje positivo impreso antes del cierre no es suficiente.

No se requiere instalar una aplicación, reiniciar, tocar la pantalla, modificar propiedades persistentes ni cambiar las particiones. Mantén las bibliotecas de esta versión histórica dentro del experimento.
