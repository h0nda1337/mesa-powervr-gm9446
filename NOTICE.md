# Atribución

El código original, las herramientas de prueba y la documentación de BloodRose se distribuyen bajo la [licencia MIT](LICENSE). Los parches contienen líneas de contexto del proyecto Mesa. Sus autores conservan sus derechos y los archivos originales mantienen sus propias licencias. Consulta la [información de licencia de Mesa](https://docs.mesa3d.org/license.html) y las cabeceras de cada archivo.

## Fuentes de terceros

La [escena de la rosa](scene/rose_scene.c), los trazos de las letras, el icono y el [fotograma de demostración](docs/rose-f72.png) son originales del proyecto. El empaquetado local usa `android_native_app_glue` del NDK, que conserva la licencia indicada en sus fuentes. No se distribuyen el NDK ni los binarios resultantes en este repositorio.

- [Mesa 22.1.7](https://archive.mesa3d.org/older-versions/22.x/mesa-22.1.7.tar.xz) aporta las rutas Gallium, Zink, DRI, OSMesa y EGL que se usaron en las pruebas físicas.
- [Mesa 26.3.3](https://archive.mesa3d.org/mesa-26.3.3.tar.xz) aporta Zink moderno, las herramientas de compilación y la implementación PowerVR experimental.
- [libdrm 2.4.125](https://dri.freedesktop.org/libdrm/libdrm-2.4.125.tar.xz) se compila como dependencia. El [NDK de Android](https://developer.android.com/ndk) y las herramientas del sistema se obtienen por separado.
- Los [datos de identificación de OPPO](docs/architecture.md#powervr-nativo) se contrastaron con el código publicado para MT6779. Aquí se recogen parámetros técnicos y referencias a los archivos originales.

El [manifiesto](config/sources.json) identifica los archivos de origen utilizados. El repositorio incluye los cambios en forma de parches, sin los archivos de distribución originales, las bibliotecas compiladas, el firmware del dispositivo ni sus imágenes de sistema.

## Avisos presentes en los archivos de Mesa que se modifican

```text
Copyright 2008-2010 VMware, Inc.
Copyright 2008 VMware, Inc.
Copyright 2009 VMware, Inc.
Copyright 2009-2010 Chia-I Wu
Copyright 2010-2011 LunarG, Inc.
Copyright 2012 Google, Inc
Copyright (C) 2013 Rob Clark
Copyright (C) 2014-2016 Emil Velikov
Copyright (C) 2016 Intel Corporation
Copyright (c) 2014 The Chromium OS Authors.
Copyright 2015-2016 Collabora Ltd.
Copyright 2018 Collabora Ltd.
Copyright © 2017 Dylan Baker
Copyright © 2010 Intel Corporation
Copyright © 2011 Intel Corporation
Copyright © 2017 Intel Corporation
Copyright © 2017-2018 Intel Corporation
Copyright © 2017-2019 Intel Corporation
Copyright © 2017-2020 Intel Corporation
Copyright © 2018 Intel Corporation
Copyright 2020 Intel Corporation
Copyright 2020 Red Hat, Inc.
Copyright © 2020 Hoe Hao Cheng
Copyright © 2021 Valve Corporation
Copyright © 2022 Imagination Technologies Ltd.
Copyright 2023 Alyssa Rosenzweig
Copyright © 2025 Imagination Technologies Ltd.
```

BloodRose es un proyecto experimental independiente. Los nombres comerciales identifican los componentes y equipos utilizados. No se atribuye patrocinio ni certificación a sus fabricantes o a Mesa.
