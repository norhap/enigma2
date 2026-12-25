# Analisis de EGL en OpenViX

Fecha de consulta: 18 de diciembre de 2026. Analisis estatico; no se ha
ejecutado OpenViX, instalado software ni modificado el receptor.

## Alcance y versiones

Se ha revisado el checkout `vix-u5pvr`, rama `python3`, commit
`e93984a947ff6aaae2b4ba86a847775570deb118`. Su referencia local
`upstream/Developer` estaba en `1946845d68a1fcc72f6fe981b08921d749754ce3`.
Los archivos de EGL, configuracion y arranque tratados aqui coincidian entre
esas dos revisiones locales.

La rama publica `OpenViX/Developer` estaba ya en
`e4f89e2b36c699fd7b81430b26896df7488eb637`, 368 commits por delante de la
referencia local. Se han contrastado los cambios posteriores relevantes para
EGL, sin actualizar el checkout. Las cifras son una instantanea de la consulta,
no una afirmacion sobre futuras versiones.
[Comparacion publica](https://github.com/OpenViX/enigma2/compare/1946845d68a1fcc72f6fe981b08921d749754ce3...e4f89e2b36c699fd7b81430b26896df7488eb637).

La informacion detallada de EGL esta principalmente en codigo, comentarios y
commits. No se ha encontrado un manual especifico de EGL en los README y
documentos buscados. Los comentarios que mencionan pruebas en dispositivos son
testimonios del propio proyecto, no pruebas que hayamos reproducido.

## Como seleccionan EGL

En [`configure.ac`](https://github.com/OpenViX/enigma2/blob/1946845d68a1fcc72f6fe981b08921d749754ce3/configure.ac)
`--with-egl` esta desactivado por defecto. Cuando se solicita, se buscan EGL
y GLES2; GLES3 se trata por separado y se excluye por modelo en determinados
receptores. En particular, el codigo desactiva la ruta compilada GLES3 para
`vuduo4kse`, `vusolo4k` y `vuultimo4k`: sus comentarios advierten que tener
cabeceras GLES3 no implica que la biblioteca exporte sus funciones.

[`egl-gles-extras/openvix.conf`](https://github.com/OpenViX/enigma2/blob/1946845d68a1fcc72f6fe981b08921d749754ce3/egl-gles-extras/openvix.conf)
incluye tanto varios GigaBlue como `vuduo4kse` en la lista de
`ENABLE_E2EGL`. El
[bbappend de Enigma2](https://github.com/OpenViX/enigma2/blob/1946845d68a1fcc72f6fe981b08921d749754ce3/egl-gles-extras/meta-local/recipes-local/enigma2.bbappend)
anade dependencias `libvupl` para los Vu+ indicados cuando se selecciona
`e2egl`. Los appends de las distintas maquinas completan metadatos de
compilacion como `egl.pc` y `glesv2.pc`.

Estas listas describen el codigo y la configuracion suministrada: no hemos
verificado que una imagen concreta incorpore esa capa, que BitBake la
seleccione efectivamente, ni que cada modelo funcione en hardware. Nuestro
entorno OpenPLi no es el OE Alliance al que se refieren esos appends.

## GigaBlue: dos rutas distintas

* **Broadcom/Nexus**: el
  [proveedor gbquad](https://github.com/OpenViX/enigma2/blob/e4f89e2b36c699fd7b81430b26896df7488eb637/lib/gdi/egl/platform/gbquad/gbquad_window_provider.cpp)
  se une al servidor Nexus, registra la plataforma NXPL y crea y muestra una
  ventana nativa. Al cerrar, oculta y destruye la ventana, desregistra la
  plataforma y libera la union correspondiente. Algunos modelos Zgemma
  utilizan otra llamada de union por no disponer de `libnxclient`.
* **HiSilicon/Mali**: los modelos `gbip4k`, `gbtrio4k` y `gbtrio4kpro`
  usan el [proveedor hisi](https://github.com/OpenViX/enigma2/blob/1946845d68a1fcc72f6fe981b08921d749754ce3/lib/gdi/egl/platform/hisi/hisi_window_provider.cpp),
  que prepara una ventana `fbdev` para `libMali`, no la secuencia Nexus.
  Su [bbappend](https://github.com/OpenViX/enigma2/blob/1946845d68a1fcc72f6fe981b08921d749754ce3/egl-gles-extras/meta-local/recipes-local/machine-gbmv200/mali/gigablue-opengl-gbmv200.bbappend)
  genera metadatos EGL/GLES2. Los comentarios del proyecto describen limites
  y pruebas de resolucion en esa familia; no deben extrapolarse a Vu+.

La marca GigaBlue por si sola no identifica el controlador ni permite copiar
la secuencia de inicializacion a otro receptor.

## Vu+ Duo 4K SE

El [proveedor Vu+](https://github.com/OpenViX/enigma2/blob/1946845d68a1fcc72f6fe981b08921d749754ce3/lib/gdi/egl/platform/vuplus/vuplus_window_provider.cpp)
usa `libvupl`: inicializa la plataforma, registra el display, crea una
ventana con `stretch`, obtiene su cliente y la hace visible. Tambien crea o
usa `fbClass`, solicita un modo de 32 bits y limpia el framebuffer si ese
ajuste tiene exito. Al cerrar invoca ocultacion, destruccion, desregistro y
terminacion de la plataforma.

Es una ruta relacionada con nuestro `VuplWindowProvider`, pero no equivalente:
el nuestro es experimental, no selecciona EGL como salida principal, conserva
la plataforma tras suspender y no afirma que el framebuffer haya quedado
libre. El de OpenViX modifica ademas la representacion interna de la ventana
para mezcla y redimensionado cuando encuentra una marca esperada; depende de
un layout interno, por lo que no es una API portable que podamos copiar sin
validar la biblioteca y ABI exactas.

La propia [cabecera Vu+ de OpenViX](https://github.com/OpenViX/enigma2/blob/1946845d68a1fcc72f6fe981b08921d749754ce3/lib/gdi/egl/platform/vuplus/vuplus_window_provider.h)
distingue lo observado en un GigaBlue de su hipotesis de que `/dev/fb0`
quede debajo de la ventana Nexus en Vu+: indica que esto ultimo no estaba
confirmado en hardware Vu+. En nuestro receptor verificamos los archivos
`libdvb` y `libnxpl` de referencia, pero `/usr/lib/libvupl.so` no existia en
la ruta consultada. No se ha instalado ni se ha comprobado el resto del
sistema de archivos.

## Renderizado y framebuffer

Con `HAVE_EGL`, el [Makefile de GDI](https://github.com/OpenViX/enigma2/blob/1946845d68a1fcc72f6fe981b08921d749754ce3/lib/gdi/Makefile.inc)
compila `gEGLDC` y excluye `gfbdc.cpp` y `sdl.cpp`: es una seleccion del
backend principal en compilacion, no una prueba de fallback automatico.
[`egl_init.cpp`](https://github.com/OpenViX/enigma2/blob/1946845d68a1fcc72f6fe981b08921d749754ce3/lib/gdi/egl/egl_init.cpp)
crea el proveedor; el contexto EGL se inicializa en el hilo de renderizado
de [`gRC`](https://github.com/OpenViX/enigma2/blob/1946845d68a1fcc72f6fe981b08921d749754ce3/lib/gdi/grc.cpp),
para respetar la afinidad del contexto.

El [renderizador](https://github.com/OpenViX/enigma2/blob/1946845d68a1fcc72f6fe981b08921d749754ce3/lib/gdi/egl/gegldc.cpp)
intenta GLES3 y despues GLES2; si la superficie no conserva contenido entre
presentaciones, contempla un framebuffer sombra. Contiene tratamiento de
texturas, texto, spinner, transparencia, cambios de resolucion y captura.
En ciertos casos, el bloqueo de `fbClass` hace que se presente una ventana
transparente para descubrir la capa inferior; esa logica depende del camino
de framebuffer sombra y no demuestra liberacion fisica de recursos.

Estas tecnicas pueden orientar futuras pruebas visuales y de rendimiento. No
son una demostracion de que la cesion a teletexto, el retorno a framebuffer
o la recuperacion tras bloqueo del driver sean seguros en nuestro Vu+.

## Arranque y fallos: hallazgo importante

El [launcher de OpenViX](https://github.com/OpenViX/enigma2/blob/e4f89e2b36c699fd7b81430b26896df7488eb637/tools/enigma2.sh.in)
puede lanzar `showiframe` en segundo plano antes de Enigma2. En los puntos
inspeccionados no se ha encontrado una guardia persistente equivalente a
nuestro prototipo. Esto no es una auditoria exhaustiva de todos los servicios
externos de OpenViX.

En `Developer` publico, el
[commit c2c0bbb](https://github.com/OpenViX/enigma2/commit/c2c0bbb38fe61ed916d6d1b0f392ad85d2cce409)
anadio hasta diez intentos de union Nexus en el proveedor gbquad, con nueve
pausas de 500 ms, y una salida con codigo 1 si no se crea `gMainDC`. Esos
reintentos no aparecen en la revision local examinada ni en el proveedor
`libvupl` de Vu+. Las pausas suman hasta 4,5 segundos; no se ha demostrado
un limite temporal para las propias llamadas cerradas al proveedor.

Atencion: el launcher publico inspeccionado interpreta el codigo 1 de
Enigma2 como solicitud de `/sbin/halt`. Asi, si ese flujo concreto llega al
launcher con codigo 1, este solicita apagar el sistema; no es una recuperacion
SSH garantizada. Es una conclusion de lectura del codigo, no una prueba de lo
que hace una imagen instalada, otro launcher o nuestro receptor.

## Conclusion para nuestro proyecto

OpenViX va mas avanzado en integracion del renderizador y soporte de familias
de receptores. Su codigo confirma que hay trabajo util sobre Nexus, `libvupl`,
GLES2, composicion y cambios de modo. Sin embargo, no hemos encontrado en el
flujo revisado evidencia suficiente de aislamiento frente a procesos
supervivientes, liberacion fisica de pantalla o recuperacion remota tras un
fallo temprano.

Mantener nuestro framebuffer normal, la seleccion experimental separada y
los criterios de seguridad del [README](../README.md). Las proximas acciones
razonables son estudiar por separado las ideas visuales, contrastar las
dependencias en nuestro build y resolver identidad persistente y recuperacion;
no fusionar el backend completo ni iniciar una prueba activa solo por figurar
el modelo en la configuracion de OpenViX.
