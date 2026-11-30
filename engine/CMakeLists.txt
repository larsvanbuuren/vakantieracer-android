cmake_minimum_required(VERSION 3.16)
project(VakantieRacer CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

if(NOT TARGET SDL2::SDL2)
  find_package(SDL2 REQUIRED)  # Android: SDL2 komt als subproject uit android/app/jni/CMakeLists.txt
endif()

set(VR_SOURCES
  src/main.cpp
  src/assets.cpp
  src/world.cpp
  src/gfx.cpp
  src/car.cpp
  src/race.cpp
  src/traffic.cpp
  src/police.cpp
  src/menu.cpp
  src/vacation.cpp
  src/winhelp.cpp
  src/settings.cpp
  src/records.cpp
  src/effects.cpp src/touch.cpp src/avi.cpp
  src/intro.cpp
  src/dfm.cpp
  src/ttf.cpp
  src/hud.cpp
  src/audio.cpp
)
if(ANDROID)
  # SDLActivity laadt libmain.so en roept daarin SDL_main (= main) aan
  add_library(vracer SHARED ${VR_SOURCES})
  set_target_properties(vracer PROPERTIES OUTPUT_NAME main)
else()
  add_executable(vracer ${VR_SOURCES})
endif()
target_include_directories(vracer PRIVATE src third_party)
target_link_libraries(vracer PRIVATE SDL2::SDL2)

if(APPLE)
  # macOS heeft geen OpenGL ES; desktop-GL 3.3 core gebruikt dezelfde shaders.
  find_package(OpenGL REQUIRED)
  target_link_libraries(vracer PRIVATE OpenGL::GL)
  target_compile_definitions(vracer PRIVATE GL_SILENCE_DEPRECATION VR_GL_DESKTOP)
elseif(ANDROID)
  target_link_libraries(vracer PRIVATE GLESv3 log)
endif()

target_compile_options(vracer PRIVATE -Wall -Wextra -Wno-unused-parameter)
