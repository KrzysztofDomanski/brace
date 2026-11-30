# CPack settings. Build the dist preset, then run `cpack --preset dist`.

set(CPACK_PACKAGE_NAME ${PROJECT_NAME})
set(CPACK_PACKAGE_VERSION ${PROJECT_VERSION})
set(CPACK_PACKAGE_VENDOR "brace contributors")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Cargo-style command line front end for CMake C++ projects")
set(CPACK_PACKAGE_INSTALL_DIRECTORY ${PROJECT_NAME})
set(CPACK_PACKAGE_FILE_NAME "${PROJECT_NAME}-${PROJECT_VERSION}-${CMAKE_SYSTEM_NAME}-${CMAKE_SYSTEM_PROCESSOR}")

# The archive holds only the brace component: the executable and the README.
# bracelib's headers, library and CMake package files are installed too, but
# they are of no use outside brace's own build.
install(FILES ${PROJECT_SOURCE_DIR}/README.md DESTINATION ${CMAKE_INSTALL_DOCDIR}
        COMPONENT brace)
set(CPACK_ARCHIVE_COMPONENT_INSTALL ON)
set(CPACK_COMPONENTS_ALL brace)
set(CPACK_COMPONENTS_GROUPING ALL_COMPONENTS_IN_ONE)
# Component archives drop the brace-<version>-<system> folder by default.
set(CPACK_COMPONENT_INCLUDE_TOPLEVEL_DIRECTORY ON)

if(WIN32)
    set(CPACK_GENERATOR ZIP)
else()
    set(CPACK_GENERATOR ZIP TGZ)
endif()

include(CPack)
