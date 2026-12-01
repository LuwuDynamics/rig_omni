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
