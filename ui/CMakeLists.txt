cmake_minimum_required(VERSION 3.20)
project(WallPaper LANGUAGES CXX)

set(SDL_HOME $ENV{SDL_HOME})
set(STB_PATH $ENV{STB_PATH})
message(STATUS "SDL_HOME : ${SDL_HOME}")
message(STATUS "STB_PATH : ${STB_PATH}")

if(NOT EXISTS "${SDL_HOME}/build/libSDL3.dylib")
    message(FATAL_ERROR "SDL3 library not found: ${SDL_HOME}/build/libSDL3.dylib")
endif()

# ffmpeg
set(FFMPEG_HOME "" CACHE PATH "FFmpeg installation prefix")
if(NOT FFMPEG_HOME)
    if(DEFINED ENV{FFMPEG_HOME} AND EXISTS "$ENV{FFMPEG_HOME}/include/libavformat/avformat.h")
        set(FFMPEG_HOME "$ENV{FFMPEG_HOME}")
    elseif(APPLE AND EXISTS "/opt/homebrew/opt/ffmpeg/include/libavformat/avformat.h")
        set(FFMPEG_HOME "/opt/homebrew/opt/ffmpeg")
    endif()
endif()

if(FFMPEG_HOME)
    set(FFMPEG_INCLUDE_DIRS "${FFMPEG_HOME}/include")
    set(FFMPEG_LIBRARY_DIRS "${FFMPEG_HOME}/lib")
    set(FFMPEG_LIBRARIES avformat avcodec avutil swscale)
else()
    if(APPLE)
        execute_process(
            COMMAND brew --prefix
            OUTPUT_VARIABLE HOMEBREW_PREFIX
            OUTPUT_STRIP_TRAILING_WHITESPACE
        )
        set(ENV{PKG_CONFIG_PATH}
            "${HOMEBREW_PREFIX}/opt/ffmpeg/lib/pkgconfig:$ENV{PKG_CONFIG_PATH}"
        )
    endif()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(FFMPEG REQUIRED
        libavformat
        libavcodec
        libavutil
        libswscale
    )
endif()

add_executable(WallPapertest
        uimain.cpp
        childprocess.cpp
        videodecode.cpp
        uiutils.cpp
        loadconfig.cpp
        )

if(APPLE)
    add_dependencies(WallPapertest CopyRendererToBundle CopyShaderToBundle)
endif()

if(ENABLE_LOGGING)
    target_compile_definitions(WallPapertest PRIVATE ENABLE_LOGGING)
endif()

set_target_properties(WallPapertest PROPERTIES
    MACOSX_BUNDLE TRUE
    MACOSX_BUNDLE_GUI_IDENTIFIER "com.yourname.WallPaper"
    MACOSX_BUNDLE_BUNDLE_NAME "WallPaper"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "1.0"
    MACOSX_BUNDLE_BUNDLE_VERSION "1"
    MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/Info.plist.in"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_SOURCE_DIR}/build"
)

target_include_directories(WallPapertest PRIVATE 
    "${SDL_HOME}/include" 
    ${STB_PATH}
    ${CMAKE_CURRENT_SOURCE_DIR}/../3rdparty
    )

target_link_libraries(WallPapertest PRIVATE
    "${SDL_HOME}/build/libSDL3.dylib"
    "-Wl,-rpath,${SDL_HOME}/build"
)

if(APPLE)
    add_custom_command(TARGET WallPapertest POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
                ${CMAKE_CURRENT_SOURCE_DIR}/../config
                $<TARGET_BUNDLE_CONTENT_DIR:WallPapertest>/Resources/config
    )
endif()

target_include_directories(WallPapertest PRIVATE ${FFMPEG_INCLUDE_DIRS})
target_link_directories(WallPapertest PRIVATE ${FFMPEG_LIBRARY_DIRS})
target_link_libraries(WallPapertest PRIVATE ${FFMPEG_LIBRARIES})

if(APPLE)
    target_compile_options(WallPapertest PRIVATE ${FFMPEG_CFLAGS_OTHER})
    target_link_libraries(WallPapertest PRIVATE
        "-framework CoreText"
        "-framework CoreGraphics"
        "-framework CoreFoundation"
    )
endif()
