#include "Camera.h"

Camera::Camera() = default;

void Camera::update(float) {
}

void Camera::move(float forward, float right, float dt, bool grounded, float speedScale) {
    XMVECTOR facing = XMVectorSet(cosf(yaw), 0.0f, sinf(yaw), 0.0f);
    XMVECTOR sideways = XMVectorSet(sinf(yaw), 0.0f, -cosf(yaw), 0.0f);

    // Momentum: steer the horizontal velocity toward what the keys ask for
    // instead of teleporting it there, so releasing input coasts to a stop.
    float inputLength = sqrtf(forward * forward + right * right);
    if (inputLength > 1.0f) { forward /= inputLength; right /= inputLength; }
    XMVECTOR desired = (facing * forward + sideways * right) * speed * speedScale;
    bool hasInput = forward != 0.0f || right != 0.0f;
    XMVECTOR dv = desired - velocity;
    float gap = XMVectorGetX(XMVector3Length(dv));
    float maxStep = (hasInput ? accel : (grounded ? decelGround : decelAir)) * dt;
    if (gap <= maxStep || gap < 1e-5f) velocity = desired;
    else velocity += dv * (maxStep / gap);

    position += velocity * dt;
}

void Camera::rotate(float pitchDelta, float yawDelta) {
    pitch += pitchDelta * sensitivity;
    yaw += yawDelta * sensitivity;

    if (pitch > XM_PIDIV2 - 0.1f) pitch = XM_PIDIV2 - 0.1f;
    if (pitch < -XM_PIDIV2 + 0.1f) pitch = -XM_PIDIV2 + 0.1f;
}

XMMATRIX Camera::getViewMatrix() const {
    return XMMatrixLookAtLH(position, XMVectorAdd(position, getForward()), XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f));
}

XMVECTOR Camera::getForward() const {
    return XMVectorSet(cosf(yaw) * cosf(pitch), sinf(pitch), sinf(yaw) * cosf(pitch), 0.0f);
}

XMMATRIX Camera::getProjectionMatrix() const {
    return XMMatrixPerspectiveFovLH(fov, aspectRatio, nearPlane, farPlane);
}
