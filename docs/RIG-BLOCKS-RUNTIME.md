# Runtime Python de RIG-Blocks

Referencia del intérprete que ejecuta el subconjunto de Python de los bloques en RIG-Puppy.

## Rama

`docs/RIG-BLOCKS-SPIKE.md` dice `Runtime elegido: A`. Este corte implementa esa rama: intérprete propio en C++, sin dependencias nuevas. No hay código de la rama B. No existe `components/micropython_embed/`.

La cita de la decisión está en la sección Decisión de ese spike. B quedaba fuera porque esta sesión no tenía el tamaño de la imagen Puppy ni un tamaño medido de MicroPython, y la condición para B era dejar al menos 131072 bytes libres en el slot de 4128768.

## Tarea

Un script a la vez, en la tarea FreeRTOS `rig_py`.

| dato | valor |
| --- | --- |
| Pila | 16384 bytes (`kRigPyTaskStackBytes`) |
| Prioridad | 3 (`kRigPyTaskPriority`), por debajo de `robot_task` (prioridad 5) |
| Núcleo | 0 |
| Tope de heap del script | 32768 bytes (`kRigPyHeapCap`) |
| Rebanada de espera | 50 ms (`kRigPySliceMs`) |

La tarea no es el host de NimBLE ni `robot_control`. En el host de pruebas no hay FreeRTOS: `RigPySubmit` corre el script en el llamador y el reloj es el que inyecta `RigPySetClock`.

## Interrupción

Ctrl-C (0x03) pone una bandera atómica. El intérprete la mira al empezar cada sentencia y dentro de `time.sleep`, `time.sleep_ms` y `RigPyWaitMs`, en rebanadas de 50 ms. El script termina con `KeyboardInterrupt` en el formato de traceback. Un Ctrl-D mientras esa bandera de ocupación está puesta responde `OSError: script en ejecución` y no arranca otro script.

Si el heap contado pasa de 32768 bytes, el script termina con `MemoryError`. El proceso sigue. El script siguiente empieza con el contador en cero.

Al desconectarse el IDE, el REPL llama a `RigPyInterrupt` y vacía la salida pendiente. Esa salida vive en un `std::string` con tope de 4096 bytes (`kRigReplPendingCap`), distinto del heap del script. Si un notify no sale, el resto de esa salida se descarta. El tope evita que un `print` en bucle llene el heap de FreeRTOS.

## Registro

`rig_py.h` registra módulos y funciones por nombre, y métodos de un tipo de objeto nativo. Los argumentos y el retorno pueden ser entero, flotante, cadena, booleano, lista, diccionario, bytes o `None`. `RigPyInterrupted` y `RigPyWaitMs` dejan que la función nativa vea Ctrl-C.

Este corte registra `time`, `math`, `random`, `sys` y `json`. No registra `rig`, `os` ni `open`. Un nombre que no está registrado responde `ImportError: no module named '<nombre>'`.

## Salida y log

`print` termina cada línea con `\r\n`. El REPL parte las notificaciones en trozos de a lo más MTU - 3 bytes y no parte un carácter UTF-8. El log del runtime solo escribe `error=<tipo>`. No escribe el código recibido.

## Prueba física

Estas comprobaciones las hace Carlos en el Puppy con el IDE en Chrome. Este corte no las da por hechas.

- Pegar un script de bloques con `while`, `print` y `time.sleep`.
- Ver la salida en el terminal del IDE.
- Ctrl-C corta el script.
