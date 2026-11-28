# Manifest-backed immutable third-party versions for SzEngine Next.
#
# The JSON manifest is the single source of truth. This module intentionally exposes
# metadata only; cmake/Dependencies.cmake creates the editor-facing imported targets.

if(DEFINED SZ_THIRDPARTY_VERSIONS_INCLUDED)
    return()
endif()
set(SZ_THIRDPARTY_VERSIONS_INCLUDED TRUE)

get_filename_component(SZ_ENGINE_ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
set(SZ_THIRDPARTY_MANIFEST_PATH "${SZ_ENGINE_ROOT}/Scripts/ThirdPartyDependencies.json"
    CACHE FILEPATH "Canonical third-party dependency manifest")

if(NOT EXISTS "${SZ_THIRDPARTY_MANIFEST_PATH}")
    message(FATAL_ERROR "Third-party dependency manifest not found: ${SZ_THIRDPARTY_MANIFEST_PATH}")
endif()

if(NOT DEFINED SZ_THIRDPARTY_ROOT)
    if(DEFINED ENV{SZ_THIRDPARTY_ROOT} AND NOT "$ENV{SZ_THIRDPARTY_ROOT}" STREQUAL "")
        set(SZ_THIRDPARTY_ROOT "$ENV{SZ_THIRDPARTY_ROOT}")
    else()
        set(SZ_THIRDPARTY_ROOT "${SZ_ENGINE_ROOT}/ThirdParty")
    endif()
endif()
set(SZ_THIRDPARTY_ROOT "${SZ_THIRDPARTY_ROOT}" CACHE PATH
    "Root directory containing immutable third-party checkouts")

if(NOT DEFINED SZ_THIRDPARTY_BUILD_ROOT)
    if(DEFINED ENV{SZ_THIRDPARTY_BUILD_ROOT} AND NOT "$ENV{SZ_THIRDPARTY_BUILD_ROOT}" STREQUAL "")
        set(SZ_THIRDPARTY_BUILD_ROOT "$ENV{SZ_THIRDPARTY_BUILD_ROOT}")
    else()
        set(SZ_THIRDPARTY_BUILD_ROOT "${SZ_ENGINE_ROOT}/build/ThirdParty")
    endif()
endif()
set(SZ_THIRDPARTY_BUILD_ROOT "${SZ_THIRDPARTY_BUILD_ROOT}" CACHE PATH
    "Root directory containing third-party build outputs")

file(READ "${SZ_THIRDPARTY_MANIFEST_PATH}" _sz_thirdparty_manifest_json)
string(JSON _sz_manifest_schema GET "${_sz_thirdparty_manifest_json}" schemaVersion)
if(NOT _sz_manifest_schema STREQUAL "1")
    message(FATAL_ERROR "Unsupported third-party manifest schema '${_sz_manifest_schema}'")
endif()
string(JSON SZ_THIRDPARTY_MANIFEST_VERSION GET "${_sz_thirdparty_manifest_json}" manifestVersion)
string(JSON _sz_dependency_count LENGTH "${_sz_thirdparty_manifest_json}" dependencies)
if(_sz_dependency_count LESS 1)
    message(FATAL_ERROR "Third-party manifest contains no dependencies")
endif()

set(SZ_THIRDPARTY_NAMES "")
math(EXPR _sz_last_dependency "${_sz_dependency_count} - 1")
foreach(_sz_index RANGE 0 ${_sz_last_dependency})
    string(JSON _sz_dependency_json GET "${_sz_thirdparty_manifest_json}" dependencies ${_sz_index})
    string(JSON _sz_name GET "${_sz_dependency_json}" name)
    string(JSON _sz_display_name GET "${_sz_dependency_json}" displayName)
    string(JSON _sz_url GET "${_sz_dependency_json}" url)
    string(JSON _sz_destination GET "${_sz_dependency_json}" destination)
    string(JSON _sz_commit GET "${_sz_dependency_json}" pinnedCommit)
    string(JSON _sz_pin_is_tag GET "${_sz_dependency_json}" pinIsReleaseTag)
    string(JSON _sz_tag_type GET "${_sz_dependency_json}" releaseTag TYPE)
    if(_sz_tag_type STREQUAL "STRING")
        string(JSON _sz_release_tag GET "${_sz_dependency_json}" releaseTag)
        string(JSON _sz_release_commit GET "${_sz_dependency_json}" releaseTagCommit)
    else()
        set(_sz_release_tag "none")
        set(_sz_release_commit "none")
    endif()
    string(JSON _sz_lfs GET "${_sz_dependency_json}" gitLfs)

    string(TOUPPER "${_sz_name}" _sz_upper)
    set(_sz_prefix "SZ_THIRDPARTY_${_sz_upper}")
    set(SZ_THIRDPARTY_NAMES "${SZ_THIRDPARTY_NAMES};${_sz_name}")
    set(${_sz_prefix}_NAME "${_sz_name}")
    set(${_sz_prefix}_DISPLAY_NAME "${_sz_display_name}")
    set(${_sz_prefix}_URL "${_sz_url}")
    set(${_sz_prefix}_DESTINATION "${_sz_destination}")
    set(${_sz_prefix}_SOURCE_DIR "${SZ_THIRDPARTY_ROOT}/${_sz_destination}")
    set(${_sz_prefix}_PINNED_COMMIT "${_sz_commit}")
    set(${_sz_prefix}_RELEASE_TAG "${_sz_release_tag}")
    set(${_sz_prefix}_RELEASE_TAG_COMMIT "${_sz_release_commit}")
    set(${_sz_prefix}_PIN_IS_RELEASE_TAG "${_sz_pin_is_tag}")
    set(${_sz_prefix}_GIT_LFS "${_sz_lfs}")

    string(JSON _sz_submodule_count LENGTH "${_sz_dependency_json}" submodules)
    set(_sz_submodules "")
    if(_sz_submodule_count GREATER 0)
        math(EXPR _sz_last_submodule "${_sz_submodule_count} - 1")
        foreach(_sz_submodule_index RANGE 0 ${_sz_last_submodule})
            string(JSON _sz_submodule_json GET "${_sz_dependency_json}" submodules ${_sz_submodule_index})
            string(JSON _sz_submodule_path GET "${_sz_submodule_json}" path)
            string(JSON _sz_submodule_url GET "${_sz_submodule_json}" url)
            string(JSON _sz_submodule_commit GET "${_sz_submodule_json}" commit)
            set(_sz_submodules "${_sz_submodules};${_sz_submodule_path}|${_sz_submodule_commit}|${_sz_submodule_url}")
        endforeach()
    endif()
    set(${_sz_prefix}_SUBMODULES "${_sz_submodules}")

    string(JSON _sz_license_count LENGTH "${_sz_dependency_json}" licenses)
    set(_sz_licenses "")
    if(_sz_license_count GREATER 0)
        math(EXPR _sz_last_license "${_sz_license_count} - 1")
        foreach(_sz_license_index RANGE 0 ${_sz_last_license})
            string(JSON _sz_license_json GET "${_sz_dependency_json}" licenses ${_sz_license_index})
            string(JSON _sz_license_source GET "${_sz_license_json}" sourcePath)
            string(JSON _sz_license_destination GET "${_sz_license_json}" destinationPath)
            string(JSON _sz_license_hash GET "${_sz_license_json}" sha256)
            set(_sz_licenses "${_sz_licenses};${_sz_license_source}|${_sz_license_destination}|${_sz_license_hash}")
        endforeach()
    endif()
    set(${_sz_prefix}_LICENSES "${_sz_licenses}")
endforeach()
list(REMOVE_ITEM SZ_THIRDPARTY_NAMES "")

# Verify one checkout without mutating it. The caller decides whether a failure is fatal.
function(sz_verify_thirdparty_checkout _sz_name)
    string(TOUPPER "${_sz_name}" _sz_upper)
    set(_sz_prefix "SZ_THIRDPARTY_${_sz_upper}")
    set(_sz_source "${${_sz_prefix}_SOURCE_DIR}")
    set(_sz_expected "${${_sz_prefix}_PINNED_COMMIT}")
    set(SZ_THIRDPARTY_VERIFY_RESULT "FAILED")
    set(SZ_THIRDPARTY_VERIFY_MESSAGE "")
    set(_sz_messages "")

    if(NOT IS_DIRECTORY "${_sz_source}")
        set(SZ_THIRDPARTY_VERIFY_RESULT "MISSING")
        set(SZ_THIRDPARTY_VERIFY_MESSAGE "Checkout is missing: ${_sz_source}")
        set(${_sz_prefix}_VERIFIED OFF PARENT_SCOPE)
        return()
    endif()

    find_package(Git QUIET)
    if(NOT GIT_EXECUTABLE)
        list(APPEND _sz_messages "Git was not found while verifying ${_sz_name}")
        set(SZ_THIRDPARTY_VERIFY_MESSAGE "${_sz_messages}")
        set(${_sz_prefix}_VERIFIED OFF PARENT_SCOPE)
        return()
    endif()

    execute_process(
        COMMAND "${GIT_EXECUTABLE}" -C "${_sz_source}" rev-parse HEAD
        RESULT_VARIABLE _sz_git_result
        OUTPUT_VARIABLE _sz_head
        ERROR_VARIABLE _sz_git_error
        OUTPUT_STRIP_TRAILING_WHITESPACE)
    if(NOT _sz_git_result EQUAL 0)
        list(APPEND _sz_messages "HEAD could not be read: ${_sz_git_error}")
    elseif(NOT _sz_head STREQUAL "${_sz_expected}")
        list(APPEND _sz_messages "HEAD is ${_sz_head}; expected ${_sz_expected}")
    endif()

    execute_process(
        COMMAND "${GIT_EXECUTABLE}" -C "${_sz_source}" status --porcelain=v1 --untracked-files=all
        RESULT_VARIABLE _sz_status_result
        OUTPUT_VARIABLE _sz_status
        ERROR_VARIABLE _sz_status_error
        OUTPUT_STRIP_TRAILING_WHITESPACE)
    if(NOT _sz_status_result EQUAL 0)
        list(APPEND _sz_messages "Working-tree status could not be read: ${_sz_status_error}")
    elseif(NOT _sz_status STREQUAL "")
        list(APPEND _sz_messages "Working tree is dirty: ${_sz_status}")
    endif()

    set(_sz_release_tag "${${_sz_prefix}_RELEASE_TAG}")
    if(NOT _sz_release_tag STREQUAL "none")
        execute_process(
            COMMAND "${GIT_EXECUTABLE}" -C "${_sz_source}" rev-parse "refs/tags/${_sz_release_tag}^{commit}"
            RESULT_VARIABLE _sz_tag_result
            OUTPUT_VARIABLE _sz_tag_commit
            ERROR_VARIABLE _sz_tag_error
            OUTPUT_STRIP_TRAILING_WHITESPACE)
        set(_sz_expected_tag_commit "${${_sz_prefix}_RELEASE_TAG_COMMIT}")
        if(NOT _sz_tag_result EQUAL 0)
            list(APPEND _sz_messages "Release tag ${_sz_release_tag} could not be resolved")
        elseif(NOT _sz_tag_commit STREQUAL "${_sz_expected_tag_commit}")
            list(APPEND _sz_messages "Release tag ${_sz_release_tag} resolves to ${_sz_tag_commit}; expected ${_sz_expected_tag_commit}")
        endif()
    endif()

    foreach(_sz_submodule IN LISTS ${_sz_prefix}_SUBMODULES)
        if(_sz_submodule STREQUAL "")
            continue()
        endif()
        string(REPLACE "|" ";" _sz_submodule_parts "${_sz_submodule}")
        list(GET _sz_submodule_parts 0 _sz_submodule_path)
        list(GET _sz_submodule_parts 1 _sz_submodule_commit)
        set(_sz_submodule_dir "${_sz_source}/${_sz_submodule_path}")
        execute_process(
            COMMAND "${GIT_EXECUTABLE}" -C "${_sz_submodule_dir}" rev-parse HEAD
            RESULT_VARIABLE _sz_submodule_result
            OUTPUT_VARIABLE _sz_submodule_head
            ERROR_VARIABLE _sz_submodule_error
            OUTPUT_STRIP_TRAILING_WHITESPACE)
        if(NOT _sz_submodule_result EQUAL 0)
            list(APPEND _sz_messages "Submodule ${_sz_submodule_path} is not initialized")
        elseif(NOT _sz_submodule_head STREQUAL "${_sz_submodule_commit}")
            list(APPEND _sz_messages "Submodule ${_sz_submodule_path} is ${_sz_submodule_head}; expected ${_sz_submodule_commit}")
        endif()
    endforeach()

    if(_sz_messages STREQUAL "")
        set(SZ_THIRDPARTY_VERIFY_RESULT "OK")
        set(SZ_THIRDPARTY_VERIFY_MESSAGE "${_sz_name} is at ${_sz_expected} with a clean tree and exact submodules")
        set(${_sz_prefix}_VERIFIED ON PARENT_SCOPE)
    else()
        string(REPLACE ";" "\n - " _sz_message_text "${_sz_messages}")
        set(SZ_THIRDPARTY_VERIFY_MESSAGE "${_sz_message_text}")
        set(${_sz_prefix}_VERIFIED OFF PARENT_SCOPE)
    endif()
endfunction()
