# Install rules and CPack configuration. Include last, after every target exists.

include(GNUInstallDirs)

install(DIRECTORY "${PROJECT_SOURCE_DIR}/include/"
        DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
        COMPONENT Development)

install(TARGETS Editor Frigga
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
        LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
        COMPONENT Engine)

# Shaders and editor assets land in build/Resources; ship them beside the binary
# so relative "./Resources/..." lookups keep working when launched from the
# install prefix / package root.
install(DIRECTORY "${CMAKE_BINARY_DIR}/Resources"
        DESTINATION ${CMAKE_INSTALL_BINDIR}
        COMPONENT Engine
        OPTIONAL)

install(DIRECTORY "${CMAKE_BINARY_DIR}/Sdk"
        DESTINATION ${CMAKE_INSTALL_BINDIR}
        COMPONENT Engine
        OPTIONAL)

install(FILES "${PROJECT_SOURCE_DIR}/LICENSE.txt" "${PROJECT_SOURCE_DIR}/README.md"
        DESTINATION ${CMAKE_INSTALL_DOCDIR}
        COMPONENT Engine)

set(CPACK_PACKAGE_NAME "Frigga")
set(CPACK_PACKAGE_VENDOR "Gilmar Sales")
set(CPACK_PACKAGE_CONTACT "gilmar.custodio@outlook.com.br")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Frigga game engine and editor")
set(CPACK_PACKAGE_VERSION ${PROJECT_VERSION})
set(CPACK_PACKAGE_INSTALL_DIRECTORY "Frigga")
set(CPACK_RESOURCE_FILE_LICENSE "${PROJECT_SOURCE_DIR}/LICENSE.txt")
set(CPACK_RESOURCE_FILE_README "${PROJECT_SOURCE_DIR}/README.md")
set(CPACK_GENERATOR "TGZ;ZIP")
set(CPACK_SOURCE_GENERATOR "TGZ")
set(CPACK_PACKAGE_FILE_NAME
        "frigga-${PROJECT_VERSION}-${CMAKE_SYSTEM_NAME}-${CMAKE_SYSTEM_PROCESSOR}")
include(CPack)
