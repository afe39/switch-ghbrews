cmake_minimum_required(VERSION 3.10)

# GH Browser: GUI borealis per Nintendo Switch.
# Build:  aarch64-none-elf-cmake -B build -DPLATFORM_SWITCH=ON -DUSE_DEKO3D=ON && make -C build ghbrowser.nro

set(BOREALIS_DIR ${CMAKE_CURRENT_SOURCE_DIR}/library/borealis)
set(BOREALIS_LIBRARY ${BOREALIS_DIR}/library)

include(${BOREALIS_LIBRARY}/cmake/commonOption.cmake)

option(USE_SHARED_LIB "Whether to use shared libs provided by system" OFF)
cmake_dependent_option(USE_SYSTEM_FMT "" OFF "NOT USE_SHARED_LIB" ON)
cmake_dependent_option(USE_SYSTEM_TINYXML2 "" OFF "NOT USE_SHARED_LIB" ON)
cmake_dependent_option(USE_SYSTEM_TWEENY "" OFF "NOT USE_SHARED_LIB" ON)

include(${BOREALIS_LIBRARY}/cmake/toolchain.cmake)

project(ghbrowser C CXX)
set(APP_TITLE "GH Browser")
set(PROJECT_AUTHOR "andrea")
set(VERSION_MAJOR "0")
set(VERSION_MINOR "2")
set(VERSION_ALTER "0")
set(PROJECT_RESOURCES ${CMAKE_CURRENT_SOURCE_DIR}/resources)
set(PROJECT_ICON ${CMAKE_CURRENT_SOURCE_DIR}/icon.jpg)

if (NOT PLATFORM_SWITCH)
    message(FATAL_ERROR "Per ora si compila solo per Switch: -DPLATFORM_SWITCH=ON")
endif ()

add_subdirectory(${BOREALIS_LIBRARY} borealis)

find_package(Threads REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(CURL REQUIRED libcurl)

file(GLOB APP_SRC
    ${CMAKE_CURRENT_SOURCE_DIR}/source/app/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/source/core/*.c)
list(APPEND APP_SRC ${BOREALIS_LIBRARY}/lib/platforms/switch/switch_wrapper.c)

program_target(${PROJECT_NAME} "${APP_SRC}")
set_target_properties(${PROJECT_NAME} PROPERTIES CXX_STANDARD 17)
target_include_directories(${PROJECT_NAME} PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/source/app
    ${CMAKE_CURRENT_SOURCE_DIR}/source/core
    ${CURL_INCLUDE_DIRS})
target_compile_options(${PROJECT_NAME} PRIVATE -ffunction-sections -fdata-sections)
target_link_libraries(${PROJECT_NAME} PRIVATE borealis ${CURL_LIBRARIES} ${CMAKE_THREAD_LIBS_INIT})

# token GitHub compilato nell'app: da $GHB_TOKEN o dalla prima riga di github_token.txt
# (letto quando si lancia cmake: dopo averlo cambiato va rilanciato)
set(GHB_TOKEN "$ENV{GHB_TOKEN}")
if (NOT GHB_TOKEN AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/github_token.txt)
    file(STRINGS ${CMAKE_CURRENT_SOURCE_DIR}/github_token.txt GHB_TOKEN LIMIT_COUNT 1)
    string(STRIP "${GHB_TOKEN}" GHB_TOKEN)
endif ()
if (GHB_TOKEN)
    target_compile_definitions(${PROJECT_NAME} PRIVATE GHB_TOKEN="${GHB_TOKEN}")
    message(STATUS "Token GitHub: incluso")
else ()
    message(STATUS "Token GitHub: assente (limiti API senza login)")
endif ()

# shader deko3d nella romfs
if (USE_DEKO3D)
    gen_dksh("${PROJECT_RESOURCES}/shaders")
endif ()

add_custom_target(${PROJECT_NAME}.nro DEPENDS ${PROJECT_NAME}
    COMMAND ${NX_NACPTOOL_EXE} --create "${APP_TITLE}" "${PROJECT_AUTHOR}"
            "${VERSION_MAJOR}.${VERSION_MINOR}.${VERSION_ALTER}" ${PROJECT_NAME}.nacp
    COMMAND ${CMAKE_COMMAND} -E remove_directory ${CMAKE_BINARY_DIR}/resources
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${PROJECT_RESOURCES} ${CMAKE_BINARY_DIR}/resources
    COMMAND ${CMAKE_COMMAND} -E remove_directory ${CMAKE_BINARY_DIR}/resources/font
    COMMAND ${NX_ELF2NRO_EXE} ${PROJECT_NAME}.elf ${PROJECT_NAME}.nro --icon=${PROJECT_ICON}
            --nacp=${PROJECT_NAME}.nacp --romfsdir=${CMAKE_BINARY_DIR}/resources
)
