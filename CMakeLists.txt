cmake_minimum_required(VERSION 3.25)

project(AetherEngine
    VERSION 0.1.0
    DESCRIPTION "Aether 3D Game Engine"
    LANGUAGES CXX
)

# Keep all generated / fetched content inside the project tree (F: drive).
set(FETCHCONTENT_BASE_DIR "${CMAKE_BINARY_DIR}/_deps" CACHE PATH "" FORCE)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(AETHER_BUILD_TESTS "Build AetherEngine unit tests" ON)

if(MSVC)
    add_compile_options(
        /W4
        /permissive-
        /Zc:__cplusplus
        /utf-8
    )
endif()

add_compile_definitions(
    UNICODE
    _UNICODE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    _WIN32_WINNT=0x0A00
    WINVER=0x0A00
)

# -----------------------------------------------------------------------------
# AetherCore: foundation (logging), no dependency on upper layers
# -----------------------------------------------------------------------------
add_library(AetherCore STATIC
    Engine/Core/Logging/Log.cpp
)

target_include_directories(AetherCore
    PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/Engine
)

# -----------------------------------------------------------------------------
# AetherPlatform: Win32 window, input and platform services
# -----------------------------------------------------------------------------
add_library(AetherPlatform STATIC
    Engine/Platform/Windows/Win32Window.cpp
    Engine/Platform/Windows/Input/WindowsInput.cpp
)

target_include_directories(AetherPlatform
    PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/Engine
)

target_link_libraries(AetherPlatform
    PUBLIC
        user32
        gdi32
)

# -----------------------------------------------------------------------------
# AetherRHI: DirectX 12 backend (Stage 2)
# -----------------------------------------------------------------------------
add_library(AetherRHI STATIC
    Engine/RHI/D3D12/Device/D3D12Device.cpp
    Engine/RHI/D3D12/SwapChain/D3D12SwapChain.cpp
    Engine/RHI/D3D12/D3D12Context.cpp
)

target_include_directories(AetherRHI
    PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/Engine
)

target_link_libraries(AetherRHI
    PUBLIC
        AetherCore
        AetherPlatform
        d3d12
        dxgi
        dxguid
)

# -----------------------------------------------------------------------------
# AetherApplication: engine lifecycle orchestration
# -----------------------------------------------------------------------------
add_library(AetherApplication STATIC
    Engine/Core/Application/Application.cpp
)

target_include_directories(AetherApplication
    PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/Engine
)

target_link_libraries(AetherApplication
    PUBLIC
        AetherCore
        AetherPlatform
        AetherRHI
)

# -----------------------------------------------------------------------------
# Applications (console subsystem during Stage 0-2 so logs are visible)
# -----------------------------------------------------------------------------
add_executable(AetherEditor
    Editor/Main/main.cpp
)

target_link_libraries(AetherEditor
    PRIVATE AetherApplication
)

add_executable(AetherRuntime
    Runtime/Main/main.cpp
)

target_link_libraries(AetherRuntime
    PRIVATE AetherApplication
)

# -----------------------------------------------------------------------------
# Unit and integration tests (local pinned GoogleTest source dependency)
# -----------------------------------------------------------------------------
if(AETHER_BUILD_TESTS)
    include(FetchContent)
    FetchContent_Declare(
        googletest
        SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/googletest-1.17.0"
    )
    set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(googletest)

    enable_testing()

    add_executable(AetherUnitTests
        Tests/UnitTests/CoreTests.cpp
    )

    target_link_libraries(AetherUnitTests
        PRIVATE
            AetherCore
            AetherPlatform
            GTest::gtest_main
    )

    add_executable(AetherIntegrationTests
        Tests/IntegrationTests/WindowIntegrationTest.cpp
        Tests/IntegrationTests/D3D12IntegrationTest.cpp
    )

    target_link_libraries(AetherIntegrationTests
        PRIVATE
            AetherCore
            AetherPlatform
            AetherRHI
            GTest::gtest_main
    )

    include(GoogleTest)
    gtest_discover_tests(AetherUnitTests)
    gtest_discover_tests(AetherIntegrationTests)
endif()
