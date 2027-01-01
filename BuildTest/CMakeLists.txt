cmake_minimum_required(VERSION 3.20)

project(SimpleFilesCompressorGUI VERSION 2.2.2 LANGUAGES CXX)
# 构建与测试位于根目录 BuildTest/（本文件为 GUI 构建，tests/ 为单元测试）：GUI 代码在 ../src/SFC_GUI，其余模块在 ../src 各目录
# 核心库源清单与包含目录由 sfc_core.cmake 唯一定义（与 tests/ 共用，避免两份清单漂移）
include("${CMAKE_CURRENT_LIST_DIR}/sfc_core.cmake")
set(REPO_ROOT "${SFC_REPO_ROOT}")
set(GUI_DIR "${SFC_SOURCE_ROOT}/SFC_GUI")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# ========================
# 工具链（MinGW 11.2.0 x64）
# ========================
set(CMAKE_C_COMPILER "D:/qt/Tools/mingw1120_64/bin/gcc.exe")
set(CMAKE_CXX_COMPILER "D:/qt/Tools/mingw1120_64/bin/g++.exe")

# ========================
# LTO 归档器修正
# 开启 LTO 后 GCC 使用 -fno-fat-lto-objects，对象文件只含 GIMPLE；普通 ar/ranlib
# 无法处理，构建时会打 "plugin needed to handle lto object"。换用工具链自带的
# gcc-ar/gcc-ranlib 即消除该告警（实测产物与用 ar 时逐字节相同）。
# ========================
if(NOT MSVC AND CMAKE_CXX_COMPILER_AR)
    set(CMAKE_AR "${CMAKE_CXX_COMPILER_AR}" CACHE FILEPATH "Archiver for LTO objects" FORCE)
    set(CMAKE_RANLIB "${CMAKE_CXX_COMPILER_RANLIB}" CACHE FILEPATH "Ranlib for LTO objects" FORCE)
endif()

# ========================
# Windows 资源
# ========================
if (WIN32)
    enable_language(RC)
    set(WINRES_OBJ "${CMAKE_BINARY_DIR}/app_res.o")
    add_custom_command(
        OUTPUT ${WINRES_OBJ}
        COMMAND windres -i "${GUI_DIR}/app.rc" -o ${WINRES_OBJ}
        DEPENDS
            "${GUI_DIR}/app.rc"
            "${GUI_DIR}/app.manifest"
            "${GUI_DIR}/YONAGII_512x512.ico"
            "${GUI_DIR}/images/background.jpg"
    )
endif()

# ========================
# include 目录（来自 sfc_core.cmake，与 tests/ 同源）
# ========================
include_directories(${SFC_CORE_INCLUDE_DIRS})

# ========================
# GUI 源文件
# ========================
set(GUI_SOURCES
    "${GUI_DIR}/src/main.cpp"
    "${GUI_DIR}/src/MainWindow.cpp"
    "${GUI_DIR}/src/MainWindow_Compression.cpp"
    "${GUI_DIR}/src/MainWindow_Decompression.cpp"
    "${GUI_DIR}/src/CompressionWorker.cpp"
    "${GUI_DIR}/src/NativeDialogs.cpp"
    "${GUI_DIR}/src/Translations.cpp"
    "${GUI_DIR}/IconHandler.cpp"
)

# ========================
# 创建可执行文件
# ========================
add_executable(SimpleFilesCompressorGUI
    ${SFC_CORE_SOURCES}
    ${GUI_SOURCES}
)

# ========================
# LTO（链接时优化）
# 热点函数（BitHandler::handleFast、Huffman::encode 等）定义在独立 .cpp 中，
# 无 LTO 时每个符号都要付一次跨翻译单元调用。同源码同 -O3 下实测：
# 8MB 不可压数据压缩合计 301.5 -> 421.5 MB/s（对未优化基线 57.6 MB/s 为 7.3x）。
# ========================
set_property(TARGET SimpleFilesCompressorGUI PROPERTY INTERPROCEDURAL_OPTIMIZATION TRUE)

if (WIN32)
    target_sources(SimpleFilesCompressorGUI PRIVATE ${WINRES_OBJ})
endif()

target_compile_definitions(SimpleFilesCompressorGUI PRIVATE
    UNICODE
    _UNICODE
    NOMINMAX
    WINVER=0x0A00
    _WIN32_WINNT=0x0A00
)

target_link_libraries(SimpleFilesCompressorGUI PRIVATE
    ws2_32
    crypt32
    gdi32
    shell32
    ole32
    oleaut32
    uuid
    comctl32
    gdiplus
    bcrypt
    advapi32
    shlwapi
)

if (WIN32)
    set_target_properties(SimpleFilesCompressorGUI PROPERTIES
        WIN32_EXECUTABLE TRUE
    )
endif()

target_compile_options(SimpleFilesCompressorGUI PRIVATE -Wall -Wextra -Wswitch)

# ========================
# Release 编译与链接选项
# ========================
if(CMAKE_BUILD_TYPE STREQUAL "Release")
    target_compile_options(SimpleFilesCompressorGUI PRIVATE
        -O3
        -DNDEBUG
        -ffunction-sections
        -fdata-sections
    )
    target_link_options(SimpleFilesCompressorGUI PRIVATE
        -Wl,--gc-sections
        -Wl,--as-needed
        -static-libgcc
        -static-libstdc++
        -static
        -s
    )
endif()

set_target_properties(SimpleFilesCompressorGUI PROPERTIES
    OUTPUT_NAME "SimpleFilesCompressorGUI"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_SOURCE_DIR}/bin/SFC"
)
