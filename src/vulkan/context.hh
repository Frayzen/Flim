#pragma once

#include <cstdint>
#include <fwd.hh>
#include <vulkan/vulkan_core.h>

namespace Flim {

class RenderParams;
class VulkanContext {
public:
  uint32_t currentImage;
  uint32_t currentUpdate;
  // Background of the scene, sRGB (the swap chain is sRGB)
  float clearColor[4] = {0.0f, 0.0f, 0.0f, 1.0f};
  VkInstance instance;
  GLFWwindow *window;
  VkPhysicalDevice physicalDevice;
  VkDevice device;
  VkSurfaceKHR surface;
  Queues queues;
  CommandPool commandPool;
  SwapChain swapChain;
  Image depthImage;
} extern context;

}; // namespace Flim
