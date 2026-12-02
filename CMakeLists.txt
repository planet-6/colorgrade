cmake_minimum_required(VERSION 3.21)
project(ColorGrade CXX)

if(NOT APPLE)
    message(FATAL_ERROR "ColorGrade currently only targets macOS (FFGL .bundle build).")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# ColorGrade is its own repository: the FFGL SDK (vendor/ffgl submodule), the
# bundle Info.plist template and the install script all live inside it. It
# started as a folder of the Planet 6 Advanced Output plugins repo, which is why
# REPO_ROOT exists at all; it now simply names this directory.
set(REPO_ROOT "${CMAKE_SOURCE_DIR}")

# FFGL SDK example plugins are not built: FFGL_BUILD_EXAMPLE_PLUGINS defaults to OFF
# automatically here because we're including the SDK as a subdirectory of our own
# project (CMAKE_SOURCE_DIR != vendor/ffgl's CMAKE_CURRENT_SOURCE_DIR).
add_subdirectory("${REPO_ROOT}/vendor/ffgl" "${CMAKE_BINARY_DIR}/vendor-ffgl")

# No tinyxml2, no ScreenSetupParser, no SequenceFileParser: ColorGrade is the one
# plugin here that reads nothing off disk except its own shaders. It is a
# full-frame colour operator and knows nothing about slices.
add_library(ColorGrade MODULE
    src/ColorGradePlugin.h
    src/ColorGradePlugin.cpp
)

target_link_libraries(ColorGrade PRIVATE
    ffgl::sdk
    "-framework OpenGL"
    "-framework CoreFoundation"
)

target_include_directories(ColorGrade PRIVATE
    "${CMAKE_SOURCE_DIR}/src"
)

# Dev-loop shader loading: read straight from disk so edits show up on the
# next build without a re-embed step, same convention as Chaser/SliceEdge/Tiler.
target_compile_definitions(ColorGrade PRIVATE
    COLORGRADE_SHADER_DIR="${CMAKE_SOURCE_DIR}/shaders"
)

set_target_properties(ColorGrade PROPERTIES
    BUNDLE TRUE
    BUNDLE_EXTENSION "bundle"
    OUTPUT_NAME "ColorGrade"
    PREFIX ""
    MACOSX_BUNDLE_INFO_PLIST "${REPO_ROOT}/cmake/Info.plist.in"
    MACOSX_BUNDLE_GUI_IDENTIFIER "com.gregorkunc.colorgrade"
    MACOSX_BUNDLE_BUNDLE_NAME "ColorGrade"
    MACOSX_BUNDLE_BUNDLE_VERSION "1.0"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "1.0"
)

# Dev-loop install target: symlinks the built .bundle into Resolume's
# "Extra Effects" folder so `cmake --build build --target install_dev`
# is all that's needed between edit/build/test cycles.
add_custom_target(install_dev
    COMMAND "${REPO_ROOT}/scripts/install_dev.sh" "$<TARGET_BUNDLE_DIR:ColorGrade>"
    DEPENDS ColorGrade
    COMMENT "Symlinking ColorGrade.bundle into ~/Documents/Resolume/Extra Effects"
)
