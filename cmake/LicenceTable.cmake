# The machinery behind the third-party licence table: the entry macro, the
# coverage check and the build-time generation. The entries themselves are in
# licences_list.cmake; cmake/licences.cmake ties the three together.

# splashedit_licence(ID <id> NAME <display name> URL <homepage> FILE <licence file>
#                    [EXTRACT <regex>])
# ID is what the coverage check matches against: the FetchContent_Declare name,
# a .gitmodules path, third_party/support/third_party/<dir> for a piece of
# support that is compiled, or a free-form id for the rest. FILE is read as is at
# build time. EXTRACT (a CMake regex) keeps only the part of FILE it matches,
# for a licence that lives in a source comment.
# A function, not a macro: a macro would unescape the backslashes of EXTRACT again.
function(splashedit_licence)
    cmake_parse_arguments(_LIC "" "ID;NAME;URL;FILE;EXTRACT" "" ${ARGN})
    foreach(_k ID NAME URL FILE)
        if(NOT _LIC_${_k})
            message(FATAL_ERROR "splashedit_licence(${ARGN}): ${_k} is missing")
        endif()
    endforeach()
    set(SPLASHEDIT_LIC_IDS ${SPLASHEDIT_LIC_IDS} "${_LIC_ID}" PARENT_SCOPE)
    set(SPLASHEDIT_LIC_${_LIC_ID}_NAME "${_LIC_NAME}" PARENT_SCOPE)
    set(SPLASHEDIT_LIC_${_LIC_ID}_URL "${_LIC_URL}" PARENT_SCOPE)
    set(SPLASHEDIT_LIC_${_LIC_ID}_FILE "${_LIC_FILE}" PARENT_SCOPE)
    set(SPLASHEDIT_LIC_${_LIC_ID}_EXTRACT "${_LIC_EXTRACT}" PARENT_SCOPE)
endfunction()

# splashedit_no_licence(<name or path> <why>): a target, a system package or a
# directory of media that needs no entry: ours, or not shipped by us. An entry
# may also be named here for a target called otherwise (recast is built from
# recastnavigation): give its id as the reason with a leading '='.
function(splashedit_no_licence WHAT WHY)
    if(WHY STREQUAL "")
        message(FATAL_ERROR "splashedit_no_licence(${WHAT}): say why")
    endif()
    set(SPLASHEDIT_NO_LICENCE ${SPLASHEDIT_NO_LICENCE} "${WHAT}" PARENT_SCOPE)
    set(SPLASHEDIT_NO_LICENCE_${WHAT} "${WHY}" PARENT_SCOPE)
endfunction()

# Fails (FATAL_ERROR, naming every offender) when a dependency under ROOT has no
# entry, or an entry's licence file is missing, empty or does not match its
# EXTRACT. The dependencies are derived from ROOT's own files:
#   - every name given to FetchContent_Declare in CMakeLists.txt, core/, cli/,
#     third_party/ and cmake/ (SDL3 and freetype too, though only fetched when
#     the system has no copy),
#   - every `path =` in .gitmodules,
#   - every ${SUPPORT_DIR}/third_party/<dir>/ that third_party/CMakeLists.txt
#     compiles from the support submodule,
#   - every *LICENSE* file in assets/fonts, and every font there, whose licence
#     is the *LICENSE* file starting with the font's name up to its first '-',
#   - every library those files add by hand (add_library, aliases aside) and
#     every package they take from the system (find_package),
#   - every picture, sound, font, model and icon under assets/, templates/ and
#     examples/.
# The last two pass with an entry or a splashedit_no_licence() line.
# An in-tree copy of a fetched dependency's licence must carry its GIT_TAG in the
# file name, so bumping the pin without refreshing the copy is caught.
function(splashedit_check_licences ROOT)
    set(errors "")
    set(have "")
    foreach(id ${SPLASHEDIT_LIC_IDS})
        string(TOLOWER "${id}" lid)
        list(APPEND have "${lid}")
    endforeach()

    set(cmls ${ROOT}/CMakeLists.txt ${ROOT}/third_party/CMakeLists.txt ${ROOT}/core/CMakeLists.txt ${ROOT}/cli/CMakeLists.txt)
    file(GLOB extra ${ROOT}/cmake/*.cmake)
    list(APPEND cmls ${extra})
    set(declared "")
    foreach(f ${cmls})
        if(NOT EXISTS "${f}")
            continue()
        endif()
        file(STRINGS "${f}" lines REGEX "^[ \t]*FetchContent_Declare\\([ \t]*[A-Za-z0-9_]+")
        foreach(l ${lines})
            string(REGEX REPLACE "^[ \t]*FetchContent_Declare\\([ \t]*([A-Za-z0-9_]+).*$" "\\1" n "${l}")
            list(APPEND declared "${n}")
        endforeach()
    endforeach()
    foreach(n ${declared})
        string(TOLOWER "${n}" ln)
        if(NOT ln IN_LIST have)
            string(APPEND errors "\n  FetchContent dependency '${n}' has no entry")
        endif()
    endforeach()

    if(EXISTS "${ROOT}/.gitmodules")
        file(STRINGS "${ROOT}/.gitmodules" lines REGEX "^[ \t]*path[ \t]*=")
        foreach(l ${lines})
            string(REGEX REPLACE "^[ \t]*path[ \t]*=[ \t]*(.*[^ \t])[ \t]*$" "\\1" p "${l}")
            string(TOLOWER "${p}" lp)
            if(NOT lp IN_LIST have)
                string(APPEND errors "\n  git submodule '${p}' has no entry")
            endif()
        endforeach()
    endif()

    if(EXISTS "${ROOT}/third_party/CMakeLists.txt")
        file(STRINGS "${ROOT}/third_party/CMakeLists.txt" lines REGEX "SUPPORT_DIR\\}/third_party/[A-Za-z0-9_.-]+/")
        set(pieces "")
        foreach(l ${lines})
            string(REGEX MATCHALL "SUPPORT_DIR\\}/third_party/[A-Za-z0-9_.-]+/" ms "${l}")
            foreach(m ${ms})
                string(REGEX REPLACE "SUPPORT_DIR\\}/third_party/([A-Za-z0-9_.-]+)/" "third_party/support/third_party/\\1" p "${m}")
                list(APPEND pieces "${p}")
            endforeach()
        endforeach()
        list(REMOVE_DUPLICATES pieces)
        foreach(p ${pieces})
            string(TOLOWER "${p}" lp)
            if(NOT lp IN_LIST have)
                string(APPEND errors "\n  compiled piece of support '${p}' has no entry")
            endif()
        endforeach()
    endif()

    set(files "")
    foreach(id ${SPLASHEDIT_LIC_IDS})
        list(APPEND files "${SPLASHEDIT_LIC_${id}_FILE}")
    endforeach()
    set(noted "")
    foreach(w ${SPLASHEDIT_NO_LICENCE})
        if(SPLASHEDIT_NO_LICENCE_${w} MATCHES "^=(.*)$")
            string(TOLOWER "${CMAKE_MATCH_1}" as)
            if(NOT as IN_LIST have)
                string(APPEND errors "\n  '${w}' is covered by '${CMAKE_MATCH_1}', which has no entry")
            endif()
        endif()
        string(TOLOWER "${w}" lw)
        list(APPEND noted "${lw}")
    endforeach()
    foreach(f ${cmls})
        if(NOT EXISTS "${f}")
            continue()
        endif()
        file(STRINGS "${f}" lines REGEX "^[ \t]*([Aa][Dd][Dd]_[Ll][Ii][Bb][Rr][Aa][Rr][Yy]|[Ff][Ii][Nn][Dd]_[Pp][Aa][Cc][Kk][Aa][Gg][Ee])[ \t]*\\(")
        foreach(l ${lines})
            if(l MATCHES "[ \t]ALIAS[ \t]")
                continue()
            endif()
            string(REGEX MATCH "^[ \t]*([A-Za-z_]+)[ \t]*\\([ \t]*([^ \t)]*)" m "${l}")
            if("${CMAKE_MATCH_2}" STREQUAL "")
                string(APPEND errors "\n  ${f}: put the name on the same line as ${CMAKE_MATCH_1}(, or this check cannot read it")
                continue()
            endif()
            string(TOLOWER "${CMAKE_MATCH_2}" ln)
            if(NOT ln IN_LIST have AND NOT ln IN_LIST noted)
                string(APPEND errors "\n  ${CMAKE_MATCH_1}(${CMAKE_MATCH_2}) has no entry and no splashedit_no_licence() line")
            endif()
        endforeach()
    endforeach()

    foreach(dir assets templates examples)
        file(GLOB_RECURSE media RELATIVE ${ROOT} ${ROOT}/${dir}/*)
        foreach(m ${media})
            string(TOLOWER "${m}" lm)
            if(NOT lm MATCHES "\\.(png|jpg|jpeg|bmp|tga|gif|svg|ico|icns|wav|ogg|mp3|flac|xm|mod|it|ttf|otf|glb|gltf|fbx|obj|blend|mesh)$")
                continue()
            endif()
            set(ok FALSE)
            foreach(w ${SPLASHEDIT_NO_LICENCE})
                string(FIND "${m}" "${w}/" at)
                if(at EQUAL 0)
                    set(ok TRUE)
                    break()
                endif()
            endforeach()
            if(NOT ok AND lm MATCHES "^assets/fonts/([^/-]+)[^/]*\\.(ttf|otf)$")
                get_filename_component(family "${CMAKE_MATCH_1}" NAME_WE)
                string(TOLOWER "${family}" family)
                foreach(f ${files})
                    get_filename_component(base "${f}" NAME)
                    string(TOLOWER "${base}" base)
                    string(FIND "${base}" "${family}-license" at)
                    if(at EQUAL 0)
                        set(ok TRUE)
                        break()
                    endif()
                endforeach()
            endif()
            if(NOT ok)
                string(APPEND errors "\n  '${m}' has no entry and is in no splashedit_no_licence() directory")
            endif()
        endforeach()
    endforeach()

    file(GLOB fonts ${ROOT}/assets/fonts/*LICENSE*)
    foreach(f ${fonts})
        if(NOT f IN_LIST files)
            string(APPEND errors "\n  bundled font licence '${f}' has no entry")
        endif()
    endforeach()

    foreach(id ${SPLASHEDIT_LIC_IDS})
        set(f "${SPLASHEDIT_LIC_${id}_FILE}")
        if(NOT EXISTS "${f}")
            string(APPEND errors "\n  entry '${id}': licence file '${f}' does not exist")
            continue()
        endif()
        file(SIZE "${f}" sz)
        if(sz EQUAL 0)
            string(APPEND errors "\n  entry '${id}': licence file '${f}' is empty")
            continue()
        endif()
        if(SPLASHEDIT_LIC_${id}_EXTRACT)
            file(READ "${f}" body)
            string(REGEX MATCH "${SPLASHEDIT_LIC_${id}_EXTRACT}" got "${body}")
            if(NOT got)
                string(APPEND errors "\n  entry '${id}': EXTRACT matches nothing in '${f}'")
            endif()
        endif()
        # An in-tree copy of a fetched dependency's licence names the tag it came from.
        get_filename_component(dir "${f}" DIRECTORY)
        get_filename_component(base "${f}" NAME)
        if(dir STREQUAL "${ROOT}/third_party/licences")
            foreach(src ${cmls})
                if(NOT EXISTS "${src}")
                    continue()
                endif()
                file(READ "${src}" text)
                string(REGEX MATCH "FetchContent_Declare\\(${id}[^)]*GIT_TAG[ \t]+([^ \t\r\n)]+)" m "${text}")
                if(m)
                    string(FIND "${base}" "${CMAKE_MATCH_1}" at)
                    if(at EQUAL -1)
                        string(APPEND errors "\n  entry '${id}': '${base}' does not carry the pinned GIT_TAG ${CMAKE_MATCH_1}")
                    endif()
                endif()
            endforeach()
        endif()
    endforeach()

    if(errors)
        message(FATAL_ERROR "Third-party licence table (cmake/licences_list.cmake) is incomplete:${errors}\n"
                            "Add a splashedit_licence() entry pointing at the dependency's own licence file, "
                            "or a splashedit_no_licence() line when it is ours or not shipped.")
    endif()
endfunction()

# Sets up the build-time generation of ${OUT_DIR}/licences.inc (what
# src/editor/licences.cpp includes) and ${OUT_DIR}/THIRD_PARTY_LICENSES.txt, from
# the entries, through cmake -P cmake/GenerateLicences.cmake. Every licence file is
# a dependency, so editing one regenerates both.
function(splashedit_generate_licences ROOT OUT_DIR)
    set(manifest "")
    set(n 0)
    set(files "")
    foreach(id ${SPLASHEDIT_LIC_IDS})
        string(APPEND manifest "set(LIC_${n}_NAME [=[${SPLASHEDIT_LIC_${id}_NAME}]=])\n"
                               "set(LIC_${n}_URL [=[${SPLASHEDIT_LIC_${id}_URL}]=])\n"
                               "set(LIC_${n}_FILE [=[${SPLASHEDIT_LIC_${id}_FILE}]=])\n"
                               "set(LIC_${n}_EXTRACT [=[${SPLASHEDIT_LIC_${id}_EXTRACT}]=])\n")
        list(APPEND files "${SPLASHEDIT_LIC_${id}_FILE}")
        math(EXPR n "${n} + 1")
    endforeach()
    string(APPEND manifest "set(LIC_COUNT ${n})\n")
    # Only rewritten when the entries change.
    file(CONFIGURE OUTPUT ${OUT_DIR}/licences_manifest.cmake CONTENT "${manifest}" @ONLY NEWLINE_STYLE UNIX)
    add_custom_command(
        OUTPUT ${OUT_DIR}/licences.inc ${OUT_DIR}/THIRD_PARTY_LICENSES.txt
        COMMAND ${CMAKE_COMMAND} -DMANIFEST=${OUT_DIR}/licences_manifest.cmake -DOUT_INC=${OUT_DIR}/licences.inc
                -DOUT_TXT=${OUT_DIR}/THIRD_PARTY_LICENSES.txt -P ${ROOT}/cmake/GenerateLicences.cmake
        DEPENDS ${OUT_DIR}/licences_manifest.cmake ${ROOT}/cmake/GenerateLicences.cmake ${files}
        COMMENT "Generating third-party licence texts"
        VERBATIM)
    add_custom_target(third_party_licences ALL DEPENDS ${OUT_DIR}/licences.inc ${OUT_DIR}/THIRD_PARTY_LICENSES.txt)
endfunction()
