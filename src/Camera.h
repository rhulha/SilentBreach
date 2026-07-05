#pragma once
#include <directxmath.h>

using namespace DirectX;

class Camera {
public:
    Camera();

    void update(float dt);
    void setAspectRatio(float ar) { aspectRatio = ar; }

    void move(float forward, float right, float dt);
    void rotate(float pitchDelta, float yawDelta);

    XMMATRIX getViewMatrix() const;
    XMMATRIX getProjectionMatrix() const;
    XMVECTOR getPosition() const { return position; }
    void setPosition(FXMVECTOR p) { position = p; }

private:
    XMVECTOR position = XMVectorSet(0.0f, 1.5f, -3.0f, 1.0f);
    float pitch = 0.0f, yaw = XM_PIDIV2;
    float speed = 8.0f;
    float sensitivity = 0.002f;
    float aspectRatio = 16.0f / 9.0f;
    float fov = XM_PI / 2.0f;
    float nearPlane = 0.1f, farPlane = 3000.0f;
};
