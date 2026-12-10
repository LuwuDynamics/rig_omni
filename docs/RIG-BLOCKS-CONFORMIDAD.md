# Correr el extractor contra el bundle del IDE

El bundle del IDE no está en este repo. Es código cerrado. Esta guía dice cómo comparar lo que ese bundle publica con `tests/fixtures/rig_blocks_ide_expectations.txt`.

Copia `assets/main-D-fW4KA3.js` y `assets/firmware-534sFVJQ.js` a una carpeta fuera del repo. No los agregues al commit.

Desde la raíz del repo:

```
python tools/rig_blocks_extract.py --bundle-dir <carpeta con los .js> --fixture tests/fixtures/rig_blocks_ide_expectations.txt
```

El extractor solo escribe UUID, el prefijo de nombre, las secuencias del REPL, las firmas `robot.*` y las instrucciones de archivos. No copia el JavaScript.

## Qué significa el código de salida

0. El bundle y el fixture coinciden.

10. Alguna clave cambió, o `--write` dejaría fuera una clave que el fixture ya tiene. El comando imprime una clave por línea, por ejemplo `uuid.servicio`. Ese `--write` no toca el fixture. No copies texto del bundle al repo. Si el valor de una clave cambió y ninguna clave falta, confirma el valor en el bundle y regenera:

```
python tools/rig_blocks_extract.py --bundle-dir <carpeta con los .js> --fixture tests/fixtures/rig_blocks_ide_expectations.txt --write
```

Revisa el diff del fixture antes de commitearlo. Si el bundle cambió de forma y el extractor no reconoce una clave, ajusta el extractor en un cambio aparte. El fixture sigue siendo solo nombres, UUID, secuencias y firmas.

20. No se pudo leer la carpeta, no hay ningún `.js`, no se pudo leer el fixture, o `--write` no encontró ninguna clave. En ese último caso el fixture no se toca.

## Qué busca el extractor

El banco sintético `tests/fixtures/rig_blocks_mini_bundle/` usa la misma forma que el extractor sabe leer.

- UUID `bb37a001`, `bb37a002` y `bb37a003` con el resto `b922-4018-8e74-e14824b3a638`. El `001` es el servicio, el `002` es RX (escritura) y el `003` es TX (notificación).
- `namePrefix` con un texto entre comillas.
- `bleTrozo = <número>` y `blePausaMs = <número>`.
- Funciones `ejecutar`, `detener` y `reinicio_suave` con `send(0xNN)`, `wait(N)` y `send(code)`.
- `replPrompt = "..."`.
- Un arreglo `const llamadas = [ "robot...." ]`.
- Constantes `archivosListar`, `archivosLeer`, `archivosSubir` y `archivosBorrar`.

El bundle real puede estar minificado y no usar estos nombres. En ese caso el comando sale con 10 o con 20. `--write` con cero claves sale 20. `--write` que perdería una clave del fixture sale 10. Ninguno de los dos reemplaza el fixture. Eso es la señal de que el IDE cambió de forma. Lo revisa quien tenga el bundle delante.
