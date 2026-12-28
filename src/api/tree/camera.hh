#pragma once

#include "api/transform.hh"
#include <fwd.hh>
namespace Flim {

class Scene;

class Camera {

public:
  Scene &scene;
  Transform transform;

  bool controls;
  bool is2D;

  float orthoScale;
  float minOrthoScale;
  float maxOrthoScale;

  float near;
  float far;
  float fov; // in degrees

  float speed;
  float sensivity;
  // Angles in the units of TO_RAD (half degrees)
  float pitch, yaw, lockPitch;

  // Part of the window the scene is projected into: x, y (from the top
  // left), width, height, in fractions of the window
  Vector4f viewport = Vector4f(0, 0, 1, 1);

  // Looks along `direction` from `position` (sets yaw / pitch)
  void lookFrom(const Vector3f &position, const Vector3f &direction);
  Vector3f viewDirection() const;
  // transform.rotation from yaw / pitch
  void syncRotation();

  Matrix4f getProjMat(float screenRatio) const;
  Matrix4f getViewMat() const;
  Vector3f computeDir(int x, int y, int width, int height) const;
  Vector3f getMouseDir() const;

  void handleInputs(double deltaTime);
  static void keyCallback(GLFWwindow *window, int key, int scancode, int action,
                          int mods);

private:
  Camera(Scene &scene)
      : scene(scene), is2D(false), near(0.1f), far(1000000), fov(90), speed(1),
        sensivity(1), pitch(0), yaw(0), lockPitch(45), orthoScale(242),
        minOrthoScale(0.1f), maxOrthoScale(1000), controls(false) {};
  void handleInputs3D(double deltaTime);
  void handleInputs2D(double deltaTime);
  friend Scene;
};

} // namespace Flim
