# Opt-in cache of the sources FetchExternalDependencies.cmake downloads into ext/, so that a fresh
# checkout doesn't have to download them again. Enabled by setting the PANDORA_DEPS_CACHE environment
# variable to an absolute path; without it, none of this does anything.
#
# The cache holds one copy of the downloaded sources per version of FetchExternalDependencies.cmake,
# so changing a pin starts a new entry and never alters an old one. Entries are copied into ext/, not
# linked: whatever a build does to its own ext/ (FetchContent deletes and re-clones directories) can't
# reach the cache or another checkout. CMake clones files where the filesystem can, so on btrfs the
# copies take next to no space. Any entry can be deleted at any time.

set(PANDORA_DEPS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/ext")
# Names the cache entry that ext/ matches. Only written once ext/ is complete.
set(PANDORA_DEPS_STAMP "${PANDORA_DEPS_DIR}/.pandora-deps-cache")
file(SHA256 "${CMAKE_CURRENT_LIST_DIR}/FetchExternalDependencies.cmake" PANDORA_DEPS_KEY)

# Call before declaring the dependencies, after include(FetchContent).
function(pandora_restore_cached_dependencies)
    set(stamp "")
    if(EXISTS "${PANDORA_DEPS_STAMP}")
        file(READ "${PANDORA_DEPS_STAMP}" stamp)
        if(stamp STREQUAL PANDORA_DEPS_KEY)
            set(FETCHCONTENT_FULLY_DISCONNECTED ON PARENT_SCOPE)
            return()
        endif()
        # The pins have changed since: ext/ has to be replaced, from the cache or by downloading.
        file(REMOVE "${PANDORA_DEPS_STAMP}")
    endif()

    set(cache "$ENV{PANDORA_DEPS_CACHE}")
    if(cache STREQUAL "")
        return()
    elseif(NOT IS_ABSOLUTE "${cache}")
        message(WARNING "Pandora: ignoring PANDORA_DEPS_CACHE, it isn't an absolute path: ${cache}")
        return()
    endif()
    set(entry "${cache}/${PANDORA_DEPS_KEY}")

    # An ext/ that didn't come from the cache may have local changes, so it's neither replaced nor
    # saved. The Emscripten SDK also lives in there, but isn't one of these dependencies.
    file(GLOB existing "${PANDORA_DEPS_DIR}/*")
    list(REMOVE_ITEM existing "${PANDORA_DEPS_DIR}/emsdk")
    if(existing AND stamp STREQUAL "")
        return()
    endif()

    if(EXISTS "${entry}")
        message(STATUS "Pandora: copying external dependencies from ${entry}")
        if(existing)
            file(REMOVE_RECURSE ${existing})
        endif()
        file(COPY "${entry}/" DESTINATION "${PANDORA_DEPS_DIR}")
        file(WRITE "${PANDORA_DEPS_STAMP}" "${PANDORA_DEPS_KEY}")
        set(FETCHCONTENT_FULLY_DISCONNECTED ON PARENT_SCOPE)
    elseif(NOT existing AND TARGET_PLATFORM_NATIVE)
        # Only native builds download every dependency. Web builds use a subset of them.
        set(PANDORA_DEPS_SAVE_TO "${entry}" PARENT_SCOPE)
    endif()
endfunction()

# Call once every dependency has been made available.
function(pandora_save_cached_dependencies)
    if(NOT PANDORA_DEPS_SAVE_TO)
        return()
    endif()

    message(STATUS "Pandora: saving external dependencies to ${PANDORA_DEPS_SAVE_TO}")
    # Renamed into place once complete, so that nobody copies half an entry. If another checkout got
    # there first the rename fails, and its entry is as good as this one.
    string(RANDOM LENGTH 8 suffix)
    set(temp "${PANDORA_DEPS_SAVE_TO}.${suffix}.tmp")
    file(GLOB dependencies "${PANDORA_DEPS_DIR}/*")
    list(REMOVE_ITEM dependencies "${PANDORA_DEPS_DIR}/emsdk")
    file(COPY ${dependencies} DESTINATION "${temp}")
    file(RENAME "${temp}" "${PANDORA_DEPS_SAVE_TO}" RESULT result)
    if(NOT result EQUAL 0)
        file(REMOVE_RECURSE "${temp}")
    endif()
    file(WRITE "${PANDORA_DEPS_STAMP}" "${PANDORA_DEPS_KEY}")
endfunction()
