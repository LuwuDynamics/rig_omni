namePrefix: 'RIG-'
const uuidServicio = "bb37a001-b922-4018-8e74-e14824b3a638";
const uuidRx = "bb37a002-b922-4018-8e74-e14824b3a638";
const uuidTx = "bb37a003-b922-4018-8e74-e14824b3a638";
const bleTrozo = 20;
const blePausaMs = 30;
function ejecutar(code) {
  send(0x03); wait(100);
  send(0x03); wait(200);
  send(0x05); wait(100);
  send(code); send(0x0a); wait(50);
  send(0x04);
}
function detener() {
  send(0x03); wait(50);
  send(0x03);
}
function reinicio_suave() {
  send(0x03); wait(100);
  send(0x04);
}
const replPrompt = ">>> ";
const llamadas = [
  "robot.status()",
  "robot.stand()",
  "robot.relax()",
  "robot.reset()",
  "robot.shutdown()",
  "robot.forward(speed=100)",
  "robot.backward(speed=100)",
  "robot.turn_left(speed=100)",
  "robot.turn_right(speed=100)",
  "robot.move(vx=0, vyaw=0)",
  "robot.stop()",
  "robot.wave(wait=True)",
  "robot.naughty(wait=True)",
  "robot.lookup(wait=True)",
  "robot.swing(wait=True)",
  "robot.rolling(wait=True)",
  "robot.angry(wait=True)",
  "robot.swimming(wait=True)",
  "robot.pee(wait=True)",
  "robot.stretch(wait=True)",
  "robot.bouncing(wait=True)",
  "robot.shaking(wait=True)",
  "robot.sit(wait=True)",
  "robot.scratch(wait=True)",
  "robot.hug(wait=True)",
  "robot.keep_sit()",
  "robot.start_show()",
  "robot.stop_show()",
  "robot.set_leg_positions(p1, p2, p3, p4, p5)",
  "robot.set_angles(a1, a2, a3, a4, a5)",
  "robot.servo.set_pos(id, pos)",
  "robot.servo.set_all([p1..p5])",
  "robot.servo.enable(id, on)",
  "robot.servo.read_state(id)",
  "robot.get_imu_data()",
  "robot.get_pitch()",
  "robot.get_roll()",
  "robot.is_shaking(threshold=20.0)",
  "robot.is_upside_down()",
  "robot.get_pose()",
  "robot.on_pose(pose, callback)",
  "robot.set_pose_threshold(angle=30)",
  "robot.set_fall_threshold(angle=60)",
  "robot.imu.accel_x",
  "robot.imu.accel_y",
  "robot.imu.accel_z",
  "robot.imu.get_tilt_direction()",
  "robot.show_eyes(emotion='neutral')",
  "robot.show_text(text, x=None, y=None, color=None, font_size=16)",
  "robot.clear_screen()",
  "robot.play_sound(name, wait=False)",
  "robot.stop_sound()",
  "robot.set_volume(vol)",
  "robot.beep()",
  "robot.laser_on()",
  "robot.laser_off()",
  "robot.laser_toggle()",
  "robot.laser_blink(times=3, on_ms=200, off_ms=200)",
  "robot.take_photo(slot=1)",
  "robot.show_photo(slot=1)",
  "robot.preview(duration_s=5, fps=10)",
  "robot.button.wait_click(timeout_ms=5000)",
  "robot.button.is_pressed",
  "robot.connect_gamepad(timeout_ms=10000)",
  "robot.gamepad.connected",
  "robot.gamepad.button_pressed(btn)",
  "robot.set_gamepad_button_action(btn, action)",
  "robot.speed_up(step=5)",
  "robot.speed_down(step=5)",
  "robot.robot_type"
];
const archivosListar = "import os\nprint('LS_BEGIN')\nfor _n in os.listdir():\n    print(_n)\nprint('LS_END')\n";
const archivosLeer = "import ubinascii\nprint('RF_BEGIN')\n_f = open('main.py', 'rb')\nwhile True:\n    _b = _f.read(162)\n    if not _b:\n        break\n    print(ubinascii.b2a_base64(_b).decode().strip())\n_f.close()\nprint('RF_END')\n";
const archivosSubir = "import ubinascii\n_f = open('/main.py', 'wb')\n_f.write(ubinascii.a2b_base64('cHJpbnQoMSk='))\n_f.close()\nprint('UPLOAD_OK /main.py', 8)\n";
const archivosBorrar = "import os\ntry:\n    os.remove('/main.py')\n    print('REMOVE_OK /main.py')\nexcept OSError:\n    print('REMOVE_FAIL /main.py')\n";
