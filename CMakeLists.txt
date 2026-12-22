cmake_minimum_required(VERSION 3.25)

# The C++ runtime is linked in: each program is one file that needs no redistributable.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

project(noexplorer LANGUAGES CXX RC)

# --- Version: what each program's Properties show. The whole set has one. It comes
# from git - the newest v* tag, plus the number of commits since it - so a build of
# a tagged commit is that version and nothing has to be edited for a release.
# Without git or a tag (a source zip) it is 0.0.0, which means "unknown".
# -DNOEXPLORER_VERSION=1.2.3 overrides it.
# It is worked out when CMake configures (build.bat always does), not on every build.
if(DEFINED CACHE{NOEXPLORER_VERSION})
    if(NOT NOEXPLORER_VERSION MATCHES "^v?[0-9]+\\.[0-9]+")
        message(FATAL_ERROR "NOEXPLORER_VERSION is \"${NOEXPLORER_VERSION}\", not a version like 1.2.3")
    endif()
elseif(EXISTS "${CMAKE_SOURCE_DIR}/.git") # else git would describe a repository around this folder
    find_package(Git QUIET)
    if(GIT_FOUND)
        execute_process(
            COMMAND ${GIT_EXECUTABLE} describe --tags --match "v[0-9]*" --dirty
            WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
            OUTPUT_VARIABLE NOEXPLORER_VERSION
            OUTPUT_STRIP_TRAILING_WHITESPACE
            ERROR_QUIET
        )
    endif()
endif()
if(NOT NOEXPLORER_VERSION MATCHES "^v?[0-9]+\\.[0-9]+")
    set(NOEXPLORER_VERSION "0.0.0")
endif()
string(REGEX REPLACE "^v" "" NOEXPLORER_VERSION_TEXT "${NOEXPLORER_VERSION}")
string(REGEX MATCH "^([0-9]+)\\.([0-9]+)(\\.([0-9]+))?" _version_parts "${NOEXPLORER_VERSION_TEXT}")
set(NOEXPLORER_VERSION_MAJOR "${CMAKE_MATCH_1}")
set(NOEXPLORER_VERSION_MINOR "${CMAKE_MATCH_2}")
set(NOEXPLORER_VERSION_PATCH "${CMAKE_MATCH_4}")
string(REGEX MATCH "-([0-9]+)-g[0-9a-f]+(-dirty)?$" _version_parts "${NOEXPLORER_VERSION_TEXT}")
set(NOEXPLORER_VERSION_BUILD "${CMAKE_MATCH_1}") # commits since the tag
foreach(_part PATCH BUILD)
    if(NOEXPLORER_VERSION_${_part} STREQUAL "")
        set(NOEXPLORER_VERSION_${_part} 0)
    endif()
endforeach()
message(STATUS "noexplorer version: ${NOEXPLORER_VERSION_TEXT}")
configure_file(common/version.h.in ${CMAKE_BINARY_DIR}/generated/version.h @ONLY)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# --- The programs: one source file each. The libraries they need, and the manifest
# for the current Common Controls, are named in the sources (#pragma comment).
# PART_... selects the program's name and description in common/version.rc.
function(noexplorer_program name kind source) # kind: WIN32 or CONSOLE
    set(_win32 "")
    if(kind STREQUAL "WIN32")
        set(_win32 WIN32)
    endif()
    string(TOUPPER "${name}" _part)
    add_executable(${name} ${_win32} ${source} common/version.rc)
    target_include_directories(${name} PRIVATE ${CMAKE_BINARY_DIR}/generated) # version.h
    target_compile_definitions(${name} PRIVATE UNICODE _UNICODE PART_${_part})
    # Off: the warning for "MONITORINFO mi = {sizeof(mi)}", which is meant that way.
    target_compile_options(${name} PRIVATE
        "$<$<COMPILE_LANGUAGE:CXX>:/W4;/utf-8;/EHsc;-Wno-missing-field-initializers>"
    )
    set_target_properties(${name} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_SOURCE_DIR}/out")
endfunction()

noexplorer_program(traycore WIN32 traypop/traycore.cpp)
noexplorer_program(traypop  WIN32 traypop/traypop.cpp)
noexplorer_program(taskpop  WIN32 taskpop/taskpop.cpp)
noexplorer_program(notepop  WIN32 notepop/notepop.cpp)
noexplorer_program(volpop   WIN32 volpop/volpop.cpp)

# notepop looks for new versions, for all of them. Vendored, unmodified; see its VERSION.txt.
target_sources(notepop PRIVATE third_party/ghupdate/update.cpp)
target_include_directories(notepop PRIVATE third_party)

# Test programs, not part of a release. Both are run by hand: they need a desktop.
noexplorer_program(traytest CONSOLE traypop/traytest.cpp)
noexplorer_program(dlgtest  CONSOLE filedlg/dlgtest.cpp)
# The Windhawk mod traycore-tap, run against a copy of traycore with other names.
noexplorer_program(tapcore  WIN32   traypop/traycore.cpp)
noexplorer_program(taptest  CONSOLE traypop/taptest.cpp)
target_compile_definitions(tapcore PRIVATE TRAYCORE_TEST)
