#pragma once

class RigHost {
public:
    virtual ~RigHost() = default;

    virtual void Move(float vx, float vyaw) = 0;
    virtual void CancelMove() = 0;
    virtual void Settle() = 0;
    virtual void Stand() = 0;
    virtual void Relax() = 0;
    virtual void Reset() = 0;
    virtual void StartAction(int id) = 0;
    virtual bool ActionDone() = 0;
    virtual void ShowLoop(bool on) = 0;
    virtual void SetAngles(float a1, float a2, float a3, float a4, float a5) = 0;
    virtual void SetLegs(int p1, int p2, int p3, int p4, int p5) = 0;
    virtual void ServoSet(int id, int pos) = 0;
    virtual void ServoEnable(int id, bool on) = 0;
    virtual void ServoRead(int id, int* des, int* fb, int* zero) = 0;
    virtual void Imu(float out[8]) = 0;
    virtual void SetEmotion(const char* name) = 0;
    virtual void Play(const char* name) = 0;
    virtual void SetVolume(int volume) = 0;
    virtual void SetLaser(int on) = 0;
    virtual int LaserLevel() = 0;
    virtual bool CameraOk() = 0;
    virtual bool Grab(int slot, int* width, int* height) = 0;
    virtual bool HasPhoto(int slot) = 0;
    virtual void ShowPhoto(int slot) = 0;
    virtual void PreviewFrame() = 0;
    virtual void PreviewEnd() = 0;
    virtual bool GamepadConnected() = 0;
    virtual void Net() {}
    virtual void Ble() {}
    virtual void Flash() {}
};
