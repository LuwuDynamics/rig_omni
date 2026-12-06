# Mapeo RIG-Blocks en RIG-Puppy

Cada llamada que se observo en los bloques tiene una fila. `rig_call_status` lee la misma tabla que `main/boards/puppy/rig_module.cc`.

`wait=True` en una accion espera a que el ultimo cuadro llame `Clear_State(1)` (`main/boards/puppy/robot_action.cc:136`), que pone `ACTION_DONE` en 1. `wait=False` vuelve en cuanto queda `Action_ID`.

## Dueno

Mientras `rig_script_running()` es verdadero, el script es el unico dueno. La velocidad de `forward`, `backward`, `turn_left`, `turn_right` y `move` se recorta a 60 en la escala de la llamada (`kRigScriptSpeedCap`) y cada movimiento dura como maximo 10 s si el script no lo renueva o lo detiene. Ctrl-C y un clic del boton BOOT ganan: cortan el script, ponen `vx` y `vyaw` en 0, cancelan el movimiento, llaman `Clear_State(2)` y apagan el laser. El clic no abre la charla. Sin script, el clic sigue alternando la charla y la pulsacion de 3 s sigue borrando NVS. El mando Xbox queda suspendido. `self.dog.move`, las acciones, `Reset`, `set_motor_angle`, `action_loop` y `self.laser.control` lanzan `Script de RIG-Blocks en ejecución` y no cambian `vx`, `vyaw`, `Action_ID` ni el laser. Un paquete de movimiento en `0xFFF0` tampoco cambia `vx`. `self.ble.remote_control` con `enable=0` corta el script. Sin script, esas vias se comportan como antes. Al terminar el script: `vx=0`, `vyaw=0`, laser apagado y pantalla `neutral`.

## Foto y sonido

`take_photo` copia RGB565 a RAM del robot (ranuras 1..3). `show_photo` pinta esa copia en la pantalla redonda. `preview` pinta la camara en esa pantalla y no devuelve bytes. Ninguna de las tres llama red, BLE ni flash. Si la camara no arranco, las tres lanzan `OSError: camera no disponible`.

`play_sound` solo reproduce un nombre de la lista embebida, sin extension y sin ruta. No graba.

El boton, durante un script, es parada de emergencia y no es API del script. El mando queda suspendido: `robot.gamepad.connected` es `False` y el resto de `gamepad` no existe como API.

| Llamada | Estado | Real o motivo |
| --- | --- | --- |
| robot.status | no soportada | no hay una funcion de estado; el nombre no dice que campos devolver |
| robot.stand | soportada | Clear_State(2) en main/boards/puppy/robot_action.cc:131 |
| robot.relax | soportada | EnableAllMotor(0) en main/boards/puppy/motor.cc:53 |
| robot.reset | soportada | DogMoveCancel en main/boards/puppy/dog_move.cc:60 y Clear_State(2) |
| robot.shutdown | no soportada | no hay una funcion que apague el robot; reiniciar no es apagarlo |
| robot.forward | soportada | escala int(2.2*speed) sobre speed recortado a 60; se apaga a los 10 s si no se renueva |
| robot.backward | soportada | la misma escala con speed negativo, mismo tope de 60 y mismos 10 s |
| robot.turn_left | soportada | vyaw = int(-2.8*speed) con speed recortado a 60; 10 s si no se renueva |
| robot.turn_right | soportada | vyaw = int(-2.8*(-speed)) con el mismo tope y los mismos 10 s |
| robot.move | soportada | cada eje se recorta a 60 y el movimiento dura como maximo 10 s |
| robot.stop | soportada | DogMoveCancel en main/boards/puppy/dog_move.cc:60 |
| robot.wave | soportada | Wave_ID 0x01; espera ACTION_DONE si wait=True (default) |
| robot.naughty | soportada | Naughty_ID 0x02 |
| robot.lookup | soportada | Lookup_ID 0x03 |
| robot.swing | soportada | Swing_ID 0x04 |
| robot.rolling | soportada | Rolling_ID 0x05 |
| robot.angry | soportada | Angry_ID 0x06 |
| robot.swimming | soportada | Swimming_ID 0x07 |
| robot.pee | soportada | Pee_ID 0x08 |
| robot.stretch | soportada | Stretch_ID 0x09 |
| robot.bouncing | soportada | Bouncing_ID 0x0A |
| robot.shaking | soportada | Shaking_ID 0x0B |
| robot.sit | soportada | Sit_ID 0x0C |
| robot.scratch | soportada | Scratch_ID 0x0D |
| robot.hug | soportada | Hug_ID 0x0E |
| robot.keep_sit | soportada | Keep_Sit_ID 0x0F; no llama Clear_State(1), no espera |
| robot.start_show | soportada | set_action_loop_flag(1) en main/boards/puppy/robot.cc:44 |
| robot.stop_show | soportada | set_action_loop_flag(0) |
| robot.set_leg_positions | soportada | set_motor_pos en main/boards/puppy/robot_action.cc:96 |
| robot.set_angles | soportada | set_motor_angle en main/boards/puppy/robot_action.cc:104; -135..135 y -30..30 en el quinto |
| robot.servo.set_pos | soportada | DesPos = ZeroPos + pos del eje 1..5 |
| robot.servo.set_all | soportada | set_motor_pos |
| robot.servo.enable | soportada | EnableMotor en main/boards/puppy/motor.cc:49 |
| robot.servo.read_state | soportada | ReadMotorState; dict des, fb, zero |
| robot.get_imu_data | soportada | roll, pitch, yaw, accel_x, accel_y, accel_z, pit_gyro, dq en main/boards/common/imu.h:11 |
| robot.get_pitch | soportada | pitch |
| robot.get_roll | soportada | roll |
| robot.is_shaking | no soportada | el firmware solo publica el IMU crudo, sin detector de sacudida |
| robot.is_upside_down | no soportada | no hay clasificador de postura ni umbral de caida |
| robot.get_pose | no soportada | no hay clasificador de postura ni umbral de caida |
| robot.on_pose | no soportada | no hay clasificador de postura ni umbral de caida |
| robot.set_pose_threshold | no soportada | no hay clasificador de postura ni umbral de caida |
| robot.set_fall_threshold | no soportada | no hay clasificador de postura ni umbral de caida |
| robot.imu.accel_x | soportada | accel_x |
| robot.imu.accel_y | soportada | accel_y |
| robot.imu.accel_z | soportada | accel_z |
| robot.imu.get_tilt_direction | no soportada | no hay una etiqueta de direccion de inclinacion |
| robot.show_eyes | soportada | SetEmotion; nombre igual al .eaf de main/boards/puppy/emoji |
| robot.show_text | no soportada | SetChatMessage y ShowNotification no ponen texto en x, y, color y tamano |
| robot.clear_screen | no soportada | no hay una llamada que borre la pantalla |
| robot.play_sound | soportada | PlaySound de un ogg embebido; wait se acepta y no bloquea |
| robot.stop_sound | no soportada | no hay una llamada que pare solo el sonido sin apagar el audio |
| robot.set_volume | soportada | SetOutputVolume; entero 0..100 |
| robot.beep | no soportada | no hay un sonido llamado beep |
| robot.laser_on | soportada | gpio del laser a 1 |
| robot.laser_off | soportada | gpio del laser a 0 |
| robot.laser_toggle | soportada | invierte el nivel leido del gpio |
| robot.laser_blink | soportada | on/off con el reloj inyectado; termina en 0 |
| robot.take_photo | soportada | copia RGB565 en RAM, ranuras 1..3; no sale del robot |
| robot.show_photo | soportada | SetPreviewRgb565 de esa copia |
| robot.preview | soportada | Capture pinta la pantalla; duration maximo 30 s |
| robot.button.wait_click | no soportada | durante un script el boton es parada de emergencia, no una API del script |
| robot.button.is_pressed | no soportada | durante un script el boton es parada de emergencia, no una API del script |
| robot.connect_gamepad | no soportada | el mando queda suspendido mientras corre un script y no hay API de botones |
| robot.gamepad.connected | soportada | False si el mando esta suspendido; si no, el enlace real |
| robot.gamepad.button_pressed | no soportada | el mando queda suspendido mientras corre un script y no hay API de botones |
| robot.set_gamepad_button_action | no soportada | el mando queda suspendido mientras corre un script y no hay API de botones |
| robot.speed_up | no soportada | no hay un escalon de velocidad de marcha distinto del argumento de movimiento |
| robot.speed_down | no soportada | no hay un escalon de velocidad de marcha distinto del argumento de movimiento |
| robot.robot_type | soportada | puppy |
