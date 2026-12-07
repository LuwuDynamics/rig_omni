# Archivos de RIG-Blocks en el Puppy

El IDE lista, lee, sube y borra scripts con las mismas instrucciones Python que ya manda por el REPL. Un script guardado corre solo cuando alguien lo pide. Después de un reinicio no corre nada solo.

## Topes

El almacén es NVS, namespace `rigfs`, una clave por archivo. La partición de datos sigue siendo la de `partitions/16m.csv`: NVS de 16 KB, dos ranuras OTA y `assets` hasta el final de los 16 MB. Esa tabla no se cambió.

- Como máximo 3 archivos.
- Como máximo 1200 bytes por archivo.
- El nombre tiene de 1 a 15 caracteres, solo `A-Z`, `a-z`, `0-9`, `_` y `.`. No hay carpetas.
- `/main.py` y `main.py` son el mismo archivo. Se guarda sin la barra.
- Antes de escribir, `nvs_get_stats` de la partición `nvs` tiene que dejar al menos 100 entradas libres después de la escritura. Si no, no se escribe y la respuesta es `OSError: sin espacio`.
- Un blob de 8 bytes o menos ocupa 1 entrada. Uno más grande ocupa 2 entradas más una por cada 32 bytes. Esa es la cuenta que se resta de las entradas libres.
- La escritura va primero a una clave temporal y solo entonces pasa al nombre. Si falla a mitad, el archivo anterior queda como estaba.

## Borrado del botón

Una pulsación de 3 segundos del botón borra todo NVS (`nvs_flash_erase` en el Puppy). Los scripts se pierden con ese borrado, igual que el Wi-Fi y los emparejamientos. El sector `0xFFF000` de la posición cero de los servos no guarda scripts.

## Sin autorun

Ningún arranque lee ni ejecuta un script guardado: ni `app_main`, ni `PuppyBoard`, ni `ble_remote_init`, ni el servicio BLE. No hay clave `autorun`, ni `boot.py`, ni un `main.py` especial. Tras apagar y prender, o tras parar y volver a crear el servicio BLE, no corre nada.

La única forma de correr un archivo es la línea `exec(open('nombre').read())` con el nombre entre comillas. Otra forma de `exec`, incluida una cadena, responde `NotImplementedError`.

«Upload & Run» del IDE queda cubierto por subir el script (el principal va a `/main.py`) y luego esa línea, o por pegar el script como siempre.

## Qué no se anota

El log no lleva el nombre ni el contenido. Solo el motivo del error y conteos (`files`, `bytes`). Los scripts no salen por la red.
