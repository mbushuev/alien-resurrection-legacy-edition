# Never link the game, its assets, the guest runtime or a generated translation.
find_package(SDL3 3.4 CONFIG REQUIRED)
find_program(GLSLC glslc REQUIRED)
set(renderer "${CMAKE_CURRENT_SOURCE_DIR}/../src/render")
set(imgui "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/imgui")
add_executable(RebornShowcase main.cpp facility.cpp audio.cpp benchmark.cpp
    "${renderer}/native_scene.cpp" "${renderer}/gpu_device.c"
    "${imgui}/imgui.cpp" "${imgui}/imgui_draw.cpp"
    "${imgui}/imgui_tables.cpp" "${imgui}/imgui_widgets.cpp"
    "${imgui}/backends/imgui_impl_sdl3.cpp" "${imgui}/backends/imgui_impl_sdlgpu3.cpp")
set_target_properties(RebornShowcase PROPERTIES C_STANDARD 11 CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
target_compile_definitions(RebornShowcase PRIVATE REBORN_NATIVE_ONLY)
target_include_directories(RebornShowcase PRIVATE "${renderer}" "${imgui}" "${imgui}/backends")
target_link_libraries(RebornShowcase PRIVATE SDL3::SDL3)
if(MINGW)
  target_link_options(RebornShowcase PRIVATE -static -static-libgcc -static-libstdc++)
endif()
if(WIN32)
  add_custom_command(TARGET RebornShowcase POST_BUILD COMMAND ${CMAKE_COMMAND} -E
    copy_if_different "$<TARGET_FILE:SDL3::SDL3>" "$<TARGET_FILE_DIR:RebornShowcase>")
endif()

# Keep SPIR-V beside the executable for independent packaging.
set(out "${CMAKE_CURRENT_BINARY_DIR}/shaders")
foreach(shader disp.vert disp.frag glow.frag native.vert native.frag native_depth.vert
               native_depth.frag native_volume.frag native_air.frag native_finish.frag)
  set(source "${renderer}/shaders/${shader}")
  add_custom_command(OUTPUT "${out}/${shader}.spv"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${out}"
    COMMAND "${GLSLC}" -O -MD -MF "${out}/${shader}.d" "${source}" -o "${out}/${shader}.spv"
    DEPENDS "${source}" DEPFILE "${out}/${shader}.d" VERBATIM)
  list(APPEND shaders "${out}/${shader}.spv")
endforeach()
add_custom_target(showcase_shaders DEPENDS ${shaders})
add_dependencies(RebornShowcase showcase_shaders)
if(CMAKE_CONFIGURATION_TYPES)
  add_custom_command(TARGET RebornShowcase POST_BUILD COMMAND ${CMAKE_COMMAND} -E
    copy_directory "${out}" "$<TARGET_FILE_DIR:RebornShowcase>/shaders")
endif()

add_test(NAME showcase_path COMMAND RebornShowcase --self-test)
add_test(NAME benchmark_isolation COMMAND RebornShowcase --benchmark --labels)
set_tests_properties(benchmark_isolation PROPERTIES WILL_FAIL TRUE)
install(TARGETS RebornShowcase RUNTIME DESTINATION .)
install(FILES ${shaders} DESTINATION shaders)
install(FILES README.md DESTINATION .)
install(FILES "../LICENSE" DESTINATION notices RENAME Renderer.txt)
install(FILES "${imgui}/LICENSE.txt" DESTINATION notices RENAME ImGui.txt)
if(WIN32)
  install(FILES "$<TARGET_FILE:SDL3::SDL3>" DESTINATION .)
  find_file(SDL_NOTICE LICENSE.txt PATHS "${SDL3_DIR}/../../../.." "${SDL3_DIR}/../../.." NO_DEFAULT_PATH)
  if(SDL_NOTICE)
    install(FILES "${SDL_NOTICE}" DESTINATION notices RENAME SDL.txt)
  endif()
endif()
