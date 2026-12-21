cmake_minimum_required(VERSION 3.22)

#
# This file is generated only once,
# and is not re-generated if converter is called multiple times.
#
# User is free to modify the file as much as necessary
#

# Setup compiler settings
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)


# Define the build type
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE "Debug")
endif()

# Set the project name
set(CMAKE_PROJECT_NAME VESC_F4)

# Enable compile command to ease indexing with e.g. clangd
set(CMAKE_EXPORT_COMPILE_COMMANDS TRUE)

# Core project settings
project(${CMAKE_PROJECT_NAME})
message("Build type: " ${CMAKE_BUILD_TYPE})

# Enable CMake support for ASM and C languages
enable_language(C ASM)

# Create an executable object type
add_executable(${CMAKE_PROJECT_NAME})

# Add STM32CubeMX generated sources
add_subdirectory(cmake/stm32cubemx)

# Debug 使用 O2 优化，保留完整调试信息
foreach(target_name IN ITEMS
        ${CMAKE_PROJECT_NAME}
        STM32_Drivers
        USB_Device_Library
)
    target_compile_options(${target_name} PRIVATE
            "$<$<AND:$<CONFIG:Debug>,$<COMPILE_LANGUAGE:C,CXX>>:-O2>"
            "$<$<AND:$<CONFIG:Debug>,$<COMPILE_LANGUAGE:C,CXX>>:-g3>"
    )
endforeach()

# Link directories setup
target_link_directories(${CMAKE_PROJECT_NAME} PRIVATE
    # Add user defined library search paths
)

file(GLOB_RECURSE USER
    "./UserFile/*.c"
)
list(FILTER USER EXCLUDE REGEX "/UserFile/LetterShell/")
add_subdirectory(UserFile/LetterShell)

# Add sources to executable
target_sources(${CMAKE_PROJECT_NAME} PRIVATE
    # Add user sources here
        ${USER}
)

# Add include paths
target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE
    # Add user defined include paths
    ./UserFile/Application
    ./UserFile/Bsp
    ./UserFile/Foc
    ./UserFile/Comm
)

# Add project symbols (macros)
target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE
    # Add user defined symbols
)
target_compile_definitions(stm32cubemx INTERFACE
    USER_VECT_TAB_ADDRESS VECT_TAB_OFFSET=0x00008000U
)

# Remove wrong libob.a library dependency when using cpp files
list(REMOVE_ITEM CMAKE_C_IMPLICIT_LINK_LIBRARIES ob)

# Add linked libraries
target_link_libraries(${CMAKE_PROJECT_NAME}
    stm32cubemx
    letter_shell

    # Add user defined libraries
)

# Convert the linked ELF image into a raw binary for flashing tools.
set(FIRMWARE_BIN "${CMAKE_CURRENT_BINARY_DIR}/${CMAKE_PROJECT_NAME}.bin")
add_custom_command(TARGET ${CMAKE_PROJECT_NAME} POST_BUILD
    COMMAND ${CMAKE_OBJCOPY} -O binary
            $<TARGET_FILE:${CMAKE_PROJECT_NAME}>
            ${FIRMWARE_BIN}
    BYPRODUCTS ${FIRMWARE_BIN}
    COMMENT "Generating ${FIRMWARE_BIN}"
    VERBATIM
)

find_package(Python3 COMPONENTS Interpreter REQUIRED)

set(BOOTLOADER_BUILD_DIR "${PROJECT_SOURCE_DIR}/BootLoader/build/${CMAKE_BUILD_TYPE}")
set(BOOTLOADER_BIN "${BOOTLOADER_BUILD_DIR}/BootLoader.bin")
set(COMBINED_FIRMWARE_BIN "${CMAKE_CURRENT_BINARY_DIR}/${CMAKE_PROJECT_NAME}_Boot_App.bin")

add_custom_target(package_firmware
    COMMAND ${CMAKE_COMMAND}
            -S "${PROJECT_SOURCE_DIR}/BootLoader"
            -B "${BOOTLOADER_BUILD_DIR}"
            -G "${CMAKE_GENERATOR}"
            -DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE}
            -DCMAKE_TOOLCHAIN_FILE=${PROJECT_SOURCE_DIR}/BootLoader/cmake/gcc-arm-none-eabi.cmake
            -DBOOT_DEBUG_DIRECT_APP=OFF
    COMMAND ${CMAKE_COMMAND} --build "${BOOTLOADER_BUILD_DIR}" --target BootLoader --parallel
    COMMAND ${Python3_EXECUTABLE} "${PROJECT_SOURCE_DIR}/tool/package_firmware.py"
            "${BOOTLOADER_BIN}" "${FIRMWARE_BIN}" "${COMBINED_FIRMWARE_BIN}"
    DEPENDS ${CMAKE_PROJECT_NAME}
    BYPRODUCTS "${COMBINED_FIRMWARE_BIN}"
    COMMENT "Building BootLoader and packaging combined firmware"
    VERBATIM
)
