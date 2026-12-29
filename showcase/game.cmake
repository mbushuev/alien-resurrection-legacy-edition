# Include the lab in regular desktop builds with glslc. The native helper
# passes are embedded so the game can be moved without loose shader files.
find_program(REBORN_GLSLC glslc)
set(facility_default OFF)
if(REBORN_GLSLC AND SDL3_VERSION VERSION_GREATER_EQUAL "3.4.0")
  set(facility_default ON)
endif()
option(REBORN_FACILITY "Include the MERIDIAN game renderer mode" ${facility_default})
if(REBORN_FACILITY)
  if(NOT REBORN_GLSLC OR SDL3_VERSION VERSION_LESS "3.4.0")
    message(FATAL_ERROR "MERIDIAN requires glslc and SDL >= 3.4")
  endif()
  set(lab ${CMAKE_CURRENT_LIST_DIR})
  set(renderdir ${lab}/../src/render)
  set(embedded ${CMAKE_CURRENT_BINARY_DIR}/facility_shaders)
  set(facility_headers)
  foreach(name disp.vert native.vert native.frag native_depth.vert native_depth.frag native_volume.frag native_air.frag native_finish.frag)
    set(output ${embedded}/${name}.inc)
    add_custom_command(OUTPUT ${output}
      COMMAND ${CMAKE_COMMAND} -E make_directory ${embedded}
      COMMAND "${REBORN_GLSLC}" -O -mfmt=c -MD -MF "${output}.d" "${renderdir}/shaders/${name}" -o "${output}"
      DEPFILE "${output}.d" DEPENDS "${renderdir}/shaders/${name}" VERBATIM)
    list(APPEND facility_headers ${output})
  endforeach()
  target_sources(AlienResurrectionReborn PRIVATE ${facility_headers}
    ${lab}/main.cpp ${lab}/audio.cpp ${lab}/benchmark.cpp ${lab}/facility.cpp
    ${renderdir}/native_scene.cpp ${lab}/game_mesh.cpp)
  target_include_directories(AlienResurrectionReborn PRIVATE ${renderdir} ${embedded})
  target_compile_definitions(AlienResurrectionReborn PRIVATE REBORN_GAME_FACILITY)
  set_property(TARGET AlienResurrectionReborn PROPERTY CXX_STANDARD 17)
endif()
