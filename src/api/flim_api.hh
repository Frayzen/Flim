#pragma once

#include "api/scene.hh"
#include "vulkan/app.hh"
#include <GLFW/glfw3.h>
#include <functional>
#include <vector>

namespace Flim {

class FlimAPI {

public:
  static FlimAPI init();
  int run(const std::function<void(float)> &renderMethod);
  int run();
  // Runs `task` at the beginning of the next frame, before any command is
  // recorded: the place to create or destroy renderers while running.
  void defer(std::function<void()> task);
  void setupGraphics();
  Scene &getScene();

  bool graphicsLoaded() const;
  GLFWwindow *getWindow() const;
  void cleanup();

private:
  bool isGraphicsSetup;
  std::vector<std::function<void()>> deferredTasks;
  VulkanApplication app;
  Scene scene;
  FlimAPI() : scene(*this), isGraphicsSetup(false) {};
};

} // namespace Flim
