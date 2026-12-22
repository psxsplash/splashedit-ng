# Third-party licences: the table (licences_list.cmake), the coverage check that
# fails the configure when a dependency has no entry, and the build-time
# generation of licences.inc and THIRD_PARTY_LICENSES.txt. Include after every
# FetchContent_MakeAvailable the entries read a source dir from.
include(${CMAKE_CURRENT_LIST_DIR}/LicenceTable.cmake)
include(${CMAKE_CURRENT_LIST_DIR}/licences_list.cmake)
splashedit_check_licences(${CMAKE_CURRENT_SOURCE_DIR})
splashedit_generate_licences(${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_BINARY_DIR}/generated)
