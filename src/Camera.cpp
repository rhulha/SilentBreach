#include "Camera.h"

Camera::Camera() = default;

void Camera::update(float) {
}

void Camera::move(float forward, float right, float dt) {
    XMVECTOR facing = XMVectorSet(cosf(yaw), 0.0f, sinf(yaw), 0.0f);
    XMVECTOR sideways = XMVectorSet(-sinf(yaw), 0.0f, cosf(yaw), 0.0f);

    position += facing * forward * speed * dt;
    position += sideways * right * speed * dt;
}

void Camera::rotate(float pitchDelta, float yawDelta) {
    pitch += pitchDelta * sensitivity;
    yaw += yawDelta * sensitivity;

    if (pitch > XM_PIDIV2 - 0.1f) pitch = XM_PIDIV2 - 0.1f;
    if (pitch < -XM_PIDIV2 + 0.1f) pitch = -XM_PIDIV2 + 0.1f;
}

XMMATRIX Camera::getViewMatrix() const {
    XMVECTOR facing = XMVectorSet(cosf(yaw) * cosf(pitch), sinf(pitch), sinf(yaw) * cosf(pitch), 0.0f);
    return XMMatrixLookAtLH(position, XMVectorAdd(position, facing), XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f));
}

XMMATRIX Camera::getProjectionMatrix() const {
    return XMMatrixPerspectiveFovLH(fov, aspectRatio, nearPlane, farPlane);
}
