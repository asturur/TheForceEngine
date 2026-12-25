cmake_minimum_required(VERSION 3.18)
project(OutlawsGallery LANGUAGES CXX)

# Isolated viewer: no game loop, editor or Dark Forces renderer dependencies.
set(engine "${CMAKE_CURRENT_LIST_DIR}/../..")
add_executable(outlaws-gallery
    main.cpp gallery.cpp renderer.cpp game.cpp effects.cpp
    "${engine}/TFE_Polygon/polygon.cpp"
    "${engine}/TFE_Polygon/clipper.cpp"
    "${engine}/TFE_System/math.cpp")
target_compile_features(outlaws-gallery PRIVATE cxx_std_14)
target_include_directories(outlaws-gallery PRIVATE "${engine}")
if(PINEDRA_SDK)
    target_include_directories(outlaws-gallery PRIVATE
        "${PINEDRA_SDK}/include/SDL2" "${PINEDRA_SDK}/sdl2/include/SDL2")
    target_compile_definitions(outlaws-gallery PRIVATE TFE_PINEDRA _FILE_OFFSET_BITS=64)
    target_compile_options(outlaws-gallery PRIVATE -ffunction-sections -fdata-sections)
    target_link_options(outlaws-gallery PRIVATE -Wl,--gc-sections -s)
    target_link_libraries(outlaws-gallery PRIVATE "${PINEDRA_SDK}/lib/libSDL2.so"
        "${PINEDRA_SDK}/lib/libGL.so" pthread dl m)
    set_target_properties(outlaws-gallery PROPERTIES SKIP_BUILD_RPATH TRUE)
else()
    find_package(SDL2 REQUIRED CONFIG)
    find_package(OpenGL REQUIRED)
    target_compile_definitions(outlaws-gallery PRIVATE GL_SILENCE_DEPRECATION)
    target_link_libraries(outlaws-gallery PRIVATE SDL2::SDL2 OpenGL::GL)
endif()
