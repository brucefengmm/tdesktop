# This file is part of Telegram Desktop,
# the official desktop application for the Telegram messaging service.
#
# For license and copyright information please follow this link:
# https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL

# llama.cpp: CPU-only GGUF inference behind the A文 translate-and-send
# button (SourceFiles/translate/, see docs/translate-send-windows-design.md
# and m1-engine/README.md). Pinned checkout at Telegram/ThirdParty/llama.cpp
# (branch/commit validated by the M1/M2 smoke tests).

set(llama_loc ${third_party_loc}/llama.cpp)

# All cache vars must be forced: llama.cpp declares them as option() with
# its own defaults, and options already in the cache never update.
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)

# CMake 4.5 flags llama.cpp/ggml's directory-scope commands and the ASM
# language policy as "project developer" errors (-Werror=dev is set by the
# cmake_helpers runner); keep them as warnings for this vendored copy.
set(CMAKE_POLICY_DEFAULT_CMP0194 OLD CACHE STRING "" FORCE)

set(LLAMA_BUILD_IS_DEV OFF CACHE BOOL "" FORCE)
set(LLAMA_BUILD_COMMON OFF CACHE BOOL "" FORCE)
set(LLAMA_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(LLAMA_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
set(LLAMA_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(LLAMA_BUILD_SERVER OFF CACHE BOOL "" FORCE)
set(LLAMA_BUILD_APP OFF CACHE BOOL "" FORCE)
set(LLAMA_ALL_WARNINGS OFF CACHE BOOL "" FORCE)
set(LLAMA_FATAL_WARNINGS OFF CACHE BOOL "" FORCE)
set(LLAMA_CURL OFF CACHE BOOL "" FORCE)

add_subdirectory(
	${llama_loc}
	${CMAKE_CURRENT_BINARY_DIR}/llama.cpp
	EXCLUDE_FROM_ALL)

add_library(desktop-app::lib_llama ALIAS llama)

# llama.cpp's own CMake attaches the OpenMP flags to its targets, so the
# link interface propagates them to Telegram (ggml-cpu is built with
# OpenMP on every platform).
target_link_libraries(Telegram PRIVATE desktop-app::lib_llama)
