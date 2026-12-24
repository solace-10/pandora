# The native web UI (src/ui/cef/): CEF, the Chromium Embedded Framework, rendering the game's web UI
# off-screen. Native builds only.
#
# CEF's prebuilt minimal distribution is pinned to its LTS branch, so upgrades stay rare: the UI is
# local content, so there's no need to chase every Chromium release. It lives outside ext/ and
# DependencyCache.cmake, as it is large (~250 MB download, ~1 GB unpacked) and web builds don't need
# it. With PANDORA_DEPS_CACHE set it is unpacked there once and shared by every checkout, as
# nothing writes into it (libcef_dll_wrapper builds in the build directory); without it, it goes into
# the build directory.
#
# Provides the pandora_cef_helper target, and pandora_deploy_web_ui() and pandora_build_web_ui() below.

set(PANDORA_CEF_VERSION "150.0.26+g3457369+chromium-150.0.7871.323") # M150, CEF's LTS branch.
if(TARGET_PLATFORM_WINDOWS)
    set(_cef_platform windows64)
    set(_cef_sha1 1aaa6f741402f2abea0f6a7d36779fec3c734398)
else()
    set(_cef_platform linux64)
    set(_cef_sha1 8653327ec3e8addc6b8fbbf649001002c58046e2)
endif()
set(_cef_name "cef_binary_${PANDORA_CEF_VERSION}_${_cef_platform}_minimal")

set(_cef_dir "${CMAKE_BINARY_DIR}/_deps/cef")
if(IS_ABSOLUTE "$ENV{PANDORA_DEPS_CACHE}")
    set(_cef_dir "$ENV{PANDORA_DEPS_CACHE}/cef")
endif()
set(CEF_ROOT "${_cef_dir}/${_cef_name}")

if(NOT EXISTS "${CEF_ROOT}/cmake/FindCEF.cmake")
    # Downloaded and unpacked under a temporary name, then renamed into place, so that nobody uses
    # half a distribution. If another checkout got there first the rename fails, and its copy is as
    # good as this one.
    string(RANDOM LENGTH 8 _cef_suffix)
    set(_cef_temp "${_cef_dir}/${_cef_name}.${_cef_suffix}.tmp")
    string(REPLACE "+" "%2B" _cef_url_name "${_cef_name}")
    message(STATUS "Pandora: downloading CEF ${PANDORA_CEF_VERSION} into ${_cef_dir}")
    file(DOWNLOAD "https://cef-builds.spotifycdn.com/${_cef_url_name}.tar.xz" "${_cef_temp}.tar.xz"
        EXPECTED_HASH SHA1=${_cef_sha1}
        STATUS _cef_status
    )
    list(GET _cef_status 0 _cef_status_code)
    if(NOT _cef_status_code EQUAL 0)
        file(REMOVE "${_cef_temp}.tar.xz")
        message(FATAL_ERROR "Pandora: failed to download CEF: ${_cef_status}")
    endif()
    file(ARCHIVE_EXTRACT INPUT "${_cef_temp}.tar.xz" DESTINATION "${_cef_temp}")
    file(RENAME "${_cef_temp}/${_cef_name}" "${CEF_ROOT}" RESULT _cef_result)
    file(REMOVE_RECURSE "${_cef_temp}" "${_cef_temp}.tar.xz")
endif()

# CEF's CMake defaults to the static CRT on Windows; Pandora and its dependencies use the dynamic one.
set(CEF_RUNTIME_LIBRARY_FLAG "/MD")
# With Ninja on Windows, FindCEF clears CMAKE_CXX_FLAGS* for the whole directory, which would take
# /EHsc and the debug flags away from Pandora itself. Its own targets get CEF's flags regardless.
foreach(_cef_flags CMAKE_CXX_FLAGS CMAKE_CXX_FLAGS_DEBUG CMAKE_CXX_FLAGS_RELEASE)
    set(_cef_saved_${_cef_flags} "${${_cef_flags}}")
endforeach()
list(APPEND CMAKE_MODULE_PATH "${CEF_ROOT}/cmake")
find_package(CEF REQUIRED)
foreach(_cef_flags CMAKE_CXX_FLAGS CMAKE_CXX_FLAGS_DEBUG CMAKE_CXX_FLAGS_RELEASE)
    set(${_cef_flags} "${_cef_saved_${_cef_flags}}")
endforeach()
# The minimal distribution only has a Release libcef, which debug builds use too: only the wrapper,
# built here, has to match the build type.
set(CEF_BINARY_DIR "${CEF_ROOT}/Release")
add_subdirectory("${CEF_LIBCEF_DLL_WRAPPER_PATH}" "${CMAKE_BINARY_DIR}/_deps/libcef_dll_wrapper" EXCLUDE_FROM_ALL)

# The executable CEF launches for its renderer, GPU and utility processes. A separate one, rather
# than the game re-launching itself, keeps the game's startup free of CEF's subprocess dispatch.
add_executable(pandora_cef_helper ${PANDORA_CEF_HELPER_SOURCES})
target_include_directories(pandora_cef_helper PRIVATE "${CMAKE_CURRENT_LIST_DIR}/../../src")
target_include_directories(pandora_cef_helper SYSTEM PRIVATE "${CEF_INCLUDE_PATH}")
target_link_libraries(pandora_cef_helper PRIVATE libcef_dll_wrapper ${CEF_STANDARD_LIBS})
if(TARGET_PLATFORM_WINDOWS)
    target_link_libraries(pandora_cef_helper PRIVATE "${CEF_BINARY_DIR}/libcef.lib")
    # Chromium refuses to run on what it believes is an old Windows, which is what Windows reports to
    # an executable without a supportedOS manifest. The game executable needs one too.
    target_sources(pandora_cef_helper PRIVATE "${CMAKE_CURRENT_LIST_DIR}/../../src/ui/cef/compatibility.manifest")
    set_target_properties(pandora_cef_helper PROPERTIES WIN32_EXECUTABLE TRUE)
else()
    target_link_libraries(pandora_cef_helper PRIVATE "${CEF_BINARY_DIR}/libcef.so")
    set_target_properties(pandora_cef_helper PROPERTIES BUILD_RPATH "\$ORIGIN")
    # Chromium's zygote gives each process it forks a new stack canary, so a main() with a canary
    # check (which compilers defaulting to -fstack-protector-strong add) aborts when it returns.
    target_compile_options(pandora_cef_helper PRIVATE -fno-stack-protector)
endif()

target_include_directories(pandora SYSTEM PUBLIC "${CEF_INCLUDE_PATH}")
target_link_libraries(pandora PUBLIC libcef_dll_wrapper ${CEF_STANDARD_LIBS})
if(TARGET_PLATFORM_WINDOWS)
    target_link_libraries(pandora PUBLIC "${CEF_BINARY_DIR}/libcef.lib")
else()
    target_link_libraries(pandora PUBLIC "${CEF_BINARY_DIR}/libcef.so")
endif()

# What pandora_deploy_web_ui() copies. Cache variables, as FindCEF's are only visible in this directory.
set(_cef_files)
foreach(_cef_file IN LISTS CEF_BINARY_FILES)
    # Not the Linux sandbox's setuid helper: CEF runs unsandboxed here.
    if(NOT _cef_file STREQUAL "chrome-sandbox")
        list(APPEND _cef_files "${CEF_BINARY_DIR}/${_cef_file}")
    endif()
endforeach()
foreach(_cef_file IN LISTS CEF_RESOURCE_FILES)
    if(NOT _cef_file STREQUAL "locales")
        list(APPEND _cef_files "${CEF_RESOURCE_DIR}/${_cef_file}")
    endif()
endforeach()
set(PANDORA_CEF_RUNTIME_FILES "${_cef_files}" CACHE INTERNAL "")
set(PANDORA_CEF_LOCALES_DIR "${CEF_RESOURCE_DIR}/locales" CACHE INTERNAL "")
set(PANDORA_CEF_CREDITS "${CEF_ROOT}/CREDITS.html" CACHE INTERNAL "")
set(PANDORA_CEF_MANIFEST "${CMAKE_CURRENT_LIST_DIR}/../../src/ui/cef/compatibility.manifest" CACHE INTERNAL "")

# Copies CEF's runtime and the helper next to `target` after every build, into `destination`, which is
# where the game runs from. The web UI itself goes in a `ui` directory there (see web_ui.hpp):
# pandora_build_web_ui() puts it there.
function(pandora_deploy_web_ui target destination)
    if(TARGET_PLATFORM_WINDOWS)
        target_sources(${target} PRIVATE "${PANDORA_CEF_MANIFEST}")
    else()
        # The game is run from `destination`, which is not where it was linked.
        set_property(TARGET ${target} APPEND PROPERTY BUILD_RPATH "\$ORIGIN")
    endif()

    # Its own target rather than a POST_BUILD step of `target`, so that a rebuilt helper is deployed
    # even when the game itself didn't need relinking.
    set(_stamp "${CMAKE_CURRENT_BINARY_DIR}/${target}_web_ui_deployed.stamp")
    add_custom_command(OUTPUT "${_stamp}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${destination}/locales"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${PANDORA_CEF_RUNTIME_FILES} "${destination}"
        COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different "${PANDORA_CEF_LOCALES_DIR}" "${destination}/locales"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:pandora_cef_helper>" "${destination}"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${PANDORA_CEF_CREDITS}" "${destination}/cef_credits.html"
        COMMAND ${CMAKE_COMMAND} -E touch "${_stamp}"
        DEPENDS pandora_cef_helper ${PANDORA_CEF_RUNTIME_FILES}
        COMMENT "Deploying CEF to ${destination}"
    )
    add_custom_target(${target}_deploy_web_ui DEPENDS "${_stamp}")
    add_dependencies(${target} ${target}_deploy_web_ui)
endfunction()

# Builds the SvelteKit app in `webapp` with npm and copies its static build to `destination`, before
# `target`. Extra arguments are the files, globs and directories outside `webapp` that the UI is built from;
# Pandora's own web modules are always included.
#
# It checks on every build, but runs npm only if something changed (see BuildWebUI.cmake). A UI that
# doesn't build fails the build; without Node.js and npm on the PATH, it only warns.
function(pandora_build_web_ui target webapp destination)
    file(REAL_PATH "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../../src/ui" _pandora_ui)
    add_custom_target(${target}_build_web_ui
        COMMAND ${CMAKE_COMMAND}
            "-DWEBAPP=${webapp}"
            "-DDESTINATION=${destination}"
            "-DINPUTS=${_pandora_ui}/*.ts;${ARGN}"
            -P "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/BuildWebUI.cmake"
        COMMENT "Checking the web UI"
        VERBATIM
    )
    add_dependencies(${target} ${target}_build_web_ui)
endfunction()
