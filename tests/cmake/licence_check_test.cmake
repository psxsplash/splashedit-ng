# Proves the licence coverage check can fire (and does not fire for nothing):
#   cmake -DROOT=<repo> -DDEPS=<FETCHCONTENT_BASE_DIR> -DTMP=<scratch> -P licence_check_test.cmake
# Each case runs licence_check_run.cmake doctored and asserts the exit status and
# that the message names the offender.
cmake_minimum_required(VERSION 3.24)  # policies for `cmake -P` (IN_LIST needs CMP0057)
set(failed "")
function(expect doctor want_fail needle)
    execute_process(COMMAND ${CMAKE_COMMAND} -DROOT=${ROOT} -DDEPS=${DEPS} -DTMP=${TMP} -DDOCTOR=${doctor}
                            -P ${ROOT}/tests/cmake/licence_check_run.cmake
        RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
    message(STATUS "case '${doctor}': exit ${rc}\n${err}${out}")
    if(want_fail)
        if(rc EQUAL 0)
            set(failed "${failed}\n  '${doctor}': the check did not fire" PARENT_SCOPE)
        elseif(NOT err MATCHES "${needle}")
            set(failed "${failed}\n  '${doctor}': the message does not say '${needle}'" PARENT_SCOPE)
        endif()
    elseif(NOT rc EQUAL 0)
        set(failed "${failed}\n  '${doctor}': the check fired on the real table: ${err}" PARENT_SCOPE)
    endif()
endfunction()

file(MAKE_DIRECTORY ${TMP})
expect(none FALSE "")
expect(drop:lz4 TRUE "FetchContent dependency 'lz4' has no entry")
expect(drop:SDL3 TRUE "FetchContent dependency 'SDL3' has no entry")
expect(drop:third_party/zlib TRUE "git submodule 'third_party/zlib' has no entry")
expect(drop:third_party/support/third_party/fmt TRUE "compiled piece of support 'third_party/support/third_party/fmt' has no entry")
expect(drop:font-lucide TRUE "bundled font licence .*Lucide-LICENSE.txt' has no entry")
expect(empty:imgui TRUE "entry 'imgui': licence file '.*empty.txt' is empty")
expect(missing:stb TRUE "entry 'stb': licence file '.*not-there.txt' does not exist")

if(failed)
    message(FATAL_ERROR "licence check test failed:${failed}")
endif()
message(STATUS "licence check test: every doctored table was refused, the real one passed")
