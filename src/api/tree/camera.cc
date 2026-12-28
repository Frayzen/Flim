#include "camera.hh"
#include "api/flim_api.hh"
#include "api/scene.hh"
#include "vulkan/rendering/utils.hh"
#include <Eigen/Core>
#include <GLFW/glfw3.h>
#include <algorithm>
#include <fwd.hh>

namespace Flim {

void Camera::syncRotation() {
  transform.rotation = AngleAxisf(TO_RAD(yaw), Vector3f::UnitY()) *
                       AngleAxisf(TO_RAD(pitch), Vector3f::UnitX());
}

Vector3f Camera::viewDirection() const {
  const float p = TO_RAD(pitch), y = TO_RAD(yaw);
  return Vector3f(-std::cos(p) * std::sin(y), std::sin(p),
                  -std::cos(p) * std::cos(y));
}

void Camera::lookFrom(const Vector3f &position, const Vector3f &direction) {
  const Vector3f d = direction.normalized();
  transform.position = position;
  // TO_RAD(a) = a * pi / 360
  // Straight up / down: keep +Z up on screen (as ParaView)
  if (std::abs(d.y()) > 0.9999f)
    yaw = d.y() < 0 ? 360.0f : 0.0f;
  else
    yaw = std::atan2(-d.x(), -d.z()) * 360.0f / M_PI;
  pitch = std::asin(std::clamp(d.y(), -1.0f, 1.0f)) * 360.0f / M_PI;
  syncRotation();
}

// Pan in the view plane (WASD, HJKL), zoom with space / shift
void Camera::handleInputs2D(double deltaTime) {
  auto win = scene.api.getWindow();
  auto pressed = [&](int key) { return glfwGetKey(win, key) == GLFW_PRESS; };
  const float pan = deltaTime * orthoScale * 1.2f;
  if (pressed(GLFW_KEY_D) || pressed(GLFW_KEY_L))
    transform.position += pan * transform.right();
  if (pressed(GLFW_KEY_A) || pressed(GLFW_KEY_H))
    transform.position -= pan * transform.right();
  if (pressed(GLFW_KEY_W) || pressed(GLFW_KEY_K))
    transform.position += pan * transform.up();
  if (pressed(GLFW_KEY_S) || pressed(GLFW_KEY_J))
    transform.position -= pan * transform.up();
  if (pressed(GLFW_KEY_LEFT_SHIFT))
    orthoScale *= std::exp(1.5f * deltaTime);
  if (pressed(GLFW_KEY_SPACE))
    orthoScale *= std::exp(-1.5f * deltaTime);
  orthoScale = std::clamp(orthoScale, minOrthoScale, maxOrthoScale);
}

void Camera::handleInputs3D(double deltaTime) {
  auto win = scene.api.getWindow();
  float curSpeed = speed * deltaTime;
  if (glfwGetKey(win, GLFW_KEY_D) == GLFW_PRESS)
    transform.position += curSpeed * transform.right();
  if (glfwGetKey(win, GLFW_KEY_A) == GLFW_PRESS)
    transform.position += curSpeed * -transform.right();
  if (glfwGetKey(win, GLFW_KEY_W) == GLFW_PRESS)
    transform.position += curSpeed * transform.front();
  if (glfwGetKey(win, GLFW_KEY_S) == GLFW_PRESS)
    transform.position += curSpeed * -transform.front();
  if (glfwGetKey(win, GLFW_KEY_LEFT_SHIFT) == GLFW_PRESS)
    transform.position += curSpeed * -world_up;
  if (glfwGetKey(win, GLFW_KEY_SPACE) == GLFW_PRESS)
    transform.position += curSpeed * world_up;

  float curSensivity = sensivity;
  if (glfwGetKey(win, GLFW_KEY_L) == GLFW_PRESS)
    yaw -= curSensivity;
  if (glfwGetKey(win, GLFW_KEY_H) == GLFW_PRESS)
    yaw += curSensivity;
  if (glfwGetKey(win, GLFW_KEY_J) == GLFW_PRESS)
    pitch -= curSensivity;
  if (glfwGetKey(win, GLFW_KEY_K) == GLFW_PRESS)
    pitch += curSensivity;
  pitch = std::max(std::min(pitch, lockPitch), -lockPitch);

  // Inverse of the view rotation: front() is the view direction
  syncRotation();
}

void Camera::handleInputs(double deltaTime) {
  if (is2D)
    handleInputs2D(deltaTime);
  else
    handleInputs3D(deltaTime);
}

Matrix4f Camera::getViewMat() const {
  // Create a translation matrix
  auto translation = Eigen::Translation3f(-transform.position);
  // Create a rotation matrix
  auto rotationMatrix = toQuaternion(0.0f, -TO_RAD(pitch), -TO_RAD(yaw));
  // Create a scale matrix
  auto scaleMatrix = Eigen::Scaling(transform.scale);

  // Apply transformations in the same order as (translate, rotate, scale)
  return (scaleMatrix * rotationMatrix * translation).matrix();
}

Matrix4f Camera::getProjMat(float screenRatio) const {
  // Projection into the viewport rectangle: aspect ratio of the rectangle,
  // then NDC scaled / shifted onto it
  const float w = std::max(viewport.z(), 1e-3f), h = std::max(viewport.w(), 1e-3f);
  Eigen::Matrix4f region = Eigen::Matrix4f::Identity();
  region(0, 0) = w;
  region(1, 1) = h;
  region(0, 3) = 2.0f * viewport.x() + w - 1.0f;
  region(1, 3) = 2.0f * viewport.y() + h - 1.0f;
  screenRatio *= w / h;

  if (is2D) {
    Eigen::Matrix4f ortho = Eigen::Matrix4f::Identity();
    // Orthographic projection
    float left = -screenRatio * orthoScale;
    float right = screenRatio * orthoScale;
    // inverted to match opengl y axis
    float bottom = 1.0f * orthoScale;
    float top = -1.0f * orthoScale;

    ortho(0, 0) = 2.0f / (right - left);
    ortho(1, 1) = 2.0f / (top - bottom);
    ortho(2, 2) = -2.0f / (far - near);
    ortho(0, 3) = -(right + left) / (right - left);
    ortho(1, 3) = -(top + bottom) / (top - bottom);
    ortho(2, 3) = -(near) / (far - near);
    return region * ortho;
  } else {
    Eigen::Matrix4f proj = Eigen::Matrix4f::Identity();
    // Perspective projection
    float tanHalfFov = std::tan(TO_RAD(fov)); // Convert fov to radians

    proj(0, 0) = 1.0f / (screenRatio * tanHalfFov);
    proj(1, 1) = -1.0f / tanHalfFov;
    proj(2, 2) = -(far + near) / (far - near);
    proj(2, 3) = -(2.0f * far * near) / (far - near);
    proj(3, 2) = -1.0f;
    proj(3, 3) = 0.0f;

    return region * proj;
  }
}
Vector3f Camera::computeDir(int x, int y, int width, int height) const {
  // 1. Convert Pixel to NDC (Normalized Device Coordinates)
  // Range: [-1, 1], where -1 is left/bottom and +1 is right/top
  float ndcX = (2.0f * x) / width - 1.0f;
  float ndcY = 1.0f - (2.0f * y) / height; // Flip Y because screen Y grows down

  // 2. Create the point in Clip Space
  // We use z = -1.0f (near plane) for the direction calculation
  Eigen::Vector4f rayClip(ndcX, ndcY, -1.0f, 1.0f);

  // 3. Clip Space -> View Space
  Eigen::Matrix4f invProj = getProjMat(width / (float)height).inverse();
  Eigen::Vector4f rayView = invProj * rayClip;

  // For a direction, we only care about the X and Y movement relative to the
  // forward Z
  rayView.z() = -1.0f;
  rayView.w() = 0.0f;

  // 4. View Space -> World Space
  Eigen::Matrix4f invView = getViewMat().inverse();
  Eigen::Vector3f rayWorldDir = (invView * rayView).head<3>();

  return rayWorldDir.normalized();
}

Vector3f Camera::getMouseDir() const {
  int width, height;
  glfwGetWindowSize(scene.api.getWindow(), &width, &height);
  if (width > 0 && height > 0) {
    double x, y;
    glfwGetCursorPos(scene.api.getWindow(), &x, &y);
    y = height - y; // because glfw is top 0 bot max but camera class is bot
                    // 0 top max
    return computeDir(x, y, width, height);
  }
  return Vector3f(0, 0, 0);
}

} // namespace Flim
