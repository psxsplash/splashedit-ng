# One run of the third-party licence coverage check, optionally doctored:
#   cmake -DROOT=<repo> -DDEPS=<FETCHCONTENT_BASE_DIR> -DDOCTOR=<what> -P licence_check_run.cmake
# DOCTOR: none | drop:<id> (remove the entry) | empty:<id> (point its file at an
# empty one) | missing:<id> (point it at a file that is not there)
# Exits non-zero, with the message on stderr, when the check fires.
cmake_minimum_required(VERSION 3.24)  # policies for `cmake -P` (IN_LIST needs CMP0057)
set(CMAKE_CURRENT_SOURCE_DIR ${ROOT})
include(${ROOT}/cmake/LicenceTable.cmake)
foreach(n imgui stb nlohmann_json recastnavigation psxlua dr_libs cgltf ufbx meshoptimizer lz4 args googletest)
    set(${n}_SOURCE_DIR ${DEPS}/${n}-src)
endforeach()
include(${ROOT}/cmake/licences_list.cmake)

if(DOCTOR MATCHES "^([a-z]+):(.+)$")
    set(how ${CMAKE_MATCH_1})
    set(id ${CMAKE_MATCH_2})
    if(NOT id IN_LIST SPLASHEDIT_LIC_IDS)
        message(FATAL_ERROR "test bug: no entry '${id}' to doctor")
    endif()
    if(how STREQUAL "drop")
        list(REMOVE_ITEM SPLASHEDIT_LIC_IDS ${id})
    elseif(how STREQUAL "empty")
        file(WRITE ${TMP}/empty.txt "")
        set(SPLASHEDIT_LIC_${id}_FILE ${TMP}/empty.txt)
    elseif(how STREQUAL "missing")
        set(SPLASHEDIT_LIC_${id}_FILE ${TMP}/not-there.txt)
    else()
        message(FATAL_ERROR "test bug: unknown doctoring '${how}'")
    endif()
endif()

splashedit_check_licences(${ROOT})
message(STATUS "licence check passed")
