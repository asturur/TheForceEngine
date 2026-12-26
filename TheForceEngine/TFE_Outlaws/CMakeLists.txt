file(GLOB SOURCES "*.cpp")
target_sources(tfe PRIVATE ${SOURCES})

option(TFE_OUTLAWS "Select Outlaws in the Pinedra TFE executable" OFF)
if(TFE_OUTLAWS)
    if(NOT PINEDRA_SDK OR NOT TFE_GPU_3D)
        message(FATAL_ERROR "Outlaws requires the Pinedra 3D engine")
    endif()
    target_compile_definitions(tfe PRIVATE TFE_OUTLAWS)
    set_target_properties(tfe PROPERTIES OUTPUT_NAME outlaws-mister)
    target_sources(tfe PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/Runtime/gallery.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/Runtime/game.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/Runtime/world.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/Runtime/mission.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/Runtime/effects.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/Runtime/save.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/Runtime/media.cpp")
endif()
