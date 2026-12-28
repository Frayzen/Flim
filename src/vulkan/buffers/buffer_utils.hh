#pragma once

#include <fwd.hh>
#include <vulkan/vulkan_core.h>

#include "utils/backend.hh"
namespace Flim {

class Buffer {
public:
  // Filled once from the host through a staging buffer: lives in GPU memory
  Buffer(std::string name, void *ptr, int size, VkBufferUsageFlags usage = 0,
         VkMemoryPropertyFlags properties = 0, bool external = false)
      : Buffer(name, size, usage | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
               properties | VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, external) {
    populate(ptr);
  };

  // external: the memory is always GPU local, and shared with CUDA / HIP
  Buffer(std::string name, int size,
         VkBufferUsageFlags usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
         VkMemoryPropertyFlags properties = 0, bool external = false)
      : size(size), mappedPtr(nullptr), buffer(0), external(external),
        externalPtr(nullptr), name(name) {
    create(usage, properties);
  };

  const VkDeviceMemory &getVkBufferMemory() const { return bufferMemory; };
  const VkBuffer &getVkBuffer() const { return buffer; };
  void *getPtr() const { return mappedPtr; };
  int getSize() const { return size; };

  void map();
  void unmap();

  void copy(const Buffer &from) const;
  void populate(void *value) const;

  ~Buffer();

  const std::string name;
  // CUDA / HIP address of an external buffer
  void *getExternalPtr() const;
  // Address usable by the kernels of the default Kokkos execution space: the
  // Vulkan memory itself, shared (GPU backends) or mapped (CPU backends)
  void *getKernelPtr() const { return external ? getExternalPtr() : mappedPtr; }

private:
  void create(VkBufferUsageFlags usage, VkMemoryPropertyFlags properties);
  int size; // in bytes
  VkDeviceMemory bufferMemory;
  VkBuffer buffer;
  void *mappedPtr;

  bool external;
  void *externalPtr;
  int externalFd = -1;

#ifdef FLIM_HIP
  hipExternalMemory_t extMem = nullptr;
#elif defined(FLIM_CUDA)
  cudaExternalMemory_t extMem = nullptr;
#endif
};

uint32_t findMemoryType(uint32_t typeFilter, VkMemoryPropertyFlags properties);

VkCommandBuffer beginSingleTimeCommands();

void endSingleTimeCommands(VkCommandBuffer commandBuffer);
} // namespace Flim
