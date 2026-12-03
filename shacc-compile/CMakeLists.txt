cmake_minimum_required(VERSION 3.16)

if(DEFINED ENV{VITASDK} AND NOT DEFINED CMAKE_TOOLCHAIN_FILE)
    set(CMAKE_TOOLCHAIN_FILE "$ENV{VITASDK}/share/vita.toolchain.cmake" CACHE PATH "VitaSDK toolchain file")
endif()

project(SceShaccCg LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Detect PS Vita / VitaSDK cross-compilation target
set(SHACC_IS_VITA FALSE)
if(DEFINED VITA OR DEFINED VITASDK OR CMAKE_SYSTEM_NAME STREQUAL "Generic")
    if(DEFINED ENV{VITASDK} AND EXISTS "$ENV{VITASDK}/share/vita.cmake")
        include("$ENV{VITASDK}/share/vita.cmake" REQUIRED)
        set(SHACC_IS_VITA TRUE)
    elseif(EXISTS "${CMAKE_PREFIX_PATH}/share/vita.cmake")
        include("${CMAKE_PREFIX_PATH}/share/vita.cmake" REQUIRED)
        set(SHACC_IS_VITA TRUE)
    endif()
endif()

option(SHACC_BUILD_SUPRX "Build PS Vita SceShaccCg .suprx plugin via VitaSDK" ${SHACC_IS_VITA})
option(SHACC_BUILD_HOST_SHARED "Build host shared library (libshacccg.so/.dll)" ON)
option(SHACC_BUILD_CLI "Build standalone host shader compiler CLI" ON)
option(SHACC_BUILD_TESTS "Build and register unit/integration tests" ON)

set(SHACC_SOURCES
    src/frontend/cg_preprocessor.cpp
    src/frontend/cg_lexer.cpp
    src/frontend/cg_parser.cpp
    src/frontend/cg_lower.cpp
    src/backend/usse_encoder.cpp
    src/backend/reg_alloc.cpp
    src/backend/gxp_builder.cpp
    src/abi/shacccg_api.cpp
)

set(SHACC_INCLUDE_DIRS
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/ref_vita3k/gxm/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/ref_vita3k/shader/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/ref_vita3k/util/include"
)

add_library(shacc_objects OBJECT ${SHACC_SOURCES})
target_include_directories(shacc_objects PUBLIC ${SHACC_INCLUDE_DIRS})

if(MSVC)
    target_compile_options(shacc_objects PRIVATE /W4 /O2)
else()
    target_compile_options(shacc_objects PRIVATE -Wall -Wextra -Wno-unused-parameter -O2)
endif()

if(SHACC_BUILD_SUPRX)
    if(NOT COMMAND vita_create_self)
        message(FATAL_ERROR "SHACC_BUILD_SUPRX=ON requires VitaSDK (set VITASDK and CMAKE_TOOLCHAIN_FILE=$VITASDK/share/vita.toolchain.cmake)")
    endif()

    # ARM Cortex-A9 / NEON optimization flags for PS Vita hardware
    target_compile_options(shacc_objects PRIVATE
        -mcpu=cortex-a9
        -mfpu=neon
        -mfloat-abi=hard
        -fno-exceptions
        -fno-rtti
        -fvisibility=default
    )

    add_library(shacc_core STATIC $<TARGET_OBJECTS:shacc_objects>)
    target_include_directories(shacc_core PUBLIC ${SHACC_INCLUDE_DIRS})

    # PRX ELF executable embedding all object files so every exported NID symbol is retained
    add_executable(libshacccg
        src/abi/prx_entry.cpp
        $<TARGET_OBJECTS:shacc_objects>
    )

    target_include_directories(libshacccg PRIVATE ${SHACC_INCLUDE_DIRS})

    target_compile_options(libshacccg PRIVATE
        -mcpu=cortex-a9
        -mfpu=neon
        -mfloat-abi=hard
        -fno-exceptions
        -fno-rtti
        -fvisibility=default
    )

    target_link_libraries(libshacccg PRIVATE
        stdc++
        m
        SceLibKernel_stub
        SceSysmem_stub
        SceKernelThreadMgr_stub
    )

    if(NOT CMAKE_EXE_LINKER_FLAGS MATCHES "-Wl,-q")
        set_target_properties(libshacccg PROPERTIES
            LINK_FLAGS "-Wl,-q"
        )
    endif()

    set(VITA_ELF_CREATE_FLAGS "-vvv" CACHE STRING "vita-elf-create flags" FORCE)

    vita_create_self(libshacccg.suprx libshacccg
        CONFIG "${CMAKE_CURRENT_SOURCE_DIR}/exports.yml"
        UNSAFE
    )

    vita_create_stubs(libshacccg_stubs libshacccg
        "${CMAKE_CURRENT_SOURCE_DIR}/exports.yml"
    )
else()
    target_compile_options(shacc_objects PRIVATE -fPIC)

    add_library(shacc_core STATIC $<TARGET_OBJECTS:shacc_objects>)
    target_include_directories(shacc_core PUBLIC ${SHACC_INCLUDE_DIRS})

    if(SHACC_BUILD_HOST_SHARED)
        add_library(shacccg SHARED $<TARGET_OBJECTS:shacc_objects>)
        target_include_directories(shacccg PUBLIC ${SHACC_INCLUDE_DIRS})
    endif()

    if(SHACC_BUILD_CLI)
        add_executable(shacccg_cli src/cli/main.cpp)
        target_link_libraries(shacccg_cli PRIVATE shacc_core)
    endif()

    if(SHACC_BUILD_TESTS)
        enable_testing()
        add_executable(shacc_tests
            tests/real_world/test_shacccg.cpp
            ref_vita3k/shader/src/usse_disasm.cpp
            ref_vita3k/gxm/src/gxp.cpp
        )
        target_link_libraries(shaccc_tests PRIVATE shacc_core)
        add_test(NAME shacc_unit_tests COMMAND shacc_tests)
    endif()
endif()
