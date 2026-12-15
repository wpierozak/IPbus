cmake_minimum_required(VERSION 3.14)

# Project name and version
project(IPbusProject VERSION 1.0 LANGUAGES CXX)

# Parent's standard must win when used as a subproject.
if (NOT DEFINED CMAKE_CXX_STANDARD)
    set(CMAKE_CXX_STANDARD 20)
endif ()
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Set the output directories for binaries and libraries
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/bin)
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/lib)

# Include GNUInstallDirs to use standard directory variables
include(GNUInstallDirs)

# Resolve standalone Asio (prefer existing target, then system, then FetchContent)
if (TARGET asio::asio)
    set(IPBUS_ASIO_TARGET asio::asio)
elseif (TARGET asio)
    set(IPBUS_ASIO_TARGET asio)
else ()
    find_package(asio CONFIG QUIET)
    if (TARGET asio::asio)
        set(IPBUS_ASIO_TARGET asio::asio)
    else ()
        find_path(ASIO_INCLUDE_DIR asio.hpp)
        if (ASIO_INCLUDE_DIR)
            add_library(ipbus_asio INTERFACE)
            target_include_directories(ipbus_asio INTERFACE ${ASIO_INCLUDE_DIR})
            set(IPBUS_ASIO_TARGET ipbus_asio)
        else ()
            include(FetchContent)
            FetchContent_Declare(
                asio
                GIT_REPOSITORY https://github.com/chriskohlhoff/asio.git
                GIT_TAG        asio-1-32-0
                GIT_SHALLOW    TRUE
            )
            FetchContent_MakeAvailable(asio)
            add_library(ipbus_asio INTERFACE)
            target_include_directories(ipbus_asio INTERFACE ${asio_SOURCE_DIR}/asio/include)
            set(IPBUS_ASIO_TARGET ipbus_asio)
        endif ()
    endif ()
endif ()

# Resolve spdlog (prefer existing target, then system, then FetchContent)
if (TARGET spdlog::spdlog)
    set(IPBUS_SPDLOG_TARGET spdlog::spdlog)
elseif (TARGET spdlog::spdlog_header_only)
    set(IPBUS_SPDLOG_TARGET spdlog::spdlog_header_only)
else ()
    find_package(spdlog CONFIG QUIET)
    if (TARGET spdlog::spdlog)
        set(IPBUS_SPDLOG_TARGET spdlog::spdlog)
    elseif (TARGET spdlog::spdlog_header_only)
        set(IPBUS_SPDLOG_TARGET spdlog::spdlog_header_only)
    else ()
        include(FetchContent)
        FetchContent_Declare(
            spdlog
            GIT_REPOSITORY https://github.com/gabime/spdlog.git
            GIT_TAG        v1.15.1
            GIT_SHALLOW    TRUE
        )
        FetchContent_MakeAvailable(spdlog)
        set(IPBUS_SPDLOG_TARGET spdlog::spdlog)
    endif ()
endif ()

# Add the library
add_library(ipbus STATIC src/IPbusMaster.cxx src/IPbusRequest.cxx src/IPbusResponse.cxx src/IPbusSlave.cxx)

target_include_directories(ipbus PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/inc)
target_compile_definitions(ipbus PUBLIC ASIO_STANDALONE)
target_link_libraries(ipbus
    PUBLIC  ${IPBUS_ASIO_TARGET}
    PRIVATE ${IPBUS_SPDLOG_TARGET}
)
target_compile_options(ipbus PRIVATE -Wall -Wextra -Wpedantic)

option(IPBUS_BUILD_CLI "Build the IPbus CLI tool" OFF)
if (IPBUS_BUILD_CLI)
    add_subdirectory(cli)
endif ()