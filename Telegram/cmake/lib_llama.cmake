# This file is part of Telegram Desktop,
# the official desktop application for the Telegram messaging service.
#
# For license and copyright information please follow this link:
# https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL

# llama.cpp: CPU-only GGUF inference behind the A文 translate-and-send
# button (SourceFiles/translate/, see docs/translate-send-windows-design.md
# and m1-engine/README.md).
#
# The vendored submodule lives at Telegram/ThirdParty/llama.cpp, but it is
# NOT configured as a subdirectory of this project: CMake 4.5 promotes
# ggml's directory-scope commands to configure errors under the
# -Werror=dev the cmake_helpers runner sets (see translate-send CI round 2).
# Instead the CI builds llama.cpp as a standalone top-level project
# (workflow step "llama.cpp build.") and this file IMPORTS the result.
#
# Build it into %TBUILD%\llama-build (CI) or anywhere else, e.g.:
#   cmake -S Telegram/ThirdParty/llama.cpp -B <build> \
#       -DBUILD_SHARED_LIBS=OFF -DLLAMA_BUILD_TESTS=OFF \
#       -DLLAMA_BUILD_EXAMPLES=OFF -DLLAMA_BUILD_TOOLS=OFF \
#       -DLLAMA_BUILD_SERVER=OFF -DLLAMA_CURL=OFF
#   cmake --build <build> --config Release --target llama
# then pass -D llama_build_dir=<build> to the Telegram configure, or rely
# on the search paths below.

if (WIN32)
    set(llama_loc ${third_party_loc}/llama.cpp)
    set(llama_build_dir "" CACHE PATH
        "Standalone llama.cpp build dir (MSVC: contains src/Release/llama.lib).")

    if ("${llama_build_dir}" STREQUAL "")
        foreach (llama_build_candidate
                "${CMAKE_BINARY_DIR}/../../llama-build"
                "${llama_loc}/build")
            if (EXISTS "${llama_build_candidate}/src")
                set(llama_build_dir "${llama_build_candidate}")
                break()
            endif()
        endforeach()
    endif()

    if ("${llama_build_dir}" STREQUAL "")
        message(FATAL_ERROR
            "llama.cpp build not found. Build the submodule standalone first:"
            " cmake -S ${llama_loc} -B <dir> -DBUILD_SHARED_LIBS=OFF"
            " -DLLAMA_BUILD_TESTS=OFF -DLLAMA_BUILD_EXAMPLES=OFF"
            " -DLLAMA_BUILD_TOOLS=OFF -DLLAMA_BUILD_SERVER=OFF -DLLAMA_CURL=OFF"
            " && cmake --build <dir> --config Release --target llama"
            " (or pass -D llama_build_dir=<dir>)")
    endif()

    file(GLOB llama_import_libs
        LIST_DIRECTORIES false
        "${llama_build_dir}/src/Release/*.lib"
        "${llama_build_dir}/ggml/src/Release/*.lib"
        "${llama_build_dir}/ggml/src/ggml-cpu/Release/*.lib")
    set(llama_main_lib "")
    set(llama_extra_libs "")
    foreach (lib ${llama_import_libs})
        if (lib MATCHES "llama\\.lib$")
            list(APPEND llama_main_lib "${lib}")
        else()
            list(APPEND llama_extra_libs "${lib}")
        endif()
    endforeach()
    list(LENGTH llama_main_lib llama_main_count)
    if (llama_main_count EQUAL 0)
        message(FATAL_ERROR
            "llama.lib not found under ${llama_build_dir} — was it built"
            " with --config Release?")
    endif()

    add_library(llama_imported STATIC IMPORTED GLOBAL)
    set_target_properties(llama_imported PROPERTIES
        IMPORTED_LOCATION "${llama_main_lib}"
        INTERFACE_INCLUDE_DIRECTORIES
            "${llama_loc}/include;${llama_loc}/ggml/include")
    if (NOT "${llama_extra_libs}" STREQUAL "")
        set_property(TARGET llama_imported PROPERTY
            INTERFACE_LINK_LIBRARIES ${llama_extra_libs})
    endif()

    add_library(desktop-app::lib_llama ALIAS llama_imported)
else()
    # The A文 feature is Windows-only for now; keep the link name valid on
    # other platforms so the common CMakeLists stays unchanged.
    add_library(lib_llama_stub INTERFACE)
    add_library(desktop-app::lib_llama ALIAS lib_llama_stub)
endif()
