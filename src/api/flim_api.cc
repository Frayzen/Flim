#include "flim_api.hh"
#include <GLFW/glfw3.h>
#include <cassert>
#include <functional>
#include <iostream>

namespace Flim {

FlimAPI FlimAPI::init() {
  FlimAPI flim;
  flim.app.init();
  return flim;
}

Scene &FlimAPI::getScene() { return scene; }

void FlimAPI::setupGraphics() {
  if (isGraphicsSetup)
    return;
  isGraphicsSetup = true;
  app.setupGraphics(scene);
}

void FlimAPI::defer(std::function<void()> task) {
  deferredTasks.push_back(std::move(task));
}

bool FlimAPI::graphicsLoaded() const { return isGraphicsSetup; }

int FlimAPI::run(const std::function<void(float)> &renderMethod) {
  setupGraphics();
  try {
    double lastTime = glfwGetTime();
    while (true) {
      auto tasks = std::move(deferredTasks);
      deferredTasks.clear();
      for (auto &task : tasks)
        task();
      if (app.mainLoop(renderMethod, scene))
        break;
      double curTime = glfwGetTime();
      double deltaTime = curTime - lastTime;
      if (scene.camera.controls)
        scene.camera.handleInputs(deltaTime);
      lastTime = curTime;
    }
    app.finish();
  } catch (const std::exception &e) {
    std::cerr << e.what() << std::endl;
    return EXIT_FAILURE;
  }
  return EXIT_SUCCESS;
}

GLFWwindow *FlimAPI::getWindow() const { return context.window; }

} // namespace Flim
