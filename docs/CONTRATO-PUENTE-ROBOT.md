# Contrato puente robot

Este contrato es el mismo en el firmware y en el puente. No hay campos, tipos ni valores fuera de los de esta página.

El firmware no usa `tts`, `stt`, `llm`, `mcp`, `system`, `alert` ni `custom` para decir quién habla.

## Firmware al puente: palabra de activación

`Protocol::SendWakeWordDetected` en `main/protocols/protocol.cc` manda este mensaje cuando `CONFIG_SEND_WAKE_WORD_DATA` está activo. La forma es la concatenación actual, sin campos de más:

```
{"session_id":"<session_id>","type":"listen","state":"detect","text":"<wake_word>"}
```

Los nombres de los asistentes son «Groki» (Grok) y «Gemi» (Gemini). El campo `text` de cada comando Multinet, y por tanto el `<wake_word>` de este JSON, coincidencia exacta incluida la mayúscula, es la pronunciación en inglés: `Groki` y `Yemi`. No se usa `Gemi` como texto de Multinet. El modelo EN solo cubre en/cn y, en inglés, «Gemi» suena «Jemi». «Yemi» da la pronunciación correcta.

- `Groki` hace que el puente enrute a Groki (Grok) y, con la sesión abierta, envíe el mensaje de quién habla con `speaker` igual a `grok`.
- `Yemi` hace que el puente enrute a Gemi (Gemini) y, con la sesión abierta, envíe el mensaje de quién habla con `speaker` igual a `gemini`.

Cualquier otro `text` no cambia el ruteo por palabra de activación. El ruteo usa este JSON, no el STT del audio de la palabra. Con `SEND_WAKE_WORD_DATA` el firmware también puede mandar ese audio en binario. En la misma detección puede ir el abort ya existente `{"session_id":"...","type":"abort","reason":"wake_word_detected"}`. No se altera y no se le agregan campos.

## Puente al firmware: quién habla

Tipo nuevo. Forma:

```
{"session_id":"<session_id>","type":"speaker","speaker":"<valor>"}
```

Cuando `speaker` es `bot`, y solo entonces, se agrega `accent` con un color `#RRGGBB` (numeral y seis dígitos hexadecimales, mayúsculas o minúsculas):

```
{"session_id":"<session_id>","type":"speaker","speaker":"bot","accent":"#RRGGBB"}
```

Valores de `speaker`, exactos, en minúsculas: `grok`, `gemini`, `claude`, `bot`, `nemo`, `linxis-jr`.

`session_id` es el de la sesión WebSocket ya abierta, el mismo que en los demás mensajes. El firmware puede ignorarlo al aplicar la paleta. Si `speaker` es `bot` y `accent` falta o no es `#` más seis hex, el firmware ignora el mensaje y deja la paleta anterior.

Ningún otro campo forma parte del contrato. El puente no manda los hex de las paletas fijas. Solo manda `accent` cuando `speaker` es `bot`. El firmware aplica estas paletas en los ojos y la cara de EmoteDisplay sobre el GC9A01. Los colores se distinguen entre sí.

- `grok`: azul eléctrico `#0077FF`, acento naranja `#FF6A00`.
- `gemini`: degradado de violeta `#7C3AED` a rosa `#F472B6`.
- `claude`: terracota `#C45C3E`, acento naranja arcilla `#E08A5C`.
- `bot`: fondo negro `#000000` y el `accent` del mensaje.
- `nemo`: invertido. Ojos negros `#000000` sobre fondo azul marino `#0A1F44`.
- `linxis-jr`: ámbar `#F5A623` sobre negro `#000000`.

El robot no tiene LEDs RGB. El láser solo prende y apaga. Ni el láser ni un LED se usan para este color.

## Sesión permanente y llamada

No se reutilizan `tts`, `stt`, `llm`, `mcp`, `system`, `alert`, `custom` ni `speaker` para la llamada ni para el keepalive. El audio sigue el encuadre binario y los `audio_params` que ya existen (Opus, 16 kHz, mono, 60 ms; versiones 1, 2 y 3): un paquete Opus de 60 ms por mensaje binario.

Con red y en estado Idle, el firmware abre el WebSocket al puente con el `OpenAudioChannel` que ya existe (mismas cabeceras y mismo `hello`) y lo mantiene abierto en Idle. Si el canal se cierra o falla estando en Idle, reintenta con espera creciente de 5 s hasta un máximo de 60 s. En Idle con el canal abierto el firmware no envía audio del micrófono. La palabra de activación sigue funcionando como hoy y usa el canal ya abierto.

Mientras la sesión está abierta, el puente envía cada 30 s:

```
{"session_id":"<session_id>","type":"keepalive"}
```

El firmware lo acepta sin advertencia, no cambia el estado ni la pantalla, y solo cuenta como dato entrante (el tope de 120 s sin datos de `Protocol::IsTimeout` no se alcanza).

Tipo `call`, campo `state` con exactamente `start` o `stop`:

```
{"session_id":"<session_id>","type":"call","state":"start"}
{"session_id":"<session_id>","type":"call","state":"stop"}
```

- `start`: si el firmware está en Idle o Listening, entra en llamada: modo de escucha `auto` (`kListeningModeAutoStop`), estado Listening y envío del micrófono como Opus por el canal (el `{"session_id":"…","type":"listen","state":"start","mode":"auto"}` que ya manda `Protocol::SendStartListening` sigue igual). En Speaking, lo aplica al terminar de hablar.
- Durante la llamada, la voz de Carlos llega con los mensajes `tts` que ya existen: `{"session_id":"…","type":"tts","state":"start"}`, los paquetes Opus, y `{"session_id":"…","type":"tts","state":"stop"}`. Al `stop` el firmware vuelve a Listening (sigue en llamada). Es por turnos: no hay cancelación de eco en este corte.
- `stop`: el firmware sale de la llamada, deja de enviar micrófono y vuelve a Idle sin cerrar el canal.
- Un `call` con `state` distinto de `start` o `stop`, o sin `state`, se ignora.
- Si el canal se cierra, la llamada termina en los dos lados.

El firmware no manda mensajes nuevos para la llamada. El micrófono va en binario como hoy.

## Puppy: self.dog.move y self.dog.Reset

Estas tools ya existen en la placa Puppy. No agregan campos al WebSocket.

`self.dog.move` tiene los argumentos `dog_vx`, `dog_vyaw` y `time`. `dog_vx` y `dog_vyaw` van de -100 a 100. `time` va de 0 a 10000 milisegundos. La tool responde `true` en cuanto fija la velocidad. No espera `time` milisegundos.

La marcha usa `vx = 2.2 * dog_vx` truncado a entero y `vyaw = -2.8 * dog_vyaw` truncado a entero. `control_mode` queda en 0 y `motor_speed` queda en 0.

Si `time` es mayor que 0 y `dog_vx` o `dog_vyaw` no es 0, el robot marcha con esa velocidad. Al cumplirse `time` milisegundos, `vx` y `vyaw` vuelven a 0.

Si `time` es 0 y `dog_vx` o `dog_vyaw` no es 0, el robot sigue marchando hasta un DETENER, un `self.dog.Reset` o un `self.dog.move` nuevo.

Una llamada nueva sustituye la velocidad y el plazo en el momento. El plazo anterior no vuelve a poner `vx` y `vyaw` en 0 ni pisa la velocidad nueva.

DETENER es `self.dog.move` con `dog_vx` 0 y `dog_vyaw` 0. Vale cualquier `time`, incluido 0. `vx` y `vyaw` pasan a 0 en ese momento y el plazo anterior queda cancelado.

`self.dog.Reset` no tiene argumentos. Antes de la pose de reset cancela el movimiento en curso. `vx` y `vyaw` pasan a 0 y no queda plazo pendiente. Después usa `Clear_State(2)` y espera 1000 ms. No espera el `time` de un `self.dog.move` anterior.

## Puppy: self.screen.set_eye_color

Tool MCP nueva, solo en la placa Puppy, registrada en `InitializeTools()` y fuera del grupo `user_only`.

- Nombre: `self.screen.set_eye_color`.
- Argumento: `color` (string, obligatorio). Forma exacta `#RRGGBB`: numeral y seis dígitos hexadecimales, mayúsculas o minúsculas.
- Efecto: los ojos y la cara de EmoteDisplay se pintan con ese color sobre fondo negro `#000000`, con la misma paleta que `speaker` `bot`. El color queda hasta el próximo mensaje `speaker` válido, que aplica la paleta de su asistente, o hasta reiniciar.
- Resultado exitoso: `true`.
- Si `color` no tiene la forma `#RRGGBB`, o no viene, la tool falla con el mensaje `Invalid color` y la paleta no cambia.
- La expresión no usa esta tool. Sigue el mensaje `{"session_id":"<uuid>","type":"llm","emotion":"<nombre>"}`.

Ningún otro argumento ni valor forma parte de esta tool. El robot no usa LEDs ni el láser para este color.

## Puppy: mando Xbox por BLE

Estas dos tools existen solo en la placa Puppy, en `InitializeTools()`, fuera de `user_only`. No tienen argumentos. Ningún otro argumento ni tool de mando forma parte de este contrato.

El stick y los botones usan los nombres del layout estándar de Xbox. El firmware traduce el reporte HID del mando a esos botones.

- Stick izquierdo: moverse, con zona muerta del 12 % y recorte a -100..100. Arriba es `dog_vx` positivo. A la izquierda es `dog_vyaw` positivo. El firmware aplica `vx = 2.2 * dog_vx` y `vyaw = -2.8 * dog_vyaw`, truncados a entero, sin bloquear, con `control_mode` 0, `motor_speed` 0 y `Action_ID` 0 al empezar a moverse. Con el stick en la zona muerta, `vx` y `vyaw` quedan en 0.
- A es `self.dog.Wave`. B es `self.dog.Sit`. X es `self.dog.Hug`. Y es `self.dog.Stretch`. LB es `self.dog.Shaking`. RB es `self.dog.Reset`. En el firmware, el `Action_ID` de esa acción, con `vx` y `vyaw` en 0. Reset usa `Clear_State(2)`. Se aplica al presionar, una sola vez si se mantiene.
- RT con más de la mitad del recorrido prende el láser. Por debajo de la mitad lo apaga. Es `self.laser.control` con `mode` 1 y 0.
- Menú es DETENER: `vx` y `vyaw` en 0, lo mismo que `self.dog.move` con 0 y 0.
- El stick derecho y el resto de botones no hacen nada en este corte.

`self.gamepad.pair` busca durante 30 s un mando que anuncie el servicio HID 0x1812, se conecta, se vincula con LE Secure Connections Just Works y guarda el bond. Resultado: el texto `paired` seguido del nombre del mando. Errores, con `message` y nada más: `No gamepad found` si no aparece ninguno en 30 s, `Unsupported gamepad` si el Vendor ID del PnP ID no es 0x045E, y `BLE remote active` si `self.ble.remote_control` está prendido.

`self.gamepad.forget` desconecta el mando, borra su bond y apaga la búsqueda en segundo plano. Resultado: `true`.

Con un mando vinculado y desconectado, el robot busca en segundo plano solo ese mando y se reconecta al prenderlo. Sin bond no busca. Al desconectarse el mando, `vx` y `vyaw` pasan a 0 y el láser se apaga si lo había prendido el mando. Mientras `self.ble.remote_control` está prendido, el mando se desconecta y no se busca. Al apagar ese modo, la búsqueda sigue.

## BluFi: URL de OTA

El celular envía la URL de check OTA como datos personalizados de BluFi. El evento es `ESP_BLUFI_EVENT_RECV_CUSTOM_DATA`. El cuerpo es la URL en UTF-8, sin JSON y sin otros campos. El formato es el mismo que envía CAL-1037.

Una URL válida cumple todo esto:

- Empieza por `https://`.
- No tiene espacios.
- Mide como máximo 200 caracteres.
- La ruta es `/xiaolu/ota` o `/xiaolu/ota/`.
- El host es una IPv4 de cuatro enteros de 0 a 255, o un nombre de 1 a 253 caracteres con letras, dígitos, puntos y guiones.
- No trae query, fragmento, usuario, puerto ni otro esquema.

Si la ruta es `/xiaolu/ota`, el firmware agrega la barra final al guardar.

Si la URL es válida, el firmware la escribe en NVS en el namespace `wifi` y la clave `ota_url`. `Ota::GetCheckVersionUrl` ya lee esa clave. Este evento no escribe `websocket.url`, `token`, `cf_id`, `cf_secret` ni cambia `CONFIG_WEBSOCKET_URL`.

Si el payload está vacío o la URL no es válida, el firmware no escribe `ota_url` y no la borra. El valor anterior sigue igual.

Ejemplos que se aceptan: `https://192.0.2.10/xiaolu/ota/`, `https://robot.example.test/xiaolu/ota/` y `https://192.0.2.10/xiaolu/ota` (se guarda con la barra final). Se rechazan el vacío, `http://192.0.2.10/xiaolu/ota/`, `javascript:alert(1)`, `https://999.1.1.1/xiaolu/ota/`, un valor con espacios, uno de 201 caracteres o más, y una ruta distinta de `/xiaolu/ota` o `/xiaolu/ota/`.
