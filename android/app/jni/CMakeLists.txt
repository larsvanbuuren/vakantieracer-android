# Native deel van de Android-app: SDL2 (gedeelde lib libSDL2.so) + de engine (libmain.so).
cmake_minimum_required(VERSION 3.16)
project(VakantieRacerAndroid C CXX)

set(SDL_SHARED ON CACHE BOOL "" FORCE)
set(SDL_STATIC OFF CACHE BOOL "" FORCE)
set(SDL_TEST OFF CACHE BOOL "" FORCE)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../../third_party/SDL2-2.32.10 SDL2)
if(NOT TARGET SDL2::SDL2)
  add_library(SDL2::SDL2 ALIAS SDL2)
endif()

add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../../../engine engine)
