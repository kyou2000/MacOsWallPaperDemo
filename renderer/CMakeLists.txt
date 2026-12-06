cmake_minimum_required(VERSION 3.20)
project(WallPaperRenderer LANGUAGES CXX OBJCXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_SOURCE_DIR}/build")

set(METALCPP_HOME $ENV{METALCPP_HOME})
set(SDL_HOME $ENV{SDL_HOME})
set(STB_PATH $ENV{STB_PATH})


message(STATUS "METALCPP_HOME : ${METALCPP_HOME}")
message(STATUS "SDL_HOME : ${SDL_HOME}")
message(STATUS "STB_PATH : ${STB_PATH}")

if(NOT EXISTS "${SDL_HOME}/build/libSDL3.dylib")
    message(FATAL_ERROR "SDL3 library not found: ${SDL_HOME}/build/libSDL3.dylib")
endif()

add_executable(WallPaperRenderer
    rendermain.cpp
    src/application.cpp
    src/background.mm
    src/backgroundrender.cpp
    src/framesolt.cpp
    src/render.cpp
    src/utils.cpp
    src/videodecodergpu.mm
    ${CMAKE_CURRENT_SOURCE_DIR}/../ipc/ipc.cpp
)

target_include_directories(WallPaperRenderer PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${STB_PATH}
    ${METALCPP_HOME}
    ${SDL_HOME}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../3rdparty
    ${CMAKE_CURRENT_SOURCE_DIR}/../ipc
    ${CMAKE_CURRENT_SOURCE_DIR}/../windowmannager
)

target_compile_definitions(WallPaperRenderer PRIVATE USE_METAL)
target_compile_options(WallPaperRenderer PRIVATE -fobjc-arc)

target_link_libraries(WallPaperRenderer PRIVATE
    "${SDL_HOME}/build/libSDL3.dylib"
    "-framework Foundation"
    "-framework Metal"
    "-framework QuartzCore"
    "-framework CoreVideo"
    "-framework CoreMedia"
    "-framework VideoToolbox"
    "-framework AVFoundation"
    "-framework Cocoa"
    "-framework CoreGraphics"
)
# 添加编译着色器命令以及编译产物复制到bubdle中
if(APPLE)
    set(WALLPAPER_RENDERER_BUNDLE_PATH
        "${CMAKE_BINARY_DIR}/WallPaper.app/Contents/MacOS/WallPaperRenderer")
    add_custom_command(
        OUTPUT "${WALLPAPER_RENDERER_BUNDLE_PATH}"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:WallPaperRenderer>
                "${WALLPAPER_RENDERER_BUNDLE_PATH}"
        DEPENDS WallPaperRenderer
        VERBATIM
    )
    add_custom_target(CopyRendererToBundle ALL
        DEPENDS "${WALLPAPER_RENDERER_BUNDLE_PATH}"
    )

    set(WALLPAPER_SHADER_BUNDLE_PATH
        "${CMAKE_BINARY_DIR}/WallPaper.app/Contents/shader/background.metallib")
    set(WALLPAPER_SHADER_BUILD_DIR "${CMAKE_BINARY_DIR}/shader")
    set(WALLPAPER_SHADER_AIR_PATH "${WALLPAPER_SHADER_BUILD_DIR}/background.air")
    set(WALLPAPER_SHADER_METALLIB_PATH "${WALLPAPER_SHADER_BUILD_DIR}/background.metallib")
    set(WALLPAPER_SHADER_SOURCE_PATH "${CMAKE_SOURCE_DIR}/shader/background.metal")
    set(WALLPAPER_SHADER_MODULE_CACHE "${WALLPAPER_SHADER_BUILD_DIR}/module-cache")
    add_custom_command(
        OUTPUT "${WALLPAPER_SHADER_AIR_PATH}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${WALLPAPER_SHADER_BUILD_DIR}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${WALLPAPER_SHADER_MODULE_CACHE}"
        COMMAND xcrun -sdk macosx metal -c
                "${WALLPAPER_SHADER_SOURCE_PATH}"
                -fmodules-cache-path="${WALLPAPER_SHADER_MODULE_CACHE}"
                -o "${WALLPAPER_SHADER_AIR_PATH}"
        DEPENDS "${WALLPAPER_SHADER_SOURCE_PATH}"
        VERBATIM
    )
    add_custom_command(
        OUTPUT "${WALLPAPER_SHADER_METALLIB_PATH}"
        COMMAND xcrun -sdk macosx metal
                "${WALLPAPER_SHADER_AIR_PATH}"
                -o "${WALLPAPER_SHADER_METALLIB_PATH}"
        DEPENDS "${WALLPAPER_SHADER_AIR_PATH}"
        VERBATIM
    )
    add_custom_command(
        OUTPUT "${WALLPAPER_SHADER_BUNDLE_PATH}"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${WALLPAPER_SHADER_METALLIB_PATH}"
                "${WALLPAPER_SHADER_BUNDLE_PATH}"
        DEPENDS "${WALLPAPER_SHADER_METALLIB_PATH}"
        VERBATIM
    )
    add_custom_target(CopyShaderToBundle ALL
        DEPENDS "${WALLPAPER_SHADER_BUNDLE_PATH}"
    )
endif()
