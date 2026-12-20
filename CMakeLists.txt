# Linux (and other non-Visual-Studio) build.  The Visual Studio solution is unchanged and still
# uses the prebuilt libraries in ThirdParty/.  This build uses system packages instead:
#   sudo apt install build-essential cmake libglew-dev freeglut3-dev libfreetype-dev
cmake_minimum_required(VERSION 3.16)
project(ParticleCollisionWithGeometry CXX)

set(CMAKE_CXX_STANDARD 14)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

find_package(OpenGL REQUIRED)
find_package(GLEW REQUIRED)
find_package(GLUT REQUIRED)
find_package(Freetype REQUIRED)
find_package(Threads REQUIRED)     # for the watchdog thread in main.cpp

file(GLOB_RECURSE APP_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_SOURCE_DIR}/Source/*.cpp
    ${CMAKE_SOURCE_DIR}/Shaders/*.cpp)

add_executable(ParticleCollision main.cpp ${APP_SOURCES})

# The code includes everything relative to the repository root ("Include/...", "ThirdParty/glm/...").
target_include_directories(ParticleCollision PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries(ParticleCollision PRIVATE
    OpenGL::GL GLEW::GLEW GLUT::GLUT Freetype::Freetype Threads::Threads)

# Shaders, the font and the Blender meshes are loaded at run time by paths relative to the
# working directory, so run the program from the repository root (scripts/run.sh does that).
