#pragma once
#include <directxmath.h>

using namespace DirectX;

class Camera {
public:
    Camera();

    void update(float dt);
    void setAspectRatio(float ar) { aspectRatio = ar; }

    void move(float forward, float right, float dt, bool grounded, float speedScale = 1.0f);
    void reset(FXMVECTOR p) { position = p; velocity = XMVectorZero(); pitch = 0.0f; yaw = XM_PIDIV2; }
    void setFov(float value) { fov = value; }
    void rotate(float pitchDelta, float yawDelta);

    XMMATRIX getViewMatrix() const;
    XMMATRIX getProjectionMatrix() const;
    XMVECTOR getForward() const;
    XMVECTOR getPosition() const { return position; }
    void setPosition(FXMVECTOR p) { position = p; }

private:
    XMVECTOR position = XMVectorSet(0.0f, 1.5f, -3.0f, 1.0f);
    XMVECTOR velocity = XMVectorZero(); // horizontal (XZ) momentum
    float pitch = 0.0f, yaw = XM_PIDIV2;
    float speed = 4.2f;
    float accel = 30.0f;       // m/s² toward the wanted velocity while keys are held
    float decelGround = 24.0f; // m/s² braking once input stops, feet planted
    float decelAir = 14.0f;    // m/s² braking mid-air, less grip
    float sensitivity = 0.002f;
    float aspectRatio = 16.0f / 9.0f;
    float fov = XM_PI / 2.0f;
    float nearPlane = 0.1f, farPlane = 3000.0f;
};
