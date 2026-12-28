# Get all immediate subdirectories of a specific folder
file(
  GLOB SUBDIRECTORIES
  LIST_DIRECTORIES true
  "${CMAKE_CURRENT_SOURCE_DIR}/*")

# Simulations writing Vulkan buffers directly from Kokkos
# (kokkos/renderer_accesser.hh) need a GPU backend sharing memory with Vulkan.
if(Kokkos_ENABLE_HIP OR Kokkos_ENABLE_CUDA)
  set(FLIM_VULKAN_INTEROP ON)
else()
  set(FLIM_VULKAN_INTEROP OFF)
endif()

foreach(subdir ${SUBDIRECTORIES})
  if(NOT IS_DIRECTORY "${subdir}")
    continue()
  endif()
  if(NOT FLIM_VULKAN_INTEROP)
    file(GLOB_RECURSE sim_sources "${subdir}/*.cc")
    set(uses_interop OFF)
    foreach(source ${sim_sources})
      file(STRINGS "${source}" interop_include
           REGEX "#include \"kokkos/renderer_accesser.hh\"")
      if(interop_include)
        set(uses_interop ON)
      endif()
    endforeach()
    if(uses_interop)
      get_filename_component(sim_name "${subdir}" NAME)
      message(STATUS "Skipping simulation '${sim_name}': it needs a Kokkos "
                     "GPU backend (HIP or CUDA) for Vulkan interop")
      continue()
    endif()
  endif()
  add_subdirectory(${subdir})
endforeach()
