# Spike del enlace BLE de RIG-Blocks

El firmware de RIG-Puppy anuncia el servicio que el IDE escribe, junto al control remoto 0xFFF0, y un REPL de host ejecuta cuatro comandos. Este documento guarda lo medido y la decisión de runtime. No es el producto final.

## Qué se probó

El servicio `bb37a001-b922-4018-8e74-e14824b3a638` se registra en los dos caminos de `ble_remote_init` que llaman a `ble_gatts_count_cfg` y `ble_gatts_add_svcs`, al lado de 0xFFF0. Los UUID 0xFFF0, 0xFFF1 y 0xFFF2 y `ble_remote_on_rx` no cambiaron. `bb37a002-b922-4018-8e74-e14824b3a638` es RX porque el IDE escribe ahí. `bb37a003-b922-4018-8e74-e14824b3a638` es TX porque el IDE se suscribe a sus notificaciones. Los tres UUID están en little-endian en `main/boards/puppy/rig_blocks_ble.h`. `tests/rig_repl_test.cc` convierte esos arreglos a texto y exige los tres valores de arriba.

El anuncio no lleva el UUID de 128 bits. El filtro del IDE acepta un nombre que empieza por `RIG-`, y el nombre ya es `RIG-Puppy` más dos bytes de la MAC. El servicio va en `optionalServices`, así que no hace falta anunciarlo para ese filtro. Si Chrome no lista el robot, la prueba manual de abajo es el dato que obligaría a cambiar `ble_remote_advertise`.

El REPL vive en el mismo ciclo que `ble_remote_init` y `ble_remote_deinit`. No hay un modo nuevo ni una tool MCP nueva. Tras `deinit` deja de aceptar escrituras. NimBLE no quita el servicio. Al desconectarse el cliente se cancela un avance o un saludo que el REPL haya iniciado. Una desconexión sin ese movimiento no publica un alto, para no cambiar el comportamiento de 0xFFF0.

En el host, `tests\run_rig_repl_test.bat` cubre el prompt `>>> ` al conectar y al suscribirse, el texto de pegado, el eco `=== `, Ctrl-D en orden, Ctrl-C con `KeyboardInterrupt` y alto del movimiento, las tres líneas silenciosas, `NotImplementedError: spike`, `MemoryError` por encima de 2048 bytes, la secuencia de Ejecutar en trozos de 20 bytes, en cada corte y de a un byte, el eco UTF-8 con MTU 23, y que el log solo tiene estado y conteo. `robot.forward(80)` deja `vx` en 176 y se apaga a los 5000 ms del reloj inyectado. `robot.forward(5000)`, `robot.forward(-1)` y `robot.forward(x)` no mueven. También siguen en verde `tests\run_dog_move_test.bat` y `tests\run_xbox_ble_report_test.bat`.

No se flasheó el robot y no se abrió el IDE.

## Tabla de datos

| dato | valor | cómo se midió | estado |
| --- | --- | --- | --- |
| MTU negociado con el IDE | pendiente (manual) | `BLE_GAP_EVENT_MTU` ya lo registra en `main/boards/puppy/ble_remote_control.cc`. Hay que leer esa línea con el IDE conectado. | pendiente (manual) |
| RAM interna libre al arrancar el servicio, al conectar y al desconectar | pendiente (manual) | Log `RigBlocks heap internal=<n> psram=<n>`, `heap_caps_get_free_size(MALLOC_CAP_INTERNAL)`, nivel WARN. | pendiente (manual) |
| PSRAM libre en esos tres momentos | pendiente (manual) | El mismo log, `MALLOC_CAP_SPIRAM`. | pendiente (manual) |
| Tamaño de la imagen Puppy frente al slot de 4 128 768 bytes | no medido | `where.exe idf.py` respondió `INFO: Could not find files for the given pattern(s).` No se inventó un build. | sin ESP-IDF |
| Slot `ota_0` / `ota_1` | 4 128 768 bytes | `partitions/16m.csv` fija `0x3f0000`. `0x3f0000` = 4 128 768. El archivo no se modificó. | medido en el archivo de particiones |
| Estabilidad con el cliente conectado y con notificaciones | pendiente (manual) | Hace falta el Puppy y Chrome. | pendiente (manual) |
| Tiempo de Ctrl-C hasta que el robot físico se detiene | pendiente (manual) | En host, Ctrl-C deja `vx` en 0 y el plazo de 5000 ms no reanuda el avance. El tiempo en el robot no se midió. | pendiente (manual) |
| El IDE detecta `RIG-PuppyXXXX` en Chrome | pendiente (manual) | No se abrió ide.xgorobot.com ni se flasheó. | pendiente (manual) |
| Formas nombradas del subconjunto | 60 | Censo del párrafo del encargo, listado abajo. No es un conteo de líneas de C++ ni de flash. | medido |
| Reserva mínima para el módulo `rig` y archivos | 131 072 bytes | 128 KiB, la condición decidida para poder elegir MicroPython. | dato de la decisión, no una medición de flash |

Las 60 formas son estas. `from rig import Robot`, `import time`, `robot = Robot()`. `while`, `for` sobre `range`, `for` sobre listas, `if`, `elif`, `else`, `def`, `return`, `global`, `try`, `except`, `del`. `print`, `int`, `str`, `len`, `abs`, `min`, `max`, `sorted`, `dir`, `globals`. `append`, `index`, cortes, `join`, `split`. `random.randint`, `random.random`, `random.choice`. `sin`, `cos`, `tan`, `asin`, `acos`, `atan`, `sqrt`, `pow`, `exp`, `log`, `fabs`, `floor`, `ceil`, `pi`, `e`. `time.sleep`, `time.sleep_ms`. `sys.maxsize`. `os.listdir`, `os.remove`, `open` en `rb`, `open` en `wb`, `ubinascii.b2a_base64`, `ubinascii.a2b_base64`, `json.dumps`. `try/except OSError` y expresiones generadoras.

El número 60 cuenta nombres. No dice cuánta flash ocupan ni cuántas líneas haría falta escribir. La cifra de 2 a 3 mil líneas del intérprete propio, y la de 300 a 500 KB de MicroPython, siguen siendo las estimaciones del encargo.

## Comparación de runtimes

| | A. Intérprete propio en C++ | B. MicroPython embebido (`ports/embed`, MIT) |
| --- | --- | --- |
| Flash | El spike de cuatro comandos no es ese intérprete. El encargo estima 2 a 3 mil líneas para el subconjunto. El tamaño en bytes no está medido. | 300 a 500 KB, estimación del encargo. No se compiló `ports/embed`. |
| RAM | El pegado del spike guarda como máximo 2048 bytes y no escribe NVS ni flash. La RAM del intérprete completo no está medida. | Hace falta un arena contigua. No está medida. NimBLE ya usa memoria externa (`CONFIG_BT_NIMBLE_MEM_ALLOC_MODE_EXTERNAL`, pila del host de 4096). |
| Esfuerzo | Hay que implementar las 60 formas, sobre todo generadores, `try/except` y archivos. | El VM ya ejecuta casi todo el subconjunto. Falta el módulo `rig`, el puerto y medirlo en este árbol. |
| Riesgo | Una forma que el IDE manda y el intérprete no tiene rompe archivos o el autocompletado. No come el slot antes de existir. | Si la imagen actual más la huella de B no dejan 128 KiB, no cabe el módulo `rig` ni los archivos. |
| Subconjunto y consultas del IDE | Cada forma sería código nuevo. `try/except OSError` y las expresiones generadoras hay que escribirlas. | El VM ejecuta esas consultas. El módulo `rig` igual hay que agregarlo, en C o en Python. |

Tope para poder elegir B con la estimación alta. 500 × 1024 = 512 000. 4 128 768 − 131 072 − 512 000 = 3 485 696. Sin el tamaño de la imagen no se sabe si el firmware actual está bajo ese techo. Con la estimación baja, 300 × 1024 = 307 200, el techo sube a 3 690 496. Sigue sin poder comprobarse.

## Decisión

Runtime elegido: A

1. B solo vale si la huella medida o estimada deja al menos 128 KiB libres en el slot de 4 128 768 bytes. Esta sesión no tiene ni el tamaño de la imagen Puppy ni un tamaño medido de MicroPython, así que esa holgura no está demostrada.
2. Usar 500 KB como cota alta deja un techo de 3 485 696 bytes para la imagen actual. `idf.py` no está en el PATH y no hay `.bin` de este corte. Elegir B sería saltarse la condición.
3. El spike solo tiene que aceptar cuatro comandos exactos y dejar este dato. Las 60 formas, los archivos y las consultas del IDE quedan para el runtime que quepa después de medir.

El dato que cambiaría la decisión es el tamaño medido de la imagen Puppy de este firmware más el tamaño medido de un build `ports/embed`, si la suma deja al menos 131 072 bytes libres en el slot de 4 128 768.

## Prueba física manual

Estas comprobaciones las hace Carlos en el robot. Este corte no las da por hechas.

- Chrome de escritorio y Chrome de Android ven `RIG-PuppyXXXX`, conectan y muestran `>>> `.
- `robot.forward(80)` mueve y Ctrl-C detiene.
- Anotar el MTU de `BLE_GAP_EVENT_MTU`.
- Anotar `RigBlocks heap internal=<n> psram=<n>` al arrancar el servicio, al conectar y al desconectar.
- Anotar si el enlace sigue estable con el cliente conectado y con notificaciones.
- Anotar el tiempo desde Ctrl-C hasta que el movimiento real se detiene.
