# Builds a game's web UI and copies it to where the game loads it from. Run as a script (cmake -P) on
# every native build by pandora_build_web_ui() in WebUI.cmake; it runs npm only when it needs to.
#
# WEBAPP: the SvelteKit app. DESTINATION: replaced with its static build. INPUTS: files, globs and
# directories outside WEBAPP that the UI is built from.
#
# Staleness is decided by content hashes rather than by the build system's timestamps: those miss
# deleted files, and the webapp is shared by every build directory of a checkout.
cmake_minimum_required(VERSION 3.22)

# Everything in the webapp but what is generated: by npm, by SvelteKit, by Vite while it loads its
# config, and by the game's web builds.
file(GLOB _entries "${WEBAPP}/*")
list(FILTER _entries EXCLUDE REGEX "/(node_modules|\\.svelte-kit|build|vite\\.config\\.[jt]s\\.timestamp-[^/]*)$")
foreach(_input IN LISTS INPUTS)
    file(GLOB _matches "${_input}")
    list(APPEND _entries ${_matches})
endforeach()
set(_files)
foreach(_entry IN LISTS _entries)
    if(IS_DIRECTORY "${_entry}")
        file(GLOB_RECURSE _entry "${_entry}/*")
    endif()
    list(APPEND _files ${_entry})
endforeach()
list(REMOVE_ITEM _files "${WEBAPP}/static/game.js" "${WEBAPP}/static/game.wasm")

set(_hashes)
foreach(_file IN LISTS _files)
    file(SHA256 "${_file}" _hash)
    string(APPEND _hashes "${_file} ${_hash}\n")
endforeach()
string(SHA256 _inputs_hash "${_hashes}")

file(SHA256 "${WEBAPP}/package.json" _package_hash)
file(SHA256 "${WEBAPP}/package-lock.json" _lock_hash)
set(_packages_hash "${_package_hash} ${_lock_hash}")

# Sets `result` to whether `file` holds exactly `content`.
function(file_holds file content result)
    set(_actual)
    if(EXISTS "${file}")
        file(READ "${file}" _actual)
    endif()
    if(_actual STREQUAL content)
        set(${result} TRUE PARENT_SCOPE)
    else()
        set(${result} FALSE PARENT_SCOPE)
    endif()
endfunction()

# Sets `result` to the hash of the UI build in `directory`, or to nothing if there is none. SvelteKit
# puts a new version in index.html on every build, so that file identifies the whole build.
function(hash_build directory result)
    set(_hash)
    if(EXISTS "${directory}/index.html")
        file(SHA256 "${directory}/index.html" _hash)
    endif()
    set(${result} "${_hash}" PARENT_SCOPE)
endfunction()

function(run_npm)
    if(CMAKE_HOST_WIN32)
        # npm is a batch file there.
        set(_npm cmd /c npm)
    else()
        set(_npm npm)
    endif()
    list(JOIN ARGN " " _arguments)
    message(STATUS "Web UI: npm ${_arguments}")
    execute_process(COMMAND ${_npm} ${ARGN} WORKING_DIRECTORY "${WEBAPP}" RESULT_VARIABLE _result)
    if(NOT _result EQUAL 0)
        message(FATAL_ERROR "Web UI: `npm ${_arguments}` failed in ${WEBAPP} (${_result})")
    endif()
endfunction()

# Both stamps are in node_modules, so deleting it, which `npm ci` does too, also makes them stale. The
# build's stamp includes the build itself, so that one made by hand isn't taken for this script's.
set(_packages_stamp "${WEBAPP}/node_modules/.pandora-packages")
set(_build_stamp "${WEBAPP}/node_modules/.pandora-build")
file_holds("${_packages_stamp}" "${_packages_hash}" _packages_current)
hash_build("${WEBAPP}/build" _build_hash)
file_holds("${_build_stamp}" "${_inputs_hash} ${_build_hash}" _build_current)

if(NOT _packages_current OR NOT _build_hash OR NOT _build_current)
    find_program(_npm_path NAMES npm.cmd npm PATHS ENV PATH NO_DEFAULT_PATH)
    find_program(_node_path NAMES node PATHS ENV PATH NO_DEFAULT_PATH)
    if(_npm_path AND _node_path)
        if(NOT _packages_current)
            run_npm(ci)
            file(WRITE "${_packages_stamp}" "${_packages_hash}")
        endif()
        run_npm(run build)
        hash_build("${WEBAPP}/build" _build_hash)
        if(NOT _build_hash)
            message(FATAL_ERROR "Web UI: `npm run build` left no index.html in ${WEBAPP}/build")
        endif()
        file(WRITE "${_build_stamp}" "${_inputs_hash} ${_build_hash}")
    elseif(_build_hash)
        message(WARNING "Web UI: Node.js and npm aren't on the PATH, so the UI may be out of date.")
    else()
        message(WARNING "Web UI: Node.js and npm aren't on the PATH, so the UI can't be built: the game runs without it.")
    endif()
endif()

hash_build("${DESTINATION}" _deployed_hash)
if(_build_hash AND NOT _build_hash STREQUAL _deployed_hash)
    # Copied under a temporary name, so that an interrupted copy isn't taken for a complete one.
    # Replaced rather than updated, as the build's file names are content hashes that change.
    file(REMOVE_RECURSE "${DESTINATION}.tmp")
    file(COPY "${WEBAPP}/build/" DESTINATION "${DESTINATION}.tmp")
    file(REMOVE_RECURSE "${DESTINATION}")
    file(RENAME "${DESTINATION}.tmp" "${DESTINATION}")
endif()
